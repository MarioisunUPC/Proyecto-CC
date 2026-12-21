"""
Protocolo de aplicación entre el satélite y la estación de tierra (v4.7).

Hay dos tramos, y este módulo trabaja con el segundo:

  1) RADIO (satélite <-> Arduino de tierra): tramas BINARIAS cifradas con
     AES-128 CTR, una por turno. El formato bit a bit está en la cabecera
     de satelite_v4.7.ino; el cifrado, en cripto_v4_7.h.
         [SYNC] [LONGITUD] [contador 4 B] [CIFRADO(datos + comprobación)] [CHECKSUM]
     SYNC = A5 satélite, 5A tierra. CHECKSUM (punto 6.1) = suma de LONGITUD y
     de todo lo que va detrás, truncada a un byte: si no coincide, el Arduino
     de tierra descarta la trama y avisa al PC con "10:".

  2) USB (Arduino de tierra <-> PC, 115200 baudios): LÍNEAS DE TEXTO. El
     Arduino de tierra descifra cada trama y la traduce a estas líneas, ya
     comprobadas. Cada línea acaba en '\n'; los campos se separan con ':' y
     el primero es siempre el código del mensaje.

Líneas Arduino de tierra -> PC:
  1:<temp>:<hum>                  -> Temperatura (°C) y humedad (%)
  2:<distF>:<distT>:<ang>:<modo>  -> Distancias (cm) del sensor frontal y trasero.
                                     -1 = sin eco, -2 = envío de distancia parado.
                                     ang = ángulo del servo (0-180); el sensor
                                     trasero apunta a ang + 180.
                                     modo: 0 = rastreo, 1 = manual, 2 = fijo
  3:                              -> Alarma: fallo del sensor DHT11
  4:<oigo>:<esp>                  -> Latido del satélite (cada 2 s). oigo = 1 si el
                                     satélite recibe las respuestas de tierra, 0 si
                                     no (falla la ida). esp = enlace satélite-ESP32
                                     (ENLACE_OK, ENLACE_FALLO_IDA o ENLACE_FALLO_TOTAL)
  5:                              -> Alarma: fallo de un sensor de distancia
  6:<media>                       -> Media de las 10 últimas temperaturas, calculada
                                     en el satélite (llega justo después del 1:)
  7:<x>:<y>:<z>                   -> Posición simulada del satélite (metros, origen
                                     en el centro de la Tierra)
  8:<cod>:<valor>                 -> Confirmación: el satélite ha ejecutado el
                                     comando <cod> con ese valor (0 si no llevaba)
  9:<e>                           -> Enlace con el satélite (lo calcula el Arduino de
                                     tierra): 0 bien, 1 falla la ida, 2 no llega nada
  10:                             -> Trama descartada por checksum (o por clave
                                     distinta); la genera el Arduino de tierra
  11:<bytes>:<trozos>             -> Foto hecha: tamaño del JPEG y nº de trozos
  12:<n>:<base64>                 -> Trozo n de la foto (TAM_TROZO bytes; por radio van
                                     en binario y el Arduino de tierra los pasa a
                                     base64 para que quepan en una línea de texto)
  13:<cod>                        -> Error de la cámara (ver ERRORES_FOTO)
  14:<e>                          -> Enlace satélite-ESP32 (lo calcula el Arduino de
                                     tierra): 0 bien, 1 falla la ida, 2 no llega nada,
                                     3 no se sabe (no llega nada del satélite)

Comandos PC -> satélite (el PC los manda como línea "<código>:<valor>"):
  1:<ms>    -> Periodo de envío de T/H en milisegundos (1000-60000)
  2:<dir>   -> Joystick: -1, 0, 1 (lo genera el Arduino de tierra, no el PC)
  3:        -> Volver a modo rastreo (barrido automático)
  4:<0|1>   -> Parar (0) o reanudar (1) el envío de T/H
  5:<0|1>   -> Parar (0) o reanudar (1) el envío de distancia
  6:<ms>    -> Periodo de envío de distancia en milisegundos (50-5000)
  7:<ang>   -> Orientar el radar hacia un ángulo fijo (0-359)
  8:<0|1>   -> Dónde se calcula la media: 0 = tierra, 1 = satélite
  9:<0|1>   -> Parar (0) o reanudar (1) el envío de la posición
  10:<ms>   -> Periodo de envío de la posición en milisegundos (500-10000)
  11:<n>    -> Prueba de checksum: el satélite corrompe 1 de cada n tramas (0 = no)
  12:<id>   -> Hacer una foto (id 1-255; un id repetido no repite la foto)
  13:<n>    -> Volver a enviar el trozo n de la foto

Envío de comandos (diálogo por turnos, v4.7):
  1) El PC manda el comando UNA vez al Arduino de tierra, que lo pone en cola.
  2) El satélite manda una trama y espera la respuesta de tierra (máx. 700 ms).
  3) Tierra contesta SIEMPRE a cada trama; si tiene un comando, va dentro de la
     respuesta, y lo repite en cada respuesta hasta recibir la confirmación.
  4) El satélite lo ejecuta y lo confirma en su trama siguiente; tierra pasa
     al PC la línea 8:<cod>:<valor>. Si no llega en TIMEOUT_CMD, la interfaz
     avisa de "SIN CONFIRMAR".

Todos los comandos fijan un estado (no son "toggles"): recibirlos dos veces
no cambia el resultado, por eso se pueden repetir sin peligro.

Las funciones de checksum de texto ("*HH") de este módulo son las de la v3:
ya no se usan por radio, se dejan como referencia y para los tests.
"""


#  LIBRERÍAS

import base64






#  CÓDIGOS Y CONSTANTES

#  Códigos de las tramas Satélite -> Tierra 

SILENCIO = '0'                 # Solo v4.6: en la v4.7 ya no llega
TH = '1'
DISTANCIA = '2'
FALLO_TH = '3'
LATIDO = '4'
FALLO_DIST = '5'
MEDIA_SAT = '6'
POSICION = '7'
ACK = '8'
ESTADO_ENLACE = '9'
MSG_CORRUPTO = '10'
FOTO_INFO = '11'
FOTO_TROZO = '12'
FOTO_ERROR = '13'
ESTADO_CAMARA = '14'           # v4.6: enlace satélite-ESP32 (lo genera el Arduino de tierra)



#  Estados de un enlace (v4.6) 

ENLACE_OK, ENLACE_FALLO_IDA, ENLACE_FALLO_TOTAL, ENLACE_SIN_DATOS = 0, 1, 2, 3

TEXTO_ENLACE = {
    ENLACE_OK: "OK",
    ENLACE_FALLO_IDA: "FALLO DE IDA",
    ENLACE_FALLO_TOTAL: "SIN ENLACE",
    ENLACE_SIN_DATOS: "SIN DATOS",
}



#  Valores especiales de distancia 

SIN_ECO = -1
DIST_PARADA = -2



#  Modos del radar 

MODO_RASTREO, MODO_MANUAL, MODO_FIJO = 0, 1, 2



#  Cámara 

TAM_TROZO = 80                 # Bytes de foto por trozo (igual que camara_v4.7.ino)

ERRORES_FOTO = {
    1: "la cámara no ha podido hacer la foto",
    2: "la ESP32 no tiene memoria para la foto",
    3: "la ESP32 no tiene esa foto o ese trozo",
    4: "la cámara de la ESP32 no arrancó (revisa el cable plano)",
    9: "la ESP32 no contesta al satélite",
}







#  COMANDOS  Tierra -> Satélite


def cmd_periodo_th(periodo_ms):
    """Genera el comando para cambiar el periodo de T/H.
    Parámetros: periodo_ms (número, 1000-60000). Resultado: str, p. ej. "1:3000"."""
    return f"1:{int(periodo_ms)}"


def cmd_joystick(direccion):
    """Genera el comando de movimiento manual (-1, 0, 1).
    Parámetros: direccion (-1, 0 o 1). Resultado: str, p. ej. "2:1"."""
    return f"2:{int(direccion)}"


def cmd_modo_auto():
    """Genera el comando para activar el barrido automático.
    Parámetros: ninguno. Resultado: str."""
    return "3:"


def cmd_toggle_th(activo):
    """Genera el comando para parar o reanudar el envío de T/H.
    Parámetros: activo (bool: True reanuda, False para). Resultado: str "4:1" o "4:0"."""
    return f"4:{1 if activo else 0}"


def cmd_toggle_dist(activo):
    """Genera el comando para parar o reanudar el envío de distancia.
    Parámetros: activo (bool: True reanuda, False para). Resultado: str "5:1" o "5:0"."""
    return f"5:{1 if activo else 0}"


def cmd_periodo_dist(periodo_ms):
    """Genera el comando para cambiar el periodo de distancia.
    Parámetros: periodo_ms (número, 50-5000). Resultado: str, p. ej. "6:100"."""
    return f"6:{int(periodo_ms)}"


def cmd_angulo_fijo(angulo):
    """Genera el comando para orientar el radar a un ángulo fijo (0-359).
    Parámetros: angulo (grados; se redondea y se lleva a 0-359). Resultado: str, p. ej. "7:270"."""
    return f"7:{int(round(angulo)) % 360}"


def cmd_origen_media(en_satelite):
    """Genera el comando para elegir dónde se calcula la media de temperatura.
    Parámetros: en_satelite (bool). Resultado: str "8:1" (satélite) o "8:0" (tierra)."""
    return f"8:{1 if en_satelite else 0}"


def cmd_toggle_pos(activo):
    """Genera el comando para parar o reanudar el envío de la posición.
    Parámetros: activo (bool: True reanuda, False para). Resultado: str "9:1" o "9:0"."""
    return f"9:{1 if activo else 0}"


def cmd_periodo_pos(periodo_ms):
    """Genera el comando para cambiar el periodo de envío de la posición.
    Parámetros: periodo_ms (número, 500-10000). Resultado: str, p. ej. "10:1000"."""
    return f"10:{int(periodo_ms)}"


def cmd_corromper(cada):
    """Genera el comando de prueba del checksum: el satélite altera 1 de cada
    'cada' líneas después de calcular su checksum (0 = desactivado).
    Parámetros: cada (int, 0-1000; 0 = desactivado). Resultado: str, p. ej. "11:5"."""
    return f"11:{int(cada)}"


def cmd_pedir_foto(id_foto):
    """Genera el comando para hacer una foto.
    Parámetros: id_foto (int, 1-255). Resultado: str, p. ej. "12:7"."""
    return f"12:{int(id_foto)}"


def cmd_reenviar_trozo(n):
    """Genera el comando para que el satélite vuelva a enviar un trozo.
    Parámetros: n (int, número de trozo). Resultado: str, p. ej. "13:4"."""
    return f"13:{int(n)}"


def describir_comando(comando):
    """Descripción legible de un comando, para el registro de eventos.
    Parámetros: comando (str, p. ej. "4:0"). Resultado: str con la descripción."""
    codigo, valor = valor_comando(comando)
    if codigo == '1':
        return f"Cambiar periodo de T/H a {valor / 1000:g} s"
    if codigo == '2':
        return {1: "Joystick: girar a la derecha",
                -1: "Joystick: girar a la izquierda"}.get(valor, "Joystick: parar")
    if codigo == '3':
        return "Poner el radar en modo rastreo"
    if codigo == '4':
        return "Reanudar envío de temperatura/humedad" if valor else "Detener envío de temperatura/humedad"
    if codigo == '5':
        return "Reanudar envío de distancia" if valor else "Detener envío de distancia"
    if codigo == '6':
        return f"Cambiar periodo de distancia a {valor / 1000:g} s"
    if codigo == '7':
        return f"Fijar el radar a {valor}°"
    if codigo == '8':
        return "Calcular la media en el satélite" if valor else "Calcular la media en tierra"
    if codigo == '9':
        return "Reanudar envío de posición" if valor else "Detener envío de posición"
    if codigo == '10':
        return f"Cambiar periodo de posición a {valor / 1000:g} s"
    if codigo == '11':
        return (f"Prueba de checksum: corromper 1 de cada {valor} mensajes" if valor
                else "Prueba de checksum: desactivada")
    if codigo == '12':
        return f"Hacer una foto (id {valor})"
    if codigo == '13':
        return f"Volver a enviar el trozo {valor} de la foto"
    return f"Comando desconocido ({comando})"



def valor_comando(comando):
    """Separa un comando en código y valor numérico (0 si no lleva valor),
    para compararlo con la confirmación del satélite.
    Parámetros: comando (str). Resultado: tupla (código str, valor int)."""
    codigo, _, valor = comando.partition(':')
    return codigo, int(valor) if valor else 0



#  CHECKSUM (punto 6.1) - mismo cálculo que en los Arduinos

def calcular_checksum(texto):
    """Suma de todos los bytes del texto truncada a un byte.
    Parámetros: texto (str). Resultado: int de 0 a 255."""
    return sum(texto.encode('latin-1')) % 256



def anadir_checksum(mensaje):
    """Añade "*HH" (checksum en hexadecimal) al final de un mensaje.
    Parámetros: mensaje (str). Resultado: str con "*HH" al final."""
    return f"{mensaje}*{calcular_checksum(mensaje):02X}"



def verificar_checksum(linea):
    """Comprueba el checksum de una línea y lo separa del mensaje.
    Parámetros: linea (str, con "*HH" al final).
    Resultado: tupla (correcto bool, mensaje sin "*HH")."""
    mensaje, ast, cs = linea.rpartition('*')
    if not ast or len(cs) != 2:
        return False, linea
    try:
        recibido = int(cs, 16)
    except ValueError:
        return False, linea
    return recibido == calcular_checksum(mensaje), mensaje





#  TRAMAS  Satélite -> Tierra


def parsear_trama(linea):
    """Trocea una línea recibida por el puerto serie.
    Parámetros: linea (str).
    Resultado: tupla (código str, lista de campos str); ("", []) si la línea está vacía."""
    partes = linea.strip().split(':')
    if not partes or not partes[0]:
        return "", []
    return partes[0], partes[1:]


def parsear_th(campos):
    """Interpreta los campos de una trama 1:<temp>:<hum>.
    Parámetros: campos (lista de str). Resultado: tupla (temperatura °C, humedad %).
    Lanza ValueError o IndexError si los campos no son válidos."""
    return float(campos[0]), float(campos[1])


def parsear_distancia(campos):
    """Interpreta los campos de una trama 2:<distF>:<distT>:<ang>:<modo>.
    Parámetros: campos (lista de 4 str).
    Resultado: tupla (distF cm, distT cm, ángulo, modo). Lanza ValueError si no cuadra."""
    if len(campos) != 4:
        raise ValueError("La trama de distancia debe tener 4 campos")
    modo = int(campos[3])
    if modo not in (MODO_RASTREO, MODO_MANUAL, MODO_FIJO):
        raise ValueError(f"Modo desconocido: {modo}")
    return float(campos[0]), float(campos[1]), float(campos[2]), modo


def angulo_trasero(angulo_servo):
    """Dirección a la que apunta el sensor trasero.
    Parámetros: angulo_servo (grados, 0-180). Resultado: grados (0-359)."""
    return (angulo_servo + 180) % 360


def parsear_posicion(campos):
    """Interpreta los campos de una trama 7:<x>:<y>:<z>.
    Parámetros: campos (lista de 3 str).
    Resultado: tupla (x, y, z) en metros. Lanza ValueError si no cuadra."""
    if len(campos) != 3:
        raise ValueError("La trama de posición debe tener 3 campos")
    return float(campos[0]), float(campos[1]), float(campos[2])


def parsear_ack(campos):
    """Interpreta los campos de una trama 8:<cod>:<valor>.
    Parámetros: campos (lista de 2 str).
    Resultado: tupla (código str, valor int). Lanza ValueError si no cuadra."""
    if len(campos) != 2:
        raise ValueError("La confirmación debe tener 2 campos")
    return str(int(campos[0])), int(campos[1])


def parsear_latido(campos):
    """Interpreta los campos de una trama 4:<oigo>:<esp> (v4.6).
    Resultado: (el satélite oye a tierra (bool), estado de la ESP32)."""
    if len(campos) != 2:
        raise ValueError("El latido debe tener 2 campos")
    esp = int(campos[1])
    if esp not in (ENLACE_OK, ENLACE_FALLO_IDA, ENLACE_FALLO_TOTAL):
        raise ValueError(f"Estado de la ESP32 desconocido: {esp}")
    return campos[0] == '1', esp


def parsear_estado_enlace(campos):
    """Interpreta los campos de 9:<e> o 14:<e> (v4.6). Resultado: estado (int)."""
    estado = int(campos[0])
    if estado not in TEXTO_ENLACE:
        raise ValueError(f"Estado de enlace desconocido: {estado}")
    return estado


def parsear_foto_info(campos):
    """Interpreta los campos de una trama 11:<bytes>:<trozos>.
    Parámetros: campos (lista de 2 str).
    Resultado: tupla (bytes del JPEG, nº de trozos). Lanza ValueError si no cuadran."""
    if len(campos) != 2:
        raise ValueError("El aviso de foto debe tener 2 campos")
    tamano, trozos = int(campos[0]), int(campos[1])
    if tamano <= 0 or trozos != -(-tamano // TAM_TROZO):    # Redondeo hacia arriba
        raise ValueError("Tamaño y número de trozos no cuadran")
    return tamano, trozos


def parsear_trozo(campos):
    """Interpreta los campos de una trama 12:<n>:<base64>.
    Parámetros: campos (lista de 2 str).
    Resultado: tupla (n int, datos bytes). Lanza ValueError si el base64 no es válido."""
    if len(campos) != 2:
        raise ValueError("El trozo de foto debe tener 2 campos")
    return int(campos[0]), base64.b64decode(campos[1], validate=True)


def parsear_error_foto(campos):
    """Interpreta los campos de una trama 13:<cod>.
    Parámetros: campos (lista de str).
    Resultado: tupla (código int, texto del error)."""
    codigo = int(campos[0])
    return codigo, ERRORES_FOTO.get(codigo, f"error desconocido de la cámara ({codigo})")
