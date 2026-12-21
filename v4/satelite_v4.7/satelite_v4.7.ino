/*
 * ==================================================================
 *  ARDUINO SATÉLITE - Versión 4.7 (tramas binarias + diálogo + cifrado AES-128 CTR)
 * ==================================================================
 *
 *  QUÉ HACE
 *    - Lee temperatura y humedad (DHT11) y detecta si el sensor falla.
 *    - Calcula (si se le pide) la media de las 10 últimas temperaturas.
 *    - Radar de 360º: dos HC-SR04 montados espalda con espalda sobre un
 *      servo de 180º (frontal = ángulo del servo, trasero = ángulo + 180º).
 *    - Detecta fallos de los sensores de distancia.
 *    - Simula su posición en una órbita circular ecuatorial (punto 6.2).
 *    - Hace fotos con la cámara ESP32 y las envía a tierra en trozos.
 *
 *  NUEVO EN LA v4.7: UNA TRAMA BINARIA POR TURNO Y UN DIÁLOGO
 *    Antes se mandaban líneas de texto ("2:34:-1:90:0*4F") y tierra
 *    tenía que "pedir silencio" para poder hablar. Ahora:
 *      1) En cada turno el satélite manda UNA sola trama binaria con
 *         todo lo pendiente (T/H, media, posición, latido, alarmas,
 *         pulsos, confirmación de comando, distancias y un trozo de foto).
 *      2) Tierra contesta SIEMPRE a cada trama con una trama corta (con
 *         un comando si tiene alguno). El satélite espera esa respuesta
 *         (como en una conversación: habla uno y luego el otro) antes de
 *         volver a hablar, o TIMEOUT_RESPUESTA_MS si no llega.
 *      3) Si la respuesta traía un comando, el satélite lo ejecuta y lo
 *         confirma en su trama siguiente. Tierra lo repite en cada
 *         respuesta hasta que llega la confirmación.
 *      4) Si tierra no contesta a una trama, es que se ha perdido: lo
 *         importante que llevaba (confirmación de comando, aviso de foto
 *         hecha o error de la cámara) se vuelve a enviar en la siguiente,
 *         hasta que tierra conteste a esa trama (la respuesta lleva su nº).
 *         Las medidas no se repiten: llegan otras nuevas enseguida.
 *    Ya no hace falta el protocolo de silencio: el satélite sabe cuándo
 *    le toca escuchar. Tierra traduce cada trama a las líneas de texto de
 *    siempre para el PC, así que la interfaz Python casi no cambia.
 *
 *  POR QUÉ BINARIO (codificación con desplazamientos de bits y AND/OR)
 *    Cada dato ocupa los bits justos (ver FORMATO DE LA TRAMA). Una
 *    trama típica pasa de ~200 bytes de texto a ~40 (+ el trozo de foto,
 *    que ahora va en bytes "crudos" y no en base64). Menos bytes = menos
 *    tiempo de radio = más rato escuchando a tierra y fotos más rápidas.
 *    Inconveniente: si se estropea un byte se pierde la trama entera (con
 *    texto solo se perdía una línea). En la práctica la radio LoRa pierde
 *    paquetes enteros, así que casi no se nota.
 *    "Primer dato y luego los cambios": en las distancias el primer
 *    ángulo va entero (8 bits) y los siguientes como diferencia con el
 *    anterior (6 bits), porque el servo se mueve poco entre medida y
 *    medida. Solo dentro de la misma trama: si se pierde una, la
 *    siguiente se entiende igual.
 *
 *  CIFRADO AES-128 CTR (de la v4.6, adaptado a tramas binarias)
 *    Todo lo que sale y entra por la RADIO va cifrado (ver cripto_v4_7.h y
 *    claves_v4_7.h, que deben estar en la carpeta de este programa y ser
 *    iguales a los de tierra_v4.7). El cable con la ESP32 NO se cifra.
 *    Los datos de cada trama se cifran y delante va un contador que no se
 *    repite nunca (se guarda en la EEPROM). El checksum se calcula sobre
 *    lo que viaja (contador y datos cifrados), así detecta los errores de
 *    radio antes de descifrar. Dentro de lo cifrado va además un byte de
 *    comprobación que solo cuadra con la clave buena (como el "*HH" de la
 *    v4.6, que iba dentro del cifrado). Una respuesta de tierra con un
 *    contador ya usado (una repetición) o que no cuadra se ignora.
 *    Librería necesaria: "Crypto" de Rhys Weatherley.
 *
 *  ENLACE RADIO (punto 6.3)
 *      LoRa TXD (pin 5) ------------------------> Arduino pin 10 (RX)
 *      LoRa RXD (pin 4) <-- divisor de tensión <-- Arduino pin 11 (TX)
 *    Los dos módulos con la MISMA configuración en DRF Tool
 *    (recomendado: RF_Factor 128 = SF7, BW 125K, UART 9600).
 *
 *  CÁMARA (ESP32-S3 Freenove, programa camara_v4.7.ino)
 *      ESP32 pin 42 (TX) ------------------------> Arduino pin 0 (RX)
 *      ESP32 pin 41 (RX) <-- divisor de tensión <-- Arduino pin 1 (TX)
 *      ESP32 GND --------------------------------- GND
 *    La ESP32 se alimenta por su propio USB (powerbank o PC).
 *    ¡Quitar el cable del pin 0 al subir un programa a este Arduino!
 *    El satélite solo PREGUNTA a la ESP32 justo después de mandar su
 *    trama (cuando no está transmitiendo), una pregunta cada vez.
 *    Preguntas (texto): "?:" pulso, "F:" haz foto, "I:" ¿cómo es la
 *    foto?, "T:<n>" dame el trozo n. La ESP32 contesta con tramas
 *    binarias (ver camara_v4.7.ino). Además manda SOLA un pulso cada
 *    segundo. Con el pulso (vuelta) y la respuesta a "?:" (ida) se sabe
 *    el estado de la conexión: 0 OK, 1 fallo de ida, 2 sin señal,
 *    3 la ESP32 contesta pero su cámara no arranca.
 *    El Arduino solo tiene 2 KB de RAM: la foto la guarda la ESP32 y el
 *    satélite se la pide trozo a trozo, uno por turno.
 *
 *  FORMATO DE LAS TRAMAS
 *    Radio (cifradas):
 *      [SYNC] [LONGITUD] [contador 4] [CIFRADO(datos + comprobación)] [CHECKSUM]
 *    Cable con la ESP32 (sin cifrar):
 *      [SYNC] [LONGITUD n] [n bytes de datos] [CHECKSUM]
 *    SYNC: byte fijo para saber dónde empieza (A5 satélite, 5A tierra,
 *    C3 cámara). LONGITUD: bytes que hay entre ella y el CHECKSUM.
 *    CHECKSUM (punto 6.1): suma de LONGITUD y de todo lo que va detrás
 *    (hasta el CHECKSUM), truncada a un byte. Si no coincide, la trama se
 *    descarta. Los "datos" son los bits de abajo.
 *
 *  FORMATO DE LA TRAMA DEL SATÉLITE (bits seguidos, el más alto primero)
 *    seq 4                         nº de trama (0-15)
 *    hayTH 1, hayMedia 1, hayPos 1, latido 1, hayAck 1, hayFoto 1
 *    si latido:  falloTH 1, falloDist 1, estadoCam 2, oyeTierra 1
 *    numDist 4                     distancias que vienen (0-8)
 *    si hayTH:    temp*10 11 (con signo), hum*10 10
 *    si hayMedia: media*100 14 (con signo)
 *    si hayPos:   x 24, y 24, z 24 (metros, con signo)
 *    si hayAck:   código 4, valor 20 (con signo)
 *    cada distancia: modo 2, ángulo (el 1º: 8 bits; los demás: diferencia
 *                    6 bits con signo; -32 = "va entero en 8 bits"),
 *                    distF 9, distT 9 (0-400 cm; 511 sin eco, 510 parado)
 *    si hayFoto:  tipo 2 -> 0 info: bytes 16, trozos 12
 *                           1 trozo: n 12, longitud 7, datos (8 por byte)
 *                           2 error: código 4
 *
 *  FORMATO DE LA RESPUESTA DE TIERRA
 *    seq 4 (la trama a la que contesta), hayCmd 1,
 *    si hayCmd: código 4, valor 20 (con signo)
 *
 *  CÓDIGOS DE COMANDO (los mismos que antes)
 *    1 periodo T/H (ms)       2 joystick (-1/0/1)    3 modo rastreo
 *    4 T/H on/off             5 distancia on/off     6 periodo distancia
 *    7 ángulo fijo (0-359)    8 media en satélite    9 posición on/off
 *    10 periodo posición      11 prueba checksum     12 hacer foto (id)
 *    13 reenviar trozo n
 *  Todos fijan un ESTADO (no son "toggles"): recibirlos repetidos no
 *  tiene efectos secundarios.
 * ==================================================================
 */









// ==================================================================
//  LIBRERÍAS Y CANAL DE RADIO
// ==================================================================

#include <DHT.h>
#include "cripto_v4_7.h"   // Cifrado AES-128 CTR (librería "Crypto" de Rhys Weatherley)


// 1 = MODO PRUEBA: el satélite NO transmite nada, solo escucha. El LED
// se enciende 300 ms con cada respuesta de tierra: sirve para comprobar
// si llega algo de tierra. Dejar a 0 en funcionamiento normal.
#define PRUEBA_SOLO_RX 0


const int PIN_RX = 10;     // RX software <- TXD del módulo LoRa
const int PIN_TX = 11;     // TX software -> divisor -> RXD del módulo LoRa

#include <SoftwareSerial.h>
SoftwareSerial enlace(PIN_RX, PIN_TX);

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

const long BAUDIOS = 9600;                       // Igual que la UART configurada en el LoRa
const unsigned long VENTANA_MIN_MS       = 500;  // Mínimo entre dos tramas
const unsigned long TIMEOUT_RESPUESTA_MS = 700;  // Máx. espera a la respuesta de tierra
const unsigned long TIMEOUT_TIERRA_MS    = 5000; // Sin respuestas en este tiempo -> no oigo a tierra
const unsigned long MAX_ENTRE_BYTES_MS   = 100;  // Trama a medias más tiempo -> se descarta
const byte MAX_COLA_DIST = 8;                    // Distancias que caben en una trama
const int  TAM_DATOS     = 140;                  // Bytes máximos de datos de una trama
const byte SYNC_SATELITE = 0xA5;                 // Primer byte de cada trama del satélite
const byte SYNC_TIERRA   = 0x5A;                 // ... de tierra
const byte SYNC_CAMARA   = 0xC3;                 // ... de la ESP32



// ----------------------------- Cámara -----------------------------

const long BAUDIOS_CAMARA = 9600;                 // Igual que en camara_v4.7.ino
const int  TAM_TROZO      = 80;                   // Bytes de foto por trozo (igual que la ESP32)
const unsigned long PERIODO_PREGUNTA_MS = 1000;   // Cada cuánto se pregunta "?:" a la ESP32
const unsigned long PERIODO_INFO_MS     = 1000;   // Cada cuánto se pregunta "I:" mientras hace la foto
const unsigned long TIMEOUT_RESPUESTA_CAM_MS = 300; // Máx. espera a una respuesta de la ESP32
const unsigned long TIMEOUT_ESP_MS      = 4000;   // Sin pulso / sin respuestas -> fallo
const unsigned long TIMEOUT_FOTO_MS     = 8000;   // Máx. espera a que la foto esté hecha
const unsigned long HUECO_PREGUNTAS_MS  = 250;    // Preguntar solo hasta este tiempo tras enviar



// ----------------------- Prueba de checksum -----------------------

// 0 = no se altera nada. N = se corrompe 1 de cada N tramas enviadas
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



// --------------- Datos pendientes de enviar (van en la próxima trama) -----------------------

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



// --------------------- Diálogo con tierra -------------------------

struct Lector {                 // Lee una trama byte a byte (ver leerTrama)
  byte *buf;                    // Donde se guardan los datos
  byte tam;                     // Tamaño de buf
  byte sync;                    // Byte de inicio que se espera
  byte estado;                  // 0 buscando sync, 1 longitud, 2 datos, 3 checksum
  byte len, idx, suma;
  unsigned long tUltimo;        // Cuándo llegó el último byte
};

struct Bits {                   // "Cursor" para escribir o leer bits sueltos
  byte *buf;
  int  pos;                     // Bit por el que vamos
  int  max;                     // Bits disponibles
  bool error;                   // Se ha intentado pasar de max
};

// (Se definen aquí arriba, antes de cualquier función, porque el
//  Arduino IDE coloca los prototipos de las funciones delante de la
//  primera función: si Bits estuviera más abajo, no la conocería.)

byte bufTierra[CRIPTO_CABECERA + 8 + CRIPTO_EXTRA];   // Contador + respuesta de tierra
Lector lectorTierra = {bufTierra, sizeof(bufTierra), SYNC_TIERRA, 0, 0, 0, 0, 0};

byte seqTrama = 0;                    // Nº de la próxima trama (0-15)
bool esperandoTierra = false;         // Trama enviada: le toca hablar a tierra
unsigned long tFinEnvio = 0;          // Cuándo acabó de salir la última trama
unsigned long ultimaRespuestaTierra = 0;  // Última respuesta buena (0 = nunca)
unsigned long tramasEnviadas = 0;     // Para la prueba de corrupción
unsigned long tramasMalasRx = 0;      // Respuestas descartadas por checksum

bool hayAck = false;                  // Confirmación pendiente para la próxima trama
byte ackCodigo = 0;
long ackValor = 0;

// Lo importante que iba en la última trama: se repite hasta que tierra la conteste
byte seqPorConfirmar = 0;             // Nº de la última trama enviada
bool ackSinConfirmar = false;         // Llevaba la confirmación de un comando
bool fotoSinConfirmar = false;        // Llevaba el aviso de foto o un error de la cámara



// ----------------------------- Cámara -----------------------------

enum EstadoFoto { FOTO_LIBRE, FOTO_HACIENDO, FOTO_ENVIANDO };
EstadoFoto estadoFoto = FOTO_LIBRE;

byte idFoto = 0;                   // Id de la última foto pedida (0 = ninguna)
unsigned int tamFoto = 0;          // Bytes de la foto actual
int  numTrozos = 0;                // Trozos de la foto actual
int  siguienteTrozo = 0;           // Próximo trozo del envío en orden
int  trozoReenvio = -1;            // Trozo que tierra ha pedido repetir (-1 = ninguno)
unsigned long tInicioFoto = 0;     // Cuándo se pidió la foto a la ESP32

// Pregunta en curso a la ESP32 (solo una a la vez)
bool esperandoCam = false;
char tipoPregunta = 0;             // '?' pulso, 'I' info de la foto, 'T' trozo
int  trozoPedido = -1;
unsigned long tPreguntaCam = 0;
unsigned long tUltimaPreguntaPulso = 0, tUltimaPreguntaInfo = 0;

// Pulso de la ESP32
unsigned long ultimoPulsoEsp = 0;     // Último pulso (0 = nunca)      -> la VUELTA funciona
unsigned long ultimoRecibidoEsp = 0;  // Última respuesta a una pregunta -> la IDA funciona
bool camaraOk = false;                // Lo que dice la ESP32 en su pulso

byte bufEsp[TAM_TROZO + 8];
Lector lectorEsp = {bufEsp, sizeof(bufEsp), SYNC_CAMARA, 0, 0, 0, 0, 0};

// Lo de la cámara que irá en la próxima trama
enum FotoPendiente { NADA, INFO, TROZO, ERROR_FOTO };
FotoPendiente fotoPendiente = NADA;
int  trozoN = 0;                   // Nº del trozo pendiente
byte trozoLen = 0;
byte trozoDatos[TAM_TROZO];
byte errorCam = 0;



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









// ==================================================================
//  TRAMAS BINARIAS (bits, checksum y lectura)
// ==================================================================





/* Escribe los n bits más bajos de 'valor' (el más alto primero).
 * Cada bit se saca con un desplazamiento (>>) y un AND con 1, y se mete
 * en su byte con un OR en la posición que le toca.
 * Los números negativos se guardan en complemento a 2 (basta con quedarse
 * con sus n bits más bajos).
 * Parámetros: b (cursor), valor, n (1-32). Resultado: ninguno. */
void ponerBits(Bits &b, long valor, byte n) {
  if (b.pos + n > b.max) { b.error = true; return; }
  for (int i = n - 1; i >= 0; i--) {
    byte bit = ((unsigned long)valor >> i) & 1;
    int  k   = b.pos >> 3;                          // Byte donde va (pos / 8)
    byte d   = 7 - (b.pos & 7);                     // Posición dentro del byte (pos % 8)
    if ((b.pos & 7) == 0) b.buf[k] = 0;             // Byte nuevo: se empieza a cero
    b.buf[k] |= bit << d;
    b.pos++;
  }
}



/* Lee n bits como número sin signo.
 * Parámetros: b (cursor), n (1-32). Resultado: el número (0 si no hay bits). */
long sacarBits(Bits &b, byte n) {
  if (b.pos + n > b.max) { b.error = true; return 0; }
  unsigned long v = 0;
  for (byte i = 0; i < n; i++) {
    byte bit = (b.buf[b.pos >> 3] >> (7 - (b.pos & 7))) & 1;
    v = (v << 1) | bit;
    b.pos++;
  }
  return (long)v;
}



/* Lee n bits como número con signo (complemento a 2): si el bit más alto
 * es 1, el número es negativo y se rellenan con 1 los bits de arriba.
 * Parámetros: b (cursor), n (1-32). Resultado: el número. */
long sacarBitsConSigno(Bits &b, byte n) {
  unsigned long v = sacarBits(b, n);
  if (n < 32 && (v >> (n - 1)) & 1) v |= ~((1UL << n) - 1);
  return (long)v;
}



/* Checksum (punto 6.1): suma de la longitud y de todos los datos,
 * truncada a un byte (al ser 'byte', la suma se trunca sola).
 * Parámetros: datos, n. Resultado: 0-255. */
byte checksumTrama(const byte *datos, byte n) {
  byte suma = n;
  for (byte i = 0; i < n; i++) suma += datos[i];
  return suma;
}



/* Envía una trama: SYNC, longitud, datos y checksum, todo seguido (así
 * el módulo LoRa lo manda en un solo paquete).
 * Parámetros: canal, sync, datos, n, corromper (prueba: altera un bit de
 * los datos DESPUÉS de calcular el checksum). Resultado: ninguno. */
void enviarTrama(Stream &canal, byte sync, byte *datos, byte n, bool corromper) {
  byte suma = checksumTrama(datos, n);
  if (corromper && n > 0) datos[n / 2] ^= 0x10;
  canal.write(sync);
  canal.write(n);
  canal.write(datos, n);
  canal.write(suma);
}



/* Lee los bytes que hayan llegado y va montando una trama.
 * Parámetros: canal, l (lector con su estado).
 * Resultado: 1 trama buena (datos en l.buf, longitud l.len),
 *   -1 trama completa pero con checksum malo, 0 aún nada. */
int leerTrama(Stream &canal, Lector &l) {
  while (canal.available()) {
    byte c = canal.read();
    if (l.estado != 0 && millis() - l.tUltimo > MAX_ENTRE_BYTES_MS) l.estado = 0;   // Restos viejos
    l.tUltimo = millis();

    switch (l.estado) {
      case 0:                                       // Buscando el inicio
        if (c == l.sync) l.estado = 1;
        break;
      case 1:                                       // Longitud
        if (c == 0 || c > l.tam) { l.estado = 0; break; }
        l.len = c;
        l.idx = 0;
        l.suma = c;
        l.estado = 2;
        break;
      case 2:                                       // Datos
        l.buf[l.idx++] = c;
        l.suma += c;
        if (l.idx == l.len) l.estado = 3;
        break;
      case 3:                                       // Checksum
        l.estado = 0;
        return (c == l.suma) ? 1 : -1;
    }
  }
  return 0;
}



/* Indica si el lector está a mitad de una trama (llegando ahora).
 * Parámetros: l. Resultado: bool. */
bool recibiendo(Lector &l) {
  return l.estado != 0 && millis() - l.tUltimo < MAX_ENTRE_BYTES_MS;
}



/* Indica si algo pasó hace menos de 'limite' ms (0 = nunca pasó).
 * Parámetros: momento (millis() de cuando pasó), limite (ms).
 * Resultado: true si es reciente. */
bool reciente(unsigned long momento, unsigned long limite) {
  return momento != 0 && millis() - momento < limite;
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


/* Estado de la conexión con la cámara (ver cabecera).
 * Parámetros: ninguno. Resultado: 0 OK, 1 fallo de ida, 2 sin señal,
 *   3 la ESP32 contesta pero su cámara no arranca. */
byte estadoCamara() {
  if (!reciente(ultimoPulsoEsp, TIMEOUT_ESP_MS))    return 2;
  if (!reciente(ultimoRecibidoEsp, TIMEOUT_ESP_MS)) return 1;
  if (!camaraOk)                                    return 3;
  return 0;
}



/* Pide una foto nueva a la ESP32 y olvida la anterior.
 * Parámetros: ninguno. Resultado: ninguno. */
void empezarFoto() {
  fotoPendiente = NADA;
  esperandoCam = false;
  numTrozos = 0;
  siguienteTrozo = 0;
  trozoReenvio = -1;

  camara.print("F:\n");
  estadoFoto = FOTO_HACIENDO;
  tInicioFoto = tUltimaPreguntaInfo = millis();    // "I:" dentro de PERIODO_INFO_MS
}



/* Envía una pregunta a la ESP32 y apunta que se espera respuesta.
 * Parámetros: texto (sin '\n'), tipo ('?', 'I' o 'T'), n (trozo, si es 'T').
 * Resultado: ninguno. */
void preguntar(const char *texto, char tipo, int n) {
  camara.print(texto);
  if (tipo == 'T') camara.print(n);
  camara.print('\n');
  esperandoCam = true;
  tipoPregunta = tipo;
  trozoPedido = n;
  tPreguntaCam = millis();
}



/* Interpreta una trama de la ESP32. El primer byte dice qué es:
 *   'P' pulso (+1 byte: cámara OK)   'R' recibido
 *   'I' info (+2 bytes tamaño, +2 bytes nº de trozos)
 *   'T' trozo (+2 bytes nº de trozo, + los datos)   'E' error (+1 byte código)
 * Los números de 2 bytes van con el byte alto primero: n = (b1 << 8) | b2.
 * Parámetros: len (bytes de datos en bufEsp). Resultado: ninguno. */
void procesarTramaCamara(byte len) {
  char tipo = bufEsp[0];


  // ---- Pulso: la VUELTA (ESP32 -> satélite) funciona ----
  if (tipo == 'P') {
    ultimoPulsoEsp = millis();
    camaraOk = (len > 1 && bufEsp[1] == 1);
    return;
  }

  // Cualquier otra trama es una RESPUESTA: la pregunta llegó (la IDA funciona)
  ultimoRecibidoEsp = millis();


  // ---- Recibido (respuesta a "?:") ----
  if (tipo == 'R') {
    if (tipoPregunta == '?') esperandoCam = false;
  }


  // ---- Info: foto hecha -> empieza el envío de trozos ----
  else if (tipo == 'I' && len >= 5) {
    if (tipoPregunta == 'I') esperandoCam = false;
    if (estadoFoto != FOTO_HACIENDO) return;       // Repetida: ya lo sabíamos
    tamFoto   = ((unsigned int)bufEsp[1] << 8) | bufEsp[2];
    numTrozos = ((unsigned int)bufEsp[3] << 8) | bufEsp[4];
    estadoFoto = FOTO_ENVIANDO;
    fotoPendiente = INFO;                           // Tierra necesita saber el tamaño
  }


  // ---- Trozo: el que habíamos pedido ----
  else if (tipo == 'T' && len >= 4) {
    if (tipoPregunta != 'T' || !esperandoCam) return;
    esperandoCam = false;
    int n = ((unsigned int)bufEsp[1] << 8) | bufEsp[2];
    if (n != trozoPedido) return;                   // No es el que tocaba: se pedirá otra vez
    trozoN = n;
    trozoLen = min(len - 3, TAM_TROZO);
    memcpy(trozoDatos, bufEsp + 3, trozoLen);
    fotoPendiente = TROZO;
    if (n == trozoReenvio) trozoReenvio = -1;
    else if (n == siguienteTrozo) siguienteTrozo++;
  }


  // ---- Error de la cámara ----
  else if (tipo == 'E' && len >= 2) {
    esperandoCam = false;
    if (estadoFoto == FOTO_LIBRE) return;
    estadoFoto = FOTO_LIBRE;
    errorCam = bufEsp[1];
    fotoPendiente = ERROR_FOTO;
  }
}



/* Justo después de mandar una trama (hasta HUECO_PREGUNTAS_MS) y si no
 * hay otra pregunta en curso, hace la pregunta que toque, por orden:
 *   1) "I:" mientras la ESP32 hace la foto
 *   2) "T:<n>" si hay que enviar un trozo y no hay otro esperando turno
 *   3) "?:" cada PERIODO_PREGUNTA_MS (pulso)
 * Parámetros: ninguno. Resultado: ninguno. */
void hacerPregunta() {
  if (esperandoCam || !esperandoTierra) return;
  if (millis() - tFinEnvio > HUECO_PREGUNTAS_MS) return;

  // ---- 1) ¿Está ya la foto? ----
  if (estadoFoto == FOTO_HACIENDO && millis() - tUltimaPreguntaInfo >= PERIODO_INFO_MS) {
    tUltimaPreguntaInfo = millis();
    preguntar("I:", 'I', -1);
    return;
  }

  // ---- 2) Siguiente trozo (primero los que tierra ha pedido repetir) ----
  if (estadoFoto == FOTO_ENVIANDO && fotoPendiente == NADA) {
    if (trozoReenvio >= 0)          { preguntar("T:", 'T', trozoReenvio);   return; }
    if (siguienteTrozo < numTrozos) { preguntar("T:", 'T', siguienteTrozo); return; }
  }

  // ---- 3) Pulso ----
  if (millis() - tUltimaPreguntaPulso >= PERIODO_PREGUNTA_MS) {
    tUltimaPreguntaPulso = millis();
    preguntar("?:", '?', -1);
  }
}



/* Atiende a la cámara: lee lo que llega, controla los tiempos de espera
 * y hace la siguiente pregunta cuando toca.
 * Parámetros: ninguno. Resultado: ninguno. */
void tareaCamara() {
  if (leerTrama(camara, lectorEsp) == 1) procesarTramaCamara(lectorEsp.len);

  // ---- La pregunta no tiene respuesta: se podrá preguntar otra vez ----
  if (esperandoCam && millis() - tPreguntaCam > TIMEOUT_RESPUESTA_CAM_MS) esperandoCam = false;

  // ---- La foto no llega a estar hecha ----
  if (estadoFoto == FOTO_HACIENDO && millis() - tInicioFoto > TIMEOUT_FOTO_MS) {
    estadoFoto = FOTO_LIBRE;
    errorCam = 9;
    fotoPendiente = ERROR_FOTO;
  }

  hacerPregunta();
}









// ==================================================================
//  RECEPCIÓN DE COMANDOS (respuestas de tierra)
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



/* Atiende la respuesta de tierra a la última trama. Toda respuesta
 * buena demuestra que tierra nos oye. Si trae un comando, se ejecuta
 * y se confirmará en la próxima trama.
 * Parámetros: ninguno. Resultado: ninguno. */
void tareaRecepcion() {
  int r = leerTrama(enlace, lectorTierra);
  if (r == 0) return;
  if (r < 0) {                                       // Checksum malo: se ignora
    tramasMalasRx++;
    return;
  }

  // ---- Descifrar (y descartar repeticiones de tramas viejas) ----
  uint32_t contador;
  int n = cripto_descifrar(bufTierra, lectorTierra.len, contador);
  if (n < 0) return;

  Bits b = {bufTierra + CRIPTO_CABECERA, 0, n * 8, false};
  byte seq = sacarBits(b, 4);                        // Trama a la que contesta
  bool hayCmd = sacarBits(b, 1);
  if (b.error) return;

  cripto_aceptar(contador);
  ultimaRespuestaTierra = millis();
  esperandoTierra = false;                           // Ya ha hablado: nos toca
#if PRUEBA_SOLO_RX
  encenderLedCmd();
#endif

  // ---- Tierra recibió nuestra última trama: lo importante ya no se repite ----
  if (seq == seqPorConfirmar) {
    if (ackSinConfirmar)  hayAck = false;
    if (fotoSinConfirmar) fotoPendiente = NADA;
    ackSinConfirmar = fotoSinConfirmar = false;
  }

  if (!hayCmd) return;
  int  codigo = sacarBits(b, 4);
  long valor  = sacarBitsConSigno(b, 20);
  if (b.error) return;

  if (procesarComando(codigo, true, valor)) {        // Se confirma en la próxima trama
    hayAck = true;
    ackCodigo = codigo;
    ackValor = valor;
    encenderLedCmd();
  }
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
//  ENVÍO: una trama binaria por turno
// ==================================================================


/* Convierte una distancia a 9 bits: 0-400 cm tal cual, 511 = sin eco
 * (-1), 510 = envío parado (-2).
 * Parámetros: d (cm). Resultado: 0-511. */
int codificarDistancia(int d) {
  if (d == -1) return 511;
  if (d < 0) return 510;
  return min(d, 400);
}



/* Cuando es nuestro turno (tierra ya contestó o se agotó la espera) y ha
 * pasado VENTANA_MIN_MS, monta una trama con todo lo pendiente (ver
 * FORMATO DE LA TRAMA DEL SATÉLITE) y la envía.
 * Parámetros: ninguno. Resultado: ninguno. */
void tareaEnvio() {
#if PRUEBA_SOLO_RX
  return;                                          // Modo prueba: no se transmite
#endif

  // ---- ¿Nos toca hablar? ----
  if (esperandoTierra && millis() - tFinEnvio < TIMEOUT_RESPUESTA_MS) return;   // Habla tierra
  if (recibiendo(lectorTierra)) return;            // Está llegando su respuesta: no pisarla
  if (millis() - ultimaVentana < VENTANA_MIN_MS) return;
  ultimaVentana = millis();


  static byte trama[CRIPTO_CABECERA + TAM_DATOS + CRIPTO_EXTRA];   // Contador + datos
  Bits b = {trama + CRIPTO_CABECERA, 0, TAM_DATOS * 8, false};
  byte numDist = numCola;
  bool hayFoto = (fotoPendiente != NADA);


  // ---- Cabecera: número de trama y qué viene ----
  ponerBits(b, seqTrama, 4);
  ponerBits(b, hayTH, 1);
  ponerBits(b, hayMedia, 1);
  ponerBits(b, hayPos, 1);
  ponerBits(b, latidoPendiente, 1);
  ponerBits(b, hayAck, 1);
  ponerBits(b, hayFoto, 1);
  if (latidoPendiente) {                           // Alarmas y pulsos van con el latido
    ponerBits(b, falloTH, 1);
    ponerBits(b, falloDist, 1);
    ponerBits(b, estadoCamara(), 2);
    ponerBits(b, reciente(ultimaRespuestaTierra, TIMEOUT_TIERRA_MS), 1);
  }
  ponerBits(b, numDist, 4);


  // ---- Temperatura, humedad y media (en décimas / centésimas) ----
  if (hayTH) {
    ponerBits(b, lround(pendT * 10), 11);
    ponerBits(b, lround(pendH * 10), 10);
  }
  if (hayMedia) ponerBits(b, lround(pendMedia * 100), 14);


  // ---- Posición (metros) ----
  if (hayPos) {
    ponerBits(b, pendX, 24);
    ponerBits(b, pendY, 24);
    ponerBits(b, pendZ, 24);
  }


  // ---- Confirmación del último comando ----
  if (hayAck) {
    ponerBits(b, ackCodigo, 4);
    ponerBits(b, ackValor, 20);
  }


  // ---- Distancias: el 1er ángulo entero, los demás como diferencia ----
  int angAnterior = 0;
  for (byte i = 0; i < numDist; i++) {
    MedidaDist &m = colaDist[(inicioCola + i) % MAX_COLA_DIST];
    ponerBits(b, m.modo, 2);
    int dif = m.ang - angAnterior;
    if (i == 0) {
      ponerBits(b, m.ang, 8);
    } else if (dif >= -31 && dif <= 31) {
      ponerBits(b, dif, 6);
    } else {                                       // Salto grande: -32 y el ángulo entero
      ponerBits(b, -32, 6);
      ponerBits(b, m.ang, 8);
    }
    angAnterior = m.ang;
    ponerBits(b, codificarDistancia(m.dF), 9);
    ponerBits(b, codificarDistancia(m.dT), 9);
  }


  // ---- Cámara: aviso de foto, trozo o error ----
  if (hayFoto) {
    if (fotoPendiente == INFO) {
      ponerBits(b, 0, 2);
      ponerBits(b, tamFoto, 16);
      ponerBits(b, numTrozos, 12);
    } else if (fotoPendiente == TROZO) {
      ponerBits(b, 1, 2);
      ponerBits(b, trozoN, 12);
      ponerBits(b, trozoLen, 7);
      for (byte i = 0; i < trozoLen; i++) ponerBits(b, trozoDatos[i], 8);
    } else {
      ponerBits(b, 2, 2);
      ponerBits(b, errorCam, 4);
    }
  }

  if (b.error) return;                             // No cabe (no debería pasar nunca)


  // ---- Cifrado y envío ----
  int total = cripto_cifrar(trama, (b.pos + 7) / 8);
  if (total == 0) return;                          // Contador agotado (no pasará)
  tramasEnviadas++;
  bool corromper = corromperCada > 0 && tramasEnviadas % corromperCada == 0;
  enviarTrama(enlace, SYNC_SATELITE, trama, total, corromper);
  tFinEnvio = millis();
  esperandoTierra = true;                          // Ahora habla tierra
  seqPorConfirmar = seqTrama;
  seqTrama = (seqTrama + 1) & 0x0F;
  encenderLedTx();


  // ---- Las medidas enviadas ya no están pendientes ----
  hayTH = hayMedia = hayPos = false;
  latidoPendiente = false;
  inicioCola = (inicioCola + numDist) % MAX_COLA_DIST;
  numCola -= numDist;

  // ---- Lo importante espera a que tierra conteste (ver tareaRecepcion) ----
  // Los trozos de foto no: si se pierde uno, la interfaz lo vuelve a pedir
  ackSinConfirmar = hayAck;
  fotoSinConfirmar = (fotoPendiente == INFO || fotoPendiente == ERROR_FOTO);
  if (fotoPendiente == TROZO) fotoPendiente = NADA;
}









// ==================================================================
//  SETUP Y LOOP
// ==================================================================


/* Arranque: configura pines, puertos serie y módulos. Se ejecuta una vez.
 * Parámetros: ninguno. Resultado: ninguno. */
void setup() {
  pinMode(PIN_LED_TX, OUTPUT);
  pinMode(PIN_TRIG, OUTPUT);
  pinMode(PIN_ECHO, INPUT);
  pinMode(PIN_TRIG2, OUTPUT);
  pinMode(PIN_ECHO2, INPUT);

  enlace.begin(BAUDIOS);
  camara.begin(BAUDIOS_CAMARA);
  cripto_iniciar(CRIPTO_DIR_SAT_A_TIERRA);         // Cifrado: clave y contador
  dht.begin();
  servoIniciar(angulo);

  radioOrbita    = R_TIERRA + ALTITUD;
  periodoOrbital = 2 * PI * sqrt(pow(radioOrbita, 3) / (G_GRAV * M_TIERRA));
}



/* Bucle principal: llama a cada tarea, que solo trabaja cuando le toca
 * (sin delay, así ninguna bloquea a las demás).
 * Parámetros: ninguno. Resultado: ninguno. */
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
