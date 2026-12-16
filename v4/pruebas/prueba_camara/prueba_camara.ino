/*
 * ==================================================================
 *  PRUEBA DE LA CÁMARA (ESP32-S3) - ¿falla la ida o la vuelta?
 * ==================================================================
 *  Programa TEMPORAL. Después hay que volver a subir camara_v4.0.ino.
 *  Mismas conexiones y ajustes de placa que camara_v4.0.ino.
 *
 *  - A los 30 s hace una foto y desde entonces envía el aviso
 *    "foto hecha" cada 2 s, SIN esperar a que se lo pidan (VUELTA).
 *  - Escribe en el Monitor Serie (115200) todo lo que le llega del
 *    satélite (IDA).
 * ==================================================================
 */


// ==================================================================
//  LIBRERÍAS
// ==================================================================

#include "esp_camera.h"










// ==================================================================
//  PINES
// ==================================================================


// ------------------------ Satélite y LEDs -------------------------

const int PIN_RX_SAT    = 41;  // RX <- divisor <- pin 1 (TX) del Arduino
const int PIN_TX_SAT    = 42;  // TX -> pin 0 (RX) del Arduino
const int PIN_FLASH     = 1;   // LED blanco: se enciende durante la foto
const int PIN_LED_TROZO = 47;  // Parpadea con cada trozo enviado



// ----------------- Cámara (Freenove ESP32-S3 WROOM) ---------------
// Los mismos que el modelo "ESP32S3_EYE" del ejemplo CameraWebServer

const int CAM_PWDN  = -1;
const int CAM_RESET = -1;
const int CAM_XCLK  = 15;
const int CAM_SIOD  = 4;
const int CAM_SIOC  = 5;
const int CAM_Y9    = 16;
const int CAM_Y8    = 17;
const int CAM_Y7    = 18;
const int CAM_Y6    = 12;
const int CAM_Y5    = 10;
const int CAM_Y4    = 8;
const int CAM_Y3    = 9;
const int CAM_Y2    = 11;
const int CAM_VSYNC = 6;
const int CAM_HREF  = 7;
const int CAM_PCLK  = 13;










// ==================================================================
//  CONFIGURACIÓN
// ==================================================================


// ------------------------- Comunicación ---------------------------

const long BAUDIOS_SAT   = 9600;    // Igual que BAUDIOS_CAMARA en satelite_v4.0.ino
const long BAUDIOS_DEBUG = 115200;  // Monitor Serie (USB UART), solo para pruebas
const int  TAM_TROZO     = 45;      // Bytes de foto por trozo (múltiplo de 3)
const int  TAM_LINEA     = 24;      // Bytes máximos de una orden del satélite



// ---------------------------- Foto --------------------------------

// Tamaño de la foto: más grande = más bonita pero tarda más en llegar.
// Con ~75 bytes/s por radio:  QQVGA 160x120 (~2-3 KB) ~ 30-40 s
//                             QVGA  320x240 (~5-8 KB) ~ 1-2 min
const framesize_t RESOLUCION = FRAMESIZE_QVGA;
const int CALIDAD_JPEG = 20;        // 10-63: cuanto MÁS alto, MÁS comprimida (y peor)
const unsigned long FLASH_PREVIO_MS = 150;   // Flash encendido antes de disparar



// ----------------------------- LED --------------------------------

const unsigned long DURACION_LED_MS = 40;

const unsigned long ESPERA_INICIAL_MS = 30000;  // Cuándo se hace la foto
const unsigned long PERIODO_AVISO_MS  = 2000;   // Cada cuánto se repite el aviso










// ==================================================================
//  ESTADO (variables globales)
// ==================================================================

uint8_t *foto = NULL;       // JPEG de la última foto (en PSRAM)
size_t   tamFoto = 0;       // Bytes de la foto
int      numTrozos = 0;

char bufSat[TAM_LINEA];     // Orden en construcción desde el satélite
byte idxSat = 0;

bool ledTrozo = false;
unsigned long tLedTrozo = 0;










// ==================================================================
//  UTILIDADES
// ==================================================================


/* Lee caracteres de un canal serie sin bloquear y va formando una línea
 * (igual que en los Arduinos).
 * Parámetros: canal (puerto), buf (buffer destino), idx (posición actual,
 *   se conserva entre llamadas), tam (tamaño del buffer).
 * Resultado: true cuando hay una línea completa (no vacía) en buf. */
bool leerLinea(Stream &canal, char *buf, byte &idx, byte tam) {
  while (canal.available()) {
    char c = canal.read();
    if (c == '\n') {
      buf[idx] = 0;
      bool hayLinea = (idx > 0);
      idx = 0;
      if (hayLinea) return true;
    } else if (c != '\r') {
      if (idx < tam - 1) buf[idx++] = c;
      else idx = 0;                       // Línea demasiado larga: se descarta
    }
  }
  return false;
}



/* Enciende el LED de trozo enviado (se apaga solo en gestionarLed).
 * Parámetros: ninguno. Resultado: ninguno. */
void parpadearLedTrozo() {
  digitalWrite(PIN_LED_TROZO, HIGH);
  ledTrozo = true;
  tLedTrozo = millis();
}



/* Apaga el LED de trozo cuando ha pasado DURACION_LED_MS.
 * Parámetros: ninguno. Resultado: ninguno. */
void gestionarLed() {
  if (ledTrozo && millis() - tLedTrozo >= DURACION_LED_MS) {
    digitalWrite(PIN_LED_TROZO, LOW);
    ledTrozo = false;
  }
}










// ==================================================================
//  CHECKSUM Y BASE64
// ==================================================================


/* Suma de todos los bytes del texto truncada a un byte (como en los Arduinos).
 * Parámetros: s (texto), n (nº de bytes). Resultado: 0-255. */
byte calcularChecksum(const char *s, int n) {
  byte suma = 0;
  for (int i = 0; i < n; i++) suma += (byte)s[i];
  return suma;
}



/* Envía una línea al satélite añadiéndole "*HH" y '\n'.
 * Parámetros: linea (mensaje sin checksum). Resultado: ninguno. */
void enviarLinea(const char *linea) {
  char cs[6];
  snprintf(cs, sizeof(cs), "*%02X\n", calcularChecksum(linea, strlen(linea)));
  Serial1.print(linea);
  Serial1.print(cs);
}



/* Convierte bytes a base64: cada 3 bytes (24 bits) se parten en 4
 * grupos de 6 bits, y cada grupo (0-63) se escribe con un carácter de
 * la tabla. Si al final sobran 1 o 2 bytes se rellena con '='.
 * Parámetros: datos, n (nº de bytes), salida (debe caber 4*(n+2)/3 + 1).
 * Resultado: ninguno (salida queda terminada en '\0'). */
void codificarBase64(const uint8_t *datos, int n, char *salida) {
  static const char TABLA[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  int j = 0;
  for (int i = 0; i < n; i += 3) {
    uint32_t grupo = (uint32_t)datos[i] << 16;                 // 1er byte
    if (i + 1 < n) grupo |= (uint32_t)datos[i + 1] << 8;       // 2º byte
    if (i + 2 < n) grupo |= datos[i + 2];                      // 3er byte

    salida[j++] = TABLA[(grupo >> 18) & 0x3F];
    salida[j++] = TABLA[(grupo >> 12) & 0x3F];
    salida[j++] = (i + 1 < n) ? TABLA[(grupo >> 6) & 0x3F] : '=';
    salida[j++] = (i + 2 < n) ? TABLA[grupo & 0x3F] : '=';
  }
  salida[j] = '\0';
}










// ==================================================================
//  CÁMARA
// ==================================================================


/* Configura y arranca la cámara.
 * Parámetros: ninguno. Resultado: true si la cámara funciona. */
bool iniciarCamara() {
  camera_config_t config = {};
  config.pin_pwdn     = CAM_PWDN;
  config.pin_reset    = CAM_RESET;
  config.pin_xclk     = CAM_XCLK;
  config.pin_sccb_sda = CAM_SIOD;
  config.pin_sccb_scl = CAM_SIOC;
  config.pin_d7       = CAM_Y9;
  config.pin_d6       = CAM_Y8;
  config.pin_d5       = CAM_Y7;
  config.pin_d4       = CAM_Y6;
  config.pin_d3       = CAM_Y5;
  config.pin_d2       = CAM_Y4;
  config.pin_d1       = CAM_Y3;
  config.pin_d0       = CAM_Y2;
  config.pin_vsync    = CAM_VSYNC;
  config.pin_href     = CAM_HREF;
  config.pin_pclk     = CAM_PCLK;

  config.xclk_freq_hz = 20000000;
  config.ledc_timer   = LEDC_TIMER_0;
  config.ledc_channel = LEDC_CHANNEL_0;
  config.pixel_format = PIXFORMAT_JPEG;
  config.frame_size   = RESOLUCION;
  config.jpeg_quality = CALIDAD_JPEG;
  config.fb_count     = 1;
  config.grab_mode    = CAMERA_GRAB_WHEN_EMPTY;
  config.fb_location  = psramFound() ? CAMERA_FB_IN_PSRAM : CAMERA_FB_IN_DRAM;

  if (esp_camera_init(&config) != ESP_OK) return false;

  // Ajustes del sensor OV3660 (los mismos que usa el ejemplo CameraWebServer)
  sensor_t *s = esp_camera_sensor_get();
  if (s->id.PID == OV3660_PID) {
    s->set_vflip(s, 1);           // La imagen sale al revés
    s->set_brightness(s, 1);
    s->set_saturation(s, -2);
  }
  return true;
}



/* Hace una foto con flash y la copia a la memoria propia (así la
 * cámara queda libre y la foto se puede repartir en trozos con calma).
 * Parámetros: ninguno.
 * Resultado: 0 si va bien, 1 si la cámara falla, 2 si no hay memoria. */
int hacerFoto() {
  digitalWrite(PIN_FLASH, HIGH);
  delay(FLASH_PREVIO_MS);                         // Que la cámara se ajuste a la luz

  // La primera imagen puede ser una antigua (hecha antes del flash): se tira
  camera_fb_t *fb = esp_camera_fb_get();
  if (fb) esp_camera_fb_return(fb);
  fb = esp_camera_fb_get();

  digitalWrite(PIN_FLASH, LOW);
  if (!fb) return 1;

  // ---- Copia de la foto (se libera la anterior) ----
  free(foto);
  foto = (uint8_t *)ps_malloc(fb->len);
  if (!foto) foto = (uint8_t *)malloc(fb->len);   // Sin PSRAM: memoria normal
  if (!foto) {
    esp_camera_fb_return(fb);
    tamFoto = numTrozos = 0;
    return 2;
  }
  memcpy(foto, fb->buf, fb->len);
  tamFoto = fb->len;
  numTrozos = (tamFoto + TAM_TROZO - 1) / TAM_TROZO;   // Redondeo hacia arriba
  esp_camera_fb_return(fb);
  return 0;
}










// ==================================================================
//  ÓRDENES DEL SATÉLITE
// ==================================================================


/* Envía el aviso "foto hecha" aunque nadie lo haya pedido.
 * Parámetros: ninguno. Resultado: ninguno. */
void enviarAviso() {
  char linea[32];
  snprintf(linea, sizeof(linea), "11:%u:%d", (unsigned)tamFoto, numTrozos);
  enviarLinea(linea);
  Serial.printf("ENVIADO al satélite:   %s\n", linea);
  parpadearLedTrozo();
}



/* Responde a "T:<n>": envía el trozo n en base64.
 * Parámetros: n (número de trozo). Resultado: ninguno. */
void ordenTrozo(int n) {
  if (foto == NULL || n < 0 || n >= numTrozos) {
    enviarLinea("13:3");
    return;
  }

  size_t inicio = (size_t)n * TAM_TROZO;
  int bytes = min((size_t)TAM_TROZO, tamFoto - inicio);   // El último es más corto

  char b64[4 * (TAM_TROZO / 3) + 4];
  codificarBase64(foto + inicio, bytes, b64);

  char linea[sizeof(b64) + 16];
  snprintf(linea, sizeof(linea), "12:%d:%s", n, b64);
  enviarLinea(linea);
  parpadearLedTrozo();
}



/* Muestra lo que llega del satélite y contesta a las peticiones de trozos.
 * A "F:" no hace falta contestar: el aviso se envía solo.
 * Parámetros: ninguno. Resultado: ninguno. */
void tareaSatelite() {
  if (!leerLinea(Serial1, bufSat, idxSat, sizeof(bufSat))) return;
  Serial.printf("RECIBIDO del satélite: %s\n", bufSat);

  if (strncmp(bufSat, "T:", 2) == 0 && bufSat[2] != '\0') ordenTrozo(atoi(bufSat + 2));
}



/* A los 30 s hace la foto y después repite el aviso cada 2 s.
 * Parámetros: ninguno. Resultado: ninguno. */
void tareaPrueba() {
  static unsigned long tAviso = 0;
  if (millis() < ESPERA_INICIAL_MS || millis() - tAviso < PERIODO_AVISO_MS) return;
  tAviso = millis();

  if (foto == NULL) {
    int error = hacerFoto();
    if (error) {
      Serial.printf("Error al hacer la foto (%d)\n", error);
      return;
    }
    Serial.println("Foto hecha. AHORA pulsa 'Pedir foto' en la interfaz.");
  }
  enviarAviso();
}



// ==================================================================
//  SETUP Y LOOP
// ==================================================================


void setup() {
  pinMode(PIN_FLASH, OUTPUT);
  pinMode(PIN_LED_TROZO, OUTPUT);
  digitalWrite(PIN_FLASH, LOW);
  digitalWrite(PIN_LED_TROZO, LOW);

  Serial.begin(BAUDIOS_DEBUG);
  Serial1.begin(BAUDIOS_SAT, SERIAL_8N1, PIN_RX_SAT, PIN_TX_SAT);

  if (!iniciarCamara()) {
    Serial.println("ERROR: la cámara no arranca (revisa el cable plano)");
    while (true) {                                // Aviso: el LED parpadea rápido
      digitalWrite(PIN_LED_TROZO, !digitalRead(PIN_LED_TROZO));
      delay(100);
    }
  }
  Serial.printf("Cámara lista. PSRAM: %s\n", psramFound() ? "sí" : "NO");
  Serial.println("PRUEBA: la foto se hará en 30 segundos...");
}



void loop() {
  tareaSatelite();
  tareaPrueba();
  gestionarLed();
}
