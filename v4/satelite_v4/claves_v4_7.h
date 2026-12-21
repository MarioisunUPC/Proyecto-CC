/*
 * EJEMPLO de claves de cifrado (valores FALSOS: no sirven para nada seguro).
 *
 * Para usarlo:
 *   1) Genera una clave propia:   python tools/cripto_referencia_v4_7.py generar
 *   2) Copia este fichero como "claves_v4_7.h" en satelite_v4.7/ y en tierra_v4.7/
 *      (el MISMO contenido en los dos) y pega ahí la clave generada.
 *   3) "claves_v4_7.h" está en el .gitignore: NO se sube a GitHub.
 */
#ifndef CLAVES_V4_7_H
#define CLAVES_V4_7_H

#include <Arduino.h>

const uint8_t CRIPTO_CLAVE[16] PROGMEM = {
  0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x99, 0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF
};

const uint8_t CRIPTO_IV[16] PROGMEM = {
  0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
};

#endif
