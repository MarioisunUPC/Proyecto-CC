"""
Registro de eventos de la estación de tierra (punto 6.4) - v4.0.

Cada evento se guarda como una línea del fichero de texto:

    AAAA-MM-DD HH:MM:SS;TIPO;Descripción

TIPO es uno de:
    COMANDO      -> Comandos que envía la estación de tierra al satélite
    ALARMA       -> Alarmas (sensores, comunicación, mensaje corrupto, temperatura...)
    OBSERVACION  -> Observaciones escritas por el usuario
    FOTO         -> Fotos de la cámara recibidas (nuevo en v4.0)

El fichero se abre en modo "añadir", así que los eventos no se pierden al
cerrar la aplicación.
"""










# ==================================================================
#  LIBRERÍAS Y CONSTANTES
# ==================================================================

import os
from datetime import datetime


COMANDO = "COMANDO"
ALARMA = "ALARMA"
OBSERVACION = "OBSERVACION"
FOTO = "FOTO"
TIPOS = (COMANDO, ALARMA, OBSERVACION, FOTO)

SEPARADOR = ';'
FORMATO_FECHA = "%Y-%m-%d %H:%M:%S"










# ==================================================================
#  ESCRITURA
# ==================================================================


def formatear_evento(momento, tipo, descripcion):
    """Convierte un evento en la línea de texto que se guarda en el fichero.
    Quita de la descripción los ';' y saltos de línea para no romper el formato.
    Parámetros: momento (datetime), tipo (str de TIPOS), descripcion (str).
    Resultado: str (sin '\\n')."""
    limpia = str(descripcion).replace(SEPARADOR, ',').replace('\n', ' ').strip()
    return f"{momento.strftime(FORMATO_FECHA)}{SEPARADOR}{tipo}{SEPARADOR}{limpia}"



def registrar(fichero, tipo, descripcion, momento=None):
    """Añade un evento al final del fichero de registro.
    Parámetros: fichero (ruta), tipo (str de TIPOS), descripcion (str),
      momento (datetime; si no se da, la hora actual).
    Resultado: la línea guardada (str).
    Lanza ValueError si el tipo no es válido."""
    if tipo not in TIPOS:
        raise ValueError(f"Tipo de evento desconocido: {tipo}")
    linea = formatear_evento(momento or datetime.now(), tipo, descripcion)
    with open(fichero, 'a', encoding='utf-8') as f:
        f.write(linea + '\n')
    return linea










# ==================================================================
#  LECTURA
# ==================================================================


def parsear_evento(linea):
    """Interpreta una línea del fichero de registro.
    Parámetros: linea (str).
    Resultado: dict con 'momento' (datetime), 'tipo' y 'descripcion',
      o None si la línea no tiene el formato correcto."""
    partes = linea.rstrip('\n').split(SEPARADOR, 2)
    if len(partes) != 3:
        return None
    try:
        momento = datetime.strptime(partes[0], FORMATO_FECHA)
    except ValueError:
        return None
    if partes[1] not in TIPOS:
        return None
    return {'momento': momento, 'tipo': partes[1], 'descripcion': partes[2]}



def leer_eventos(fichero):
    """Lee todos los eventos del fichero (las líneas mal formadas se ignoran).
    Parámetros: fichero (ruta).
    Resultado: lista de dicts (ver parsear_evento), en el orden del fichero.
      Lista vacía si el fichero aún no existe."""
    if not os.path.exists(fichero):
        return []
    eventos = []
    with open(fichero, encoding='utf-8') as f:
        for linea in f:
            evento = parsear_evento(linea)
            if evento:
                eventos.append(evento)
    return eventos










# ==================================================================
#  FILTROS
# ==================================================================


def filtrar(eventos, dia=None, desde=None, hasta=None, tipo=None):
    """Filtra una lista de eventos. Los filtros que valen None no se aplican.
    Parámetros: eventos (lista de dicts), dia (date), desde / hasta (time,
      ambos incluidos), tipo (str de TIPOS).
    Resultado: lista de dicts que cumplen todos los filtros."""
    resultado = []
    for e in eventos:
        if dia is not None and e['momento'].date() != dia:
            continue
        if desde is not None and e['momento'].time() < desde:
            continue
        if hasta is not None and e['momento'].time() > hasta:
            continue
        if tipo is not None and e['tipo'] != tipo:
            continue
        resultado.append(e)
    return resultado
