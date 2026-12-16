<div align="center">

# Proyecto CC — Satélite y estación de tierra
### Versión 4.1 · Entrega final

**Un nanosatélite educativo que mide, vigila, fotografía y transmite por radio LoRa cifrada, con una estación de tierra que se maneja sola.**

![Versión](https://img.shields.io/badge/versi%C3%B3n-4.1-4CC9F0?style=for-the-badge)
![Arduino](https://img.shields.io/badge/Arduino-Uno%2FNano-00979D?style=for-the-badge&logo=arduino&logoColor=white)
![ESP32-S3](https://img.shields.io/badge/ESP32--S3-CAM-E7352C?style=for-the-badge&logo=espressif&logoColor=white)
![Python](https://img.shields.io/badge/Python-Tkinter-3776AB?style=for-the-badge&logo=python&logoColor=white)
![LoRa](https://img.shields.io/badge/radio-LoRa%20SX1276-FFB703?style=for-the-badge)
![AES](https://img.shields.io/badge/cifrado-AES--128%20CTR-3DDC97?style=for-the-badge)

[▶ Ver el vídeo de presentación (v4)](URL_VIDEO_V4)

</div>

---

## Vídeos de las cuatro versiones

| Versión | Qué se presenta | Vídeo |
| --- | --- | --- |
| **v1** | Temperatura con DHT11 y gráfica en vivo | [▶ Ver](https://youtu.be/vMR-2T-P4Nw) |
| **v2** | Radar de 360º, media móvil, comandos y alarmas | [▶ Ver](URL_VIDEO_V2) |
| **v3** | LoRa, checksum, órbita y registro de eventos | [▶ Ver](https://youtu.be/fMMEfF1ee14) |
| **v4** | **Cámara, fotos por radio, órbita 3D, cifrado** | [▶ Ver](URL_VIDEO_V4) |


---

## La versión 4 en una frase

El satélite **hace una foto, la parte en trozos, la manda por radio cifrada y la estación de tierra la reconstruye en directo**. Si un trozo se pierde, lo pide otra vez. Todo con una interfaz de tres temas que no se bloquea.

## Qué ofrece 

| Capacidad | Qué te da | Cómo se consigue |
| --- | --- | --- |
| 📸 **Foto desde órbita** | Imágenes JPEG con flash, recibidas por radio y mostradas mientras llegan | ESP32-S3 + cámara OV3660; trozos de 45 B en Base64 |
| 🔁 **Recuperación de paquetes** | La foto llega completa aunque la radio pierda trozos | Mosaico verde/gris/naranja y reenvío automático (ARQ) |
| 📡 **Radar de 360º** | Detección de obstáculos en todas las direcciones | 2 × HC-SR04 espalda con espalda sobre un servo de 180º |
| 🌍 **Órbita en 3D** | Posición del satélite sobre una Tierra que se gira con el ratón | Órbita circular ecuatorial a 400 km, tiempo comprimido 90× |
| 🌡️ **Telemetría ambiental** | Temperatura, humedad y media móvil de las 10 últimas medidas | DHT11 + cola circular (en el satélite o en tierra, a elegir) |
| 🔐 **Comunicaciones cifradas** | Nadie con un receptor LoRa lee vuestros datos | AES-128 en modo CTR, contador anti-repetición en EEPROM |
| 🛡️ **Robustez demostrable** | Detecta mensajes corruptos, sensores caídos y pérdida de enlace | Checksum `*HH`, alarmas, protocolo de silencio con confirmación |
| 🎛️ **Control total** | Periodos, modos del radar, joystick, umbral de alarma | Interfaz por vistas + joystick analógico con histéresis |
| 🗂️ **Registro persistente** | Todo queda guardado y se puede filtrar | `eventos.txt` con filtros por día, hora y tipo |
| 🎨 **3 temas** | Espacio profundo, Control de misión y Marte | Cambio en caliente, sin perder datos |

---

## 🧩 Arquitectura

```mermaid
flowchart LR
    subgraph SAT["🛰️ SATÉLITE"]
        direction TB
        A["Arduino Uno/Nano<br/>satelite_v4.1.ino"]
        S1["DHT11<br/>temperatura y humedad"]
        S2["2 × HC-SR04 + servo<br/>radar 360º"]
        S3["Órbita simulada<br/>X, Y, Z, altitud"]
        E["ESP32-S3 CAM<br/>camara_v4.1.ino"]
        S1 --> A
        S2 --> A
        S3 --> A
        E <-->|"UART 9600 baud<br/>divisor 5V→3,3V<br/>trozos de 45 B Base64"| A
    end
    subgraph TIERRA["🌍 ESTACIÓN DE TIERRA"]
        direction TB
        G["Arduino de tierra<br/>tierra_v4.1.ino"]
        J["Joystick + LEDs<br/>de estado y alarma"]
        PC["PC · Python / Tkinter<br/>estacion_tierra_v4.0.py"]
        J --> G
        G <-->|"USB 115200 baud"| PC
    end
    A <-->|"LoRa 9600 baud · AES-128 CTR · checksum"| G
```

### El viaje de un dato

```
 sensor ──► lote de 600 ms ──► checksum *HH ──► AES-128 CTR ──► Base64 ──► LoRa
                                                                            │
 interfaz ◄── línea de texto ◄── comprueba *HH ◄── descifra ◄── Base64 ◄────┘
```

### El viaje de una foto

```
 [Pedir foto] ─► Arduino de tierra ─► satélite ─► ESP32: foto JPEG en PSRAM
                                                      │
        trozo 0, 1, 2 … (45 bytes → 60 caracteres Base64, uno por ventana)
                                                      ▼
 mosaico de trozos ◄─ tierra ◄─ radio cifrada ◄─ satélite
   verde  = llegado        Si falta uno ─► tierra pide "13:n" ─► se reenvía (naranja)
   gris   = falta          Al completarse ─► fotos/foto_AAAAMMDD_HHMMSS.jpg
```

---

## Estructura del repositorio

```
├── README.md
├── .gitignore               ← incluye claves_v4_1.h (clave secreta)
├── v1/                      Versión 1
├── v2/                      Versión 2
├── v3/                      Versión 3
├── v4/                      ★ Versión final
│   ├── satelite_v4.1/       Arduino satélite (+ cripto_v4_1.h)
│   ├── tierra_v4.1/         Arduino de tierra (+ cripto_v4_1.h)
│   ├── camara_v4.1/         ESP32-S3 CAM
│   ├── estacion_tierra/     Interfaz Python y módulos
│   ├── tools/               Referencia del cifrado en Python
│   ├── tests/               Tests unitarios
│   └── pruebas/             Programas de diagnóstico
└── docs/                    Guion del vídeo y notas
```

---

## Puesta en marcha

### 1. Material

| Nodo | Componentes |
| --- | --- |
| Satélite | Arduino Uno/Nano, DHT11, 2 × HC-SR04, servo, módulo LoRa, LED, ESP32-S3 WROOM CAM (Freenove, OV3660), 3 resistencias iguales para el divisor |
| Tierra | Arduino, módulo LoRa, joystick analógico, 4 LEDs, PC con USB |

### 2. Librerías

- Arduino IDE: **DHT sensor library** (Adafruit) y **Crypto** (Rhys Weatherley).
- Python 3:

```bash
pip install pyserial matplotlib numpy pillow pycryptodome
```

### 3. Claves de cifrado

```bash
python v4/tools/cripto_referencia_v4_1.py generar
```

Copia `claves_v4_1.example.h` como **`claves_v4_1.h`** en `satelite_v4.1/` y `tierra_v4.1/` (el mismo contenido en las dos) y pega la clave generada. Este fichero **no se sube a GitHub**.

Para comprobar que Arduino y Python hacen la misma cuenta, activa `cripto_autotest(Serial)` en `setup()` y compara con `python v4/tools/cripto_referencia_v4_1.py prueba`.

### 4. Subir los programas

| Placa | Programa | Ajustes |
| --- | --- | --- |
| Arduino satélite | `satelite_v4.1.ino` | Desconectar el cable del pin 0 al subir el programa |
| Arduino de tierra | `tierra_v4.1.ino` | — |
| ESP32-S3 | `camara_v4.1.ino` | Placa *ESP32S3 Dev Module*, PSRAM *OPI*, Flash 8 MB, USB CDC On Boot *Disabled*, USB-C "USB UART" |

Los dos módulos LoRa con la **misma configuración** (DRF Tool): RF_Factor 128 (SF7), BW 125K, UART 9600.

### 5. Conexiones de la cámara

```
ESP32 pin 42 (TX) ───────────────────► Arduino satélite pin 0 (RX)
ESP32 pin 41 (RX) ◄── divisor 5V→3,3V ◄─ Arduino satélite pin 1 (TX)
ESP32 GND ──────────────────────────── GND
```

La ESP32 se alimenta por su propio USB (powerbank), no por el 5 V del Arduino.

### 6. Lanzar la estación de tierra

```bash
cd v4/estacion_tierra
# Edita PUERTO en estacion_tierra_v4.0.py (por ejemplo 'COM7')
python estacion_tierra_v4.0.py
```

Cierra antes el Monitor Serie de Arduino. Las fotos se guardan en `fotos/` y el registro en `eventos.txt`.

### 7. Tests

```bash
python -m unittest discover v4/tests
```

---

## Robustez: lo que hemos demostrado

| Fallo | Qué ocurre | Cómo se ve |
| --- | --- | --- |
| Mensaje alterado en el aire | El checksum no coincide y se descarta | Contador "Mensajes corruptos" en naranja |
| Trozos de foto perdidos | Tierra los pide otra vez, uno a uno | Casillas naranjas que pasan a verde |
| DHT11 desconectado | Alarma a los 5 s y hueco en la gráfica | "Sensor T/H: FALLO" en rojo, LED en tierra |
| Sensor de distancia caído | Alarma tras 20 medidas sin respuesta | "Sensor distancia: FALLO" |
| Radio apagada | Alarma a los 5 s sin señal | "Comunicación: FALLO"; se recupera sola |
| Comando que no llega | Se repite con el protocolo de silencio; a los 12 s se marca | "SIN CONFIRMAR" y queda en el registro |
| Aviso de foto perdido (v4.1) | El satélite pide que la ESP32 lo repita sin hacer otra foto | La foto sigue sin intervención |
| Trama repetida o cifrado roto | Contador anti-repetición y formato Base64 | Se ignora o cuenta como corrupta |

Todo se puede provocar en vivo: el botón **"Probar checksum"** corrompe 1 de cada *N* mensajes a propósito.

---

## Seguridad: qué protege y qué no

- **Confidencialidad:** todo lo que viaja por LoRa, en los dos sentidos, va cifrado con AES-128 en modo CTR. El bloque contador incluye un IV fijo, la dirección del enlace y un contador de trama de 32 bits guardado en EEPROM, que nunca se repite aunque se reinicie la placa.
- **Anti-repetición:** el receptor ignora tramas con contador menor o igual al último aceptado.
- **Límite conocido:** CTR no autentica. El checksum de 8 bits detecta errores de radio, no ataques. Para autenticar de verdad habría que añadir un MAC (AES-GCM o ChaChaPoly), y queda como línea futura.
- **Acceso físico:** el ATmega328 no protege su memoria flash, así que quien tenga la placa en la mano puede leer la clave.

---

## Evolución del proyecto

| Versión | Novedades |
| --- | --- |
| **v1** | Temperatura y humedad con DHT11, gráfica dinámica incrustada en Tkinter, parar/reanudar sin bloquear la interfaz (`threading`), alarma de fallo del sensor y alarma de enlace caído |
| **v2** | **Radar de 360º** (2 HC-SR04 + servo), media de las 10 últimas temperaturas (en tierra o en el satélite), alarma de temperatura alta, cambio de periodos, joystick y alarma de fallo del sensor de distancia |
| **v3** | **Radio LoRa** con envío por ventanas y protocolo de silencio, **checksum**, **órbita simulada** y **registro de eventos** |
| **v4** | **Cámara ESP32-S3** con fotos en trozos y reconstrucción en vivo, **reenvío automático**, **radar 360º con dos sensores**, **órbita 3D**, **interfaz por vistas con tres temas**, USB a 115200 baud y **cifrado AES-128 CTR** |

---

## Protocolo de aplicación 

Líneas de texto con campos separados por `:`. El primero es el código. Por radio, cada línea lleva `*HH` (checksum) y cada lote va cifrado.

**Satélite → Tierra:** `1` temperatura/humedad · `2` distancias y ángulo · `3` fallo DHT11 · `4` latido · `5` fallo de distancia · `6` media · `7` posición · `8` confirmación · `11` foto hecha · `12` trozo de foto · `13` error de cámara

**Tierra → PC:** `9` estado del enlace · `10` mensaje corrupto

**Tierra → Satélite:** `0` silencio · `1`–`11` configuración · `12:<id>` hacer foto · `13:<n>` reenviar trozo *n*

Detalle completo en `v4/estacion_tierra/protocolos_v4_0.py`.

---

## Verificación

- El cifrado compilado para PC con la librería Crypto coincide byte a byte con la referencia en Python (`tools/cripto_referencia_v4_1.py test`).
- Los módulos Python (protocolo, checksum, foto en trozos, registro, cola circular) tienen tests unitarios.
