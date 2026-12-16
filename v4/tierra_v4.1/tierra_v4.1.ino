/*
 * ==================================================================
 *  ARDUINO DE TIERRA - Versión 4.1 (enlace LoRa + fotos de la cámara + cifrado AES-128 CTR)
 * ==================================================================
 *
 *  QUÉ HACE
 *    Hace de puente entre el satélite (radio LoRa por SoftwareSerial)
 *    y el PC (Serial/USB):
 *    - Satélite -> PC: valida cada trama y la reenvía al PC. Enciende
 *      los LEDs de recepción y de alarma.
 *    - PC -> Satélite: guarda los comandos de la interfaz en una cola y
 *      los envía uno a uno con el protocolo de SILENCIO (ver abajo).
 *    - Lee el joystick y manda 2:<dir> al satélite por la misma cola.
 *    - Si no llega nada del satélite en TIMEOUT_COM_MS envía 9:1 al PC
 *      (fallo de comunicación) y 9:0 cuando vuelve a recibir.
 *    - NUEVO v4.0: deja pasar los mensajes de la cámara (11:, 12:, 13:).
 *      Los trozos de foto son líneas largas (~70 caracteres) con los
 *      datos en base64; se comprueban con el mismo checksum.
 *    - NUEVO v4.0: el USB hacia el PC va a 115200 baudios (antes 9600)
 *      para que reenviar las líneas al PC nunca sea más lento que
 *      recibirlas por radio. La radio sigue a 9600.
 *
 *  CIFRADO AES-128 CTR (NUEVO v4.1)
 *    Todo lo que viaja por RADIO va cifrado (ver cripto_v4_1.h y
 *    claves_v4_1.h, que deben estar en la carpeta de este programa y ser
 *    iguales a los de satelite_v4.1). Este Arduino es quien descifra lo que
 *    llega del satélite y quien cifra los comandos, así que el PC (la
 *    interfaz en Python) NO cambia: sigue recibiendo líneas de texto
 *    normales por el USB y sigue mandando los comandos igual.
 *    - Satélite -> tierra: cada trama de radio es un lote cifrado. Se
 *      descifra, se separa en líneas y cada línea pasa por el mismo
 *      checksum y la misma validación de formato de la v4.0.
 *    - Tierra -> satélite: cada comando (y cada "0:") va en su propia
 *      trama cifrada, con un contador nuevo en cada repetición.
 *
 *  ENLACE RADIO (punto 6.3)
 *      LoRa TXD (pin 5) ------------------------> Arduino pin 10 (RX)
 *      LoRa RXD (pin 4) <-- divisor de tensión <-- Arduino pin 11 (TX)
 *    El divisor (3 x 10 kOhm en serie de pin 11 a GND) se toma DESPUÉS
 *    de la primera resistencia contando desde el pin 11 (~3,3 V).
 *    Los dos módulos LoRa con la misma configuración (DRF Tool).
 *
 *  ENVÍO DE COMANDOS: "SILENCIO"
 *    La radio es half-duplex y el satélite transmite cada 600 ms, así que
 *    un comando enviado "a lo loco" se pierde. Por eso:
 *      1) PIDIENDO_SILENCIO: se repite "0:" (muy corto) cada
 *         PERIODO_SILENCIO_MS hasta que el satélite contesta "0:".
 *      2) ENVIANDO: con el satélite callado se envía el comando cada
 *         PERIODO_REENVIO_MS hasta que llega "8:<cod>:<valor>".
 *         Si no llega en TIMEOUT_ACK_MS, se vuelve al paso 1.
 *      3) Con la confirmación se pasa al siguiente comando de la cola.
 *    Si un comando no se confirma en TIMEOUT_CMD_MS se descarta.
 *
 *  CHECKSUM (punto 6.1)
 *    Toda línea de radio lleva al final "*HH" (suma de sus bytes truncada
 *    a un byte, en hexadecimal). Al recibir del satélite se recalcula: si
 *    no coincide, la línea se descarta y se avisa al PC con "10:". Las
 *    líneas válidas se reenvían al PC ya sin el "*HH" (el USB es fiable).
 *    Los comandos hacia el satélite también se envían con checksum.
 *
 *  PROTOCOLO (ver también satelite_v4.0.ino y protocolos_v4_0.py)
 *  Satélite -> Tierra (se reenvía al PC):
 *    0:  1:<t>:<h>  2:<dF>:<dT>:<ang>:<modo>  3:  4:  5:  6:<media>
 *    7:<x>:<y>:<z>  8:<cod>:<valor>
 *    11:<bytes>:<trozos>  12:<n>:<base64>  13:<cod>   (cámara)
 *  Tierra (este Arduino) -> PC:
 *    9:<0|1>     Estado del enlace radio (1 = fallo, 0 = recuperado)
 *    10:         Mensaje corrupto descartado (checksum incorrecto)
 *  Tierra -> Satélite:
 *    0:  1:<ms>  2:<dir>  3:  4:<0|1>  5:<0|1>  6:<ms>  7:<ang>  8:<0|1>
 *    9:<0|1>  10:<ms>  11:<n>  12:<id>  13:<n>
 */

//  LIBRERÍAS Y PINES

#include <SoftwareSerial.h>
#include "cripto_v4_1.h"   // Cifrado AES-128 CTR (v4.1)

const int PIN_RX              = 10;  // RX software <- TXD del módulo LoRa
const int PIN_TX              = 11;  // TX software -> divisor -> RXD del módulo LoRa
const int PIN_JOY_X           = A0;
const int PIN_LED_RX          = 8;   // Parpadea al recibir datos
const int PIN_LED_ALARMA_TH   = 7;   // Fallo sensor temperatura/humedad
const int PIN_LED_ALARMA_DIST = 6;   // Fallo sensor de distancia
const int PIN_LED_ALARMA_COM  = 5;   // Fallo de comunicación


SoftwareSerial mySerial(PIN_RX, PIN_TX);

//  CONFIGURACIÓN

// Comunicación 
const long BAUDIOS    = 9600;                    // Igual que la UART del LoRa
const long BAUDIOS_PC = 115200;                  // USB hacia la interfaz (igual que en Python)
const unsigned long TIMEOUT_COM_MS      = 5000;  // Sin nada del satélite -> alarma
const unsigned long TIMEOUT_ALARMA_MS   = 5000;  // Sin "5:" en este tiempo -> se apaga alarma dist.
const unsigned long DURACION_LED_MS     = 50;



//  Envío de comandos 
const unsigned long PERIODO_SILENCIO_MS = 150;   // Cada cuánto se repite "0:"
const unsigned long PERIODO_REENVIO_MS  = 300;   // Cada cuánto se repite el comando
const unsigned long TIMEOUT_ACK_MS      = 1500;  // Sin ACK -> se vuelve a pedir silencio
const unsigned long TIMEOUT_CMD_MS      = 10000; // Sin ACK en total -> se descarta
const byte MAX_CMD = 4;                          // Comandos que caben en la cola
const byte TAM_CMD = 20;                         // Longitud máxima de un comando



// Joystick 
const int  JOY_ZONA_MUERTA = 150;                // Desviación para empezar a mover
const int  JOY_ZONA_SALIDA = 100;                // Desviación para volver a reposo
const bool JOY_INVERTIR    = false;
const unsigned long JOY_PERIODO_MS  = 100;       // Cada cuánto se lee el joystick
const unsigned long JOY_REFRESCO_MS = 2500;      // Recordatorio mientras se mantiene (< TIMEOUT_JOY_MS del satélite, 5000)


//  ESTADO (variables globales)

// Líneas recibidas 
const uint16_t TAM_TRAMA_RX = 336;   // Trama cifrada del satélite: un lote de hasta 240 bytes
                                     // + 4 de contador, en base64 = hasta 328 caracteres
char bufSat[TAM_TRAMA_RX];  uint16_t idxSat = 0;   // Trama en construcción desde el satélite
char bufPc[32];   uint16_t idxPc  = 0;             // Línea en construcción desde el PC

// Alarmas 

unsigned long ultimoMensajeSat = 0;
bool falloCom = false;

bool alarmaDist = false;
unsigned long ultimaAlarmaDist = 0;


// Cola de comandos
char colaCmd[MAX_CMD][TAM_CMD];
byte iniCmd = 0, numCmd = 0;

enum EstadoEnvio { LIBRE, PIDIENDO_SILENCIO, ENVIANDO };
EstadoEnvio estadoCmd = LIBRE;
unsigned long tInicioCmd = 0;        // Cuándo se empezó con el comando actual
unsigned long tInicioFase = 0;       // Cuándo se entró en la fase actual
unsigned long tUltimoEnvioCmd = 0;   // Último "0:" o comando enviado

//  Joystick 
unsigned long ultimoJoy = 0, ultimoRefrescoJoy = 0;
int dirJoystick = 0;                 // Dirección leída
int dirEnviada  = 0;                 // Última dirección puesta en la cola
int joyCentro   = 512;


//  LED 
bool ledRxEncendido = false;
unsigned long tLedRx = 0;

//  UTILIDADES

/* Lee caracteres de un canal serie sin bloquear y va formando una línea.*/
bool leerLinea(Stream &canal, char *buf, uint16_t &idx, uint16_t tam) {   // (v4.1: uint16_t, las tramas cifradas pasan de 255)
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


/* Enciende el LED de recepción (se apaga solo en gestionarLedRx).*/
void parpadearLedRx() {
  digitalWrite(PIN_LED_RX, HIGH);
  ledRxEncendido = true;
  tLedRx = millis();
}


/* Apaga el LED de recepción cuando ha pasado DURACION_LED_MS.*/
void gestionarLedRx() {
  if (ledRxEncendido && (millis() - tLedRx >= DURACION_LED_MS)) {
    digitalWrite(PIN_LED_RX, LOW);
    ledRxEncendido = false;
  }
}

//  CHECKSUM 


/* Calcula el checksum de un texto: suma de todos sus bytes truncada a un byte (al ser 'byte', la suma se trunca sola: módulo 256).*/
byte calcularChecksum(const char *s, int n) {
  byte suma = 0;
  for (int i = 0; i < n; i++) suma += (byte)s[i];
  return suma;
}


/* Valor de una cifra hexadecimal.*/
int valorHex(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return -1;
}


/* Comprueba el checksum de una línea recibida y, si es correcto, lo quita (deja solo el mensaje). */
bool verificarChecksum(char *linea) {
  char *ast = strrchr(linea, '*');
  if (ast == NULL || strlen(ast) != 3) return false;
  int alto = valorHex(ast[1]), bajo = valorHex(ast[2]);
  if (alto < 0 || bajo < 0) return false;
  if ((byte)(alto * 16 + bajo) != calcularChecksum(linea, ast - linea)) return false;
  *ast = '\0';
  return true;
}


/* Envía una línea al satélite añadiéndole "*HH" (checksum en hexadecimal) y
 * CIFRÁNDOLA (v4.1): sale por radio como una trama AES-128 CTR en base64.*/
void enviarConChecksum(const char *linea) {
  char pkt[CRIPTO_CABECERA + TAM_CMD + 4];        // Hueco para el contador de la trama
  char *buf = pkt + CRIPTO_CABECERA;
  strncpy(buf, linea, TAM_CMD - 1);
  buf[TAM_CMD - 1] = '\0';
  int len = strlen(buf);
  snprintf(buf + len, TAM_CMD + 4 - len, "*%02X", calcularChecksum(buf, len));
  cripto_enviar(mySerial, (uint8_t *)pkt, strlen(buf));
}



//  VALIDACIÓN DE TRAMAS DEL SATÉLITE


/* Comprueba que un texto es base64 (letras, números, '+', '/' y '=' al
 * final) y que su longitud es múltiplo de 4, como debe ser.
 * Parámetros: s (texto). Resultado: true si es base64 válido y no vacío. */
bool esBase64(const char *s) {
  size_t len = strlen(s);
  if (len == 0 || len % 4 != 0) return false;
  for (size_t i = 0; i < len; i++) {
    char c = s[i];
    bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
              (c >= '0' && c <= '9') || c == '+' || c == '/' ||
              (c == '=' && i >= len - 2 && s[len - 1] == '=');
    if (!ok) return false;
  }
  return true;
}



/* Comprueba que una trama del satélite tiene el formato del protocolo.
 * Sirve para descartar líneas corrompidas en el enlace (la radio o SoftwareSerial pueden perder o alterar bytes).
 * El código se lee con atoi (ya no basta con el primer carácter: hay
 * códigos de dos cifras, 11, 12 y 13). */
bool lineaValida(const char *l) {
  const char *sep = strchr(l, ':');
  if (sep == NULL || sep == l) return false;
  for (const char *p = l; p < sep; p++) {          // El código: solo cifras
    if (*p < '0' || *p > '9') return false;
  }
  int codigo = atoi(l);


  //  12:<n>:<base64>  (trozo de foto) 
  if (codigo == 12) {
    const char *sep2 = strchr(sep + 1, ':');
    if (sep2 == NULL || sep2 == sep + 1) return false;
    for (const char *p = sep + 1; p < sep2; p++) {
      if (*p < '0' || *p > '9') return false;
    }
    return esBase64(sep2 + 1);
  }


  //  El resto: números separados por ':' 
  int separadores;            // Nº de ':' que debe tener la trama
  bool sinDatos = false;      // Tramas de solo código ("0:", "3:", "4:", "5:")

  switch (codigo) {
    case 1:  separadores = 2; break;               // 1:t:h
    case 2:  separadores = 4; break;               // 2:dF:dT:ang:modo
    case 6:  separadores = 1; break;               // 6:media
    case 7:  separadores = 3; break;               // 7:x:y:z
    case 8:  separadores = 2; break;               // 8:cod:valor (ACK)
    case 11: separadores = 2; break;               // 11:bytes:trozos (foto hecha)
    case 13: separadores = 1; break;               // 13:cod (error cámara)
    case 0: case 3: case 4: case 5:
      separadores = 1; sinDatos = true; break;
    default: return false;
  }

  size_t len = strlen(l);
  if (sinDatos) return sep[1] == '\0' && sep - l == 1;

  int n = 0;
  for (const char *p = sep; *p; p++) {
    if (*p == ':') n++;
    else if (!((*p >= '0' && *p <= '9') || *p == '.' || *p == '-')) return false;
  }
  if (n != separadores) return false;
  if (l[len - 1] == ':' || strstr(l, "::") != NULL) return false;   // Campos vacíos

  if (codigo == 2) {          // El modo es un único dígito 0, 1 o 2
    if (l[len - 2] != ':' || l[len - 1] < '0' || l[len - 1] > '2') return false;
  }
  return true;
}


//  TRAMAS DEL SATÉLITE

void quitarComando();   // Definida más abajo (en COLA DE COMANDOS)


/* Procesa una trama del satélite: la reenvía al PC, reinicia el control de comunicación, actualiza los LEDs y avanza el envío de comandos cuando llegan "0:" (silencio) u "8:" (confirmación). */
bool procesarLineaSatelite(char *linea) {

  //  Checksum: si no coincide, el mensaje se ha alterado por el camino 
  if (!verificarChecksum(linea)) {
    Serial.println("10:");                // Aviso a la interfaz: mensaje corrupto
    return false;
  }

  //  Formato del protocolo 
  if (!lineaValida(linea)) return false;

  Serial.println(linea);
  ultimoMensajeSat = millis();

  if (falloCom) {
    falloCom = false;
    digitalWrite(PIN_LED_ALARMA_COM, LOW);
    Serial.println("9:0");
  }

  int codigo = atoi(linea);

  switch (codigo) {

    case 0:                               // ---- Satélite en silencio ----
      if (estadoCmd == PIDIENDO_SILENCIO) {
        estadoCmd = ENVIANDO;
        tInicioFase = millis();
        tUltimoEnvioCmd = millis() - PERIODO_REENVIO_MS;   // Enviar ya
      }
      break;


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
      if (estadoCmd != LIBRE && numCmd > 0 && atoi(linea + 2) == atoi(colaCmd[iniCmd])) {
        quitarComando();
        estadoCmd = LIBRE;
      }
      break;
  }
  return true;                            // v4.1: la línea era válida
}


/* v4.1: Procesa una trama de radio cifrada: la descifra, la separa en líneas
 * y pasa cada línea por procesarLineaSatelite (checksum + formato, como en
 * la v4.0). Si al menos una línea es válida, el contador de la trama se da
 * por bueno (así un contador estropeado no bloquea el enlace). */
void procesarTramaSatelite(char *trama) {
  uint32_t contador;
  int n = cripto_descifrar(trama, contador);
  if (n == CRIPTO_REPETIDA) return;       // Contador viejo (repetición): se ignora
  if (n < 0) {                            // No es base64 / demasiado corta: llegó estropeada
    Serial.println("10:");
    return;
  }

  bool algunaValida = false;
  char *inicio = trama;
  for (int i = 0; i <= n; i++) {          // trama[n] es '\0' (lo pone cripto_descifrar)
    if (i == n || trama[i] == '\n') {
      trama[i] = '\0';
      if (trama + i > inicio && procesarLineaSatelite(inicio)) algunaValida = true;
      inicio = trama + i + 1;
    }
  }
  if (algunaValida) cripto_aceptar(contador);
}

//  COLA DE COMANDOS

/* Añade un comando a la cola. Si ya hay uno del mismo código esperando (que no sea el que se está enviando ahora), se sustituye por el nuevo.*/
void encolarComando(const char *cmd) {
  int cod = atoi(cmd);

  for (byte i = 0; i < numCmd; i++) {
    if (i == 0 && estadoCmd != LIBRE) continue;    // Ese ya se está enviando
    byte k = (iniCmd + i) % MAX_CMD;
    if (atoi(colaCmd[k]) == cod) {
      strncpy(colaCmd[k], cmd, TAM_CMD - 1);
      colaCmd[k][TAM_CMD - 1] = 0;
      return;
    }
  }

  if (numCmd == MAX_CMD) return;                   // Cola llena: se descarta
  byte k = (iniCmd + numCmd) % MAX_CMD;
  strncpy(colaCmd[k], cmd, TAM_CMD - 1);
  colaCmd[k][TAM_CMD - 1] = 0;
  numCmd++;
}

/* Quita de la cola el comando que se estaba enviando. */
void quitarComando() {
  if (numCmd == 0) return;
  iniCmd = (iniCmd + 1) % MAX_CMD;
  numCmd--;
}

//  ENVÍO DE COMANDOS CON SILENCIO

/* Máquina de estados que envía el primer comando de la cola:
 * LIBRE -> PIDIENDO_SILENCIO ("0:" repetido) -> ENVIANDO (comando repetido) -> LIBRE al llegar la confirmación (ver procesarLineaSatelite).*/
void tareaComandos() {

  //  LIBRE: si hay algo en la cola se empieza a pedir silencio 
  if (estadoCmd == LIBRE) {
    if (numCmd == 0) return;
    estadoCmd = PIDIENDO_SILENCIO;
    tInicioCmd = tInicioFase = millis();
    tUltimoEnvioCmd = millis() - PERIODO_SILENCIO_MS;    // Enviar ya
  }


  //  Demasiado tiempo sin confirmación: se descarta 
  if (millis() - tInicioCmd > TIMEOUT_CMD_MS) {
    quitarComando();
    estadoCmd = LIBRE;
    return;
  }


  //  Paso 1: pedir silencio 
  if (estadoCmd == PIDIENDO_SILENCIO) {
    if (millis() - tUltimoEnvioCmd >= PERIODO_SILENCIO_MS) {
      enviarConChecksum("0:");
      tUltimoEnvioCmd = millis();
    }
  }


  //  Paso 3: el satélite está callado, enviar el comando 
  else if (estadoCmd == ENVIANDO) {
    if (millis() - tInicioFase > TIMEOUT_ACK_MS) {       // No contesta: volver a empezar
      estadoCmd = PIDIENDO_SILENCIO;
      tInicioFase = millis();
      return;
    }
    if (millis() - tUltimoEnvioCmd >= PERIODO_REENVIO_MS) {
      enviarConChecksum(colaCmd[iniCmd]);
      tUltimoEnvioCmd = millis();
    }
  }
}


//  JOYSTICK
/* Calcula la posición de reposo del joystick (media de 32 lecturas). */
void calibrarJoystick() {
  long suma = 0;
  for (int i = 0; i < 32; i++) {
    suma += analogRead(PIN_JOY_X);
    delay(5);
  }
  joyCentro = suma / 32;
}



/* Lee el eje X del joystick con histéresis. */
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

/* Pone 2:<dir> en la cola de comandos cuando cambia la dirección del joystick, y lo recuerda cada JOY_REFRESCO_MS mientras se mantiene. */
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
/* Activa la alarma de comunicación si el satélite lleva TIMEOUT_COM_MS sin enviar nada (el latido llega cada 2 s). */
void tareaTimeoutCom() {
  if (!falloCom && (millis() - ultimoMensajeSat > TIMEOUT_COM_MS)) {
    falloCom = true;
    digitalWrite(PIN_LED_ALARMA_COM, HIGH);
    Serial.println("9:1");
  }
}

/* Apaga la alarma de distancia si el satélite ha dejado de enviar "5:" (se repite con cada latido mientras dura el fallo). */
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

  Serial.begin(BAUDIOS_PC);
  mySerial.begin(BAUDIOS);
  cripto_iniciar(CRIPTO_DIR_TIERRA_A_SAT);   // Cifrado (v4.1)
  calibrarJoystick();
  ultimoMensajeSat = millis();
}


void loop() {

  // ---- Satélite -> PC ----
  if (leerLinea(mySerial, bufSat, idxSat, sizeof(bufSat))) {
    procesarTramaSatelite(bufSat);       // v4.1: descifra y separa las líneas
  }

  // ---- PC -> cola de comandos ----
  if (leerLinea(Serial, bufPc, idxPc, sizeof(bufPc))) {
    encolarComando(bufPc);
  }

  tareaComandos();
  tareaJoystick();
  tareaTimeoutCom();
  tareaAlarmaDist();
  gestionarLedRx();
}
