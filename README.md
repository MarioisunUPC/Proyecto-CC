<div align="center">

# Proyecto CC — Satélite y estación de tierra
### Versión 4 · Entrega final · Grupo 12

**Un satélite con Arduino que mide, vigila, fotografía y transmite por radio LoRa cifrada,<br/>y una estación de tierra que lo controla, lo diagnostica y recupera lo que se pierde por el camino.**

![Versión](https://img.shields.io/badge/versi%C3%B3n-4.7-4CC9F0?style=for-the-badge)
![Arduino](https://img.shields.io/badge/Arduino-Uno-00979D?style=for-the-badge&logo=arduino&logoColor=white)
![ESP32-S3](https://img.shields.io/badge/ESP32--S3-CAM-E7352C?style=for-the-badge&logo=espressif&logoColor=white)
![Python](https://img.shields.io/badge/Python-Tkinter%20%2B%20Matplotlib-3776AB?style=for-the-badge&logo=python&logoColor=white)
![LoRa](https://img.shields.io/badge/radio-LoRa-FFB703?style=for-the-badge)
![AES](https://img.shields.io/badge/cifrado-AES--128%20CTR-3DDC97?style=for-the-badge)
![Tests](https://img.shields.io/badge/tests-14%2F14-3DDC97?style=for-the-badge)

### [▶ Ver el vídeo de la versión final](URL_VIDEO_V4)

</div>

---

## Equipo

**Candela Segura** · **Mario Isún** — Grupo 12, Ingeniería de Satélites.

---

## Las cuatro versiones

| Versión | Qué se añadió | Código | Vídeo |
| --- | --- | --- | --- |
| **v1** | Temperatura y humedad con DHT11, gráfica en vivo dentro de Tkinter, parar y reanudar sin bloquear la interfaz, alarma de sensor y alarma de enlace caído | [`v1/`](v1) · tag [`v1`](https://github.com/MarioisunUPC/Proyecto-CC/tree/v1) | [▶ Ver](https://youtu.be/vMR-2T-P4Nw) |
| **v2** | Radar de 360º (dos HC-SR04 espalda con espalda sobre un servo), media de las 10 últimas temperaturas en tierra o en el satélite, alarma de temperatura alta, cambio de periodos, joystick y alarma del sensor de distancia | [`v2/`](v2) · tag [`v2`](https://github.com/MarioisunUPC/Proyecto-CC/tree/v2) | [▶ Ver](URL_VIDEO_V2) |
| **v3** | Radio LoRa con envío por ventanas y protocolo de silencio, checksum en cada mensaje (6.1), órbita simulada en 2D (6.2) y registro de eventos con filtros (6.4) | [`v3/`](v3) · tag [`v3`](https://github.com/MarioisunUPC/Proyecto-CC/tree/v3) | [▶ Ver](https://youtu.be/fMMEfF1ee14) |
| **v4** ★ | Cámara ESP32-S3 con fotos por radio y reenvío de trozos perdidos, tramas binarias con diálogo por turnos, cifrado AES-128 CTR, latido doble con diagnóstico de ida y vuelta, órbita 3D e interfaz por vistas con tres temas | [`v4/`](v4) | [▶ Ver](URL_VIDEO_V4) |

---

## La versión 4 en una frase

El Arduino del satélite tiene **2 KB de RAM**: no le cabe ni una foto. Así que la pide a la cámara **trozo a trozo** (80 bytes), la manda **cifrada** por radio dentro de la telemetría, y la estación de tierra la **reconstruye en directo** y vuelve a pedir los trozos que se pierden.

## Qué cambia respecto a la versión 3

| | Versión 3 | Versión 4 |
| --- | --- | --- |
| **Radio** | Líneas de texto con `*HH`, un lote cada 600 ms | **Una trama binaria por turno**, empaquetada bit a bit: 42 B en lugar de 142 B para el mismo contenido (**−70 %**) |
| **Comandos** | Protocolo de silencio en 4 pasos (`0:` → `0:` → comando → `8:`) | **Diálogo**: tierra contesta a cada trama y el comando viaja en la respuesta; la confirmación llega en la trama siguiente |
| **Lo importante** | Se perdía si caía el lote | Confirmaciones, aviso de foto y errores de cámara **se repiten hasta que tierra contesta** a esa trama |
| **Seguridad** | Solo checksum | **AES-128 CTR** en los dos sentidos, contador anti-repetición guardado en EEPROM y byte de comprobación cifrado |
| **Diagnóstico** | `9:0/1` (hay enlace o no) | **Latido doble** en los dos enlaces (radio y cámara): distingue *falla la ida* de *no llega nada*, en pantalla y con LEDs |
| **Cámara** | — | **ESP32-S3 + OV3660** con flash, foto JPEG en PSRAM, envío en trozos, mosaico en vivo y reenvío automático |
| **Interfaz** | Una ventana con todo junto, colores por defecto, órbita 2D, registro en ventana aparte | **Vistas** con menú lateral, alarmas y enlaces siempre visibles, **3 temas** que se guardan, nitidez en pantallas al 125–150 %, **órbita 3D** con lo oculto tras la Tierra en tenue, registro integrado |
| **USB al PC** | 9600 baudios | 115200 baudios |
| **Tests** | Protocolo, registro, cola | + montaje de fotos desordenadas, huecos, latido, cifrado contra `pycryptodome` y una trama de ejemplo traducida igual que en tierra |

---

## Arquitectura

```mermaid
flowchart LR
    subgraph SAT["SATÉLITE"]
        direction TB
        A["Arduino Uno<br/>satelite_v4.7.ino"]
        S1["DHT11<br/>temperatura y humedad"] --> A
        S2["2 × HC-SR04 + servo<br/>radar 360º"] --> A
        S3["Órbita simulada<br/>400 km, tiempo ×90"] --> A
        E["ESP32-S3 CAM<br/>camara_v4.7.ino"] <-->|"UART 9600<br/>tramas binarias 0xC3"| A
    end
    subgraph TIERRA["ESTACIÓN DE TIERRA"]
        direction TB
        G["Arduino Uno<br/>tierra_v4.7.ino"]
        J["Joystick + 5 LEDs<br/>de estado"] --> G
        PC["PC · Python<br/>estacion_tierra_v4.7.py"]
        G <-->|"USB 115200<br/>líneas de texto"| PC
    end
    A <-->|"LoRa 9600 · AES-128 CTR<br/>una trama por turno"| G
```

El Arduino de tierra **descifra y traduce** cada trama a las mismas líneas de texto que usaba la interfaz (`1:t:h`, `2:dF:dT:ang:modo`, `12:n:base64`…). Por eso la interfaz no depende del formato de radio.

### Un turno de la conversación

```mermaid
sequenceDiagram
    participant S as Satélite
    participant T as Arduino de tierra
    participant P as Interfaz (PC)
    S->>T: Trama n cifrada: T/H, posición, latido, distancias, trozo de foto
    T->>P: 1:…  7:…  4:…  2:…  12:…
    P->>T: 4:0 (Parar T/H, una sola vez)
    T->>S: Respuesta a la trama n + comando 4:0
    S->>T: Trama n+1 + confirmación 8:4:0
    T->>P: 8:4:0 → «confirmado»
```

Si tierra no contesta en 700 ms, el satélite habla otra vez. Lo importante que llevaba la trama perdida se repite en la siguiente. Las medidas no: llegan otras nuevas enseguida.

### El viaje de una foto

```
 [Pedir foto] → 12:<id> → satélite → "F:" → ESP32: flash + JPEG en PSRAM → 'I' tamaño y nº de trozos
                                                                                 │
   un trozo de 80 B por turno: "T:n" → ESP32 → satélite → trama cifrada → tierra ┘
                                                                                 ▼
   interfaz: pinta la foto de arriba abajo con los bytes seguidos que ya tiene
             mosaico  ■ verde = llegado   ■ gris = falta   ■ naranja = pedido otra vez (13:n)
             al completarse → fotos/foto_AAAAMMDD_HHMMSS.jpg + evento FOTO en el registro
```

Un hueco se da por perdido cuando ya han llegado 3 trozos posteriores, o cuando el envío en orden ha terminado. Se pide en cuanto se detecta, sin esperar al final, para que la imagen siga pintándose. Un id de foto repetido no repite la foto.

---

## Formato de las tramas

```
Radio:   [SYNC] [LONGITUD] [contador 4 B] [ AES-CTR( datos + comprobación ) ] [CHECKSUM]
Cámara:  [0xC3] [LONGITUD] [datos]                                            [CHECKSUM]
```

- **SYNC**: `A5` satélite, `5A` tierra, `C3` cámara.
- **CHECKSUM** (6.1): suma de la longitud y todo lo que va detrás, truncada a un byte. Se comprueba **antes** de descifrar: un error de radio nunca llega a tocar el contador.
- **Comprobación**: suma de los datos en claro, cifrada con ellos. Solo cuadra con la clave buena: dos placas con claves distintas descartan las tramas en vez de inventarse datos.

### Datos de la trama del satélite (bits, el más alto primero)

| Campo | Bits | Notas |
| --- | --- | --- |
| `seq` | 4 | Nº de trama (0–15); tierra lo devuelve en su respuesta |
| `hayTH` `hayMedia` `hayPos` `latido` `hayAck` `hayFoto` | 6 × 1 | Qué viene en esta trama |
| si latido: `falloTH` `falloDist` `estadoCam` `oyeTierra` | 1 + 1 + 2 + 1 | Alarmas y estado de los enlaces |
| `numDist` | 4 | Distancias que vienen (0–8) |
| T/H | 11 + 10 | Décimas, temperatura con signo |
| Media | 14 | Centésimas, con signo |
| Posición x, y, z | 3 × 24 | Metros, con signo |
| Confirmación | 4 + 20 | Código y valor del comando |
| Cada distancia | 2 + 8 (o 6) + 9 + 9 | Modo; primer ángulo entero, los demás como diferencia; dF y dT (511 = sin eco, 510 = parado) |
| Foto | 2 + … | 0 info (16 + 12), 1 trozo (12 + 7 + 8·n), 2 error (4) |

**Respuesta de tierra:** `seq` 4 + `hayCmd` 1 + (código 4 + valor 20). Son 4 bytes de datos.

---

## Seguridad: qué protege y qué no

| | |
| --- | --- |
| ✅ **Confidencialidad** | AES-128 en modo CTR, en los dos sentidos. El bloque contador lleva un IV fijo, la dirección del enlace y un contador de trama de 32 bits: la misma información nunca se cifra igual dos veces |
| ✅ **Contador que no se repite** | Se reserva por tramos de 4096 en la EEPROM: un reinicio salta hacia delante y nunca reutiliza un número. La EEPROM se escribe una vez por tramo, no en cada trama |
| ✅ **Anti-repetición** | El receptor ignora contadores menores o iguales al último aceptado |
| ✅ **Verificado** | `tools/cripto_referencia_v4_7.py test` comprueba el cifrado contra `AES.MODE_CTR` de pycryptodome, y `prueba` da la misma salida que `cripto_autotest()` en el Arduino |
| ⚠️ **No autentica** | CTR no impide modificar bits a ciegas, y el checksum de 8 bits detecta errores de radio, no ataques. Autenticar de verdad requiere un MAC (AES-GCM o ChaChaPoly, de la misma librería) |
| ⚠️ **Reinicio del receptor** | Olvida el último contador aceptado: una trama grabada se aceptaría una vez. Es el precio de no escribir la EEPROM en cada trama |
| ⚠️ **Acceso físico** | El ATmega328 no protege su flash: con la placa en la mano se puede leer la clave |
| ⚠️ **Claves de ejemplo** | `claves_v4_7.example.h` trae valores públicos (`00 11 22 … FF`). Para un uso real hay que generar una clave propia (ver Puesta en marcha) y no subirla |

---

## Robustez

Todo esto se puede provocar en vivo y se recupera solo al deshacer el fallo.

| Fallo | Qué hace el sistema | Cómo se ve |
| --- | --- | --- |
| Mensaje alterado en el aire | Checksum incorrecto: se descarta, pero tierra contesta igual | Contador «Mensajes corruptos» en naranja; evento ALARMA |
| Trozos de foto perdidos | La interfaz pide cada hueco con `13:n` y repite la petición a los 8 s si hace falta | Casillas grises → naranjas → verdes |
| DHT11 desconectado | Alarma tras 5 s de lecturas fallidas | «Sensor T/H: FALLO», hueco en la gráfica, LED en tierra |
| Sensor de distancia caído | Alarma tras 20 medidas seguidas sin respuesta | «Sensor distancia: FALLO», LED en tierra |
| Tierra no llega al satélite | El satélite lo detecta a los 5 s sin respuestas, lo dice en su latido **y sigue enviando** | «Satélite: FALLO DE IDA» en naranja; LED parpadeando |
| No llega nada del satélite | Alarma a los 5 s sin tramas | «Satélite: SIN ENLACE» en rojo; LED fijo |
| Cable satélite → ESP32 | Llegan los pulsos pero no las respuestas | «ESP32: FALLO DE IDA» en naranja; LED verde parpadeando |
| Cable ESP32 → satélite | No llegan ni los pulsos | «ESP32: SIN ENLACE» en rojo; LED verde fijo |
| La cámara no arranca | La ESP32 sigue viva y lo dice en su pulso | Al pedir foto: «la cámara de la ESP32 no arrancó (revisa el cable plano)» |
| Comando que no se confirma | Tierra lo repite en cada respuesta; a los 12 s la interfaz lo marca | «SIN CONFIRMAR» en rojo y en el registro |
| Aviso de «foto hecha» perdido | Se repite hasta que tierra contesta; si aun así no llega, la interfaz pide otra foto | La foto sigue sin intervención |
| Dato absurdo del usuario | Se valida antes de enviar | Mensaje de error claro; nada se bloquea |
| Placa reiniciada | El contador de cifrado salta hacia delante y el otro lado lo acepta | El enlace vuelve solo |

---

## Métricas

| Medida | Valor | Origen |
| --- | --- | --- |
| Trama típica (T/H + posición + latido + 6 distancias) | **42 B** en el aire (v3: 142 B de texto para lo mismo) | Calculado del formato |
| Trama con un trozo de foto | 125 B | Calculado del formato |
| Datos de foto por trama | 80 B (sin Base64 por radio) | `TAM_TROZO` |
| Tiempo mínimo entre tramas | 500 ms | `VENTANA_MIN_MS` |
| Foto QVGA 320×240, mínimo teórico | ~32 s (JPEG de 5 KB) – ~52 s (8 KB) | 1 trozo por turno |
| Foto QVGA, medida | **`N` s** limpia · **`N` s** con 1 de cada 6 tramas corrompidas | Interfaz: «Foto completa (N s)» |
| Comando → confirmación | Una trama de ida y otra de vuelta | Diálogo por turnos |
| Latido | Cada 2 s; alarma de enlace a los 5 s | Constantes del código |
| Tests unitarios | **14 / 14** | `python -m unittest discover tests` |

---

## Interfaz

| Vista | Qué muestra | Controles |
| --- | --- | --- |
| **Temperatura y humedad** | Gráfica de T, H, media de las 10 últimas y línea del umbral | Parar/reanudar, media en tierra o satélite, periodo, umbral |
| **Radar** | Radar polar de 360º con los punteros de los dos sensores; los puntos se borran a los 5 s | Parar/reanudar, modo rastreo, periodo, ángulo fijo 0–359 |
| **Órbita 3D** | Tierra, ecuador y trayectoria; lo que queda detrás de la Tierra, en tenue. Se gira con el ratón | Parar/reanudar, periodo, vistas 3D / polo norte / ecuador, borrar trayectoria |
| **Cámara** | Visor que pinta la foto según llega y mosaico de trozos | Pedir foto (bloqueado mientras hay una en curso) |
| **Registro de eventos** | Comandos, alarmas, observaciones y fotos, con colores | Filtros por día, franja horaria y tipo |

Siempre a la vista: alarmas (barra superior), enlaces con su latido y prueba de checksum (menú lateral), observaciones y estado del último comando (barra inferior). El tema se elige arriba y se recuerda al reabrir.

---

## Hardware y conexiones

### Satélite (Arduino Uno)

| Elemento | Pin |
| --- | --- |
| DHT11 | 2 |
| HC-SR04 frontal (TRIG / ECHO) | 7 / 6 |
| HC-SR04 trasero (TRIG / ECHO) | 12 / 13 |
| Servo (Timer1, OC1A) | 9 |
| LED de transmisión | 8 |
| LoRa (RX / TX por SoftwareSerial) | 10 / 11 |
| ESP32 (Serial hardware) | 0 (RX) / 1 (TX) |

### Tierra (Arduino Uno)

| Elemento | Pin |
| --- | --- |
| LoRa (RX / TX) | 10 / 11 |
| Joystick, eje X | A0 |
| LED recepción | 8 |
| LED alarma T/H | 7 |
| LED alarma distancia | 6 |
| LED enlace con el satélite (fijo = nada, parpadeo = falla la ida) | 5 |
| LED enlace con la ESP32 (verde, mismo código) | 4 |

### Cámara (Freenove ESP32-S3 WROOM CAM, OV3660)

```
ESP32 pin 42 (TX) ─────────────────────────► Arduino satélite pin 0 (RX)
ESP32 pin 41 (RX) ◄── divisor 5 V → 3,3 V ◄── Arduino satélite pin 1 (TX)
ESP32 GND ───────────────────────────────── GND del satélite (obligatorio)
ESP32 pin 1  ──[47 Ω]── LED blanco (flash) ── GND
ESP32 pin 47 ──[220 Ω]── LED (trozo enviado) ── GND
```

### LoRa (igual en los dos Arduinos)

```
LoRa TXD (pin 5) ──────────────────────────► Arduino pin 10
LoRa RXD (pin 4) ◄── divisor 5 V → 3,3 V ◄── Arduino pin 11
```

Divisor: tres resistencias iguales en serie del pin del Arduino a GND; el módulo se conecta después de la primera. Los dos módulos LoRa tienen que tener la misma configuración en DRF Tool: RF_Factor 128 (SF7), BW 125K, UART 9600.

---

## Estructura de `v4/`

```
v4/
├── satelite_v4.7/          Arduino satélite
│   ├── satelite_v4.7.ino
│   ├── cripto_v4_7.h       AES-128 CTR (idéntico en satélite y tierra)
│   └── claves_v4_7.example.h
├── tierra_v4.7/            Arduino de tierra (puente radio ↔ USB)
│   ├── tierra_v4.7.ino
│   ├── cripto_v4_7.h
│   └── claves_v4_7.example.h
├── camara_v4.7/            ESP32-S3 CAM
│   └── camara_v4.7.ino
├── estacion_tierra/        Interfaz (se ejecuta estacion_tierra_v4.7.py)
│   ├── estacion_tierra_v4.7.py
│   ├── protocolos_v4_7.py  Códigos, comandos y lectura de tramas
│   ├── foto_v4_7.py        Foto que se completa trozo a trozo
│   ├── registro_v4_7.py    Registro de eventos (6.4)
│   ├── cola_circular_v4_7.py
│   └── tema_v4_7.py        Los tres temas de color
├── tools/
│   └── cripto_referencia_v4_7.py   Generar claves, comprobar y descifrar tramas
├── tests/
│   └── test_v4_7.py
└── pruebas/
    └── prueba_vuelta/prueba_vuelta.ino   Diagnóstico del cable ESP32 → satélite
```

Los módulos Python llevan `_v4_7` y no `v4.7` porque Python no puede importar un fichero con un punto en el nombre.

---

## Puesta en marcha

**1. Librerías**

- Arduino IDE: *DHT sensor library* (Adafruit) y *Crypto* (Rhys Weatherley). Para la ESP32, el paquete de placas *esp32* de Espressif.
- Python 3:

```bash
pip install pyserial matplotlib numpy pillow pycryptodome
```

**2. Claves de cifrado**

```bash
cd v4
python tools/cripto_referencia_v4_7.py generar
```

Copia `claves_v4_7.example.h` como **`claves_v4_7.h`** en `satelite_v4.7/` y en `tierra_v4.7/` (el mismo fichero en las dos carpetas) y pega la clave generada. Ese fichero no se sube al repositorio.

**3. Subir los programas**

| Placa | Programa | Ajustes |
| --- | --- | --- |
| Arduino satélite | `satelite_v4.7/satelite_v4.7.ino` | Quitar el cable del pin 0 mientras se sube |
| Arduino de tierra | `tierra_v4.7/tierra_v4.7.ino` | — |
| ESP32-S3 | `camara_v4.7/camara_v4.7.ino` | *ESP32S3 Dev Module* · PSRAM *OPI PSRAM* · Flash *8MB* · Partition *8M with spiffs* · USB CDC On Boot *Disabled* · puerto USB-C «USB UART» |

Al arrancar, el Monitor Serie de la ESP32 (115200) debe mostrar «PSRAM: sí», «Cámara: OK» y el tamaño de una foto de prueba.

**4. Lanzar la estación de tierra**

```bash
cd v4/estacion_tierra
# Cambia PUERTO al principio de estacion_tierra_v4.7.py (por ejemplo 'COM7')
python estacion_tierra_v4.7.py
```

Cierra antes el Monitor Serie de Arduino. Las fotos se guardan en `fotos/` y los eventos en `eventos.txt`, junto al programa.

---

## Tests y herramientas

```bash
cd v4
python -m unittest discover tests                    # 14 tests
python tools/cripto_referencia_v4_7.py test          # cifrado frente a pycryptodome
python tools/cripto_referencia_v4_7.py prueba        # comparar con cripto_autotest() del Arduino
python tools/cripto_referencia_v4_7.py descifrar <hex>   # traducir una trama capturada
```

| Grupo | Qué comprueba |
| --- | --- |
| Protocolo | Checksum, comandos de cámara, latido doble, estados de enlace, aviso de foto, errores de cámara |
| Foto | Montaje con trozos desordenados y guardado byte a byte; detección de huecos y reenvío |
| Varios | Cola circular, registro con caracteres que romperían el formato |
| Cifrado y tramas | Ida y vuelta en las dos direcciones, clave distinta detectada, checksum de trama y una trama de ejemplo del satélite traducida igual que en el Arduino de tierra |

Los 4 tests de cifrado leen `satelite_v4.7/claves_v4_7.h`. Si no existe, se saltan. El de la trama de ejemplo solo se ejecuta con las claves de ejemplo, porque esa trama se cifró con ellas.

---

<div align="center">

**Candela Segura · Mario Isún**

</div>
