/*
 * ==================================================================
 *  CIFRADO AES-128 modo CTR para el enlace LoRa - v4.7
 * ==================================================================
 *
 *  Este fichero es IDÉNTICO en satelite_v4.7 y en tierra_v4.7 (copia el
 *  mismo en las dos carpetas, junto con claves_v4_7.h). Así los dos
 *  Arduinos hacen exactamente la misma cuenta.
 *
 *  Librería necesaria: "Crypto" de Rhys Weatherley (Gestor de librerías).
 *
 *  QUÉ SE CIFRA (cambia respecto a la v4.6)
 *    Todo lo que viaja por radio, en los dos sentidos. Desde la v4.7 lo
 *    que viaja son TRAMAS BINARIAS (ver satelite_v4.7.ino), así que ya no
 *    hace falta base64. Los datos de cada trama se cifran y delante se
 *    pone el contador:
 *
 *        [SYNC] [LONGITUD] [contador 4] [CIFRADO(datos + comprobación)] [CHECKSUM]
 *
 *    - LONGITUD cuenta todo lo que hay entre ella y el CHECKSUM.
 *    - El CHECKSUM (punto 6.1) se calcula sobre lo que viaja (longitud,
 *      contador y datos cifrados): detecta errores de radio ANTES de
 *      descifrar, y un contador estropeado nunca se da por bueno.
 *    - La COMPROBACIÓN es otro byte (la suma de los datos sin cifrar,
 *      como en la v4.6, donde el "*HH" iba dentro del cifrado) que viaja
 *      cifrado con ellos. Solo cuadra si se ha descifrado con la clave
 *      buena: si los Arduinos tienen claves distintas, las tramas se
 *      descartan en vez de convertirse en datos basura.
 *    - Satélite -> tierra: cada trama del turno. Tierra -> satélite: cada
 *      respuesta.
 *
 *  BLOQUE CONTADOR (los 16 bytes que se cifran para sacar la "máscara")
 *      bytes  0- 8  IV fijo (de claves_v4_7.h)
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
 *
 *  LÍMITES (hay que conocerlos)
 *    - CTR da CONFIDENCIALIDAD, no autenticidad: no impide que alguien
 *      modifique bits a ciegas; el checksum de 8 bits detecta errores de
 *      radio, no ataques. Para autenticar de verdad haría falta añadir un
 *      MAC (por ejemplo AES-GCM o ChaChaPoly de la misma librería).
 *    - Si borras la EEPROM de un Arduino (o lo programas por ICSP con
 *      borrado), su contador vuelve a empezar: cambia también la clave.
 *    - Si un Arduino se reinicia, su contador salta hacia delante y el
 *      otro lo acepta. Si el que se reinicia es el RECEPTOR, olvida el
 *      último contador aceptado (empieza en 0): una trama vieja grabada
 *      se aceptaría una vez. Es el precio de no escribir la EEPROM en
 *      cada trama.
 *
 *  FUNCIONES PARA USAR DESDE EL PROGRAMA
 *      cripto_iniciar(dir)              -> en setup()
 *      cripto_cifrar(pkt, n)            -> pone el contador y la comprobación, y cifra
 *      cripto_descifrar(pkt, m, ctr)    -> descifra una trama recibida
 *      cripto_aceptar(ctr)              -> da por buena la trama
 *      cripto_autotest(Serial)          -> opcional, para comparar con Python
 * ==================================================================
 */

#ifndef CRIPTO_V4_7_H
#define CRIPTO_V4_7_H

#include <Arduino.h>
#include <EEPROM.h>
#include <Crypto.h>
#include <AES.h>
#include <CTR.h>

#include "claves_v4_7.h"






// ==================================================================
//  CONSTANTES
// ==================================================================

const uint8_t  CRIPTO_DIR_SAT_A_TIERRA = 1;
const uint8_t  CRIPTO_DIR_TIERRA_A_SAT = 2;

const int      CRIPTO_CABECERA    = 4;       // Bytes del contador al principio de la trama
const int      CRIPTO_EXTRA       = 1;       // Byte de comprobación al final de los datos
const int      CRIPTO_ERR_FORMATO = -1;      // Trama demasiado corta
const int      CRIPTO_REPETIDA    = -2;      // Contador viejo (repetición o reenvío)
const int      CRIPTO_ERR_CLAVE   = -3;      // No cuadra la comprobación: otra clave (o basura)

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



/* Pone el contador en la cabecera de la trama y cifra los datos en el sitio.
 * Parámetros: dir, contador, pkt (los CRIPTO_CABECERA primeros bytes están
 *   libres y los datos empiezan en pkt + CRIPTO_CABECERA), n (bytes de datos).
 * Resultado: ninguno. Al terminar pkt = contador + datos cifrados. */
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
//  CIFRAR Y DESCIFRAR
// ==================================================================


/* Byte de comprobación: suma de n y de los datos, truncada a un byte.
 * Parámetros: datos, n. Resultado: 0-255. */
static uint8_t cripto_comprobacion(const uint8_t *datos, int n) {
  uint8_t suma = n;
  for (int i = 0; i < n; i++) suma += datos[i];
  return suma;
}



/* Cifra los datos de una trama antes de enviarla, con un contador nuevo.
 * Parámetros: pkt (buffer cuyos primeros CRIPTO_CABECERA bytes quedan
 *   libres, con los n bytes de datos a continuación y sitio para
 *   CRIPTO_EXTRA bytes más), n (bytes de datos).
 * Resultado: bytes que hay que enviar desde pkt (contador + datos +
 *   comprobación, todo cifrado menos el contador), o 0 si no se puede. */
static int cripto_cifrar(uint8_t *pkt, int n) {
  if (n <= 0 || cripto_contadorTx >= 0xFFFFFFFFUL) return 0;       // Contador agotado

  if (cripto_contadorTx >= cripto_limiteTx) {                      // Tramo agotado: otro
    cripto_limiteTx += CRIPTO_PASO_RESERVA;
    EEPROM.put(CRIPTO_EEPROM_DIR, cripto_limiteTx);
  }
  pkt[CRIPTO_CABECERA + n] = cripto_comprobacion(pkt + CRIPTO_CABECERA, n);
  cripto_cifrarTrama(cripto_dirTx, cripto_contadorTx++, pkt, n + CRIPTO_EXTRA);
  return CRIPTO_CABECERA + n + CRIPTO_EXTRA;
}



/* Descifra en el sitio una trama recibida (ya con el checksum comprobado).
 * Parámetros: pkt (contador + datos cifrados), m (bytes en total),
 *   contador (salida: el de la trama).
 * Resultado: nº de bytes de datos, que quedan descifrados en
 *   pkt + CRIPTO_CABECERA; CRIPTO_ERR_FORMATO si es demasiado corta;
 *   CRIPTO_REPETIDA si su contador no es nuevo; CRIPTO_ERR_CLAVE si no
 *   cuadra la comprobación (clave distinta).
 * Si los datos se entienden, llamar después a cripto_aceptar(contador). */
static int cripto_descifrar(uint8_t *pkt, int m, uint32_t &contador) {
  if (m < CRIPTO_CABECERA + CRIPTO_EXTRA + 1) return CRIPTO_ERR_FORMATO;
  contador = ((uint32_t)pkt[0] << 24) | ((uint32_t)pkt[1] << 16) |
             ((uint32_t)pkt[2] << 8)  |  pkt[3];
  if (contador <= cripto_ultimoRx) return CRIPTO_REPETIDA;

  int n = m - CRIPTO_CABECERA - CRIPTO_EXTRA;
  cripto_prepararBloque(cripto_dirRx, contador);
  cripto_cifrador.decrypt(pkt + CRIPTO_CABECERA, pkt + CRIPTO_CABECERA, n + CRIPTO_EXTRA);
  if (pkt[CRIPTO_CABECERA + n] != cripto_comprobacion(pkt + CRIPTO_CABECERA, n))
    return CRIPTO_ERR_CLAVE;
  return n;
}



/* Da por buena una trama: a partir de ahora se rechazan contadores
 * menores o iguales.
 * Parámetros: contador. Resultado: ninguno. */
static void cripto_aceptar(uint32_t contador) {
  if (contador > cripto_ultimoRx) cripto_ultimoRx = contador;
}






// ==================================================================
//  PRUEBA OPCIONAL (para comprobar que Arduino y Python coinciden)
// ==================================================================


/* Escribe en hexadecimal (contador + datos y comprobación cifrados) lo
 * que saldría al cifrar unos datos fijos con unos contadores fijos, SIN
 * gastar contadores reales. Comparar con:
 *     python tools/cripto_referencia_v4_7.py prueba
 * Se llama una vez desde setup() y se quita cuando ya coincide.
 * Parámetros: salida (p. ej. Serial). Resultado: ninguno. */
static void cripto_autotest(Print &salida) {
  uint8_t pkt[CRIPTO_CABECERA + 20 + CRIPTO_EXTRA];
  for (uint8_t caso = 0; caso < 2; caso++) {
    uint8_t dir = (caso == 0) ? CRIPTO_DIR_SAT_A_TIERRA : CRIPTO_DIR_TIERRA_A_SAT;
    uint32_t contador = (caso == 0) ? 1UL : 70000UL;
    int n = (caso == 0) ? 20 : 3;
    for (int i = 0; i < n; i++) pkt[CRIPTO_CABECERA + i] = i;   // Datos: 00 01 02 ...
    pkt[CRIPTO_CABECERA + n] = cripto_comprobacion(pkt + CRIPTO_CABECERA, n);
    n += CRIPTO_EXTRA;
    cripto_cifrarTrama(dir, contador, pkt, n);
    salida.print(F("AUTOTEST dir="));
    salida.print(dir);
    salida.print(F(" ctr="));
    salida.print(contador);
    salida.print(F(" -> "));
    for (int i = 0; i < CRIPTO_CABECERA + n; i++) {
      if (pkt[i] < 16) salida.print('0');
      salida.print(pkt[i], HEX);
    }
    salida.println();
  }
}

#endif
