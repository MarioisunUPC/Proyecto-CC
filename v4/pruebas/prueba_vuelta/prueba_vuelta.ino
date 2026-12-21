/*
 * ==================================================================
 *  PRUEBA DEL CABLE DE VUELTA (ESP32 pin 42 -> Arduino satélite pin 0) - v4.7
 * ==================================================================
 *  Programa TEMPORAL: se sube al Arduino SATÉLITE en lugar de su programa
 *  normal. Después hay que volver a subir satelite_v4.7.ino.
 *  La ESP32 (con camara_v4.7) manda sola un pulso cada segundo.
 *
 *  Qué mirar en el LED del pin 8 (el LED de transmisión del satélite):
 *    - Destello corto cada segundo  -> llegan bytes por el cable: el
 *      cable y el pin 42 están bien, el problema es de programa.
 *    - Destello LARGO cada segundo  -> además llegan pulsos completos y
 *      correctos (con su checksum).
 *    - Nada                         -> no llega nada: pin 42 de la ESP32
 *      (o el cable / la protoboard).
 *
 *  ¡Quitar el cable del pin 0 para subir el programa y volver a ponerlo!
 * ==================================================================
 */

const int  PIN_LED     = 8;
const byte SYNC_CAMARA = 0xC3;

byte estado = 0, longitud = 0, recibidos = 0, suma = 0;
unsigned long tApagar = 0;


/* Enciende el LED durante 'ms' milisegundos.
 * Parámetros: ms (milisegundos encendido). Resultado: ninguno. */
void destello(unsigned long ms) {
  digitalWrite(PIN_LED, HIGH);
  tApagar = millis() + ms;
}


/* Arranque: configura pines, puertos serie y módulos. Se ejecuta una vez.
 * Parámetros: ninguno. Resultado: ninguno. */
void setup() {
  pinMode(PIN_LED, OUTPUT);
  Serial.begin(9600);                     // Pines 0 y 1, como el satélite
}


/* Bucle principal: llama a cada tarea, que solo trabaja cuando le toca
 * (sin delay, así ninguna bloquea a las demás).
 * Parámetros: ninguno. Resultado: ninguno. */
void loop() {
  while (Serial.available()) {
    byte c = Serial.read();
    destello(30);                         // Cualquier byte: destello corto

    // Misma lectura de tramas que el satélite: SYNC, longitud, datos, checksum
    if (estado == 0) {
      if (c == SYNC_CAMARA) estado = 1;
    } else if (estado == 1) {
      longitud = c; suma = c; recibidos = 0;
      estado = (c > 0 && c < 100) ? 2 : 0;
    } else if (estado == 2) {
      suma += c;
      if (++recibidos == longitud) estado = 3;
    } else {
      estado = 0;
      if (c == suma) destello(400);       // Trama correcta: destello largo
    }
  }

  if (millis() > tApagar) digitalWrite(PIN_LED, LOW);
}
