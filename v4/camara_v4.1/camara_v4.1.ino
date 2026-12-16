/*
 * ==================================================================
 *  CÁMARA DEL SATÉLITE (ESP32-S3) - Versión 4.1
 * ==================================================================
 *
 *  QUÉ HACE
 *    - Cuando el Arduino satélite se lo pide, hace una foto JPEG con
 *      flash y la guarda en su memoria (PSRAM).
 *    - Después se la va dando al satélite trozo a trozo: el satélite
 *      pide un trozo, la ESP32 se lo manda, y así hasta el final.
 *    - Un LED parpadea cada vez que se envía un trozo.
 *
 *  PLACA
 *    Freenove ESP32-S3-WROOM CAM (cámara OV3660). En el Arduino IDE:
 *      Placa:            ESP32S3 Dev Module
 *      PSRAM:            OPI PSRAM
 *      Flash Size:       8MB
 *      USB CDC On Boot:  Disabled  (los mensajes de depuración salen
 *                                   por el puerto "USB UART")
 *    Subir el programa por el USB-C marcado "USB UART".
 *
 *  CONEXIONES
 *      ESP32 pin 42 (TX) ------------------------> Arduino satélite pin 0 (RX)
 *      ESP32 pin 41 (RX) <-- divisor de tensión <-- Arduino satélite pin 1 (TX)
 *      ESP32 GND --------------------------------- GND del satélite
 *      ESP32 pin 1  --[resistencia]-- LED blanco (flash) -- GND
 *      ESP32 pin 47 --[220 ohm]------ LED (un trozo enviado) -- GND
 *    La ESP32 se alimenta por su USB (powerbank), NO por el 5V del Arduino.
 *    El divisor es imprescindible: el Arduino da 5 V y la ESP32 solo
 *    aguanta 3,3 V (3 resistencias iguales en serie de pin 1 a GND; la
 *    ESP32 se conecta después de la primera, igual que la antena).
 *
 *  PROTOCOLO (líneas de texto acabadas en '\n', 9600 baudios)
 *    Satélite -> ESP32
 *      F:            Haz una foto
      R:            Repite el aviso de la última foto (v4.1: si el satélite
                    no lo oyó; NO hace otra foto)
 *      T:<n>         Dame el trozo n (0, 1, 2...)
 *    ESP32 -> Satélite (todas con checksum "*HH", igual que la radio)
 *      11:<bytes>:<trozos>   Foto hecha: tamaño del JPEG y nº de trozos
 *      12:<n>:<base64>       Trozo n: TAM_TROZO bytes en base64
 *                            (el último puede ser más corto)
 *      13:<cod>              Error: 1 la cámara no hace la foto,
 *                            2 sin memoria, 3 ese trozo no existe
 *
 *  POR QUÉ BASE64
 *    Un JPEG son bytes cualquiera: alguno valdrá 10 ('\n') o 58 (':') y
 *    rompería la línea. Base64 convierte cada 3 bytes en 4 caracteres
 *    "seguros" (A-Z, a-z, 0-9, '+', '/'). Con TAM_TROZO = 45 cada trozo
 *    son 60 caracteres, sin '=' de relleno salvo en el último.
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
  if (!fb) {
    tamFoto = numTrozos = 0;                      // v4.1: la foto anterior ya no vale
    return 1;
  }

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


/* Responde a "F:": hace la foto y avisa de su tamaño (o del error).
 * Parámetros: ninguno. Resultado: ninguno. */
void ordenFoto() {
  char linea[32];
  int error = hacerFoto();
  if (error) {
    snprintf(linea, sizeof(linea), "13:%d", error);
    Serial.printf("Error al hacer la foto (%d)\n", error);
  } else {
    snprintf(linea, sizeof(linea), "11:%u:%d", (unsigned)tamFoto, numTrozos);
    Serial.printf("Foto hecha: %u bytes, %d trozos\n", (unsigned)tamFoto, numTrozos);
  }
  enviarLinea(linea);
}



/* v4.1: responde a "R:": repite el aviso de la última foto (o el error 1 si
 * no hay ninguna). No hace otra foto.
 * Parámetros: ninguno. Resultado: ninguno. */
void ordenRepetirAviso() {
  char linea[32];
  if (numTrozos == 0) snprintf(linea, sizeof(linea), "13:1");
  else snprintf(linea, sizeof(linea), "11:%u:%d", (unsigned)tamFoto, numTrozos);
  enviarLinea(linea);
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



/* Atiende las órdenes que llegan del satélite.
 * Parámetros: ninguno. Resultado: ninguno. */
void tareaSatelite() {
  if (!leerLinea(Serial1, bufSat, idxSat, sizeof(bufSat))) return;

  if (strcmp(bufSat, "F:") == 0) {
    ordenFoto();
  } else if (strcmp(bufSat, "R:") == 0) {
    ordenRepetirAviso();
  } else if (strncmp(bufSat, "T:", 2) == 0 && bufSat[2] != '\0') {
    ordenTrozo(atoi(bufSat + 2));
  }
  // Cualquier otra cosa (ruido) se ignora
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
}



void loop() {
  tareaSatelite();
  gestionarLed();
}
