/*
 * ==================================================================
 *  ARDUINO DE TIERRA - Versión 4.7 (tramas binarias + diálogo + cifrado AES-128 CTR)
 * ==================================================================
 *
 *  QUÉ HACE
 *    Hace de puente entre el satélite (radio LoRa por SoftwareSerial)
 *    y el PC (Serial/USB):
 *    - Satélite -> PC: recibe cada trama binaria del satélite, comprueba
 *      su checksum y la TRADUCE a las líneas de texto de siempre
 *      ("1:t:h", "2:dF:dT:ang:modo", "4:", "7:x:y:z", "8:cod:valor"...),
 *      así la interfaz Python funciona igual que antes. Enciende los LEDs
 *      de recepción y de alarma.
 *    - Tierra -> satélite: CONTESTA a cada trama con una trama corta (es
 *      una conversación: el satélite habla y espera la respuesta). Si hay
 *      un comando en la cola (de la interfaz o del joystick) va en la
 *      respuesta, y se repite en cada respuesta hasta que el satélite lo
 *      confirma con "8:cod:valor". Ya no hace falta pedir silencio.
 *    - Avisa al PC del estado de los dos enlaces (como la v4.6), cuando
 *      cambia y cada PERIODO_ESTADO_PC_MS:
 *        9:<e>   satélite: 0 bien, 1 falla la ida, 2 no llega nada
 *        14:<e>  ESP32:    0 bien, 1 falla la ida, 2 no llega nada,
 *                          3 no se sabe (no llega nada del satélite)
 *    - CIFRADO (de la v4.6): todo lo que viaja por radio va cifrado con
 *      AES-128 CTR (ver cripto_v4_7.h y claves_v4_7.h, iguales a los del
 *      satélite). Al PC le llega siempre texto normal.
 *    - Una trama con checksum malo se descarta y se avisa al PC con "10:"
 *      (pero se contesta igual, para que el satélite sepa que le oímos).
 *    - El USB hacia el PC va a 115200 baudios. La radio, a 9600.
 *    Formato de las tramas: ver la cabecera de satelite_v4.7.ino.
 *
 *  LEDS DE DIAGNÓSTICO - "¿falla la ida o falla todo?"
 *    LED de comunicación (pin 5) - enlace radio tierra <-> satélite
 *      apagado    = todo bien
 *      parpadea   = FALLO DE IDA: llegan tramas del satélite, pero él dice
 *                   que no recibe nuestras respuestas (revisar el TX de
 *                   tierra: pin 11, divisor, RXD del LoRa de tierra)
 *      encendido  = no llega nada del satélite (falla la vuelta o todo)
 *    LED de la ESP32 (pin 4, verde) - cable satélite <-> ESP32
 *      apagado    = todo bien (o la ESP32 contesta pero su cámara no
 *                   arranca: eso se ve en la interfaz)
 *      parpadea   = FALLO DE IDA: llega el pulso de la ESP32 pero ella no
 *                   recibe las preguntas del satélite (pin 1 del Arduino
 *                   satélite, divisor, pin 41 de la ESP32)
 *      encendido  = no llega ni el pulso de la ESP32 (apagada, GND sin
 *                   unir, cable pin 42 -> pin 0 mal), o no se sabe nada
 *                   porque no llega nada del satélite
 *
 *  ENLACE RADIO (punto 6.3)
 *      LoRa TXD (pin 5) ------------------------> Arduino pin 10 (RX)
 *      LoRa RXD (pin 4) <-- divisor de tensión <-- Arduino pin 11 (TX)
 *    El divisor (3 x 10 kOhm en serie de pin 11 a GND) se toma DESPUÉS
 *    de la primera resistencia contando desde el pin 11 (~3,3 V).
 *    Los dos módulos LoRa con la misma configuración (DRF Tool).
 *
 *  LÍNEAS AL PC (las de la interfaz v4.6, ver protocolos_v4_7.py)
 *    1:<t>:<h>  2:<dF>:<dT>:<ang>:<modo>  3:  4:<oigo>:<esp>  5:  6:<media>
 *    7:<x>:<y>:<z>  8:<cod>:<valor>  9:<e>  10:
 *    11:<bytes>:<trozos>  12:<n>:<base64>  13:<cod>  14:<e>
 *  COMANDOS DEL PC (los mismos que antes):  <código>:<valor>
 * ==================================================================
 */

//  LIBRERÍAS Y PINES

#include <SoftwareSerial.h>
#include "cripto_v4_7.h"   // Cifrado AES-128 CTR (librería "Crypto" de Rhys Weatherley)

const int PIN_RX              = 10;  // RX software <- TXD del módulo LoRa
const int PIN_TX              = 11;  // TX software -> divisor -> RXD del módulo LoRa
const int PIN_JOY_X           = A0;
const int PIN_LED_RX          = 8;   // Parpadea al recibir datos
const int PIN_LED_ALARMA_TH   = 7;   // Fallo sensor temperatura/humedad
const int PIN_LED_ALARMA_DIST = 6;   // Fallo sensor de distancia
const int PIN_LED_ALARMA_COM  = 5;   // Fallo de comunicación (fijo) o de ida (parpadea)
const int PIN_LED_ESP         = 4;   // Verde: fallo con la ESP32 (fijo) o de ida (parpadea)


SoftwareSerial mySerial(PIN_RX, PIN_TX);

//  CONFIGURACIÓN

// Comunicación
const long BAUDIOS    = 9600;                    // Igual que la UART del LoRa
const long BAUDIOS_PC = 115200;                  // USB hacia la interfaz (igual que en Python)
const unsigned long TIMEOUT_COM_MS      = 5000;  // Sin nada del satélite -> alarma
const unsigned long TIMEOUT_ALARMA_MS   = 5000;  // Sin "5:" en este tiempo -> se apaga alarma dist.
const unsigned long DURACION_LED_MS     = 50;
const unsigned long PERIODO_PARPADEO_MS  = 250;  // Medio periodo del parpadeo de los LEDs
const unsigned long PERIODO_ESTADO_PC_MS = 1000; // Cada cuánto se recuerda el estado al PC

// Estados de un enlace (los mismos números que se mandan al PC, como la v4.6)
const byte ENLACE_OK = 0, ENLACE_FALLO_IDA = 1, ENLACE_FALLO_TOTAL = 2, ENLACE_SIN_DATOS = 3;
const unsigned long MAX_ENTRE_BYTES_MS  = 100;   // Trama a medias más tiempo -> se descarta
const byte TAM_DATOS     = 150;                  // Bytes máximos de datos de una trama
const byte SYNC_SATELITE = 0xA5;                 // Primer byte de las tramas del satélite
const byte SYNC_TIERRA   = 0x5A;                 // Primer byte de nuestras respuestas


//  Envío de comandos
const unsigned long TIMEOUT_CMD_MS      = 10000; // Sin confirmación en total -> se descarta
const byte MAX_CMD = 4;                          // Comandos que caben en la cola
const byte TAM_CMD = 20;                         // Longitud máxima de un comando


// Joystick 
const int  JOY_ZONA_MUERTA = 150;                // Desviación para empezar a mover
const int  JOY_ZONA_SALIDA = 100;                // Desviación para volver a reposo
const bool JOY_INVERTIR    = false;
const unsigned long JOY_PERIODO_MS  = 100;       // Cada cuánto se lee el joystick
const unsigned long JOY_REFRESCO_MS = 2500;      // Recordatorio mientras se mantiene (< TIMEOUT_JOY_MS del satélite, 5000)



//  ESTADO (variables globales)

// Tramas del satélite
struct Lector {                      // Lee una trama byte a byte (ver leerTrama)
  byte *buf;
  byte tam;
  byte sync;
  byte estado;                       // 0 buscando sync, 1 longitud, 2 datos, 3 checksum
  byte len, idx, suma;
  unsigned long tUltimo;
};
struct Bits {                        // "Cursor" para escribir o leer bits sueltos
  byte *buf;
  int  pos;                          // Bit por el que vamos
  int  max;                          // Bits disponibles
  bool error;                        // Se ha intentado pasar de max
};

// (Se definen aquí arriba, antes de cualquier función, porque el
//  Arduino IDE coloca los prototipos de las funciones delante de la
//  primera función: si Bits estuviera más abajo, no la conocería.)

byte bufSat[CRIPTO_CABECERA + TAM_DATOS + CRIPTO_EXTRA];   // Contador + datos
Lector lectorSat = {bufSat, sizeof(bufSat), SYNC_SATELITE, 0, 0, 0, 0, 0};
byte seqRecibida = 0;                // Nº de la última trama recibida
char linea[120];                     // Línea de texto que se manda al PC

char bufPc[32];   byte idxPc  = 0;   // Línea en construcción desde el PC

// Alarmas
unsigned long ultimoMensajeSat = 0;
bool falloCom = false;

// Pulsos (diagnóstico de ida / vuelta)
byte estadoEspSat = ENLACE_SIN_DATOS; // Lo que dice el satélite de la ESP32 (en su latido)
bool satNosOye = true;               // Lo que dice el satélite de nuestras respuestas
byte estadoSatEnviado = 255, estadoEspEnviado = 255;   // Lo último avisado al PC
unsigned long tEstadoPc = 0;

bool alarmaDist = false;
unsigned long ultimaAlarmaDist = 0;


// Cola de comandos
char colaCmd[MAX_CMD][TAM_CMD];
byte iniCmd = 0, numCmd = 0;
unsigned long tInicioCmd = 0;        // Desde cuándo se está enviando el primero de la cola


//  Joystick
unsigned long ultimoJoy = 0, ultimoRefrescoJoy = 0;
int dirJoystick = 0;                 // Dirección leída
int dirEnviada  = 0;                 // Última dirección puesta en la cola
int joyCentro   = 512;


//  LED
bool ledRxEncendido = false;
unsigned long tLedRx = 0;


//  UTILIDADES

/* Lee caracteres de un canal serie sin bloquear y va formando una línea.
 * Parámetros: canal (puerto), buf (destino), idx (posición actual, se
 *   conserva entre llamadas), tam (tamaño de buf).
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


/* Enciende el LED de recepción (se apaga solo en gestionarLedRx).
 * Parámetros: ninguno. Resultado: ninguno. */
void parpadearLedRx() {
  digitalWrite(PIN_LED_RX, HIGH);
  ledRxEncendido = true;
  tLedRx = millis();
}


/* Apaga el LED de recepción cuando ha pasado DURACION_LED_MS.
 * Parámetros: ninguno. Resultado: ninguno. */
void gestionarLedRx() {
  if (ledRxEncendido && (millis() - tLedRx >= DURACION_LED_MS)) {
    digitalWrite(PIN_LED_RX, LOW);
    ledRxEncendido = false;
  }
}


/* Convierte bytes a base64 (cada 3 bytes -> 4 caracteres "seguros"), para
 * mandar los trozos de foto al PC dentro de una línea de texto.
 * Parámetros: datos, n, salida (debe caber 4*(n+2)/3 + 1). */
void codificarBase64(const byte *datos, int n, char *salida) {
  static const char TABLA[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  int j = 0;
  for (int i = 0; i < n; i += 3) {
    unsigned long grupo = (unsigned long)datos[i] << 16;
    if (i + 1 < n) grupo |= (unsigned long)datos[i + 1] << 8;
    if (i + 2 < n) grupo |= datos[i + 2];
    salida[j++] = TABLA[(grupo >> 18) & 0x3F];
    salida[j++] = TABLA[(grupo >> 12) & 0x3F];
    salida[j++] = (i + 1 < n) ? TABLA[(grupo >> 6) & 0x3F] : '=';
    salida[j++] = (i + 2 < n) ? TABLA[grupo & 0x3F] : '=';
  }
  salida[j] = '\0';
}


//  TRAMAS BINARIAS (mismas funciones que en el satélite)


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


//  MENSAJES DEL SATÉLITE (ya en texto)

void quitarComando();   // Definida más abajo (en COLA DE COMANDOS)


/* Manda una línea al PC y actualiza los LEDs y la cola de comandos
 * según lo que sea (igual que hacía la v4 con cada línea recibida).
 * Parámetros: linea (texto sin '\n'). Resultado: ninguno. */
void procesarMensaje(char *linea) {
  Serial.println(linea);
  int codigo = atoi(linea);

  switch (codigo) {

    case 1:                               // ---- T/H: el sensor funciona ----
      parpadearLedRx();
      digitalWrite(PIN_LED_ALARMA_TH, LOW);
      break;


    case 2:                               // ---- Distancias ----
    case 6:                               // ---- Media ----
    case 7:                               // ---- Posición ----
    case 11:                              // ---- Foto hecha ----
    case 12:                              // ---- Trozo de foto ----
      parpadearLedRx();
      break;


    case 3:                               // ---- Fallo DHT11 ----
      digitalWrite(PIN_LED_ALARMA_TH, HIGH);
      break;


    case 5:                               // ---- Fallo sensor distancia ----
      alarmaDist = true;
      ultimaAlarmaDist = millis();
      digitalWrite(PIN_LED_ALARMA_DIST, HIGH);
      break;


    case 8:                               // ---- Confirmación de comando ----
      parpadearLedRx();
      if (numCmd > 0 && atoi(linea + 2) == atoi(colaCmd[iniCmd])) quitarComando();
      break;


    case 4:                               // ---- Latido doble "4:<oigo>:<esp>" ----
      satNosOye = (linea[2] == '1');
      estadoEspSat = atoi(linea + 4);
      break;
  }
}



/* Convierte un valor de 9 bits a distancia: 511 = -1 (sin eco),
 * 510 = -2 (envío parado), el resto en cm.
 * Parámetros: v (0-511). Resultado: distancia en cm, -1 o -2. */
int decodificarDistancia(int v) {
  if (v == 511) return -1;
  if (v == 510) return -2;
  return v;
}



/* Escribe en 'linea' un número con un decimal (o dos) a partir de un
 * entero en décimas (o centésimas). Ej.: 235, 10 -> "23.5".
 * Parámetros: s (texto de salida), v (entero en décimas o centésimas),
 *   divisor (10 o 100). Resultado: ninguno (el número queda escrito en s). */
void ponerDecimal(char *s, long v, int divisor) {
  char signo[2] = "";
  if (v < 0) { signo[0] = '-'; v = -v; }
  if (divisor == 10) sprintf(s, "%s%ld.%ld", signo, v / 10, v % 10);
  else               sprintf(s, "%s%ld.%02ld", signo, v / 100, v % 100);
}



/* Lee una trama del satélite (ver FORMATO en satelite_v4.7.ino) y la
 * convierte en las líneas de texto de siempre, una a una.
 * Parámetros: datos (ya descifrados), len (bytes).
 * Resultado: false si la trama no cuadra (se ha leído más de lo que hay). */
bool traducirTrama(byte *datos, int len) {
  Bits b = {datos, 0, len * 8, false};
  char t1[12], t2[12];

  // ---- Cabecera ----
  seqRecibida   = sacarBits(b, 4);
  bool hayTH    = sacarBits(b, 1);
  bool hayMedia = sacarBits(b, 1);
  bool hayPos   = sacarBits(b, 1);
  bool latido   = sacarBits(b, 1);
  bool hayAck   = sacarBits(b, 1);
  bool hayFoto  = sacarBits(b, 1);
  bool falloTH = false, falloDist = false, oye = false;
  byte cam = 2;
  if (latido) {
    falloTH   = sacarBits(b, 1);
    falloDist = sacarBits(b, 1);
    cam       = sacarBits(b, 2);
    oye       = sacarBits(b, 1);
  }
  byte numDist = sacarBits(b, 4);
  if (b.error) return false;

  // ---- T/H y media ----
  if (hayTH) {
    long t = sacarBitsConSigno(b, 11), h = sacarBits(b, 10);
    ponerDecimal(t1, t, 10);
    ponerDecimal(t2, h, 10);
    sprintf(linea, "1:%s:%s", t1, t2);
    if (!b.error) procesarMensaje(linea);
  }
  if (hayMedia) {
    ponerDecimal(t1, sacarBitsConSigno(b, 14), 100);
    sprintf(linea, "6:%s", t1);
    if (!b.error) procesarMensaje(linea);
  }

  // ---- Posición ----
  if (hayPos) {
    long x = sacarBitsConSigno(b, 24), y = sacarBitsConSigno(b, 24), z = sacarBitsConSigno(b, 24);
    sprintf(linea, "7:%ld:%ld:%ld", x, y, z);
    if (!b.error) procesarMensaje(linea);
  }

  // ---- Alarmas, latido y pulsos ----
  if (latido) {
    if (falloTH)   { strcpy(linea, "3:"); procesarMensaje(linea); }
    if (falloDist) { strcpy(linea, "5:"); procesarMensaje(linea); }
    // Latido doble (formato de la v4.6): ¿nos oye? y estado de la ESP32.
    // El "3 = la cámara no arranca" del satélite no es un fallo del enlace:
    // se manda como 0 (el enlace va bien) y se verá al pedir una foto.
    sprintf(linea, "4:%d:%d", oye ? 1 : 0, cam == 3 ? 0 : cam);
    procesarMensaje(linea);
  }

  // ---- Confirmación de comando ----
  if (hayAck) {
    int  cod = sacarBits(b, 4);
    long val = sacarBitsConSigno(b, 20);
    sprintf(linea, "8:%d:%ld", cod, val);
    if (!b.error) procesarMensaje(linea);
  }

  // ---- Distancias (1er ángulo entero, los demás como diferencia) ----
  int ang = 0;
  for (byte i = 0; i < numDist; i++) {
    int modo = sacarBits(b, 2);
    if (i == 0) ang = sacarBits(b, 8);
    else {
      int dif = sacarBitsConSigno(b, 6);
      ang = (dif == -32) ? sacarBits(b, 8) : ang + dif;
    }
    int dF = decodificarDistancia(sacarBits(b, 9));
    int dT = decodificarDistancia(sacarBits(b, 9));
    sprintf(linea, "2:%d:%d:%d:%d", dF, dT, ang, modo);
    if (!b.error) procesarMensaje(linea);
  }

  // ---- Cámara ----
  if (hayFoto) {
    byte tipo = sacarBits(b, 2);
    if (tipo == 0) {
      long tam = sacarBits(b, 16), trozos = sacarBits(b, 12);
      sprintf(linea, "11:%ld:%ld", tam, trozos);
    } else if (tipo == 1) {
      int n = sacarBits(b, 12);
      byte lt = sacarBits(b, 7);
      byte datos[96];
      if (lt > sizeof(datos)) return false;
      for (byte i = 0; i < lt; i++) datos[i] = sacarBits(b, 8);
      int k = sprintf(linea, "12:%d:", n);
      codificarBase64(datos, lt, linea + k);
    } else {
      sprintf(linea, "13:%ld", sacarBits(b, 4));
    }
    if (!b.error) procesarMensaje(linea);
  }
  return !b.error;
}


//  COLA DE COMANDOS

/* Añade un comando a la cola. Si ya hay uno del mismo código esperando (que no sea el que se está enviando ahora), se sustituye por el nuevo.
 * Parámetros: cmd (texto "<código>:<valor>"). Resultado: ninguno
 *   (si la cola está llena, el comando se descarta). */
void encolarComando(const char *cmd) {
  int cod = atoi(cmd);

  for (byte i = 0; i < numCmd; i++) {
    if (i == 0) continue;                          // Ese ya se está enviando
    byte k = (iniCmd + i) % MAX_CMD;
    if (atoi(colaCmd[k]) == cod) {
      strncpy(colaCmd[k], cmd, TAM_CMD - 1);
      colaCmd[k][TAM_CMD - 1] = 0;
      return;
    }
  }

  if (numCmd == MAX_CMD) return;                   // Cola llena: se descarta
  if (numCmd == 0) tInicioCmd = millis();          // Será el primero: empieza a contar
  byte k = (iniCmd + numCmd) % MAX_CMD;
  strncpy(colaCmd[k], cmd, TAM_CMD - 1);
  colaCmd[k][TAM_CMD - 1] = 0;
  numCmd++;
}

/* Quita de la cola el comando que se estaba enviando.
 * Parámetros: ninguno. Resultado: ninguno. */
void quitarComando() {
  if (numCmd == 0) return;
  iniCmd = (iniCmd + 1) % MAX_CMD;
  numCmd--;
  tInicioCmd = millis();                           // El siguiente empieza a contar ahora
}


//  RESPUESTA AL SATÉLITE (diálogo)

/* Contesta a una trama del satélite: seq de la trama, y el primer
 * comando de la cola si hay (se repite en cada respuesta hasta que el
 * satélite lo confirma). Un comando sin confirmar en TIMEOUT_CMD_MS
 * se descarta.
 * Parámetros: ninguno. Resultado: ninguno. */
void responderSatelite() {
  if (numCmd > 0 && millis() - tInicioCmd > TIMEOUT_CMD_MS) quitarComando();

  byte trama[CRIPTO_CABECERA + 4 + CRIPTO_EXTRA];  // Contador + respuesta
  Bits b = {trama + CRIPTO_CABECERA, 0, 4 * 8, false};
  ponerBits(b, seqRecibida, 4);
  ponerBits(b, numCmd > 0, 1);
  if (numCmd > 0) {
    char *cmd = colaCmd[iniCmd];
    char *sep = strchr(cmd, ':');
    ponerBits(b, atoi(cmd), 4);
    ponerBits(b, sep ? atol(sep + 1) : 0, 20);
  }
  int total = cripto_cifrar(trama, (b.pos + 7) / 8);
  if (total > 0) enviarTrama(mySerial, SYNC_TIERRA, trama, total, false);
}



/* Recibe las tramas del satélite, las traduce, y contesta a cada una.
 * Parámetros: ninguno. Resultado: ninguno. */
void tareaSatelite() {
  int r = leerTrama(mySerial, lectorSat);
  if (r == 0) return;

  // ---- Checksum malo: trama estropeada por el camino ----
  if (r < 0) {
    Serial.println("10:");                // Aviso a la interfaz: trama corrupta
    responderSatelite();                  // Contestar igual: así sabe que le oímos
    return;
  }

  // ---- Descifrar (una trama repetida se ignora sin contestar) ----
  uint32_t contador;
  int n = cripto_descifrar(bufSat, lectorSat.len, contador);
  if (n == CRIPTO_REPETIDA) return;

  if (n > 0 && traducirTrama(bufSat + CRIPTO_CABECERA, n)) {
    cripto_aceptar(contador);
    ultimoMensajeSat = millis();
    falloCom = false;
  } else {
    Serial.println("10:");                // No cuadra: clave distinta o trama rara
  }
  responderSatelite();
}


//  JOYSTICK
/* Calcula la posición de reposo del joystick (media de 32 lecturas).
 * Parámetros: ninguno. Resultado: ninguno (actualiza joyCentro). */
void calibrarJoystick() {
  long suma = 0;
  for (int i = 0; i < 32; i++) {
    suma += analogRead(PIN_JOY_X);
    delay(5);
  }
  joyCentro = suma / 32;
}



/* Lee el eje X del joystick con histéresis.
 * Parámetros: ninguno. Resultado: -1 (izquierda), 0 (reposo) o 1 (derecha). */
int leerDireccionJoystick() {
  long suma = 0;
  for (byte i = 0; i < 4; i++) suma += analogRead(PIN_JOY_X);
  int desv = (int)(suma / 4) - joyCentro;
  if (JOY_INVERTIR) desv = -desv;

  if (dirJoystick == 0) {
    if (desv > JOY_ZONA_MUERTA)       dirJoystick = 1;
    else if (desv < -JOY_ZONA_MUERTA) dirJoystick = -1;
  } else {
    if (abs(desv) < JOY_ZONA_SALIDA) dirJoystick = 0;
    else dirJoystick = (desv > 0) ? 1 : -1;
  }
  return dirJoystick;
}

/* Pone 2:<dir> en la cola de comandos cuando cambia la dirección del joystick, y lo recuerda cada JOY_REFRESCO_MS mientras se mantiene.
 * Parámetros: ninguno. Resultado: ninguno. */
void tareaJoystick() {
  if (millis() - ultimoJoy < JOY_PERIODO_MS) return;
  ultimoJoy = millis();

  int dir = leerDireccionJoystick();
  bool cambio   = (dir != dirEnviada);
  bool refresco = (dir != 0 && millis() - ultimoRefrescoJoy > JOY_REFRESCO_MS);

  if (cambio || refresco) {
    char cmd[8];
    snprintf(cmd, sizeof(cmd), "2:%d", dir);
    encolarComando(cmd);
    dirEnviada = dir;
    ultimoRefrescoJoy = millis();
  }
}



//  ALARMAS
/* Activa la alarma de comunicación si el satélite lleva TIMEOUT_COM_MS sin enviar nada (el latido llega cada 2 s).
 * Parámetros: ninguno. Resultado: ninguno. */
void tareaTimeoutCom() {
  if (!falloCom && (millis() - ultimoMensajeSat > TIMEOUT_COM_MS)) {
    falloCom = true;
    estadoEspSat = ENLACE_SIN_DATOS;      // Lo que se sabía de la ESP32 ya es viejo
  }
}

//  LEDS DE DIAGNÓSTICO

/* Estado del enlace con el satélite.
 * Parámetros: ninguno. Resultado: ENLACE_OK, ENLACE_FALLO_IDA o ENLACE_FALLO_TOTAL. */
byte estadoSatelite() {
  if (falloCom) return ENLACE_FALLO_TOTAL;
  return satNosOye ? ENLACE_OK : ENLACE_FALLO_IDA;
}


/* Estado del enlace satélite-ESP32 (si no llega nada del satélite, no se sabe).
 * Parámetros: ninguno. Resultado: ENLACE_OK, ENLACE_FALLO_IDA,
 *   ENLACE_FALLO_TOTAL o ENLACE_SIN_DATOS. */
byte estadoEsp() {
  return falloCom ? ENLACE_SIN_DATOS : estadoEspSat;
}


/* Pone un LED según el estado: apagado (bien o sin datos), parpadeando
 * (falla la ida) o encendido (fallo total). Sin datos de la ESP32 se
 * enciende fijo: no se puede saber si está bien.
 * Parámetros: pin (LED), estado (ENLACE_*). Resultado: ninguno. */
void ponerLedEnlace(int pin, byte estado) {
  bool parpadeo = (millis() / PERIODO_PARPADEO_MS) % 2;
  if (estado == ENLACE_FALLO_TOTAL || estado == ENLACE_SIN_DATOS) digitalWrite(pin, HIGH);
  else if (estado == ENLACE_FALLO_IDA) digitalWrite(pin, parpadeo ? HIGH : LOW);
  else                                 digitalWrite(pin, LOW);
}


/* Pone los LEDs de los pines 5 y 4 y avisa al PC con "9:<e>" y "14:<e>"
 * cuando cambia el estado (y cada PERIODO_ESTADO_PC_MS por si el PC se
 * abrió tarde).
 * Parámetros: ninguno. Resultado: ninguno. */
void tareaEnlaces() {
  byte sat = estadoSatelite();
  byte esp = estadoEsp();
  ponerLedEnlace(PIN_LED_ALARMA_COM, sat);
  ponerLedEnlace(PIN_LED_ESP, esp);

  bool recordar = (millis() - tEstadoPc >= PERIODO_ESTADO_PC_MS);
  if (sat != estadoSatEnviado || esp != estadoEspEnviado || recordar) {
    Serial.print("9:");
    Serial.println(sat);
    Serial.print("14:");
    Serial.println(esp);
    estadoSatEnviado = sat;
    estadoEspEnviado = esp;
    tEstadoPc = millis();
  }
}


/* Apaga la alarma de distancia si el satélite ha dejado de enviar "5:" (se repite con cada latido mientras dura el fallo).
 * Parámetros: ninguno. Resultado: ninguno. */
void tareaAlarmaDist() {
  if (alarmaDist && (millis() - ultimaAlarmaDist > TIMEOUT_ALARMA_MS)) {
    alarmaDist = false;
    digitalWrite(PIN_LED_ALARMA_DIST, LOW);
  }
}


//  SETUP Y LOOP
void setup() {
  pinMode(PIN_LED_RX, OUTPUT);
  pinMode(PIN_LED_ALARMA_TH, OUTPUT);
  pinMode(PIN_LED_ALARMA_DIST, OUTPUT);
  pinMode(PIN_LED_ALARMA_COM, OUTPUT);
  pinMode(PIN_LED_ESP, OUTPUT);

  Serial.begin(BAUDIOS_PC);
  mySerial.begin(BAUDIOS);
  cripto_iniciar(CRIPTO_DIR_TIERRA_A_SAT);   // Cifrado: clave y contador
  calibrarJoystick();
  ultimoMensajeSat = millis();
}


/* Bucle principal: llama a cada tarea, que solo trabaja cuando le toca
 * (sin delay, así ninguna bloquea a las demás).
 * Parámetros: ninguno. Resultado: ninguno. */
void loop() {

  // ---- Satélite -> PC (y respuesta al satélite) ----
  tareaSatelite();

  // ---- PC -> cola de comandos ----
  if (leerLinea(Serial, bufPc, idxPc, sizeof(bufPc))) {
    encolarComando(bufPc);
  }

  tareaJoystick();
  tareaTimeoutCom();
  tareaEnlaces();
  tareaAlarmaDist();
  gestionarLedRx();
}
