/*
 * ==================================================================
 *  ARDUINO SATÉLITE - Versión 4.1 (enlace LoRa + cámara ESP32 + cifrado AES-128 CTR)
 * ==================================================================
 *
 *  QUÉ HACE
 *    - Lee temperatura y humedad (DHT11) y detecta si el sensor falla.
 *    - Calcula (si se le pide) la media de las 10 últimas temperaturas.
 *    - Radar de 360º: dos HC-SR04 montados espalda con espalda sobre un
 *      servo de 180º (frontal = ángulo del servo, trasero = ángulo + 180º).
 *    - Detecta fallos de los sensores de distancia.
 *    - Simula su posición en una órbita circular ecuatorial (punto 6.2).
 *    - NUEVO v4.0: hace fotos con la cámara ESP32 y las envía a tierra
 *      en trozos, mezclados con la telemetría de siempre.
 *
 *  CÁMARA (ESP32-S3 Freenove, programa camara_v4.0.ino)
 *    Se conecta al puerto serie "de verdad" del Arduino (pines 0 y 1):
 *      ESP32 pin 42 (TX) ------------------------> Arduino pin 0 (RX)
 *      ESP32 pin 41 (RX) <-- divisor de tensión <-- Arduino pin 1 (TX)
 *      ESP32 GND --------------------------------- GND
 *    La ESP32 se alimenta por su propio USB (powerbank).
 *    ¡Quitar el cable del pin 0 al subir un programa a este Arduino!
 *
 *    El Arduino solo tiene 2 KB de RAM: no guarda la foto, hace de
 *    intermediario. La foto la guarda la ESP32 y el satélite se la va
 *    pidiendo trozo a trozo:
 *      1) Tierra manda "12:<id>" -> el satélite manda "F:" a la ESP32.
 *      2) La ESP32 hace la foto (con flash) y contesta "11:<bytes>:<trozos>".
 *      3) Justo después de cada ventana de envío el satélite pide el trozo
 *         siguiente ("T:<n>"), y la ESP32 contesta "12:<n>:<datos>".
 *         Ese trozo viaja a tierra en la ventana siguiente, junto con
 *         la telemetría. Se pide DESPUÉS de transmitir porque mientras
 *         SoftwareSerial transmite se bloquean las interrupciones y los
 *         bytes de la ESP32 se perderían.
 *      4) Si a tierra le falta un trozo, manda "13:<n>" y se reenvía.
 *    Los datos del trozo van en BASE64 (solo letras, números, '+', '/'
 *    y '='), así nunca aparece un '\n', un ':' ni un '*' que rompa la
 *    línea. Cuesta un 33 % más de bytes pero aprovecha todo el protocolo
 *    de líneas con checksum que ya teníamos.
 *    Las líneas ESP32 -> satélite también llevan "*HH": si llegan mal,
 *    el satélite vuelve a pedir el trozo.
 *
 *  ENLACE RADIO (punto 6.3)
 *      LoRa TXD (pin 5) ------------------------> Arduino pin 10 (RX)
 *      LoRa RXD (pin 4) <-- divisor de tensión <-- Arduino pin 11 (TX)
 *    Los dos módulos con la MISMA configuración en DRF Tool
 *    (recomendado: RF_Factor 128 = SF7, BW 125K, UART 9600).
 *
 *  ENVÍO POR VENTANAS
 *    Las medidas no se envían en cuanto se tienen: se guardan y cada
 *    VENTANA_TX_MS (600 ms) se juntan en un único lote, que el módulo
 *    LoRa manda en un solo paquete de radio.
 *
 *  RECEPCIÓN DE COMANDOS: "SILENCIO"
 *    La radio es half-duplex: mientras el satélite transmite no oye nada.
 *    Por eso un comando de tierra llega en cuatro pasos:
 *      1) Tierra repite "0:" (un mensaje muy corto) hasta que el
 *         satélite lo oye.
 *      2) El satélite se calla (deja de enviar lotes) y contesta "0:".
 *      3) Con el canal libre, tierra envía el comando.
 *      4) El satélite lo ejecuta, contesta "8:<cod>:<valor>" y vuelve
 *         a enviar sus lotes con normalidad.
 *    Si tierra no recibe la confirmación, repite desde el paso 1.
 *    Si en SILENCIO_MAX_MS no llega ningún comando, el satélite sale
 *    solo del silencio.
 *
 *  CHECKSUM (punto 6.1)
 *    Toda línea que viaja por radio (en los dos sentidos) lleva al final
 *    "*HH": la suma de todos sus bytes truncada a un byte (0-255),
 *    escrita en 2 cifras hexadecimales. Ejemplo: "1:23.4:45.0*33".
 *    Se escribe en hexadecimal y no como byte "crudo" porque un byte
 *    cualquiera podría valer 10 ('\n') y partir la línea en dos.
 *    El receptor recalcula la suma: si no coincide, descarta la línea.
 *    Prueba: con corromperCada = N (o el comando 11:N) el satélite altera
 *    una cifra de 1 de cada N líneas DESPUÉS de calcular su checksum.
 *
 *  CIFRADO AES-128 CTR (NUEVO v4.1)
 *    Todo lo que sale y entra por la RADIO va cifrado (ver cripto_v4_1.h y
 *    claves_v4_1.h, que deben estar en la carpeta de este programa y ser
 *    iguales a los de tierra_v4.1). El cable con la ESP32 NO se cifra.
 *    Cada lote de la ventana de envío es UNA trama cifrada:
 *        BASE64( contador[4] + AES-CTR(lote) ) + '\n'
 *    El lote por dentro es el mismo de la v4.0 (líneas con "*HH"), así que
 *    el protocolo, los checksums y los tiempos no cambian. Al cifrar, la
 *    trama de radio mide 4/3 del lote + 8 caracteres (hasta ~330 bytes).
 *    Los comandos de tierra llegan igual: una trama cifrada por comando.
 *
 *  PROTOCOLO DE APLICACIÓN
 *    Líneas de texto acabadas en '\n'. Campos separados por ':'.
 *    El primer campo es el código del mensaje. (Sin contar el "*HH".)
 *
 *  Satélite -> Tierra
 *    0:                             Estoy en silencio: ya puedes enviar
 *    1:<temp>:<hum>                 Temperatura (ºC) y humedad (%)
 *    2:<distF>:<distT>:<ang>:<modo> Distancias (cm) frontal y trasera.
 *                                   -1 = sin eco, -2 = envío parado.
 *                                   ang = ángulo del servo (0-180);
 *                                   el sensor trasero apunta a ang+180.
 *                                   modo: 0 rastreo, 1 manual, 2 fijo
 *    3:                             Alarma: fallo del DHT11
 *    4:                             Latido (el satélite sigue vivo)
 *    5:                             Alarma: fallo de un sensor de distancia
 *    6:<media>                      Media de las 10 últimas temperaturas
 *                                   (solo si se calcula en el satélite)
 *    7:<x>:<y>:<z>                  Posición simulada (metros, origen en
 *                                   el centro de la Tierra)
 *    8:<cod>:<valor>                Comando <cod> recibido y ejecutado
 *                                   (valor = 0 si no llevaba valor)
 *    11:<bytes>:<trozos>            Foto hecha: tamaño del JPEG y nº de trozos
 *    12:<n>:<base64>                Trozo n de la foto (45 bytes en base64)
 *    13:<cod>                       Error de la cámara: 1 no hace la foto,
 *                                   2 sin memoria, 3 trozo inexistente,
 *                                   9 la ESP32 no contesta
 *
 *  Tierra -> Satélite
 *    0:         Petición de silencio (paso 1)
 *    1:<ms>     Periodo de lectura de T/H (1000 - 60000 ms)
 *    2:<dir>    Joystick: -1 izquierda, 0 parado, 1 derecha
 *    3:         Volver al modo rastreo
 *    4:<0|1>    Parar (0) / reanudar (1) el envío de T/H
 *    5:<0|1>    Parar (0) / reanudar (1) el envío de distancia
 *    6:<ms>     Periodo de medida de distancia (50 - 5000 ms)
 *    7:<ang>    Orientar el radar a un ángulo fijo (0 - 359º)
 *    8:<0|1>    Dónde se calcula la media: 0 = tierra, 1 = satélite
 *    9:<0|1>    Parar (0) / reanudar (1) el envío de la posición
 *    10:<ms>    Periodo de envío de la posición (500 - 10000 ms)
 *    11:<n>     Prueba de checksum: corromper 1 de cada n líneas (0 = no)
 *    12:<id>    Hacer una foto (id 1-255: si llega repetido no se repite
 *               la foto, así el comando sigue fijando un estado)
 *    13:<n>     Volver a enviar el trozo n de la foto
 *
 *  Satélite <-> ESP32 (cable, 9600 baudios)
 *    F:                    Satélite -> ESP32: haz una foto
    R:                    Satélite -> ESP32: repite el aviso "foto hecha" (v4.1;
                          si se perdió; no hace otra foto)
 *    T:<n>                 Satélite -> ESP32: dame el trozo n
 *    11:..., 12:..., 13:.. ESP32 -> satélite (mismo formato que a tierra,
 *                          con "*HH")
 *
 *  Todos los comandos fijan un ESTADO (no son "toggles"), así que
 *  recibirlos repetidos no tiene efectos secundarios.
 * ==================================================================
 */










// ==================================================================
//  LIBRERÍAS Y CANAL DE RADIO
// ==================================================================

#include <DHT.h>
#include "cripto_v4_1.h"   // Cifrado AES-128 CTR (v4.1)


#define ENLACE_HARDWARE 0  // 1 = usar Serial (pines 0/1), 0 = SoftwareSerial (10/11)

// 1 = MODO PRUEBA: el satélite NO transmite nada, solo escucha. El LED de TX
// se enciende 300 ms con cada línea recibida: sirve para comprobar si los
// comandos de tierra llegan. Dejar a 0 en funcionamiento normal.
#define PRUEBA_SOLO_RX 0


const int PIN_RX = 10;     // RX software <- TXD del módulo LoRa
const int PIN_TX = 11;     // TX software -> divisor -> RXD del módulo LoRa


#if ENLACE_HARDWARE
  #error "En la v4.0 el puerto Serial (pines 0/1) es para la cámara: deja ENLACE_HARDWARE a 0"
#else
  #include <SoftwareSerial.h>
  SoftwareSerial enlace(PIN_RX, PIN_TX);
#endif


#define camara Serial      // Puerto serie hardware (pines 0/1) hacia la ESP32










// ==================================================================
//  PINES
// ==================================================================

const int PIN_DHT    = 2;
const int PIN_TRIG   = 7;   // Sensor de distancia frontal
const int PIN_ECHO   = 6;
const int PIN_TRIG2  = 12;  // Sensor de distancia trasero
const int PIN_ECHO2  = 13;
const int PIN_SERVO  = 9;   // OC1A: el servo se controla con el Timer1
const int PIN_LED_TX = 8;   // Parpadea al transmitir; 300 ms al recibir un comando

#define DHTTYPE DHT11










// ==================================================================
//  CONFIGURACIÓN
// ==================================================================


// ------------------------- Comunicación ---------------------------

const long BAUDIOS = 9600;                  // Igual que la UART configurada en el LoRa
const unsigned long VENTANA_TX_MS   = 600;  // Cada cuánto se envía un lote
const unsigned long SILENCIO_MAX_MS = 2000; // Máx. tiempo callado esperando un comando
const byte MAX_COLA_DIST = 8;               // Distancias que caben en un lote
const int  TAM_LOTE      = 240;             // Bytes máximos de un lote
const int  TAM_LINEA     = 80;              // Bytes máximos de una línea (con checksum);
                                            // la más larga es un trozo de foto (~72)
const int  TAM_CMD_RX    = 48;              // Bytes máximos de un comando de tierra (trama cifrada en base64: ~36)



// ----------------------------- Cámara -----------------------------

const long BAUDIOS_CAMARA = 9600;              // Igual que en camara_v4.0.ino
const unsigned long TIMEOUT_FOTO_MS   = 8000;  // Máx. espera a que la ESP32 haga la foto
const unsigned long TIMEOUT_TROZO_MS  = 300;   // Máx. espera a que llegue un trozo pedido
const unsigned long MARGEN_PETICION_MS = 150;  // No pedir trozos tan cerca de la próxima
                                               // ventana (llegaría mientras se transmite)
const unsigned long REINTENTO_AVISO_MS = 1500; // v4.1: si el aviso "foto hecha" no llega, se vuelve a pedir ("R:")
const byte MAX_REINTENTOS_AVISO = 4;           // v4.1: veces que se repite esa petición



// ----------------------- Prueba de checksum -----------------------

// 0 = no se altera nada. N = se corrompe 1 de cada N líneas enviadas
// (después de calcular su checksum) para comprobar que tierra las descarta.
// También se puede cambiar desde la interfaz con el comando 11:<N>.
unsigned int corromperCada = 0;



// --------------- Periodos (modificables desde tierra) -------------

unsigned long periodoTH_MS   = 3000;
unsigned long periodoDist_MS = 100;         // 6 distancias por ventana
unsigned long periodoPos_MS  = 1000;

const unsigned long PERIODO_TH_MIN   = 1000,  PERIODO_TH_MAX   = 60000;
const unsigned long PERIODO_DIST_MIN = 50,    PERIODO_DIST_MAX = 5000;
const unsigned long PERIODO_POS_MIN  = 500,   PERIODO_POS_MAX  = 10000;



// --------------------------- Tiempos ------------------------------

const unsigned long PERIODO_SERVO_MS    = 30;
const unsigned long PERIODO_LATIDO_MS   = 2000;
const unsigned long TIMEOUT_FALLO_MS    = 5000;  // Tiempo leyendo mal el DHT para dar alarma
const unsigned long TIMEOUT_JOY_MS      = 5000;  // Sin órdenes del joystick -> se para el servo
const unsigned long DURACION_LED_MS     = 30;
const unsigned long DURACION_LED_CMD_MS = 300;
const unsigned long ECHO_INICIO_US      = 5000;  // Máx. espera a que ECHO suba (si no, sensor KO)
const unsigned long ECHO_TIMEOUT_US     = 12000; // Máx. duración del eco (~2 m)
const int NUM_FALLOS_DIST = 20;                  // Medidas seguidas sin respuesta -> alarma



// ---------------------------- Servo -------------------------------

const int PASO_SERVO      = 1;
const int ANGULO_MIN      = 0;
const int ANGULO_MAX      = 180;
const int SENTIDO_DERECHA = -1;
const int SERVO_US_MIN    = 544;
const int SERVO_US_MAX    = 2400;



// ---------------------------- Media -------------------------------

const int N_MEDIA = 10;     // Nº de temperaturas para la media



// ------------------ Posición del satélite (6.2) -------------------

const double G_GRAV            = 6.67430e-11;   // Constante gravitatoria (m^3 kg^-1 s^-2)
const double M_TIERRA          = 5.97219e24;    // Masa de la Tierra (kg)
const double R_TIERRA          = 6371000.0;     // Radio de la Tierra (m)
const double ALTITUD           = 400000.0;      // Altura de la órbita (m)
const double VEL_ROT_TIERRA    = 7.2921159e-5;  // Rotación de la Tierra (rad/s)
const double COMPRESION_TIEMPO = 90.0;          // 90x: una órbita en ~1 minuto
const double INCLINACION       = 0.0;           // rad (0 = plano ecuatorial -> Z = 0)
const bool   USAR_ECEF         = false;         // true = tener en cuenta la rotación terrestre










// ==================================================================
//  ESTADO DEL SATÉLITE (variables globales)
// ==================================================================

DHT dht(PIN_DHT, DHTTYPE);


// --------------------------- Radar --------------------------------

int  angulo      = 90;      // Ángulo actual del servo (0-180)
bool modoManual  = false;   // Joystick
bool modoFijo    = false;   // Ángulo fijado desde la interfaz
int  dirBarrido  = 1;
int  dirJoystick = 0;



// ---------------------- Qué se envía ------------------------------

bool enviarTH     = true;
bool enviarDist   = true;
bool enviarPos    = true;
bool calcMediaSat = false;



// --------------- Cola circular de temperaturas --------------------

float temps[N_MEDIA];
int idxTemp = 0;
int conteoTemps = 0;



// ------------------------ Temporizadores --------------------------

unsigned long ultimoServo = 0, ultimoDist = 0, ultimoTH = 0, ultimoLatido = 0,
              ultimoJoy = 0, ultimaVentana = 0, ultimaPos = 0;



// ------------------------- Alarmas --------------------------------

bool leyendoMalTH = false;
unsigned long inicioFalloTH = 0;
bool falloTH = false;
int  fallosDist1 = 0, fallosDist2 = 0;   // Medidas seguidas sin respuesta de cada sensor
bool falloDist = false;



// ------------------------- Posición -------------------------------

double radioOrbita = 0;        // Distancia centro Tierra - satélite (m)
double periodoOrbital = 0;     // Periodo orbital real (s)



// --------------- Datos pendientes de enviar -----------------------

struct MedidaDist {
  int  dF, dT;      // Distancias (cm, -1 sin eco, -2 parado)
  byte ang;         // Ángulo del servo al medir
  byte modo;
};
MedidaDist colaDist[MAX_COLA_DIST];
byte inicioCola = 0, numCola = 0;

bool  hayTH = false;
float pendT = 0, pendH = 0;
bool  hayMedia = false;
float pendMedia = 0;
bool  hayPos = false;
long  pendX = 0, pendY = 0, pendZ = 0;
bool  latidoPendiente = false;



// ---------------------- Recepción / silencio ----------------------

char bufferRx[TAM_CMD_RX];
byte idxRx = 0;
unsigned long lineasEnviadas = 0;   // Para la prueba de corrupción
unsigned long lineasCorruptasRx = 0; // Comandos descartados por checksum
bool enSilencio = false;       // Callado esperando un comando de tierra
unsigned long inicioSilencio = 0;



// ----------------------------- Cámara -----------------------------

enum EstadoFoto { FOTO_LIBRE, FOTO_HACIENDO, FOTO_ENVIANDO };
EstadoFoto estadoFoto = FOTO_LIBRE;

byte idFoto = 0;                   // Id de la última foto pedida (0 = ninguna)
int  numTrozos = 0;                // Trozos de la foto actual
int  siguienteTrozo = 0;           // Próximo trozo del envío en orden
int  trozoReenvio = -1;            // Trozo que tierra ha pedido repetir (-1 = ninguno)
int  trozoPedido = -1;             // Trozo pedido a la ESP32 y aún no recibido
bool esperandoTrozo = false;
unsigned long tPeticionCam = 0;    // Cuándo se pidió la foto o el último trozo
unsigned long tReintentoCam = 0;   // v4.1: cuándo se pidió el aviso de foto hecha por última vez
byte reintentosCam = 0;            // v4.1: cuántas veces se ha repetido la petición del aviso

char bufCam[TAM_LINEA];            // Línea en construcción desde la ESP32
byte idxCam = 0;
char lineaCam[TAM_LINEA];          // Línea de la cámara lista para la próxima ventana
bool hayLineaCam = false;



// ---------------------------- LED ---------------------------------

bool ledTx = false, ledCmd = false;
unsigned long tLedTx = 0, tLedCmd = 0;










// ==================================================================
//  UTILIDADES
// ==================================================================


/* Enciende el LED un instante para indicar que se transmite.
 * Parámetros: ninguno. Resultado: ninguno. */
void encenderLedTx() {
  ledTx = true;
  tLedTx = millis();
  digitalWrite(PIN_LED_TX, HIGH);
}



/* Enciende el LED un rato largo para indicar que ha llegado un comando.
 * Parámetros: ninguno. Resultado: ninguno. */
void encenderLedCmd() {
  ledCmd = true;
  tLedCmd = millis();
  digitalWrite(PIN_LED_TX, HIGH);
}



/* Apaga el LED cuando han pasado sus tiempos de encendido.
 * Parámetros: ninguno. Resultado: ninguno. */
void gestionarLed() {
  if (ledTx  && millis() - tLedTx  >= DURACION_LED_MS)     ledTx = false;
  if (ledCmd && millis() - tLedCmd >= DURACION_LED_CMD_MS) ledCmd = false;
  digitalWrite(PIN_LED_TX, (ledTx || ledCmd) ? HIGH : LOW);
}



/* Lee caracteres de un canal serie sin bloquear y va formando una línea.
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













// ==================================================================
//  CHECKSUM (punto 6.1)
// ==================================================================


/* Calcula el checksum de un texto: suma de todos sus bytes truncada a
 * un byte (al ser 'byte', la suma se trunca sola: módulo 256).
 * Parámetros: s (texto), n (nº de bytes a sumar).
 * Resultado: checksum (0-255). */
byte calcularChecksum(const char *s, int n) {
  byte suma = 0;
  for (int i = 0; i < n; i++) suma += (byte)s[i];
  return suma;
}



/* Añade al final de la línea "*HH" (checksum en 2 cifras hexadecimales).
 * Parámetros: linea (se modifica), tam (tamaño del buffer).
 * Resultado: ninguno. */
void anadirChecksum(char *linea, int tam) {
  int len = strlen(linea);
  snprintf(linea + len, tam - len, "*%02X", calcularChecksum(linea, len));
}



/* Valor de una cifra hexadecimal.
 * Parámetros: c (carácter). Resultado: 0-15, o -1 si no es hexadecimal. */
int valorHex(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return -1;
}



/* Comprueba el checksum de una línea recibida y, si es correcto, lo
 * quita (deja solo el mensaje).
 * Parámetros: linea (se modifica si es correcta).
 * Resultado: true si el checksum coincide; false si la línea está alterada. */
bool verificarChecksum(char *linea) {
  char *ast = strrchr(linea, '*');
  if (ast == NULL || strlen(ast) != 3) return false;
  int alto = valorHex(ast[1]), bajo = valorHex(ast[2]);
  if (alto < 0 || bajo < 0) return false;
  if ((byte)(alto * 16 + bajo) != calcularChecksum(linea, ast - linea)) return false;
  *ast = '\0';
  return true;
}



/* PRUEBA: altera la línea ya preparada (después del checksum) cambiando
 * la última cifra de los datos por otra. El checksum deja de coincidir.
 * Parámetros: s (línea con checksum, se modifica). Resultado: ninguno. */
void corromperLinea(char *s) {
  char *ast = strrchr(s, '*');
  for (char *p = ast - 1; p > s; p--) {
    if (*p >= '0' && *p <= '9') {
      *p = (*p == '9') ? '0' : *p + 1;
      return;
    }
  }
  s[0] = (s[0] == '9') ? '0' : s[0] + 1;    // Líneas sin datos ("4:"): se cambia el código
}



/* Prepara una línea para enviarla: le añade el checksum y, si la prueba
 * está activa, la corrompe (1 de cada corromperCada).
 * Parámetros: linea (mensaje), salida (buffer destino), tam (su tamaño).
 * Resultado: ninguno. */
void prepararLinea(const char *linea, char *salida, int tam) {
  strncpy(salida, linea, tam - 4);
  salida[tam - 4] = '\0';
  anadirChecksum(salida, tam);
  lineasEnviadas++;
  if (corromperCada > 0 && lineasEnviadas % corromperCada == 0) corromperLinea(salida);
}



/* Cifra y transmite un texto como una trama de radio (v4.1).
 * Parámetros: pkt (buffer con CRIPTO_CABECERA bytes libres al principio y
 *   el texto a continuación), n (bytes de texto). Resultado: ninguno. */
void enviarCifrado(char *pkt, int n) {
  cripto_enviar(enlace, (uint8_t *)pkt, n);
}



/* Envía una línea suelta por radio (fuera de las ventanas), con checksum.
 * Se usa para las respuestas rápidas del protocolo de silencio ("0:" y "8:...").
 * Parámetros: linea (texto sin '\n'). Resultado: ninguno. */
void enviarLinea(const char *linea) {
#if PRUEBA_SOLO_RX
  return;                                 // Modo prueba: no se transmite nada
#endif
  char pkt[CRIPTO_CABECERA + TAM_LINEA + 1];      // Hueco para el contador de la trama
  char *conCs = pkt + CRIPTO_CABECERA;
  prepararLinea(linea, conCs, TAM_LINEA);
  int len = strlen(conCs);
  conCs[len++] = '\n';
  enviarCifrado(pkt, len);
  encenderLedTx();
}










// ==================================================================
//  COLA DE DISTANCIAS
// ==================================================================


/* Guarda una medida en la cola. Si está llena se descarta la más antigua.
 * Parámetros: m (medida). Resultado: ninguno. */
void encolarDist(const MedidaDist &m) {
  if (numCola == MAX_COLA_DIST) {
    inicioCola = (inicioCola + 1) % MAX_COLA_DIST;
    numCola--;
  }
  colaDist[(inicioCola + numCola) % MAX_COLA_DIST] = m;
  numCola++;
}










// ==================================================================
//  SENSORES DE DISTANCIA (HC-SR04)
// ==================================================================


/* Mide la distancia con un HC-SR04.
 * Distingue "no hay obstáculo" (el sensor responde pero el eco no vuelve)
 * de "sensor averiado/desconectado" (el pin ECHO nunca se pone a HIGH).
 * Parámetros: pinTrig, pinEcho (pines del sensor); sensorOk (salida: false
 *   si el sensor no ha respondido).
 * Resultado: distancia en cm, o -1 si no hay eco válido. */
long medirDistanciaCm(int pinTrig, int pinEcho, bool &sensorOk) {
  sensorOk = true;
  if (digitalRead(pinEcho) == HIGH) return -1;   // Aún ocupado con la medida anterior

  digitalWrite(pinTrig, LOW);
  delayMicroseconds(2);
  digitalWrite(pinTrig, HIGH);
  delayMicroseconds(10);
  digitalWrite(pinTrig, LOW);

  // 1) Esperar a que el sensor levante ECHO (lo hace tras emitir el pulso)
  unsigned long t0 = micros();
  while (digitalRead(pinEcho) == LOW) {
    if (micros() - t0 > ECHO_INICIO_US) {
      sensorOk = false;                          // No responde: desconectado o roto
      return -1;
    }
  }

  // 2) Medir cuánto tiempo está ECHO a HIGH (ida y vuelta del sonido)
  unsigned long inicio = micros();
  while (digitalRead(pinEcho) == HIGH) {
    if (micros() - inicio > ECHO_TIMEOUT_US) return -1;  // Sin eco: nada cerca
  }
  unsigned long duracion = micros() - inicio;
  long cm = (long)(duracion * 0.0343 / 2.0);
  if (cm < 2 || cm > 400) return -1;
  return cm;
}



/* Actualiza el contador de fallos de un sensor de distancia.
 * Parámetros: ok (el sensor ha respondido), contador (fallos seguidos).
 * Resultado: ninguno (modifica contador). */
void contarFallo(bool ok, int &contador) {
  if (ok) contador = 0;
  else if (contador < NUM_FALLOS_DIST) contador++;
}










// ==================================================================
//  SERVO (Timer1 en modo PWM, 50 Hz)
// ==================================================================


/* Mueve el servo al ángulo indicado.
 * Parámetros: grados (0-180). Resultado: ninguno. */
void servoEscribir(int grados) {
  long us = map(grados, 0, 180, SERVO_US_MIN, SERVO_US_MAX);
  OCR1A = us * 2;                                  // Tick de 0,5 us (prescaler 8)
}



/* Configura el Timer1 para generar la señal del servo y lo coloca.
 * Parámetros: grados (ángulo inicial). Resultado: ninguno. */
void servoIniciar(int grados) {
  pinMode(PIN_SERVO, OUTPUT);
  TCCR1A = _BV(COM1A1) | _BV(WGM11);               // Fast PWM, TOP = ICR1
  TCCR1B = _BV(WGM13) | _BV(WGM12) | _BV(CS11);    // Prescaler 8
  ICR1 = 39999;                                    // 20 ms
  servoEscribir(grados);
}



/* Orienta el radar hacia una dirección de 0 a 359º.
 * De 0 a 180 apunta el sensor frontal; de 181 a 359 se gira el servo
 * a (ang - 180) para que sea el sensor trasero el que apunte.
 * Parámetros: ang (grados 0-359). Resultado: ninguno. */
void fijarAngulo(long ang) {
  ang = ((ang % 360) + 360) % 360;
  angulo = (ang <= 180) ? ang : ang - 180;
  modoFijo = true;
  modoManual = false;
  dirJoystick = 0;
  servoEscribir(angulo);
}










// ==================================================================
//  CÁMARA (ESP32 por el puerto serie hardware)
// ==================================================================


/* Deja una línea de la cámara lista para enviarla en la próxima ventana.
 * Parámetros: linea (mensaje sin checksum). Resultado: ninguno. */
void guardarLineaCam(const char *linea) {
  strncpy(lineaCam, linea, sizeof(lineaCam) - 1);
  lineaCam[sizeof(lineaCam) - 1] = '\0';
  hayLineaCam = true;
}



/* Pide una foto nueva a la ESP32 y olvida la anterior.
 * Parámetros: ninguno. Resultado: ninguno. */
void empezarFoto() {
  while (camara.available()) camara.read();       // Restos de la foto anterior
  idxCam = 0;
  hayLineaCam = false;
  esperandoTrozo = false;
  numTrozos = 0;
  siguienteTrozo = 0;
  trozoReenvio = -1;

  camara.print("F:\n");
  estadoFoto = FOTO_HACIENDO;
  tPeticionCam = millis();
  tReintentoCam = tPeticionCam;
  reintentosCam = 0;
}



/* Interpreta una línea que llega de la ESP32 (ver protocolo arriba).
 * Parámetros: linea (se modifica al quitarle el checksum). Resultado: ninguno. */
void procesarLineaCamara(char *linea) {

  // ---- Llegó mal (bytes perdidos o cambiados): se volverá a pedir ----
  if (!verificarChecksum(linea)) {
    esperandoTrozo = false;
    return;
  }

  int codigo = atoi(linea);


  // ---- 11: foto hecha -> empieza el envío de trozos ----
  if (codigo == 11 && estadoFoto == FOTO_HACIENDO) {
    numTrozos = atoi(strrchr(linea, ':') + 1);
    estadoFoto = FOTO_ENVIANDO;
    guardarLineaCam(linea);                         // Tierra necesita saber el tamaño
  }


  // ---- 12: el trozo que habíamos pedido ----
  else if (codigo == 12 && esperandoTrozo) {
    esperandoTrozo = false;
    int n = atoi(linea + 3);
    if (n != trozoPedido) return;                   // No es el que tocaba: se pide otra vez
    guardarLineaCam(linea);
    if (n == trozoReenvio) trozoReenvio = -1;
    else if (n == siguienteTrozo) siguienteTrozo++;
  }


  // ---- 13: error de la cámara ----
  else if (codigo == 13) {
    estadoFoto = FOTO_LIBRE;
    esperandoTrozo = false;
    guardarLineaCam(linea);
  }
}



/* Pide a la ESP32 el trozo que irá en la próxima ventana: primero los
 * que tierra ha pedido repetir y luego los siguientes en orden.
 * Solo pide en la primera parte del hueco entre ventanas, para que la
 * respuesta no llegue mientras se está transmitiendo por radio.
 * Parámetros: ninguno. Resultado: ninguno. */
void pedirTrozo() {
  if (estadoFoto != FOTO_ENVIANDO || hayLineaCam || esperandoTrozo) return;
  if (enSilencio || millis() - ultimaVentana > VENTANA_TX_MS - MARGEN_PETICION_MS) return;

  int n;
  if (trozoReenvio >= 0)               n = trozoReenvio;
  else if (siguienteTrozo < numTrozos) n = siguienteTrozo;
  else return;                                      // Ya se han enviado todos

  camara.print("T:");
  camara.print(n);
  camara.print('\n');
  trozoPedido = n;
  esperandoTrozo = true;
  tPeticionCam = millis();
}



/* Atiende a la cámara: lee lo que contesta, controla los tiempos de
 * espera y pide el siguiente trozo cuando toca.
 * Parámetros: ninguno. Resultado: ninguno. */
void tareaCamara() {
  if (leerLinea(camara, bufCam, idxCam, sizeof(bufCam))) procesarLineaCamara(bufCam);

  // ---- La ESP32 no contesta a la petición de foto ----
  if (estadoFoto == FOTO_HACIENDO && millis() - tPeticionCam > TIMEOUT_FOTO_MS) {
    estadoFoto = FOTO_LIBRE;
    guardarLineaCam("13:9");
  }

  // ---- v4.1: el aviso "foto hecha" no llega (se pierde si coincide con una
  //      transmisión de radio, que bloquea las interrupciones): se pide que
  //      la ESP32 lo repita ("R:"), sin hacer otra foto ----
  if (estadoFoto == FOTO_HACIENDO && reintentosCam < MAX_REINTENTOS_AVISO &&
      millis() - tReintentoCam > REINTENTO_AVISO_MS) {
    camara.print("R:\n");
    reintentosCam++;
    tReintentoCam = millis();
  }

  // ---- El trozo pedido no llega: se volverá a pedir ----
  if (esperandoTrozo && millis() - tPeticionCam > TIMEOUT_TROZO_MS) esperandoTrozo = false;

  pedirTrozo();
}










// ==================================================================
//  RECEPCIÓN DE COMANDOS (con protocolo de silencio)
// ==================================================================


/* Ejecuta un comando de tierra (ver protocolo arriba).
 * Parámetros: codigo, hayValor (el comando traía valor), valor.
 * Resultado: true si el código es conocido (hay que confirmarlo). */
bool procesarComando(int codigo, bool hayValor, long valor) {
  switch (codigo) {

    case 1:   // ---- Periodo T/H ----
      if (hayValor && valor >= (long)PERIODO_TH_MIN && valor <= (long)PERIODO_TH_MAX)
        periodoTH_MS = valor;
      return true;


    case 2:   // ---- Joystick ----
      if (valor == 1 || valor == -1) {
        dirJoystick = valor;
        modoFijo = false;
        modoManual = true;
        ultimoJoy = millis();
      } else {
        dirJoystick = 0;
      }
      return true;


    case 3:   // ---- Modo rastreo ----
      modoManual = false;
      modoFijo = false;
      dirJoystick = 0;
      return true;


    case 4:   // ---- Parar / reanudar T/H ----
      if (hayValor) {
        enviarTH = (valor != 0);
        if (!enviarTH) hayTH = hayMedia = false;  // No mandar lo que quedaba
      }
      return true;


    case 5:   // ---- Parar / reanudar distancia ----
      if (hayValor) {
        enviarDist = (valor != 0);
        fallosDist1 = fallosDist2 = 0;            // No arrastrar alarmas antiguas
        falloDist = false;
      }
      return true;


    case 6:   // ---- Periodo distancia ----
      if (hayValor && valor >= (long)PERIODO_DIST_MIN && valor <= (long)PERIODO_DIST_MAX)
        periodoDist_MS = valor;
      return true;


    case 7:   // ---- Ángulo fijo ----
      if (hayValor) fijarAngulo(valor);
      return true;


    case 8:   // ---- Dónde se calcula la media ----
      if (hayValor) calcMediaSat = (valor != 0);
      return true;


    case 9:   // ---- Parar / reanudar posición ----
      if (hayValor) {
        enviarPos = (valor != 0);
        if (!enviarPos) hayPos = false;
      }
      return true;


    case 10:  // ---- Periodo posición ----
      if (hayValor && valor >= (long)PERIODO_POS_MIN && valor <= (long)PERIODO_POS_MAX)
        periodoPos_MS = valor;
      return true;


    case 11:  // ---- Prueba de checksum ----
      if (hayValor && valor >= 0 && valor <= 1000) corromperCada = valor;
      return true;


    case 12:  // ---- Hacer una foto ----
      // Si el id es el mismo es una repetición del comando: no se hace otra foto
      if (hayValor && valor >= 1 && valor <= 255 && valor != idFoto) {
        idFoto = valor;
        empezarFoto();
      }
      return true;


    case 13:  // ---- Volver a enviar un trozo de la foto ----
      if (hayValor && estadoFoto == FOTO_ENVIANDO && valor >= 0 && valor < numTrozos)
        trozoReenvio = valor;
      return true;
  }
  return false;                                     // Código desconocido
}



/* Atiende lo que llega de tierra:
 *   - "0:"    -> se calla (deja de enviar lotes) y contesta "0:".
 *   - comando -> lo ejecuta, contesta "8:<cod>:<valor>" y sale del silencio.
 * Parámetros: ninguno. Resultado: ninguno. */
void tareaRecepcion() {
  if (!leerLinea(enlace, bufferRx, idxRx, sizeof(bufferRx))) return;
  encenderLedCmd();


  // ---- Descifrar (v4.1): la trama de radio es base64 con el contador delante ----
  uint32_t contadorRx;
  int nTexto = cripto_descifrar(bufferRx, contadorRx);
  if (nTexto == CRIPTO_REPETIDA) return;             // Contador viejo: se ignora
  if (nTexto < 0) {                                  // No es una trama válida
    lineasCorruptasRx++;
    return;
  }
  while (nTexto > 0 && (bufferRx[nTexto - 1] == '\n' || bufferRx[nTexto - 1] == '\r'))
    bufferRx[--nTexto] = '\0';


  // ---- Checksum: si no coincide, la línea se ha alterado y se ignora ----
  if (!verificarChecksum(bufferRx)) {
    lineasCorruptasRx++;
    return;
  }
  cripto_aceptar(contadorRx);                        // Texto correcto: el contador vale


  // ---- Paso 2: petición de silencio ----
  if (strcmp(bufferRx, "0:") == 0) {
    enSilencio = true;
    inicioSilencio = millis();
    enviarLinea("0:");                               // "Ya estoy callado: envía"
    return;
  }


  // ---- Paso 4: comando ----
  char *sep = strchr(bufferRx, ':');
  if (sep == NULL || sep == bufferRx) return;        // Sin código: se ignora
  int  codigo   = atoi(bufferRx);
  bool hayValor = (sep[1] != '\0');
  long valor    = atol(sep + 1);

  if (!procesarComando(codigo, hayValor, valor)) return;

  char ack[24];
  snprintf(ack, sizeof(ack), "8:%d:%ld", codigo, valor);
  enviarLinea(ack);

  enSilencio = false;                                // Se reanuda la comunicación
  ultimaVentana = millis();                          // Hueco para que tierra oiga el ACK
}










// ==================================================================
//  TAREAS PERIÓDICAS (miden y guardan; NO envían)
// ==================================================================


/* Mueve el servo según el modo: fijo (no se mueve), manual (joystick)
 * o rastreo (barrido continuo 0-180-0).
 * Parámetros: ninguno. Resultado: ninguno. */
void tareaServo() {
  if (millis() - ultimoServo < PERIODO_SERVO_MS) return;
  ultimoServo = millis();

  if (modoFijo) {
    return;                                       // Ángulo bloqueado desde la interfaz
  } else if (modoManual) {
    if (dirJoystick != 0 && (millis() - ultimoJoy > TIMEOUT_JOY_MS)) dirJoystick = 0;
    angulo += dirJoystick * SENTIDO_DERECHA * PASO_SERVO;
  } else {
    angulo += dirBarrido * PASO_SERVO;
    if (angulo >= ANGULO_MAX)      { angulo = ANGULO_MAX; dirBarrido = -1; }
    else if (angulo <= ANGULO_MIN) { angulo = ANGULO_MIN; dirBarrido = 1; }
  }
  angulo = constrain(angulo, ANGULO_MIN, ANGULO_MAX);
  servoEscribir(angulo);
}



/* Mide con los dos sensores y guarda la medida (con su ángulo) en la cola.
 * Si el envío está parado guarda distancias -2 (para que tierra siga
 * viendo el ángulo y el modo). Actualiza la detección de fallos.
 * Parámetros: ninguno. Resultado: ninguno. */
void tareaDistancia() {
  if (millis() - ultimoDist < periodoDist_MS) return;
  ultimoDist = millis();

  MedidaDist m;
  m.dF = -2;
  m.dT = -2;
  m.ang = angulo;
  m.modo = modoFijo ? 2 : (modoManual ? 1 : 0);

  if (enviarDist) {
    bool ok1, ok2;
    m.dF = medirDistanciaCm(PIN_TRIG, PIN_ECHO, ok1);
    m.dT = medirDistanciaCm(PIN_TRIG2, PIN_ECHO2, ok2);
    contarFallo(ok1, fallosDist1);
    contarFallo(ok2, fallosDist2);
    falloDist = (fallosDist1 >= NUM_FALLOS_DIST) || (fallosDist2 >= NUM_FALLOS_DIST);
  }
  encolarDist(m);
}



/* Guarda una temperatura en la cola circular del satélite.
 * Parámetros: t (temperatura en ºC). Resultado: ninguno. */
void guardarTemperatura(float t) {
  temps[idxTemp] = t;
  idxTemp = (idxTemp + 1) % N_MEDIA;
  if (conteoTemps < N_MEDIA) conteoTemps++;
}



/* Calcula la media de las temperaturas guardadas.
 * Parámetros: ninguno. Resultado: media en ºC (0 si no hay datos). */
float mediaTemperaturas() {
  if (conteoTemps == 0) return 0;
  float suma = 0;
  for (int i = 0; i < conteoTemps; i++) suma += temps[i];
  return suma / conteoTemps;
}



/* Lee el DHT11, detecta fallos y deja la lectura (y la media, si se
 * calcula aquí) pendiente para la próxima ventana.
 * Parámetros: ninguno. Resultado: ninguno. */
void tareaTemperatura() {
  if (millis() - ultimoTH < periodoTH_MS) return;
  ultimoTH = millis();

  float h = dht.readHumidity();
  float t = dht.readTemperature();

  if (isnan(h) || isnan(t)) {
    if (!leyendoMalTH) {
      leyendoMalTH = true;
      inicioFalloTH = millis();
    }
    if (millis() - inicioFalloTH >= TIMEOUT_FALLO_MS) falloTH = true;
    return;
  }

  leyendoMalTH = false;
  falloTH = false;
  guardarTemperatura(t);

  if (!enviarTH) return;
  pendT = t;
  pendH = h;
  hayTH = true;
  if (calcMediaSat) {
    pendMedia = mediaTemperaturas();
    hayMedia = true;
  }
}



/* Simula la posición del satélite en una órbita circular (basado en
 * simulate_orbit del guion) y la deja pendiente para la próxima ventana.
 * El tiempo se comprime COMPRESION_TIEMPO veces. Se usa fmod para que el
 * ángulo no crezca sin límite (en AVR double = float, 7 cifras).
 * Parámetros: ninguno. Resultado: ninguno (actualiza pendX/Y/Z y hayPos). */
void tareaPosicion() {
  if (millis() - ultimaPos < periodoPos_MS) return;
  ultimaPos = millis();
  if (!enviarPos) return;

  double t   = (millis() / 1000.0) * COMPRESION_TIEMPO;               // Tiempo orbital (s)
  double ang = 2 * PI * fmod(t, periodoOrbital) / periodoOrbital;    // Ángulo recorrido (rad)

  double x = radioOrbita * cos(ang);
  double y = radioOrbita * sin(ang) * cos(INCLINACION);
  double z = radioOrbita * sin(ang) * sin(INCLINACION);

  if (USAR_ECEF) {                                 // Ejes que giran con la Tierra
    double theta = fmod(VEL_ROT_TIERRA * t, 2 * PI);
    double xe = x * cos(theta) - y * sin(theta);
    double ye = x * sin(theta) + y * cos(theta);
    x = xe;
    y = ye;
  }

  pendX = (long)x;
  pendY = (long)y;
  pendZ = (long)z;
  hayPos = true;
}



/* Marca que toca enviar el latido (y las alarmas) en la próxima ventana.
 * Parámetros: ninguno. Resultado: ninguno. */
void tareaLatido() {
  if (millis() - ultimoLatido < PERIODO_LATIDO_MS) return;
  ultimoLatido = millis();
  latidoPendiente = true;
}










// ==================================================================
//  VENTANA DE ENVÍO: junta todo lo pendiente y lo manda en un lote
// ==================================================================


/* Añade una línea al lote, con su checksum y su '\n', si cabe.
 * Parámetros: lote, n (bytes ocupados, se actualiza), linea (mensaje).
 * Resultado: true si se ha añadido. */
bool anadirAlLote(char *lote, int &n, const char *linea) {
  char conCs[TAM_LINEA];
  prepararLinea(linea, conCs, sizeof(conCs));
  int len = strlen(conCs);
  if (n + len + 1 >= TAM_LOTE) return false;
  memcpy(lote + n, conCs, len);
  n += len;
  lote[n++] = '\n';
  return true;
}



/* Cada VENTANA_TX_MS envía en un único lote: T/H, media, posición,
 * alarmas, latido, todas las distancias guardadas desde la ventana
 * anterior y, si hay, un trozo de la foto. En silencio no envía nada (salvo que se agote SILENCIO_MAX_MS).
 * Parámetros: ninguno. Resultado: ninguno. */
void tareaEnvio() {
#if PRUEBA_SOLO_RX
  return;                                          // Modo prueba: no se transmite
#endif

  // ---- En silencio: no se transmite (tierra va a mandar un comando) ----
  if (enSilencio) {
    if (millis() - inicioSilencio < SILENCIO_MAX_MS) return;
    enSilencio = false;                            // No llegó nada: se reanuda
  }

  if (millis() - ultimaVentana < VENTANA_TX_MS) return;

  // ---- Si está llegando algo, se espera (hasta 100 ms) para no pisarlo ----
  if ((idxRx > 0 || enlace.available()) && millis() - ultimaVentana < VENTANA_TX_MS + 100) return;
  ultimaVentana = millis();


  static char bufLote[CRIPTO_CABECERA + TAM_LOTE];   // 4 bytes de hueco para el contador
  char *lote = bufLote + CRIPTO_CABECERA;
  int n = 0;
  char linea[TAM_LINEA];


  // ---- Temperatura y humedad ----
  if (hayTH) {
    char sT[10], sH[10];          // En AVR, printf no admite %f: se usa dtostrf
    dtostrf(pendT, 1, 1, sT);
    dtostrf(pendH, 1, 1, sH);
    snprintf(linea, sizeof(linea), "1:%s:%s", sT, sH);
    anadirAlLote(lote, n, linea);
    hayTH = false;
  }


  // ---- Media ----
  if (hayMedia) {
    char sM[10];
    dtostrf(pendMedia, 1, 2, sM);
    snprintf(linea, sizeof(linea), "6:%s", sM);
    anadirAlLote(lote, n, linea);
    hayMedia = false;
  }


  // ---- Posición ----
  if (hayPos) {
    snprintf(linea, sizeof(linea), "7:%ld:%ld:%ld", pendX, pendY, pendZ);
    anadirAlLote(lote, n, linea);
    hayPos = false;
  }


  // ---- Alarmas y latido ----
  if (latidoPendiente) {
    if (falloTH)   anadirAlLote(lote, n, "3:");
    if (falloDist) anadirAlLote(lote, n, "5:");
    anadirAlLote(lote, n, "4:");
    latidoPendiente = false;
  }


  // ---- Distancias ----
  while (numCola > 0) {
    MedidaDist &m = colaDist[inicioCola];
    snprintf(linea, sizeof(linea), "2:%d:%d:%d:%d", m.dF, m.dT, m.ang, m.modo);
    if (!anadirAlLote(lote, n, linea)) break;      // No cabe: va en la siguiente
    inicioCola = (inicioCola + 1) % MAX_COLA_DIST;
    numCola--;
  }


  // ---- Cámara: trozo de foto, aviso de foto hecha o error ----
  // Va lo último: la telemetría tiene prioridad. Si no cabe, se guarda
  // para la ventana siguiente (no se pierde).
  if (hayLineaCam && anadirAlLote(lote, n, lineaCam)) hayLineaCam = false;


  // ---- Todo de golpe -> un paquete de radio ----
  if (n > 0) {
    enviarCifrado(bufLote, n);                     // Cifrado (v4.1)
    encenderLedTx();
  }
}










// ==================================================================
//  SETUP Y LOOP
// ==================================================================


void setup() {
  pinMode(PIN_LED_TX, OUTPUT);
  pinMode(PIN_TRIG, OUTPUT);
  pinMode(PIN_ECHO, INPUT);
  pinMode(PIN_TRIG2, OUTPUT);
  pinMode(PIN_ECHO2, INPUT);

  enlace.begin(BAUDIOS);
  camara.begin(BAUDIOS_CAMARA);
  cripto_iniciar(CRIPTO_DIR_SAT_A_TIERRA);       // Cifrado (v4.1)
  dht.begin();
  servoIniciar(angulo);

  radioOrbita    = R_TIERRA + ALTITUD;
  periodoOrbital = 2 * PI * sqrt(pow(radioOrbita, 3) / (G_GRAV * M_TIERRA));
}



void loop() {
  tareaRecepcion();
  tareaServo();
  tareaDistancia();
  tareaTemperatura();
  tareaPosicion();
  tareaLatido();
  tareaEnvio();
  tareaCamara();
  gestionarLed();
}
