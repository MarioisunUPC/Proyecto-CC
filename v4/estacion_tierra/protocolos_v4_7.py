"""
Protocolo de aplicación entre el satélite y la estación de tierra (v4.7).

NUEVO v4.7: por la RADIO ya no viajan estas líneas sino una trama binaria
cifrada por turno (ver satelite_v4.7.ino), y tierra contesta a cada una
(diálogo: ya no hay protocolo de silencio ni líneas "0:"). El Arduino de
tierra descifra cada trama y la traduce a las líneas de texto de abajo, así
que para el PC todo sigue igual que en la v4.6. El checksum lo comprueba
tierra sobre la trama; las funciones de checksum de abajo se dejan como
referencia.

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
  4:<oigo>:<esp>                  -> Latido doble (v4.6). oigo = 1 si el satélite
                                     oye a tierra, 0 si no (falla la ida).
                                     esp = enlace satélite-ESP32 (ver ENLACE_*)
  5:                              -> Alarma: fallo de un sensor de distancia
  6:<media>                       -> Media de las 10 últimas temperaturas (calculada
                                     en el satélite; se envía justo después del 1:)
  7:<x>:<y>:<z>                   -> Posición simulada del satélite (metros, origen
                                     en el centro de la Tierra)
  8:<cod>:<valor>                 -> Confirmación: el satélite ha ejecutado el
                                     comando <cod> con ese valor (0 si no llevaba)
  9:<e>                           -> Enlace con el satélite (lo genera el Arduino de
                                     tierra, v4.6): 0 bien, 1 falla la ida, 2 total
  10:                             -> Mensaje corrupto descartado por el checksum
                                     (lo genera el Arduino de tierra)
  11:<bytes>:<trozos>             -> Foto hecha: tamaño del JPEG y nº de trozos
  12:<n>:<base64>                 -> Trozo n de la foto (TAM_TROZO bytes en
                                     base64; el último puede ser más corto)
  13:<cod>                        -> Error de la cámara (ver ERRORES_FOTO)
  14:<e>                          -> Enlace satélite-ESP32 (lo genera el Arduino de
                                     tierra, v4.6): 0 bien, 1 falla la ida,
                                     2 total, 3 no se sabe (no llega el satélite)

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
  14:       -> ¿Estás ahí? (la genera el Arduino de tierra, v4.6; el satélite
               no la confirma: contesta en su próximo latido)

Latido doble (v4.6): cada lado pregunta "¿estás ahí?" y el otro manda
siempre su latido con la respuesta. Latido con respuesta -> todo bien;
latido sin respuesta -> falla la IDA; nada -> fallo total. Lo mismo se hace
entre el satélite y la ESP32 de la cámara.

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


#  LIBRERÍAS

import base64






#  CÓDIGOS Y CONSTANTES

#  Códigos de las tramas Satélite -> Tierra 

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
    """Genera el comando para cambiar el periodo de T/H."""
    return f"1:{int(periodo_ms)}"


def cmd_joystick(direccion):
    """Genera el comando de movimiento manual (-1, 0, 1)."""
    return f"2:{int(direccion)}"


def cmd_modo_auto():
    """Genera el comando para activar el barrido automático.
    Parámetros: ninguno. Resultado: str."""
    return "3:"


def cmd_toggle_th(activo):
    """Genera el comando para parar o reanudar el envío de T/H."""
    return f"4:{1 if activo else 0}"


def cmd_toggle_dist(activo):
    """Genera el comando para parar o reanudar el envío de distancia."""
    return f"5:{1 if activo else 0}"


def cmd_periodo_dist(periodo_ms):
    """Genera el comando para cambiar el periodo de distancia."""
    return f"6:{int(periodo_ms)}"


def cmd_angulo_fijo(angulo):
    """Genera el comando para orientar el radar a un ángulo fijo (0-359)."""
    return f"7:{int(round(angulo)) % 360}"


def cmd_origen_media(en_satelite):
    """Genera el comando para elegir dónde se calcula la media de temperatura."""
    return f"8:{1 if en_satelite else 0}"


def cmd_toggle_pos(activo):
    """Genera el comando para parar o reanudar el envío de la posición."""
    return f"9:{1 if activo else 0}"


def cmd_periodo_pos(periodo_ms):
    """Genera el comando para cambiar el periodo de envío de la posición."""
    return f"10:{int(periodo_ms)}"


def cmd_corromper(cada):
    """Genera el comando de prueba del checksum: el satélite altera 1 de cada
    'cada' líneas después de calcular su checksum (0 = desactivado)."""
    return f"11:{int(cada)}"


def cmd_pedir_foto(id_foto):
    """Genera el comando para hacer una foto."""
    return f"12:{int(id_foto)}"


def cmd_reenviar_trozo(n):
    """Genera el comando para que el satélite vuelva a enviar un trozo."""
    return f"13:{int(n)}"


def describir_comando(comando):
    """Descripción legible de un comando, para el registro de eventos."""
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
    para compararlo con la confirmación del satélite."""
    codigo, _, valor = comando.partition(':')
    return codigo, int(valor) if valor else 0



#  CHECKSUM (punto 6.1) - mismo cálculo que en los Arduinos

def calcular_checksum(texto):
    """Suma de todos los bytes del texto truncada a un byte."""
    return sum(texto.encode('latin-1')) % 256



def anadir_checksum(mensaje):
    """Añade "*HH" (checksum en hexadecimal) al final de un mensaje."""
    return f"{mensaje}*{calcular_checksum(mensaje):02X}"



def verificar_checksum(linea):
    """Comprueba el checksum de una línea y lo separa del mensaje."""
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
    """Trocea una línea recibida por el puerto serie."""
    partes = linea.strip().split(':')
    if not partes or not partes[0]:
        return "", []
    return partes[0], partes[1:]


def parsear_th(campos):
    """Interpreta los campos de una trama 1:<temp>:<hum>."""
    return float(campos[0]), float(campos[1])


def parsear_distancia(campos):
    """Interpreta los campos de una trama 2:<distF>:<distT>:<ang>:<modo>."""
    if len(campos) != 4:
        raise ValueError("La trama de distancia debe tener 4 campos")
    modo = int(campos[3])
    if modo not in (MODO_RASTREO, MODO_MANUAL, MODO_FIJO):
        raise ValueError(f"Modo desconocido: {modo}")
    return float(campos[0]), float(campos[1]), float(campos[2]), modo


def angulo_trasero(angulo_servo):
    """Dirección a la que apunta el sensor trasero."""
    return (angulo_servo + 180) % 360


def parsear_posicion(campos):
    """Interpreta los campos de una trama 7:<x>:<y>:<z>."""
    if len(campos) != 3:
        raise ValueError("La trama de posición debe tener 3 campos")
    return float(campos[0]), float(campos[1]), float(campos[2])


def parsear_ack(campos):
    """Interpreta los campos de una trama 8:<cod>:<valor>."""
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
    """Interpreta los campos de una trama 11:<bytes>:<trozos>."""
    if len(campos) != 2:
        raise ValueError("El aviso de foto debe tener 2 campos")
    tamano, trozos = int(campos[0]), int(campos[1])
    if tamano <= 0 or trozos != -(-tamano // TAM_TROZO):    # Redondeo hacia arriba
        raise ValueError("Tamaño y número de trozos no cuadran")
    return tamano, trozos


def parsear_trozo(campos):
    """Interpreta los campos de una trama 12:<n>:<base64>."""
    if len(campos) != 2:
        raise ValueError("El trozo de foto debe tener 2 campos")
    return int(campos[0]), base64.b64decode(campos[1], validate=True)


def parsear_error_foto(campos):
    """Interpreta los campos de una trama 13:<cod>."""
    codigo = int(campos[0])
    return codigo, ERRORES_FOTO.get(codigo, f"error desconocido de la cámara ({codigo})")
