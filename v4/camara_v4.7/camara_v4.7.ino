/*
 * ==================================================================
 *  CÁMARA DEL SATÉLITE (ESP32-S3) - Versión 4.7
 * ==================================================================
 *
 *  QUÉ HACE
 *    - Manda SOLA un pulso cada segundo al satélite ("estoy viva").
 *    - Contesta "recibido" a las preguntas de pulso del satélite.
 *      Con las dos cosas el satélite sabe si falla la ida, la vuelta o
 *      todo (ver satelite_v4.7.ino).
 *    - Cuando el satélite se lo pide, hace una foto JPEG con flash, la
 *      guarda en su memoria y se la va dando trozo a trozo.
 *    - Un LED parpadea con cada trozo enviado.
 *    - NUEVO v4.7: contesta con tramas binarias (los trozos van en bytes
 *      tal cual, sin base64) y los trozos son de 80 bytes.
 *    - Si la cámara no arranca, la ESP32 sigue funcionando y lo dice en
 *      su pulso (así se distingue "cámara rota" de "cable mal").
 *
 *  PLACA: Freenove ESP32-S3-WROOM CAM (cámara OV3660)
 *    Arduino IDE -> Tools:
 *      Board:              ESP32S3 Dev Module
 *      Port:               el COM de la ESP32 (por el USB-C "USB UART")
 *      USB CDC On Boot:    Disabled
 *      Flash Size:         8MB (64Mb)
 *      Partition Scheme:   8M with spiffs (3MB APP/1.5MB SPIFFS)
 *      PSRAM:              OPI PSRAM
 *      Upload Speed:       921600 (si falla al subir: 115200)
 *    Al arrancar, en el Monitor Serie (115200 baudios) debe salir:
 *      "PSRAM: sí", "Cámara: OK" y una foto de prueba con su tamaño.
 *    La tarjeta microSD NO hace falta.
 *
 *  CONEXIONES
 *      ESP32 pin 42 (TX) ------------------------> Arduino satélite pin 0 (RX)
 *      ESP32 pin 41 (RX) <-- divisor de tensión <-- Arduino satélite pin 1 (TX)
 *      ESP32 GND --------------------------------- GND del satélite (¡obligatorio!)
 *      ESP32 pin 1  --[47 ohm]-- LED blanco (flash) -- GND
 *      ESP32 pin 47 --[220 ohm]-- LED (trozo enviado) -- GND
 *    La ESP32 se alimenta por su USB (powerbank o PC), no por el Arduino.
 *    Divisor: 3 resistencias iguales en serie del pin 1 del Arduino a
 *    GND; la ESP32 se conecta después de la primera (~3,3 V).
 *
 *  PROTOCOLO (9600 baudios)
 *    Satélite -> ESP32: preguntas cortas en texto, acabadas en '\n'
 *      ?:            Pregunta de pulso -> contesta 'R'
 *      F:            Haz una foto (al acabar contesta 'I' o 'E')
 *      I:            ¿Cómo es la foto? -> 'I' o 'E'
 *      T:<n>         Dame el trozo n (0, 1, 2...) -> 'T' o 'E'
 *    ESP32 -> Satélite: tramas binarias (igual que la radio, v4.7)
 *      [C3] [LONGITUD n] [n bytes de datos] [CHECKSUM]
 *      CHECKSUM = suma de LONGITUD y los datos, truncada a un byte.
 *      El primer byte de datos dice qué es:
 *        'P' + cam (1 byte)             Pulso, cada segundo y sin que nadie
 *                                       pregunte (cam: 1 OK, 0 no arranca)
 *        'R'                            Recibido (respuesta a "?:")
 *        'I' + bytes (2) + trozos (2)   Foto hecha: tamaño y nº de trozos
 *        'T' + n (2) + datos            Trozo n: TAM_TROZO bytes de la foto
 *                                       tal cual (el último, más corto)
 *        'E' + código (1)               Error: 1 la cámara no hace la foto,
 *                                       2 sin memoria, 3 no hay foto / no
 *                                       existe ese trozo, 4 no arrancó
 *      Los números de 2 bytes van con el byte alto primero: se parten con
 *      desplazamientos y AND: alto = n >> 8, bajo = n & 0xFF.
 *    Como las tramas llevan su longitud, los datos de la foto pueden
 *    valer cualquier cosa (también 10 = '\n'): ya no hace falta base64.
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

const long BAUDIOS_SAT   = 9600;    // Igual que BAUDIOS_CAMARA en satelite_v4.7.ino
const long BAUDIOS_DEBUG = 115200;  // Monitor Serie (USB UART), para ver qué pasa
const int  TAM_TROZO     = 80;      // Bytes de foto por trozo (igual que en el satélite)
const byte SYNC_CAMARA   = 0xC3;    // Primer byte de cada trama hacia el satélite
const int  TAM_ORDEN     = 24;      // Bytes máximos de una orden del satélite
const unsigned long PERIODO_PULSO_MS = 1000;   // Cada cuánto se manda "P:"



// ---------------------------- Foto --------------------------------

// Tamaño de la foto: más grande = más bonita pero tarda más en llegar.
// Con ~130 bytes/s por radio: QQVGA 160x120 (~2-3 KB) ~ 20 s
//                             QVGA  320x240 (~5-8 KB) ~ 40-60 s
const framesize_t RESOLUCION = FRAMESIZE_QVGA;
const int CALIDAD_JPEG = 20;        // 10-63: cuanto MÁS alto, MÁS comprimida (y peor)
const unsigned long FLASH_PREVIO_MS = 150;   // Flash encendido antes de disparar



// ----------------------------- LED --------------------------------

const unsigned long DURACION_LED_MS = 40;










// ==================================================================
//  ESTADO (variables globales)
// ==================================================================

bool camaraOk = false;      // La cámara arrancó bien

uint8_t *foto = NULL;       // JPEG de la última foto (en PSRAM)
size_t   tamFoto = 0;       // Bytes de la foto
int      numTrozos = 0;
int      errorFoto = 3;     // Error de la última foto (0 = bien; 3 = aún no hay foto)

char bufSat[TAM_ORDEN];     // Orden en construcción desde el satélite
byte idxSat = 0;

unsigned long ultimoPulso = 0;
unsigned long preguntasRecibidas = 0;   // Solo para el Monitor Serie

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
//  TRAMAS HACIA EL SATÉLITE
// ==================================================================


/* Envía una trama al satélite: SYNC, longitud, datos y checksum (suma
 * de la longitud y de los datos, truncada a un byte).
 * Parámetros: datos, n (1-255). Resultado: ninguno. */
void enviarTrama(const uint8_t *datos, uint8_t n) {
  uint8_t suma = n;
  for (int i = 0; i < n; i++) suma += datos[i];
  Serial1.write(SYNC_CAMARA);
  Serial1.write(n);
  Serial1.write(datos, n);
  Serial1.write(suma);
}



/* Trama de un solo dato: tipo + un byte (pulso o error), o solo tipo.
 * Parámetros: tipo (carácter), valor (byte), conValor. Resultado: ninguno. */
void enviarCorta(char tipo, uint8_t valor, bool conValor) {
  uint8_t datos[2] = {(uint8_t)tipo, valor};
  enviarTrama(datos, conValor ? 2 : 1);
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
  if (s != NULL && s->id.PID == OV3660_PID) {
    s->set_vflip(s, 1);           // La imagen sale al revés
    s->set_brightness(s, 1);
    s->set_saturation(s, -2);
  }
  return true;
}



/* Hace una foto con flash y la copia a la memoria propia (así la
 * cámara queda libre y la foto se puede repartir en trozos con calma).
 * Parámetros: ninguno.
 * Resultado: 0 si va bien, 1 si la cámara falla, 2 si no hay memoria,
 *   4 si la cámara no arrancó. */
int hacerFoto() {
  if (!camaraOk) return 4;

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


/* Contesta a "I:" (y avisa al acabar "F:"): cómo es la foto o qué error hubo.
 * Parámetros: ninguno. Resultado: ninguno. */
void enviarInfoFoto() {
  if (errorFoto) {
    enviarCorta('E', errorFoto, true);
    return;
  }
  uint8_t datos[5] = {'I',
                      (uint8_t)(tamFoto >> 8),   (uint8_t)(tamFoto & 0xFF),     // Byte alto, byte bajo
                      (uint8_t)(numTrozos >> 8), (uint8_t)(numTrozos & 0xFF)};
  enviarTrama(datos, 5);
}



/* Responde a "F:": hace la foto y avisa de su tamaño (o del error).
 * Si el aviso se pierde, el satélite lo volverá a pedir con "I:".
 * Parámetros: ninguno. Resultado: ninguno. */
void ordenFoto() {
  errorFoto = hacerFoto();
  if (errorFoto) Serial.printf("Error al hacer la foto (%d)\n", errorFoto);
  else Serial.printf("Foto hecha: %u bytes, %d trozos\n", (unsigned)tamFoto, numTrozos);
  enviarInfoFoto();
}



/* Responde a "T:<n>": envía el trozo n tal cual (bytes de la foto).
 * Parámetros: n (número de trozo). Resultado: ninguno. */
void ordenTrozo(int n) {
  if (errorFoto || foto == NULL || n < 0 || n >= numTrozos) {
    enviarCorta('E', 3, true);
    return;
  }

  size_t inicio = (size_t)n * TAM_TROZO;
  int bytes = min((size_t)TAM_TROZO, tamFoto - inicio);   // El último es más corto

  uint8_t datos[3 + TAM_TROZO];
  datos[0] = 'T';
  datos[1] = n >> 8;                              // Byte alto
  datos[2] = n & 0xFF;                            // Byte bajo
  memcpy(datos + 3, foto + inicio, bytes);
  enviarTrama(datos, 3 + bytes);
  parpadearLedTrozo();
}



/* Atiende las órdenes que llegan del satélite.
 * Parámetros: ninguno. Resultado: ninguno. */
void tareaSatelite() {
  if (!leerLinea(Serial1, bufSat, idxSat, sizeof(bufSat))) return;

  if (strcmp(bufSat, "?:") == 0) {
    enviarCorta('R', 0, false);                   // "Recibido": la ida funciona
    preguntasRecibidas++;
  } else if (strcmp(bufSat, "F:") == 0) {
    ordenFoto();
  } else if (strcmp(bufSat, "I:") == 0) {
    enviarInfoFoto();
  } else if (strncmp(bufSat, "T:", 2) == 0 && bufSat[2] != '\0') {
    ordenTrozo(atoi(bufSat + 2));
  } else {
    Serial.printf("Orden desconocida: \"%s\"\n", bufSat);   // Ruido o cable mal
  }
}



/* Manda el pulso 'P' cada PERIODO_PULSO_MS, pregunte o no el
 * satélite, y cada 5 s escribe en el Monitor Serie cuántas preguntas
 * han llegado (si se queda en 0, la ida satélite -> ESP32 falla).
 * Parámetros: ninguno. Resultado: ninguno. */
void tareaPulso() {
  if (millis() - ultimoPulso < PERIODO_PULSO_MS) return;
  ultimoPulso = millis();
  enviarCorta('P', camaraOk ? 1 : 0, true);

  static byte cuenta = 0;
  if (++cuenta >= 5) {
    cuenta = 0;
    Serial.printf("Pulso enviado. Preguntas del satélite recibidas: %lu\n", preguntasRecibidas);
  }
}










// ==================================================================
//  SETUP Y LOOP
// ==================================================================


/* Arranque: configura pines, puertos serie y módulos. Se ejecuta una vez.
 * Parámetros: ninguno. Resultado: ninguno. */
void setup() {
  pinMode(PIN_FLASH, OUTPUT);
  pinMode(PIN_LED_TROZO, OUTPUT);
  digitalWrite(PIN_FLASH, LOW);
  digitalWrite(PIN_LED_TROZO, LOW);

  Serial.begin(BAUDIOS_DEBUG);
  Serial1.begin(BAUDIOS_SAT, SERIAL_8N1, PIN_RX_SAT, PIN_TX_SAT);
  delay(500);

  Serial.println();
  Serial.println("=== Cámara del satélite v4.7 ===");
  Serial.printf("PSRAM: %s\n", psramFound() ? "sí" : "NO (revisa Tools > PSRAM: OPI PSRAM)");

  camaraOk = iniciarCamara();
  Serial.printf("Cámara: %s\n", camaraOk ? "OK" : "NO ARRANCA (revisa el cable plano)");

  // ---- Foto de prueba (solo para el Monitor Serie) ----
  if (camaraOk) {
    int error = hacerFoto();
    if (error) Serial.printf("Foto de prueba: ERROR %d\n", error);
    else Serial.printf("Foto de prueba: %u bytes, %d trozos\n", (unsigned)tamFoto, numTrozos);
    errorFoto = 3;                                // Para el satélite aún no hay foto
  }
}



/* Bucle principal: llama a cada tarea, que solo trabaja cuando le toca
 * (sin delay, así ninguna bloquea a las demás).
 * Parámetros: ninguno. Resultado: ninguno. */
void loop() {
  tareaSatelite();
  tareaPulso();
  gestionarLed();
}
