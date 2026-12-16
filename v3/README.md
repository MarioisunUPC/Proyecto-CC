# Satélite y estación de tierra — Versión 3

Proyecto de la asignatura: un **satélite** simulado con un Arduino, una **estación de tierra** con otro Arduino y una **interfaz gráfica en Python** que muestra los datos y envía órdenes al satélite.

📹 **Vídeo de la versión 3:** [enlace al vídeo](https://youtu.be/fMMEfF1ee14)

---

## Novedades de la versión 3

| Punto | Novedad | Dónde está |
| --- | --- | --- |
| 6.1 | **Checksum**: cada mensaje de radio lleva `*HH` (suma de sus bytes truncada a un byte). Si no coincide, se descarta. Prueba de mensajes corruptos desde la interfaz. | `sateliteANTENA.ino`, `tierraANTENA.ino` (sección CHECKSUM) |
| 6.2 | **Posición del satélite**: órbita circular ecuatorial a 400 km, simulada con compresión de tiempo 90x y mostrada en una gráfica 2D. | `tareaPosicion()` en el satélite, gráfica de órbita en la interfaz |
| 6.3 | **Comunicación inalámbrica LoRa** (DORJI SX1276) en lugar del cable. Envío por ventanas y protocolo de silencio para los comandos. | `tareaEnvio()` en el satélite, `tareaComandos()` en tierra |
| 6.4 | **Registro de eventos** (comandos, alarmas y observaciones) guardado en `eventos.txt` y consultable con filtros por día, hora y tipo. | `registro.py`, marco "Registro de eventos" de la interfaz |

---

## Estructura del repositorio

```
├── sateliteANTENA.ino        Arduino satélite
├── tierraANTENA.ino          Arduino de tierra (puente radio ↔ PC)
├── v3_EstacionTierra.py      Interfaz gráfica (programa que se ejecuta)
├── protocolos.py             Protocolo de aplicación (tramas, comandos, checksum)
├── registro.py               Registro de eventos (6.4)
├── cola_circular.py          Cola circular para la media de las 10 últimas temperaturas
├── tests/                    Tests unitarios
│   ├── test_protocolos.py
│   ├── test_registro.py
│   └── test_cola_circular.py
└── pruebas/                  Programas de diagnóstico del enlace radio
    ├── prueba_rx_satelite.ino
    └── prueba_tx_tierra.ino
```

---

## Qué hace cada parte

### Satélite (`sateliteANTENA.ino`)
- Lee temperatura y humedad (DHT11) y detecta si el sensor falla.
- Calcula, si se le pide, la media de las 10 últimas temperaturas (cola circular).
- Radar de 360º: dos HC-SR04 espalda con espalda sobre un servo de 180º. Modos rastreo, manual (joystick) y ángulo fijo.
- Detecta fallos de los sensores de distancia.
- Simula su posición en órbita.
- Junta todos los datos y los envía cada 600 ms en un único paquete de radio, con checksum.

### Tierra (`tierraANTENA.ino`)
- Recibe los datos del satélite, comprueba el checksum y el formato, y los reenvía al PC.
- Avisa al PC si un mensaje llega corrupto (`10:`) o si se pierde la comunicación (`9:1`).
- Envía al satélite los comandos de la interfaz y del joystick con el protocolo de silencio.
- LEDs de recepción y de alarmas (T/H, distancia, comunicación).

### Interfaz (`v3_EstacionTierra.py`)
- Tres gráficas: temperatura/humedad/media, radar y órbita.
- Datos actuales, alarmas, estado del último comando y contador de mensajes corruptos.
- Controles: parar/reanudar T/H, distancia y posición; periodos; media en tierra o satélite; modo rastreo; ángulo fijo; umbral de temperatura; prueba del checksum.
- Registro de eventos: observaciones del usuario y ventana de consulta con filtros.

---

## Montaje

### Conexión del módulo LoRa (igual en los dos Arduinos)

```
LoRa TXD (pin 5) ------------------------> Arduino pin 10 (RX)
LoRa RXD (pin 4) <-- divisor de tensión <-- Arduino pin 11 (TX)
LoRa EN  (pin 3) --> GND
```

El divisor son 3 resistencias de 10 kΩ en serie entre el pin 11 y GND. El RXD del LoRa se toma **después de la primera resistencia** contando desde el pin 11 (unos 3,3 V), porque el LoRa trabaja a 3,3 V y el Arduino a 5 V.

### Configuración de los módulos (DRF Tool)
Los dos módulos deben tener **la misma configuración**. Recomendado: RF_Factor **128 (SF7)**, BW 125K, UART 9600 baudios, paridad NO.

### Pines del satélite
| Elemento | Pin |
| --- | --- |
| DHT11 | 2 |
| HC-SR04 frontal (TRIG / ECHO) | 7 / 6 |
| HC-SR04 trasero (TRIG / ECHO) | 12 / 13 |
| Servo | 9 |
| LED de transmisión | 8 |

### Pines de tierra
| Elemento | Pin |
| --- | --- |
| Joystick (eje X) | A0 |
| LED recepción | 8 |
| LED alarma T/H | 7 |
| LED alarma distancia | 6 |
| LED alarma comunicación | 5 |

---

## Cómo ponerlo en marcha

1. Instalar en el IDE de Arduino la librería **DHT sensor library** (Adafruit).
2. Subir `sateliteANTENA.ino` al Arduino satélite y `tierraANTENA.ino` al Arduino de tierra.
3. Instalar las librerías de Python:
   ```
   pip install pyserial matplotlib numpy
   ```
4. En `v3_EstacionTierra.py`, poner en `PUERTO` el puerto COM del Arduino de tierra.
5. Cerrar el Monitor Serie de Arduino (si está abierto, Python no puede usar el puerto) y ejecutar:
   ```
   python v3_EstacionTierra.py
   ```

---

## Protocolo de aplicación

Mensajes de texto acabados en `\n`, con los campos separados por `:`. El primer campo es el código. Por radio, cada mensaje lleva además `*HH` al final (checksum).

### Satélite → Tierra
| Trama | Significado |
| --- | --- |
| `0:` | El satélite está en silencio: tierra ya puede enviar el comando |
| `1:<temp>:<hum>` | Temperatura (ºC) y humedad (%) |
| `2:<distF>:<distT>:<ang>:<modo>` | Distancias (cm) frontal y trasera; -1 = sin eco, -2 = envío parado. Ángulo del servo (0-180). Modo: 0 rastreo, 1 manual, 2 fijo |
| `3:` | Alarma: fallo del DHT11 |
| `4:` | Latido (el satélite sigue vivo) |
| `5:` | Alarma: fallo de un sensor de distancia |
| `6:<media>` | Media de las 10 últimas temperaturas (si se calcula en el satélite) |
| `7:<x>:<y>:<z>` | Posición del satélite (m) |
| `8:<cod>:<valor>` | Confirmación de un comando recibido |

### Arduino de tierra → PC
| Trama | Significado |
| --- | --- |
| `9:<0\|1>` | Estado del enlace: 1 = fallo de comunicación, 0 = recuperado |
| `10:` | Mensaje corrupto descartado por el checksum |

### Tierra → Satélite
| Comando | Significado |
| --- | --- |
| `0:` | Petición de silencio |
| `1:<ms>` | Periodo de T/H (1000 - 60000 ms) |
| `2:<dir>` | Joystick: -1, 0, 1 |
| `3:` | Modo rastreo |
| `4:<0\|1>` | Parar / reanudar T/H |
| `5:<0\|1>` | Parar / reanudar distancia |
| `6:<ms>` | Periodo de distancia (50 - 5000 ms) |
| `7:<ang>` | Ángulo fijo (0 - 359º) |
| `8:<0\|1>` | Media en tierra (0) o en el satélite (1) |
| `9:<0\|1>` | Parar / reanudar posición |
| `10:<ms>` | Periodo de posición (500 - 10000 ms) |
| `11:<n>` | Prueba de checksum: corromper 1 de cada n mensajes (0 = no) |

### Envío de comandos: protocolo de silencio
La radio es half-duplex: mientras el satélite transmite no oye nada. Por eso un comando llega en cuatro pasos:
1. Tierra repite `0:` hasta que el satélite lo oye.
2. El satélite deja de transmitir y contesta `0:`.
3. Tierra envía el comando con el canal libre.
4. El satélite lo ejecuta, contesta `8:<cod>:<valor>` y vuelve a transmitir.

Si no llega la confirmación, tierra vuelve a empezar. Si en 10 s no se ha confirmado, el comando se descarta y la interfaz lo marca como "SIN CONFIRMAR".

### Checksum
Suma de todos los bytes del mensaje truncada a un byte (0-255), escrita en dos cifras hexadecimales detrás de `*`. Ejemplo: `1:23.4:45.0*33`. Se escribe en hexadecimal y no como un byte suelto porque un byte cualquiera podría valer 10 (`\n`) y partir el mensaje.

---

## Registro de eventos

Los eventos se guardan en `eventos.txt`, junto a la interfaz, una línea por evento:

```
2026-12-04 10:31:05;COMANDO;Detener envío de temperatura/humedad  [4:0]
2026-12-04 10:33:40;ALARMA;Sensor T/H: FALLO
2026-12-04 10:40:00;OBSERVACION;Salgo un momento a comer
```

- **COMANDO:** cada comando enviado al satélite (también el joystick).
- **ALARMA:** cuando una alarma salta o se recupera, los mensajes corruptos y los comandos sin confirmar.
- **OBSERVACION:** lo que escribe el usuario en la casilla "Observación".

El botón **"Ver registro"** abre una ventana para consultarlos filtrando por día, franja horaria y tipo.

---

## Tests unitarios

Desde la carpeta del proyecto:

```
python -m unittest discover tests
```

Cubren el protocolo (incluidos el checksum y las tramas nuevas), el registro de eventos y la cola circular.

---

## Diagnóstico del enlace radio

Si los datos llegan del satélite a tierra pero los comandos no llegan al satélite:

1. Comprobar en DRF Tool que los dos módulos tienen la misma configuración (RF_Factor 128).
2. Medir el pin RXD del LoRa de tierra: en reposo debe marcar unos 3,3 V.
3. Subir los programas de la carpeta `pruebas/`: `prueba_rx_satelite.ino` muestra en el Monitor Serie todo lo que le llega al satélite, y `prueba_tx_tierra.ino` envía `0:` cada segundo desde tierra.
4. En el satélite, `#define PRUEBA_SOLO_RX 1` hace que solo escuche: el LED de TX se enciende 300 ms con cada línea recibida.
