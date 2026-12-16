/*
 * ==================================================================
 *  CIFRADO AES-128 modo CTR para el enlace LoRa - v4.1
 * ==================================================================
 *
 *  Este fichero es IDÉNTICO en satelite_v4.1 y en tierra_v4.1 (copia el
 *  mismo en las dos carpetas, junto con claves_v4_1.h). Así los dos
 *  Arduinos hacen exactamente la misma cuenta.
 *
 *  Librería necesaria: "Crypto" de Rhys Weatherley (Gestor de librerías).
 *
 *  QUÉ SE CIFRA
 *    Todo lo que viaja por radio, en los dos sentidos. Una "trama" cifrada
 *    es una línea de texto:
 *
 *        BASE64( contador[4 bytes, big-endian] + texto cifrado ) + '\n'
 *
 *    - El "texto" es lo que antes viajaba tal cual: una o varias líneas
 *      del protocolo ya con su "*HH" (así el checksum de la v4.0 sigue
 *      funcionando igual, dentro del cifrado).
 *    - Se usa base64 (solo letras, números, '+', '/' y '=') porque los
 *      bytes cifrados pueden valer 10 ('\n'), y partirían la línea.
 *    - Satélite -> tierra: cada lote de la ventana de 600 ms es UNA trama.
 *    - Tierra -> satélite: cada comando es UNA trama.
 *
 *  BLOQUE CONTADOR (los 16 bytes que se cifran para sacar la "máscara")
 *      bytes  0- 8  IV fijo (de claves_v4_1.h)
 *      byte   9     dirección: 1 = satélite->tierra, 2 = tierra->satélite
 *      bytes 10-13  contador de trama (32 bits, big-endian)
 *      bytes 14-15  contador de bloque (16 bits, big-endian; lo sube la
 *                   librería: el bloque 0 usa 0, el siguiente 1, ...)
 *
 *  Reglas que NO se pueden romper (si no, el cifrado no vale nada):
 *    1) Nunca se usa dos veces el mismo contador con la misma clave y
 *       dirección. Por eso el contador se guarda en la EEPROM: al
 *       arrancar se reserva un tramo de CRIPTO_PASO_RESERVA números y se
 *       apunta en la EEPROM el final del tramo (así un reinicio salta
 *       hacia delante, nunca repite). La EEPROM se escribe solo cuando se
 *       agota un tramo, no en cada trama.
 *    2) El receptor ignora tramas con un contador menor o igual que el
 *       último que aceptó (evita que alguien repita una trama grabada).
 *       El contador solo se da por bueno cuando al menos una línea de la
 *       trama pasa su checksum (así un bit estropeado en el contador no
 *       puede dejar el enlace bloqueado).
 *
 *  LÍMITES (hay que conocerlos)
 *    - CTR da CONFIDENCIALIDAD, no autenticidad: no impide que alguien
 *      modifique bits a ciegas; el checksum de 8 bits detecta errores de
 *      radio, no ataques. Para autenticar de verdad haría falta añadir un
 *      MAC (por ejemplo AES-GCM o ChaChaPoly de la misma librería).
 *    - Si borras la EEPROM de un Arduino (o lo programas por ICSP con
 *      borrado), su contador vuelve a empezar: cambia también la clave.
 *
 *  FUNCIONES PARA USAR DESDE EL PROGRAMA
 *      cripto_iniciar(dir)      -> en setup()
 *      cripto_enviar(...)       -> cifra y transmite una trama
 *      cripto_descifrar(...)    -> convierte una trama recibida en texto
 *      cripto_aceptar(ctr)      -> da por buena la trama (tras el checksum)
 *      cripto_autotest(Serial)  -> opcional, para comparar con Python
 * ==================================================================
 */

#ifndef CRIPTO_V4_1_H
#define CRIPTO_V4_1_H

#include <Arduino.h>
#include <EEPROM.h>
#include <Crypto.h>
#include <AES.h>
#include <CTR.h>

#include "claves_v4_1.h"






// ==================================================================
//  CONSTANTES
// ==================================================================

const uint8_t  CRIPTO_DIR_SAT_A_TIERRA = 1;
const uint8_t  CRIPTO_DIR_TIERRA_A_SAT = 2;

const int      CRIPTO_CABECERA   = 4;        // Bytes del contador al principio de la trama
const int      CRIPTO_ERR_FORMATO = -1;      // No es base64 o es demasiado corta
const int      CRIPTO_REPETIDA    = -2;      // Contador viejo (repetición o reenvío)

const int      CRIPTO_EEPROM_DIR = 0;        // Dónde se guarda el contador (4 bytes)
const uint32_t CRIPTO_PASO_RESERVA = 4096;   // Tamaño de cada tramo reservado






// ==================================================================
//  ESTADO
// ==================================================================

static CTR<AES128> cripto_cifrador;          // AES-128 en modo CTR
static uint8_t  cripto_dirTx = CRIPTO_DIR_SAT_A_TIERRA;
static uint8_t  cripto_dirRx = CRIPTO_DIR_TIERRA_A_SAT;
static uint32_t cripto_contadorTx = 1;       // Próximo contador a usar al enviar
static uint32_t cripto_limiteTx = 0;         // Final del tramo reservado en la EEPROM
static uint32_t cripto_ultimoRx = 0;         // Último contador aceptado al recibir






// ==================================================================
//  BASE64 (sin tabla: ahorra RAM)
// ==================================================================


/* Carácter base64 de un valor de 6 bits.
 * Parámetros: v (0-63). Resultado: char. */
static char cripto_b64Caracter(uint8_t v) {
  if (v < 26) return 'A' + v;
  if (v < 52) return 'a' + (v - 26);
  if (v < 62) return '0' + (v - 52);
  return (v == 62) ? '+' : '/';
}



/* Valor (0-63) de un carácter base64.
 * Parámetros: c. Resultado: valor, o -1 si no es un carácter base64. */
static int8_t cripto_b64Valor(char c) {
  if (c >= 'A' && c <= 'Z') return c - 'A';
  if (c >= 'a' && c <= 'z') return c - 'a' + 26;
  if (c >= '0' && c <= '9') return c - '0' + 52;
  if (c == '+') return 62;
  if (c == '/') return 63;
  return -1;
}



/* Escribe unos bytes en base64 (de 4 en 4 caracteres, sin guardarlos).
 * Parámetros: salida (por dónde se envía), datos, n (nº de bytes).
 * Resultado: ninguno. */
static void cripto_b64Enviar(Print &salida, const uint8_t *datos, int n) {
  char grupo[4];
  for (int i = 0; i < n; i += 3) {
    uint32_t v = (uint32_t)datos[i] << 16;
    if (i + 1 < n) v |= (uint32_t)datos[i + 1] << 8;
    if (i + 2 < n) v |= datos[i + 2];
    grupo[0] = cripto_b64Caracter((v >> 18) & 0x3F);
    grupo[1] = cripto_b64Caracter((v >> 12) & 0x3F);
    grupo[2] = (i + 1 < n) ? cripto_b64Caracter((v >> 6) & 0x3F) : '=';
    grupo[3] = (i + 2 < n) ? cripto_b64Caracter(v & 0x3F) : '=';
    salida.write((const uint8_t *)grupo, 4);
  }
}



/* Decodifica base64 EN EL MISMO BUFFER (el resultado ocupa menos).
 * Parámetros: s (texto terminado en '\0'; se sobrescribe con los bytes).
 * Resultado: nº de bytes, o -1 si no es base64 válido. */
static int cripto_b64Decodificar(char *s) {
  size_t len = strlen(s);
  if (len == 0 || len % 4 != 0) return -1;
  int relleno = 0;                                   // Nº de '=' del final
  if (s[len - 1] == '=') relleno = (s[len - 2] == '=') ? 2 : 1;

  uint8_t *salida = (uint8_t *)s;
  int n = 0;
  for (size_t i = 0; i < len; i += 4) {
    bool ultimo = (i + 4 == len);
    int8_t a = cripto_b64Valor(s[i]);
    int8_t b = cripto_b64Valor(s[i + 1]);
    int8_t c = (ultimo && relleno == 2) ? 0 : cripto_b64Valor(s[i + 2]);
    int8_t d = (ultimo && relleno >= 1) ? 0 : cripto_b64Valor(s[i + 3]);
    if (a < 0 || b < 0 || c < 0 || d < 0) return -1;
    uint32_t v = ((uint32_t)a << 18) | ((uint32_t)b << 12) | ((uint32_t)c << 6) | d;
    salida[n++] = v >> 16;
    if (!(ultimo && relleno == 2)) salida[n++] = v >> 8;
    if (!(ultimo && relleno >= 1)) salida[n++] = v;
  }
  return n;
}






// ==================================================================
//  CONTADOR Y AES-CTR
// ==================================================================


/* Prepara el cifrador para una trama: monta el bloque contador
 * (IV fijo + dirección + contador de trama + contador de bloque a 0).
 * Parámetros: dir (1 o 2), contador (32 bits). Resultado: ninguno. */
static void cripto_prepararBloque(uint8_t dir, uint32_t contador) {
  uint8_t bloque[16];
  memcpy_P(bloque, CRIPTO_IV, 16);
  bloque[9]  = dir;
  bloque[10] = contador >> 24;
  bloque[11] = contador >> 16;
  bloque[12] = contador >> 8;
  bloque[13] = contador;
  bloque[14] = 0;
  bloque[15] = 0;
  cripto_cifrador.setCounterSize(2);                 // Solo suben los 2 últimos bytes
  cripto_cifrador.setIV(bloque, 16);
}



/* Pone el contador en la cabecera de la trama y cifra el texto en el sitio.
 * Parámetros: dir, contador, pkt (los CRIPTO_CABECERA primeros bytes están
 *   libres y el texto empieza en pkt + CRIPTO_CABECERA), n (bytes de texto).
 * Resultado: ninguno. Al terminar pkt = contador + texto cifrado. */
static void cripto_cifrarTrama(uint8_t dir, uint32_t contador, uint8_t *pkt, int n) {
  pkt[0] = contador >> 24;
  pkt[1] = contador >> 16;
  pkt[2] = contador >> 8;
  pkt[3] = contador;
  cripto_prepararBloque(dir, contador);
  cripto_cifrador.encrypt(pkt + CRIPTO_CABECERA, pkt + CRIPTO_CABECERA, n);
}



/* Arranca el cifrado: carga la clave y reserva un tramo de contadores
 * en la EEPROM. Llamar una vez en setup().
 * Parámetros: dirTx (CRIPTO_DIR_SAT_A_TIERRA en el satélite,
 *   CRIPTO_DIR_TIERRA_A_SAT en tierra). Resultado: ninguno. */
static void cripto_iniciar(uint8_t dirTx) {
  cripto_dirTx = dirTx;
  cripto_dirRx = (dirTx == CRIPTO_DIR_SAT_A_TIERRA) ? CRIPTO_DIR_TIERRA_A_SAT
                                                    : CRIPTO_DIR_SAT_A_TIERRA;
  uint8_t clave[16];
  memcpy_P(clave, CRIPTO_CLAVE, 16);
  cripto_cifrador.setKey(clave, 16);
  memset(clave, 0, sizeof(clave));

  uint32_t marca;
  EEPROM.get(CRIPTO_EEPROM_DIR, marca);
  if (marca == 0xFFFFFFFFUL) marca = 0;              // EEPROM sin estrenar
  cripto_contadorTx = (marca == 0) ? 1 : marca;      // El 0 no se usa
  cripto_limiteTx = marca + CRIPTO_PASO_RESERVA;
  EEPROM.put(CRIPTO_EEPROM_DIR, cripto_limiteTx);
}






// ==================================================================
//  ENVIAR Y RECIBIR
// ==================================================================


/* Cifra un texto y lo transmite como una trama (base64 + '\n').
 * Parámetros: salida (el puerto de la radio), pkt (buffer cuyos primeros
 *   CRIPTO_CABECERA bytes quedan libres y con el texto a continuación),
 *   n (bytes de texto).
 * Resultado: true si se ha enviado. */
static bool cripto_enviar(Print &salida, uint8_t *pkt, int n) {
  if (n <= 0 || cripto_contadorTx >= 0xFFFFFFFFUL) return false;   // Contador agotado

  if (cripto_contadorTx >= cripto_limiteTx) {                      // Tramo agotado: otro
    cripto_limiteTx += CRIPTO_PASO_RESERVA;
    EEPROM.put(CRIPTO_EEPROM_DIR, cripto_limiteTx);
  }
  uint32_t contador = cripto_contadorTx++;

  cripto_cifrarTrama(cripto_dirTx, contador, pkt, n);
  cripto_b64Enviar(salida, pkt, CRIPTO_CABECERA + n);
  salida.write('\n');
  return true;
}



/* Descifra una trama recibida EN EL MISMO BUFFER: al terminar, buf contiene
 * el texto (terminado en '\0').
 * Parámetros: buf (la línea recibida, sin '\n'), contador (salida: el de
 *   la trama).
 * Resultado: nº de bytes de texto; CRIPTO_ERR_FORMATO si no es una trama
 *   válida; CRIPTO_REPETIDA si su contador no es nuevo.
 * Después hay que comprobar el checksum del texto y, si es correcto,
 * llamar a cripto_aceptar(contador). */
static int cripto_descifrar(char *buf, uint32_t &contador) {
  int m = cripto_b64Decodificar(buf);
  if (m < CRIPTO_CABECERA + 1) return CRIPTO_ERR_FORMATO;

  uint8_t *b = (uint8_t *)buf;
  contador = ((uint32_t)b[0] << 24) | ((uint32_t)b[1] << 16) | ((uint32_t)b[2] << 8) | b[3];
  if (contador <= cripto_ultimoRx) return CRIPTO_REPETIDA;

  int n = m - CRIPTO_CABECERA;
  cripto_prepararBloque(cripto_dirRx, contador);
  cripto_cifrador.decrypt(b + CRIPTO_CABECERA, b + CRIPTO_CABECERA, n);
  memmove(b, b + CRIPTO_CABECERA, n);
  buf[n] = '\0';
  return n;
}



/* Da por buena una trama (su texto ha pasado el checksum): a partir de
 * ahora se rechazan contadores menores o iguales.
 * Parámetros: contador. Resultado: ninguno. */
static void cripto_aceptar(uint32_t contador) {
  if (contador > cripto_ultimoRx) cripto_ultimoRx = contador;
}






// ==================================================================
//  PRUEBA OPCIONAL (para comprobar que Arduino y Python coinciden)
// ==================================================================


/* Escribe por 'salida' las tramas que cifrarían unos textos fijos con unos
 * contadores fijos, SIN gastar contadores reales. Comparar con:
 *     python cripto_referencia_v4_1.py prueba
 * Se llama una vez desde setup() y se quita cuando ya coincide.
 * Parámetros: salida (p. ej. Serial). Resultado: ninguno. */
static void cripto_autotest(Print &salida) {
  static const char TEXTO1[] PROGMEM = "1:23.4:45.0*33\n";
  static const char TEXTO2[] PROGMEM = "7:90*5A";

  uint8_t pkt[CRIPTO_CABECERA + 16];
  for (byte caso = 0; caso < 2; caso++) {
    uint8_t dir = (caso == 0) ? CRIPTO_DIR_SAT_A_TIERRA : CRIPTO_DIR_TIERRA_A_SAT;
    uint32_t contador = (caso == 0) ? 1UL : 70000UL;
    const char *texto = (caso == 0) ? TEXTO1 : TEXTO2;
    int n = (caso == 0) ? (sizeof(TEXTO1) - 1) : (sizeof(TEXTO2) - 1);
    memcpy_P(pkt + CRIPTO_CABECERA, texto, n);
    cripto_cifrarTrama(dir, contador, pkt, n);
    salida.print(F("AUTOTEST dir="));
    salida.print(dir);
    salida.print(F(" ctr="));
    salida.print(contador);
    salida.print(F(" -> "));
    cripto_b64Enviar(salida, pkt, CRIPTO_CABECERA + n);
    salida.println();
  }
}

#endif
