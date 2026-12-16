"""
Protocolo de aplicación entre el satélite y la estación de tierra (v4.0).

Cada mensaje es una línea de texto terminada en '\\n'. Los campos se separan
con ':' y el primero es siempre el código que indica el tipo de mensaje.

Tramas Satélite -> Tierra:
  0:                              -> El satélite está en silencio (paso 2 del
                                     envío de comandos, ver abajo)
  1:<temp>:<hum>                  -> Temperatura (°C) y humedad (%)
  2:<distF>:<distT>:<ang>:<modo>  -> Distancias (cm) del sensor frontal y trasero.
                                     -1 = sin eco, -2 = envío de distancia parado.
                                     ang = ángulo del servo (0-180); el sensor
                                     trasero apunta a ang + 180.
                                     modo: 0 = rastreo, 1 = manual, 2 = fijo
  3:                              -> Alarma: fallo del sensor DHT11
  4:                              -> Latido (el satélite sigue vivo)
  5:                              -> Alarma: fallo de un sensor de distancia
  6:<media>                       -> Media de las 10 últimas temperaturas (calculada
                                     en el satélite; se envía justo después del 1:)
  7:<x>:<y>:<z>                   -> Posición simulada del satélite (metros, origen
                                     en el centro de la Tierra)
  8:<cod>:<valor>                 -> Confirmación: el satélite ha ejecutado el
                                     comando <cod> con ese valor (0 si no llevaba)
  9:<0|1>                         -> Estado del enlace (lo genera el Arduino de tierra):
                                     1 = fallo de comunicación, 0 = recuperado
  10:                             -> Mensaje corrupto descartado por el checksum
                                     (lo genera el Arduino de tierra)
  11:<bytes>:<trozos>             -> Foto hecha: tamaño del JPEG y nº de trozos
  12:<n>:<base64>                 -> Trozo n de la foto (TAM_TROZO bytes en
                                     base64; el último puede ser más corto)
  13:<cod>                        -> Error de la cámara (ver ERRORES_FOTO)

Tramas Tierra -> Satélite:
  0:        -> Petición de silencio (la genera el Arduino de tierra)
  1:<ms>    -> Periodo de envío de T/H en milisegundos (1000-60000)
  2:<dir>   -> Joystick: -1, 0, 1 (lo genera el Arduino de tierra)
  3:        -> Volver a modo rastreo (barrido automático)
  4:<0|1>   -> Parar (0) o reanudar (1) el envío de T/H
  5:<0|1>   -> Parar (0) o reanudar (1) el envío de distancia
  6:<ms>    -> Periodo de envío de distancia en milisegundos (50-5000)
  7:<ang>   -> Orientar el radar hacia un ángulo fijo (0-359)
  8:<0|1>   -> Dónde se calcula la media: 0 = tierra, 1 = satélite
  9:<0|1>   -> Parar (0) o reanudar (1) el envío de la posición
  10:<ms>   -> Periodo de envío de la posición en milisegundos (500-10000)
  11:<n>    -> Prueba de checksum: el satélite corrompe 1 de cada n líneas (0 = no)
  12:<id>   -> Hacer una foto (id 1-255; un id repetido no repite la foto)
  13:<n>    -> Volver a enviar el trozo n de la foto

Checksum (punto 6.1): por radio cada línea lleva al final "*HH", la suma de
todos sus bytes truncada a un byte, en 2 cifras hexadecimales
(p. ej. "1:23.4:45.0*33"). Lo añaden y comprueban los Arduinos; al PC las
líneas llegan ya comprobadas y sin el "*HH". Las funciones de checksum de
este módulo hacen el mismo cálculo (sirven para los tests y como referencia).

Envío de comandos (lo hace el Arduino de tierra; la interfaz solo manda
el comando una vez y espera la confirmación):
  1) Tierra repite "0:" hasta que el satélite lo oye.
  2) El satélite deja de transmitir y contesta "0:".
  3) Tierra envía el comando con el canal libre.
  4) El satélite lo ejecuta, contesta 8:<cod>:<valor> y vuelve a transmitir.

Todos los comandos fijan un estado (no son "toggles"): recibirlos dos veces
no cambia el resultado, lo que permite repetirlos por si se pierde alguno.
"""










# ==================================================================
#  LIBRERÍAS
# ==================================================================

import base64










# ==================================================================
#  CÓDIGOS Y CONSTANTES
# ==================================================================


# ---------------- Códigos de las tramas Satélite -> Tierra ----------------

SILENCIO = '0'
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



# ---------------------- Valores especiales de distancia --------------------

SIN_ECO = -1
DIST_PARADA = -2



# ------------------------------ Modos del radar ----------------------------

MODO_RASTREO, MODO_MANUAL, MODO_FIJO = 0, 1, 2



# --------------------------------- Cámara ----------------------------------

TAM_TROZO = 45                 # Bytes de foto por trozo (igual que camara_v4.0.ino)

ERRORES_FOTO = {
    1: "la cámara no ha podido hacer la foto",
    2: "la ESP32 no tiene memoria para la foto",
    3: "la ESP32 no tiene ese trozo de la foto",
    9: "la ESP32 no contesta al satélite",
}










# ==================================================================
#  COMANDOS  Tierra -> Satélite
# ==================================================================


def cmd_periodo_th(periodo_ms):
    """Genera el comando para cambiar el periodo de T/H.
    Parámetros: periodo_ms (int) en milisegundos. Resultado: str."""
    return f"1:{int(periodo_ms)}"



def cmd_joystick(direccion):
    """Genera el comando de movimiento manual (-1, 0, 1).
    Parámetros: direccion (int). Resultado: str."""
    return f"2:{int(direccion)}"



def cmd_modo_auto():
    """Genera el comando para activar el barrido automático.
    Parámetros: ninguno. Resultado: str."""
    return "3:"



def cmd_toggle_th(activo):
    """Genera el comando para parar o reanudar el envío de T/H.
    Parámetros: activo (bool). Resultado: str."""
    return f"4:{1 if activo else 0}"



def cmd_toggle_dist(activo):
    """Genera el comando para parar o reanudar el envío de distancia.
    Parámetros: activo (bool). Resultado: str."""
    return f"5:{1 if activo else 0}"



def cmd_periodo_dist(periodo_ms):
    """Genera el comando para cambiar el periodo de distancia.
    Parámetros: periodo_ms (int) en milisegundos. Resultado: str."""
    return f"6:{int(periodo_ms)}"



def cmd_angulo_fijo(angulo):
    """Genera el comando para orientar el radar a un ángulo fijo (0-359).
    Parámetros: angulo (int/float, se normaliza a 0-359). Resultado: str."""
    return f"7:{int(round(angulo)) % 360}"



def cmd_origen_media(en_satelite):
    """Genera el comando para elegir dónde se calcula la media de temperatura.
    Parámetros: en_satelite (bool). Resultado: str."""
    return f"8:{1 if en_satelite else 0}"



def cmd_toggle_pos(activo):
    """Genera el comando para parar o reanudar el envío de la posición.
    Parámetros: activo (bool). Resultado: str."""
    return f"9:{1 if activo else 0}"



def cmd_periodo_pos(periodo_ms):
    """Genera el comando para cambiar el periodo de envío de la posición.
    Parámetros: periodo_ms (int) en milisegundos. Resultado: str."""
    return f"10:{int(periodo_ms)}"



def cmd_corromper(cada):
    """Genera el comando de prueba del checksum: el satélite altera 1 de cada
    'cada' líneas después de calcular su checksum (0 = desactivado).
    Parámetros: cada (int >= 0). Resultado: str."""
    return f"11:{int(cada)}"



def cmd_pedir_foto(id_foto):
    """Genera el comando para hacer una foto.
    Parámetros: id_foto (int 1-255; cada foto nueva lleva un id distinto).
    Resultado: str."""
    return f"12:{int(id_foto)}"



def cmd_reenviar_trozo(n):
    """Genera el comando para que el satélite vuelva a enviar un trozo.
    Parámetros: n (int, número de trozo). Resultado: str."""
    return f"13:{int(n)}"



def describir_comando(comando):
    """Descripción legible de un comando, para el registro de eventos.
    Parámetros: comando (str, p. ej. "4:0"). Resultado: str."""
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
    Parámetros: comando (str, p. ej. "6:200"). Resultado: tupla (codigo_str, int)."""
    codigo, _, valor = comando.partition(':')
    return codigo, int(valor) if valor else 0










# ==================================================================
#  CHECKSUM (punto 6.1) - mismo cálculo que en los Arduinos
# ==================================================================


def calcular_checksum(texto):
    """Suma de todos los bytes del texto truncada a un byte.
    Parámetros: texto (str). Resultado: int 0-255."""
    return sum(texto.encode('latin-1')) % 256



def anadir_checksum(mensaje):
    """Añade "*HH" (checksum en hexadecimal) al final de un mensaje.
    Parámetros: mensaje (str). Resultado: str."""
    return f"{mensaje}*{calcular_checksum(mensaje):02X}"



def verificar_checksum(linea):
    """Comprueba el checksum de una línea y lo separa del mensaje.
    Parámetros: linea (str, p. ej. "1:23.4:45.0*33").
    Resultado: tupla (correcto: bool, mensaje: str sin el "*HH")."""
    mensaje, ast, cs = linea.rpartition('*')
    if not ast or len(cs) != 2:
        return False, linea
    try:
        recibido = int(cs, 16)
    except ValueError:
        return False, linea
    return recibido == calcular_checksum(mensaje), mensaje










# ==================================================================
#  TRAMAS  Satélite -> Tierra
# ==================================================================


def parsear_trama(linea):
    """Trocea una línea recibida por el puerto serie.
    Parámetros: linea (str).
    Resultado: tupla (codigo_str, lista_campos_str). ("", []) si está vacía."""
    partes = linea.strip().split(':')
    if not partes or not partes[0]:
        return "", []
    return partes[0], partes[1:]



def parsear_th(campos):
    """Interpreta los campos de una trama 1:<temp>:<hum>.
    Parámetros: campos (lista de str).
    Resultado: tupla (temperatura, humedad) en float.
    Lanza ValueError/IndexError si la trama está mal formada."""
    return float(campos[0]), float(campos[1])



def parsear_distancia(campos):
    """Interpreta los campos de una trama 2:<distF>:<distT>:<ang>:<modo>.
    Parámetros: campos (lista de str).
    Resultado: tupla (dist_frontal, dist_trasera, angulo_servo, modo).
    Lanza ValueError/IndexError si la trama está mal formada."""
    if len(campos) != 4:
        raise ValueError("La trama de distancia debe tener 4 campos")
    modo = int(campos[3])
    if modo not in (MODO_RASTREO, MODO_MANUAL, MODO_FIJO):
        raise ValueError(f"Modo desconocido: {modo}")
    return float(campos[0]), float(campos[1]), float(campos[2]), modo



def angulo_trasero(angulo_servo):
    """Dirección a la que apunta el sensor trasero.
    Parámetros: angulo_servo (grados 0-180). Resultado: grados 0-359."""
    return (angulo_servo + 180) % 360



def parsear_posicion(campos):
    """Interpreta los campos de una trama 7:<x>:<y>:<z>.
    Parámetros: campos (lista de str).
    Resultado: tupla (x, y, z) en metros (float).
    Lanza ValueError/IndexError si la trama está mal formada."""
    if len(campos) != 3:
        raise ValueError("La trama de posición debe tener 3 campos")
    return float(campos[0]), float(campos[1]), float(campos[2])



def parsear_ack(campos):
    """Interpreta los campos de una trama 8:<cod>:<valor>.
    Parámetros: campos (lista de str).
    Resultado: tupla (codigo_str, valor_int).
    Lanza ValueError/IndexError si la trama está mal formada."""
    if len(campos) != 2:
        raise ValueError("La confirmación debe tener 2 campos")
    return str(int(campos[0])), int(campos[1])



def parsear_foto_info(campos):
    """Interpreta los campos de una trama 11:<bytes>:<trozos>.
    Parámetros: campos (lista de str).
    Resultado: tupla (tamano_bytes, num_trozos) en int.
    Lanza ValueError/IndexError si la trama está mal formada."""
    if len(campos) != 2:
        raise ValueError("El aviso de foto debe tener 2 campos")
    tamano, trozos = int(campos[0]), int(campos[1])
    if tamano <= 0 or trozos != -(-tamano // TAM_TROZO):    # Redondeo hacia arriba
        raise ValueError("Tamaño y número de trozos no cuadran")
    return tamano, trozos



def parsear_trozo(campos):
    """Interpreta los campos de una trama 12:<n>:<base64>.
    Parámetros: campos (lista de str).
    Resultado: tupla (n, datos) con n int y datos bytes.
    Lanza ValueError/IndexError si la trama está mal formada
    (binascii.Error, que lanza b64decode, es un tipo de ValueError)."""
    if len(campos) != 2:
        raise ValueError("El trozo de foto debe tener 2 campos")
    return int(campos[0]), base64.b64decode(campos[1], validate=True)



def parsear_error_foto(campos):
    """Interpreta los campos de una trama 13:<cod>.
    Parámetros: campos (lista de str).
    Resultado: tupla (codigo_int, descripcion_str)."""
    codigo = int(campos[0])
    return codigo, ERRORES_FOTO.get(codigo, f"error desconocido de la cámara ({codigo})")
