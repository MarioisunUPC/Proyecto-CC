"""
 ESTACIÓN DE TIERRA - Versión 4.7

 Interfaz gráfica que recibe los datos del satélite (a través del
 Arduino de tierra) y le envía comandos.

 - NUEVO v4.0 - Interfaz por vistas y tres temas de color: un menú lateral elige qué se ve y
   solo aparecen su gráfica, sus datos y sus botones. Las alarmas y las
   observaciones están siempre a la vista. El tema se elige arriba
   (colores en tema_v4_7.py).
 - Gráfica de temperatura, humedad y media de las 10 últimas.
 - Radar de 360º.
 - Órbita del satélite en 3D (punto 6.2): se gira arrastrando con el ratón.
 - Alarmas: sensores, comunicación, temperatura alta.
 - Comandos: se envían UNA vez al Arduino de tierra, que se encarga de
   hacerlos llegar al satélite (en su respuesta a cada trama, ver protocolos_v4_7.py).
   La interfaz espera la confirmación 8:<cod>:<valor> y avisa si no llega.
 - Checksum (6.1): lo comprueba el Arduino de tierra; la interfaz cuenta
   los mensajes corruptos descartados (aviso 10:) y permite activar la
   prueba de corrupción en el satélite.
 - Registro de eventos (6.4): comandos, alarmas, observaciones y fotos se
   guardan en eventos.txt (ver registro_v4_7.py) y se consultan con filtros
   por día, hora y tipo en la vista "Registro".
 - NUEVO v4.0 - Cámara: el botón "Pedir foto" hace que la ESP32 del
   satélite haga una foto, que llega en trozos junto con la telemetría.
   El visor la va pintando de arriba abajo con los píxeles reales según
   llegan, y el mosaico de debajo muestra qué trozos han llegado (verde),
   faltan (gris) o se han vuelto a pedir (naranja). Los trozos perdidos
   se piden otra vez. No se puede pedir otra foto hasta que acaba la
   anterior. Las fotos se guardan en la carpeta "fotos".
 - NUEVO v4.0 - El USB con el Arduino de tierra va a 115200 baudios.
 - NUEVO v4.6 - Latido doble: en el menú de la izquierda, "ENLACES" enseña el
   estado del enlace con el satélite y con la ESP32 de la cámara (verde = bien,
   naranja = falla la ida, rojo = no llega nada, gris = no se sabe). El punto
   de al lado se enciende con cada latido. Los cambios se apuntan en el registro.
 - NUEVO v4.6 - Nitidez: en Windows con la escala de pantalla al 125 % o 150 %
   la ventana salía borrosa (Windows la estiraba como una foto). Ahora el
   programa avisa a Windows de que sabe dibujarse a la resolución real y
   agranda él mismo las medidas en píxeles (ver ESCALA).
 - NUEVO v4.6 - El tema elegido se guarda en tema_guardado.txt y se vuelve a
   poner al abrir el programa.
 - NUEVO v4.7 - Por debajo cambia todo el enlace (motor v5.0): por radio viaja
   UNA trama binaria cifrada por turno y tierra contesta a cada una (diálogo,
   sin protocolo de silencio). El Arduino de tierra la descifra y la traduce
   a las mismas líneas de texto de la v4.6, así que esta interfaz funciona
   igual. Solo cambia el tamaño de los trozos de foto (80 bytes), y las fotos
   llegan bastante más rápido.

 Nombres de los módulos: los que se importan llevan "_v4_7" y no "v4.7"
 porque Python no deja importar un fichero con un punto en el nombre.

"""


#  LIBRERÍAS

import ctypes
import os
import random
import time
import tkinter as tk
from datetime import date, datetime
from tkinter import messagebox

import numpy as np
import serial
from matplotlib.backends.backend_tkagg import FigureCanvasTkAgg
from matplotlib.figure import Figure

try:
    from PIL import Image, ImageTk
except ImportError:
    raise SystemExit("Falta la librería Pillow. Instálala con:  pip install pillow")

import protocolos_v4_7 as P
import registro_v4_7 as R
from cola_circular_v4_7 import CircularQueue
from foto_v4_7 import FotoEnTrozos
from tema_v4_7 import TEMAS, TEMA_INICIAL


#  NITIDEZ EN WINDOWS (v4.6)
# Sin esto, con la escala de pantalla de Windows al 125 % o 150 %, Windows
# dibuja la ventana a tamaño pequeño y la estira: se ve borrosa. Con esto el
# programa se dibuja a la resolución real. Tiene que ir ANTES de crear
# cualquier ventana. En Linux o Mac no existe y no hace falta.
try:
    ctypes.windll.shcore.SetProcessDpiAwareness(1)
except (AttributeError, OSError):
    try:
        ctypes.windll.user32.SetProcessDPIAware()    # Windows antiguos
    except (AttributeError, OSError):
        pass


#  CONFIGURACIÓN

#  Puerto serie 

PUERTO = 'COM7'
BAUDIOS = 115200         # Igual que BAUDIOS_PC en tierra_v4.7.ino



#  Temperatura y humedad 

MAX_PUNTOS = 60          # Puntos que se ven en la gráfica de temperatura
N_MEDIA = 10             # Temperaturas que se usan para la media



#  Radar 

DIST_MAX = 70            # Radio máximo del radar (cm)
MEMORIA_RADAR = 5        # Segundos que un punto se queda en el radar
SALTO_MAX = 0            # Si dos puntos están a más grados, no se unen con línea



#  Órbita 

R_TIERRA_KM = 6371       # Radio de la Tierra (km) para dibujarla
LIM_ORBITA_KM = 7500     # Límite inicial de los ejes de la gráfica de órbita
MAX_PUNTOS_ORBITA = 300  # Posiciones que se guardan en la gráfica



#  Comandos 

TIMEOUT_CMD = 12         # Segundos sin confirmación -> "SIN CONFIRMAR"



#  Registro de eventos 

# Fichero de texto junto a este programa (no se borra al cerrar)
CARPETA = os.path.dirname(os.path.abspath(__file__))
FICHERO_EVENTOS = os.path.join(CARPETA, "eventos.txt")



#  Tema (v4.6) 

FICHERO_TEMA = os.path.join(CARPETA, "tema_guardado.txt")   # Último tema elegido


def leer_tema_guardado():
    """Lee el tema que se eligió la última vez (o TEMA_INICIAL si no hay).
    Parámetros: ninguno. Resultado: nombre del tema (clave de TEMAS)."""
    try:
        with open(FICHERO_TEMA, encoding='utf-8') as f:
            nombre = f.read().strip()
    except OSError:
        return TEMA_INICIAL
    if nombre in TEMAS:
        return nombre
    return TEMA_INICIAL


def guardar_tema(nombre):
    """Apunta el tema elegido para la próxima vez.
    Parámetros: nombre (clave de TEMAS). Resultado: ninguno."""
    try:
        with open(FICHERO_TEMA, 'w', encoding='utf-8') as f:
            f.write(nombre)
    except OSError as e:
        print("No se ha podido guardar el tema:", e)


tema_actual = leer_tema_guardado()
C = dict(TEMAS[tema_actual])     # Colores en uso (los cambia el desplegable)



#  Cámara 

CARPETA_FOTOS = os.path.join(CARPETA, "fotos")   # Donde se guardan las fotos completas
ANCHO_VISOR, ALTO_VISOR = 480, 360               # Tamaño del visor (píxeles)
COLUMNAS_MOSAICO = 48                            # Casillas por fila del mosaico de trozos
ALTO_CASILLA = 7                                 # Alto de cada casilla (píxeles)

TIMEOUT_AVISO_FOTO = 20  # Segundos esperando "foto hecha" -> error
TIMEOUT_TROZOS = 40      # Segundos sin recibir ningún trozo -> foto incompleta
ESPERA_HUECOS = 3        # Segundos sin trozos para dar por acabado el envío en orden
REPETIR_PETICION = 8     # Segundos antes de volver a pedir el mismo trozo perdido
TROZOS_DETRAS = 3        # Un hueco con estos trozos ya llegados detrás se da por perdido






#  VARIABLES GLOBALES

#  Temperatura y humedad 
tiempos, temps, hums, medias = [], [], [], []
cola_temps = CircularQueue(N_MEDIA)
t0 = time.time()
ultimo_dato_th = time.time()



#  Radar 
radar = np.full(360, np.nan)   # Distancia medida en cada grado (NaN = nada)
radar_t = np.zeros(360)        # Momento en que se midió cada grado
angulo = 90                    # Ángulo actual del servo



#  Órbita 
orb_x, orb_y, orb_z = [], [], []   # Posiciones recibidas del satélite (km)



#  Vistas 
vista_actual = 'th'            # Vista que se está viendo
vistas = {}                    # Nombre -> marco de la vista
botones_menu = {}              # Nombre -> botón del menú lateral



#  Estado de los controles 
th_activo = True
dist_activo = True
pos_activo = True
media_en_satelite = False
periodo_th = 3.0
umbral = 30.0
medias_altas = 0               # Medias seguidas por encima del umbral



#  Comandos 
comandos_pendientes = {}       # Código -> [comando, momento de envío]


#  Alarmas y checksum 
estado_alarmas = {}            # Nombre de alarma -> activa (para registrar solo los cambios)
estado_enlaces = {}            # v4.6: nombre del enlace -> estado (P.ENLACE_*)
num_corruptos = 0              # Mensajes descartados por checksum


#  Cámara 
FOTO_LIBRE, FOTO_ESPERANDO, FOTO_RECIBIENDO = 0, 1, 2
estado_foto = FOTO_LIBRE
foto = None                    # FotoEnTrozos que se está recibiendo
id_foto = random.randint(1, 255)   # Al azar: así no coincide con el de una ejecución anterior
t_inicio_foto = 0              # Cuándo se pidió la foto
t_ultimo_trozo = 0             # Cuándo llegó el último trozo
trozo_pedido = None            # Trozo perdido que se ha vuelto a pedir
t_peticion_trozo = 0
casillas_mosaico = []          # Rectángulos del mosaico (uno por trozo)
imagen_visor = None            # Imagen del visor (Tkinter la borra si no se guarda)



#  FUNCIONES DE COMUNICACIÓN

def enviar(comando):
    """Envía un comando al Arduino de tierra y lo deja pendiente de
    confirmación. El Arduino de tierra lo mete en su respuesta a cada trama
    del satélite (diálogo por turnos) hasta que el satélite lo confirma.
    Parámetros: comando (str, p. ej. "4:0"). Resultado: ninguno."""
    codigo, _ = P.valor_comando(comando)
    comandos_pendientes[codigo] = [comando, time.time()]
    try:
        ser.write((comando + '\n').encode())
    except serial.SerialException:
        poner_enlace(lbl_enlace_sat, "Satélite", P.ENLACE_FALLO_TOTAL)
    lbl_cmd.config(text=f"Comando {comando}: enviando...", bg=C['aviso'])
    registrar_evento(R.COMANDO, f"{P.describir_comando(comando)}  [{comando}]")


def revisar_comandos():
    """Avisa de los comandos que no se han confirmado en TIMEOUT_CMD
    segundos. Se vuelve a llamar a sí misma cada 500 ms.
    Parámetros: ninguno. Resultado: ninguno."""
    ahora = time.time()
    for codigo, (comando, t_envio) in list(comandos_pendientes.items()):
        if ahora - t_envio > TIMEOUT_CMD:
            del comandos_pendientes[codigo]
            lbl_cmd.config(text=f"Comando {comando}: SIN CONFIRMAR", bg=C['fallo'])
            registrar_evento(R.ALARMA, f"Comando sin confirmar por el satélite: "
                                       f"{P.describir_comando(comando)}  [{comando}]")
    ventana.after(500, revisar_comandos)


def confirmar_comando(codigo, valor):
    """Procesa una confirmación del satélite: si coincide con el comando
    pendiente de ese código, se marca como confirmado.
    Parámetros: codigo (str), valor (int). Resultado: ninguno."""
    # El joystick lo envía el Arduino de tierra, no la interfaz: se registra
    # aquí, cuando el satélite confirma que lo ha recibido
    if codigo == '2':
        comando_joy = P.cmd_joystick(valor)
        registrar_evento(R.COMANDO, f"{P.describir_comando(comando_joy)}  [{comando_joy}]")

    pendiente = comandos_pendientes.get(codigo)
    if pendiente and P.valor_comando(pendiente[0])[1] == valor:
        del comandos_pendientes[codigo]
        lbl_cmd.config(text=f"Comando {pendiente[0]}: confirmado", bg=C['ok'])


def leer_puerto():
    """Lee todas las líneas que hayan llegado, las procesa y redibuja.
    Se vuelve a llamar a sí misma cada 100 ms.
    Parámetros: ninguno. Resultado: ninguno."""
    try:
        while ser.in_waiting > 0:
            linea = ser.readline().decode('utf-8', errors='ignore').strip()
            if linea:
                procesar_linea(linea)
    except serial.SerialException:
        poner_enlace(lbl_enlace_sat, "Satélite", P.ENLACE_FALLO_TOTAL)

    # Si hace rato que no llegan datos de T/H, dejamos un hueco en la gráfica
    if th_activo and time.time() - ultimo_dato_th > max(5, 1.5 * periodo_th):
        anadir_hueco()

    dibujar()
    ventana.after(100, leer_puerto)



def procesar_linea(linea):
    """Interpreta una trama recibida según su código (ver protocolos_v4_7.py).
    Parámetros: linea (str, sin el '\n'). Resultado: ninguno."""
    global angulo, ultimo_dato_th
    codigo, campos = P.parsear_trama(linea)
    try:

        # ---- 0: silencio (solo v4.6; en la v4.7 el Arduino de tierra ya no lo envía) ----
        if codigo == P.SILENCIO:
            if comandos_pendientes:
                lbl_cmd.config(text="Satélite en silencio: enviando comando...",
                               bg=C['aviso'])


        # ---- 1: temperatura y humedad ----
        elif codigo == P.TH:
            t, h = P.parsear_th(campos)
            cola_temps.push(t)
            if media_en_satelite:
                media = np.nan                  # Llegará después en la trama 6
            else:
                media = cola_temps.mean()
                comprobar_umbral(media)
            anadir_punto(t, h, media)
            ultimo_dato_th = time.time()
            lbl_temp.config(text=f"{t:.1f} °C")
            lbl_hum.config(text=f"{h:.1f} %")
            poner_alarma(lbl_alarma_th, False, "Sensor T/H")


        # ---- 2: distancias del radar ----
        elif codigo == P.DISTANCIA:
            d_front, d_tras, angulo, modo = P.parsear_distancia(campos)
            lbl_angulo.config(text=f"{angulo:.0f}°")
            lbl_modo.config(text=["RASTREO", "MANUAL", "FIJO"][modo])
            if d_front == P.DIST_PARADA:
                lbl_dist.config(text="parada")
            else:
                guardar_distancia(d_front, angulo)
                guardar_distancia(d_tras, P.angulo_trasero(angulo))
                lbl_dist.config(text=" / ".join(f"{d:.0f}" if d >= 0 else "--" for d in (d_front, d_tras)) + " cm")
                if d_front >= 0 or d_tras >= 0:
                    poner_alarma(lbl_alarma_dist, False, "Sensor distancia")


        # ---- 3: fallo del DHT11 ----
        elif codigo == P.FALLO_TH:
            poner_alarma(lbl_alarma_th, True, "Sensor T/H")
            anadir_hueco()


        # ---- 4: latido doble del satélite (v4.6) ----
        elif codigo == P.LATIDO:
            _, estado_esp = P.parsear_latido(campos)
            latir(lbl_latido_sat)
            if estado_esp != P.ENLACE_FALLO_TOTAL:     # Ha llegado el latido de la ESP32
                latir(lbl_latido_esp)


        # ---- 5: fallo de un sensor de distancia ----
        elif codigo == P.FALLO_DIST:
            poner_alarma(lbl_alarma_dist, True, "Sensor distancia")


        # ---- 6: media calculada en el satélite ----
        elif codigo == P.MEDIA_SAT:
            if media_en_satelite and medias and np.isnan(medias[-1]):
                media = float(campos[0])
                medias[-1] = media
                comprobar_umbral(media)


        # ---- 7: posición del satélite ----
        elif codigo == P.POSICION:
            guardar_posicion(*P.parsear_posicion(campos))


        # ---- 8: confirmación de un comando ----
        elif codigo == P.ACK:
            confirmar_comando(*P.parsear_ack(campos))


        # ---- 9: enlace con el satélite (lo envía el Arduino de tierra, v4.6) ----
        elif codigo == P.ESTADO_ENLACE:
            poner_enlace(lbl_enlace_sat, "Satélite", P.parsear_estado_enlace(campos))


        # ---- 14: enlace satélite-ESP32 (lo envía el Arduino de tierra, v4.6) ----
        elif codigo == P.ESTADO_CAMARA:
            poner_enlace(lbl_enlace_esp, "ESP32", P.parsear_estado_enlace(campos))


        # ---- 10: mensaje corrupto descartado (checksum incorrecto) ----
        elif codigo == P.MSG_CORRUPTO:
            mensaje_corrupto()


        # ---- 11: la cámara ha hecho la foto ----
        elif codigo == P.FOTO_INFO:
            recibir_aviso_foto(*P.parsear_foto_info(campos))


        # ---- 12: trozo de la foto ----
        elif codigo == P.FOTO_TROZO:
            recibir_trozo(*P.parsear_trozo(campos))


        # ---- 13: error de la cámara ----
        elif codigo == P.FOTO_ERROR:
            if estado_foto != FOTO_LIBRE:
                fallo_foto("Error de la cámara: " + P.parsear_error_foto(campos)[1])

    except (ValueError, IndexError):
        pass                                    # Trama mal formada: se ignora



#  FUNCIONES DE DATOS

def anadir_punto(t, h, media):
    """Añade un punto a la gráfica de temperatura (máximo MAX_PUNTOS).
    Parámetros: t (°C), h (%), media (°C o NaN). Resultado: ninguno."""
    tiempos.append(time.time() - t0)
    temps.append(t)
    hums.append(h)
    medias.append(media)
    if len(tiempos) > MAX_PUNTOS:
        del tiempos[0], temps[0], hums[0], medias[0]


def anadir_hueco():
    """Añade un punto vacío (NaN) para que la gráfica muestre un hueco.
    Parámetros: ninguno. Resultado: ninguno."""
    if temps and not np.isnan(temps[-1]):
        anadir_punto(np.nan, np.nan, np.nan)
        lbl_temp.config(text="--")
        lbl_hum.config(text="--")
        lbl_media.config(text="--")


def guardar_distancia(d, direccion):
    """Guarda una distancia en el radar (si no hay eco, borra el punto).
    Parámetros: d (cm), direccion (grados). Resultado: ninguno."""
    i = int(round(direccion)) % 360
    radar[i] = d if d >= 0 else np.nan
    radar_t[i] = time.time()


def guardar_posicion(x, y, z):
    """Añade una posición a la órbita y actualiza los datos.
    Parámetros: x, y, z en metros. Resultado: ninguno."""
    orb_x.append(x / 1000)
    orb_y.append(y / 1000)
    orb_z.append(z / 1000)
    if len(orb_x) > MAX_PUNTOS_ORBITA:
        del orb_x[0], orb_y[0], orb_z[0]

    # Si el punto se sale de los ejes, se amplían (igual que el código del guion)
    mayor = max(abs(orb_x[-1]), abs(orb_y[-1]), abs(orb_z[-1]))
    if mayor > ax_o.get_xlim()[1]:
        poner_limites_orbita(mayor * 1.1)

    altura = (x * x + y * y + z * z) ** 0.5 / 1000 - R_TIERRA_KM
    lbl_x.config(text=f"{x/1000:.0f} km")
    lbl_y.config(text=f"{y/1000:.0f} km")
    lbl_z.config(text=f"{z/1000:.0f} km")
    lbl_altura.config(text=f"{altura:.0f} km")
    actualizar_orbita()


def poner_limites_orbita(lim):
    """Pone el mismo límite en los tres ejes (así la Tierra se ve redonda).
    Parámetros: lim (km). Resultado: ninguno."""
    ax_o.set_xlim(-lim, lim)
    ax_o.set_ylim(-lim, lim)
    ax_o.set_zlim(-lim, lim)


def tapado_por_la_tierra(puntos):
    """Dice qué puntos quedan detrás de la Tierra desde el punto de vista actual (matplotlib no lo calcula solo).
    Parámetros: puntos (array numpy N x 3, en km).
    Resultado: array de bool (True = el punto queda detrás de la Tierra)."""
    elev, azim = np.radians(ax_o.elev), np.radians(ax_o.azim)
    mirada = np.array([np.cos(elev) * np.cos(azim),       # Hacia el observador
                       np.cos(elev) * np.sin(azim),
                       np.sin(elev)])
    fondo = puntos @ mirada                               # < 0: detrás del centro
    lateral = np.linalg.norm(puntos - np.outer(fondo, mirada), axis=1)
    return (fondo < 0) & (lateral < R_TIERRA_KM)


def actualizar_orbita():
    """Redibuja el ecuador, la trayectoria y el satélite: lo que queda detrás de la Tierra se dibuja discontinuo y tenue.
    Parámetros: ninguno. Resultado: ninguno."""
    if vista_actual != 'orbita':
        return                                  # Se dibujará al abrir la vista

    ecuador = np.where(tapado_por_la_tierra(ECUADOR)[:, None], np.nan, ECUADOR)
    linea_ecuador.set_data_3d(*ecuador.T)

    if orb_x:
        puntos = np.column_stack((orb_x, orb_y, orb_z))
        tapado = tapado_por_la_tierra(puntos)
        delante = np.where(tapado[:, None], np.nan, puntos)
        detras = np.where(tapado[:, None], puntos, np.nan)
        linea_orbita.set_data_3d(*delante.T)
        linea_oculta.set_data_3d(*detras.T)
        punto_sat.set_data_3d(*puntos[-1:].T)
        punto_sat.set_alpha(0.35 if tapado[-1] else 1.0)
    else:
        for linea in (linea_orbita, linea_oculta, punto_sat):
            linea.set_data_3d([], [], [])
    canvas_o.draw_idle()


def comprobar_umbral(media):
    """Activa la alarma si hay 3 medias seguidas por encima del umbral.
    Parámetros: media (°C). Resultado: ninguno."""
    global medias_altas
    lbl_media.config(text=f"{media:.1f} °C")
    if media > umbral:
        medias_altas += 1
    else:
        medias_altas = 0
    poner_alarma(lbl_alarma_temp, medias_altas >= 3, "Temperatura alta")


def poner_alarma(etiqueta, activa, nombre):
    """Pinta una alarma en rojo (activa) o verde (OK). Cuando la alarma
    cambia de estado lo apunta en el registro de eventos.
    Parámetros: etiqueta (Label), activa (bool), nombre (str). Resultado: ninguno."""
    if activa:
        etiqueta.config(text=nombre + ": FALLO", bg=C['fallo'])
    else:
        etiqueta.config(text=nombre + ": OK", bg=C['ok'])

    if estado_alarmas.get(nombre, False) != activa:
        estado_alarmas[nombre] = activa
        registrar_evento(R.ALARMA, f"{nombre}: " + ("FALLO" if activa else "recuperado"))


def poner_enlace(etiqueta, nombre, estado):
    """Pinta el estado de un enlace (v4.6): verde bien, naranja falla la ida,
    rojo fallo total, gris no se sabe. Apunta los cambios en el registro.
    Parámetros: etiqueta (Label), nombre (str), estado (P.ENLACE_*).
    Resultado: ninguno."""
    colores = {P.ENLACE_OK: 'ok', P.ENLACE_FALLO_IDA: 'aviso',
               P.ENLACE_FALLO_TOTAL: 'fallo', P.ENLACE_SIN_DATOS: 'neutro'}
    etiqueta.config(text=f"{nombre}: {P.TEXTO_ENLACE[estado]}", bg=C[colores[estado]])

    anterior = estado_enlaces.get(nombre, P.ENLACE_SIN_DATOS)
    if anterior != estado:
        estado_enlaces[nombre] = estado
        if estado == P.ENLACE_FALLO_IDA:
            detalle = "FALLO DE IDA (no recibe lo que se le envía)"
        elif estado == P.ENLACE_FALLO_TOTAL:
            detalle = "SIN ENLACE (no llega nada)"
        elif estado == P.ENLACE_SIN_DATOS:
            detalle = "sin datos"
        else:
            detalle = "OK"
        if not (anterior == P.ENLACE_SIN_DATOS and estado == P.ENLACE_OK):   # Arranque normal
            registrar_evento(R.ALARMA, f"Enlace {nombre}: {detalle}")


def latir(punto):
    """Enciende un momento el punto de latido de un enlace (v4.6).
    Parámetros: punto (Label). Resultado: ninguno."""
    punto.config(fg=C['ok'])
    ventana.after(250, lambda: punto.config(fg=C['borde']))


def mensaje_corrupto():
    """Cuenta un mensaje descartado por checksum, lo muestra en naranja durante 2 s y lo apunta en el registro.
    Parámetros: ninguno. Resultado: ninguno."""
    global num_corruptos
    num_corruptos += 1
    lbl_corruptos.config(text=f"Mensajes corruptos: {num_corruptos}", bg=C['aviso'])
    ventana.after(2000, lambda: lbl_corruptos.config(bg=C['neutro']))
    registrar_evento(R.ALARMA, "Mensaje corrupto descartado (checksum incorrecto)")


def registrar_evento(tipo, descripcion):
    """Guarda un evento en el fichero de registro sin parar la interfaz si el fichero no se puede escribir.
    Parámetros: tipo (uno de R.TIPOS), descripcion (str). Resultado: ninguno."""
    try:
        R.registrar(FICHERO_EVENTOS, tipo, descripcion)
    except OSError as e:
        print("No se ha podido escribir el registro:", e)


def dibujar():
    """Actualiza la gráfica que se está viendo (las demás no hace falta).
    Parámetros: ninguno. Resultado: ninguno."""
    if vista_actual == 'th':
        dibujar_th()
    elif vista_actual == 'radar':
        dibujar_radar()


def dibujar_th():
    """Gráfica de temperatura, humedad, media y umbral.
    Parámetros: ninguno. Resultado: ninguno."""
    linea_t.set_data(tiempos, temps)
    linea_h.set_data(tiempos, hums)
    linea_m.set_data(tiempos, medias)
    linea_umbral.set_ydata([umbral, umbral])
    ax_t.relim()
    ax_t.autoscale_view()
    canvas_t.draw_idle()


def dibujar_radar():
    """Gráfica del radar.
    Parámetros: ninguno. Resultado: ninguno."""

    # ---- Radar: punteros de los dos sensores ----
    rad = np.radians(angulo)
    puntero.set_data([rad, rad], [0, DIST_MAX])
    puntero_tras.set_data([rad + np.pi, rad + np.pi], [0, DIST_MAX])

    # ---- Radar: puntos medidos hace menos de MEMORIA_RADAR segundos ----
    recientes = ~np.isnan(radar) & (time.time() - radar_t < MEMORIA_RADAR)
    grados = np.where(recientes)[0]          # Ordenados de 0 a 359
    xs, ys = [], []
    for i in range(len(grados)):
        # Si hay un hueco grande entre dos puntos metemos un NaN para cortar la línea
        if i > 0 and grados[i] - grados[i - 1] > SALTO_MAX:
            xs.append(np.nan)
            ys.append(np.nan)
        xs.append(np.radians(grados[i]))
        ys.append(radar[grados[i]])
    linea_radar.set_data(xs, ys)
    canvas_r.draw_idle()


#  FUNCIONES DE LA CÁMARA

def recibir_aviso_foto(tamano, num_trozos):
    """La cámara ha hecho la foto: se prepara el visor para ir montándola.
    Parámetros: tamano (bytes del JPEG), num_trozos (int). Resultado: ninguno."""
    global foto, estado_foto, t_ultimo_trozo
    if estado_foto != FOTO_ESPERANDO:
        return                                  # No la habíamos pedido (o es repetido)
    foto = FotoEnTrozos(tamano, num_trozos, P.TAM_TROZO)
    estado_foto = FOTO_RECIBIENDO
    t_ultimo_trozo = time.time()
    crear_mosaico(num_trozos)
    actualizar_texto_foto()


def recibir_trozo(n, datos):
    """Guarda un trozo de la foto, lo marca en el mosaico y redibuja.
    Parámetros: n (int, número de trozo), datos (bytes). Resultado: ninguno."""
    global t_ultimo_trozo, trozo_pedido

    # El satélite ya confirmó la petición (así que no son trozos viejos de la foto anterior) y llegan trozos sin haber llegado el aviso "foto hecha" (sin él no se sabe el tamaño): se perdió y se pide otra foto
    if estado_foto == FOTO_ESPERANDO and '12' not in comandos_pendientes:   # '12' = comando Hacer foto
        registrar_evento(R.ALARMA, "Cámara: se perdió el aviso de foto hecha, se pide otra")
        pedir_foto_nueva()
        return
    if estado_foto != FOTO_RECIBIENDO:
        return

    try:
        nuevo = foto.anadir(n, datos)
    except ValueError:
        return                                  # Trozo que no cuadra: se ignora
    t_ultimo_trozo = time.time()
    if n == trozo_pedido:
        trozo_pedido = None

    if nuevo:
        lienzo_mosaico.itemconfig(casillas_mosaico[n], fill=C['trozo_llegado'])
        dibujar_foto()
    actualizar_texto_foto()
    if foto.completa():
        terminar_foto()


def pedir_trozo_perdido(n):
    """Pide al satélite que vuelva a enviar un trozo y lo marca en naranja.
    Parámetros: n (int, número de trozo). Resultado: ninguno."""
    global trozo_pedido, t_peticion_trozo
    trozo_pedido = n
    t_peticion_trozo = time.time()
    lienzo_mosaico.itemconfig(casillas_mosaico[n], fill=C['trozo_pedido'])
    enviar(P.cmd_reenviar_trozo(n))


def revisar_foto():
    """Vigila la foto en curso: tiempos de espera y trozos perdidos.
    Un trozo se da por perdido cuando ya han llegado TROZOS_DETRAS trozos posteriores, o cuando el satélite ha terminado de enviar en orden (ha llegado el último o hace ESPERA_HUECOS s que no llega nada).
    Los perdidos se piden uno a uno, en cuanto se detectan, para que la imagen pueda seguir pintándose sin esperar al final.
    Se vuelve a llamar a sí misma cada 500 ms.
    Parámetros: ninguno. Resultado: ninguno."""
    ahora = time.time()

    if estado_foto == FOTO_ESPERANDO and ahora - t_inicio_foto > TIMEOUT_AVISO_FOTO:
        fallo_foto("La cámara no ha contestado")

    elif estado_foto == FOTO_RECIBIENDO:
        if ahora - t_ultimo_trozo > TIMEOUT_TROZOS:
            fallo_foto(f"Foto incompleta: faltan {len(foto.huecos())} trozos")
        else:
            huecos = foto.huecos()
            fin_en_orden = foto.tiene(foto.num_trozos - 1) or ahora - t_ultimo_trozo > ESPERA_HUECOS
            perdido = huecos and (fin_en_orden or foto.ultimo_recibido() - huecos[0] >= TROZOS_DETRAS)
            repetir = trozo_pedido is not None and ahora - t_peticion_trozo > REPETIR_PETICION
            if perdido and (trozo_pedido is None or repetir):
                pedir_trozo_perdido(huecos[0])
            actualizar_texto_foto()

    ventana.after(500, revisar_foto)


def pedir_foto_nueva():
    """Envía la petición de una foto con un id nuevo y deja el visor vacío.
    Parámetros: ninguno. Resultado: ninguno."""
    global id_foto, foto, estado_foto, t_inicio_foto, trozo_pedido
    id_foto = id_foto % 255 + 1                 # 1, 2, ..., 255, 1, ...
    foto = None
    trozo_pedido = None
    estado_foto = FOTO_ESPERANDO
    t_inicio_foto = time.time()
    btn_foto.config(state='disabled')
    limpiar_visor()
    lbl_estado_foto.config(text="Pidiendo la foto al satélite...", bg=C['aviso'])
    enviar(P.cmd_pedir_foto(id_foto))


def terminar_foto():
    """La foto está completa: se guarda en CARPETA_FOTOS y se libera el botón.
    Parámetros: ninguno. Resultado: ninguno."""
    global estado_foto
    estado_foto = FOTO_LIBRE
    btn_foto.config(state='normal')
    segundos = time.time() - t_inicio_foto
    nombre = f"foto_{datetime.now():%Y%m%d_%H%M%S}.jpg"
    try:
        os.makedirs(CARPETA_FOTOS, exist_ok=True)
        foto.guardar(os.path.join(CARPETA_FOTOS, nombre))
        texto = f"Foto completa ({segundos:.0f} s): fotos/{nombre}"
    except OSError as e:
        texto = f"Foto completa ({segundos:.0f} s), pero no se ha podido guardar"
        print("No se ha podido guardar la foto:", e)
    lbl_estado_foto.config(text=texto, bg=C['ok'])
    registrar_evento(R.FOTO, f"{texto}  [{foto.tamano} bytes, {foto.num_trozos} trozos]")


def fallo_foto(motivo):
    """La foto no se ha podido completar: se avisa y se libera el botón.
    Parámetros: motivo (str, se muestra y se registra). Resultado: ninguno."""
    global estado_foto
    estado_foto = FOTO_LIBRE
    btn_foto.config(state='normal')
    lbl_estado_foto.config(text=motivo, bg=C['fallo'])
    registrar_evento(R.ALARMA, "Cámara: " + motivo)


def actualizar_texto_foto():
    """Muestra el progreso de la foto (trozos, porcentaje y tiempo).
    Parámetros: ninguno. Resultado: ninguno."""
    if estado_foto != FOTO_RECIBIENDO:
        return
    hechos, total = foto.recibidos(), foto.num_trozos
    segundos = time.time() - t_inicio_foto
    extra = f"  | repitiendo trozo {trozo_pedido}" if trozo_pedido is not None else ""
    lbl_estado_foto.config(text=f"Recibiendo: {hechos}/{total} trozos "
                                f"({100 * hechos // total} %)  {segundos:.0f} s{extra}",
                           bg=C['aviso'])


def dibujar_foto():
    """Pinta en el visor la parte de la foto que ya se puede decodificar, ampliada sin suavizar (se ven los píxeles reales).
    Parámetros: ninguno. Resultado: ninguno."""
    global imagen_visor
    imagen = foto.imagen_parcial() if foto else None
    if imagen is None:
        return
    escala = min(ANCHO_VISOR / imagen.width, ALTO_VISOR / imagen.height)
    tamano = (max(1, int(imagen.width * escala)), max(1, int(imagen.height * escala)))
    imagen_visor = ImageTk.PhotoImage(imagen.resize(tamano, Image.NEAREST))
    lbl_foto.config(image=imagen_visor)


def limpiar_visor():
    """Deja el visor en gris y vacía el mosaico.
    Parámetros: ninguno. Resultado: ninguno."""
    poner_visor_vacio()
    crear_mosaico(0)


def poner_visor_vacio():
    """Pinta el visor de un color liso.
    Parámetros: ninguno. Resultado: ninguno."""
    global imagen_visor
    imagen_visor = ImageTk.PhotoImage(Image.new('RGB', (ANCHO_VISOR, ALTO_VISOR), C['visor']))
    lbl_foto.config(image=imagen_visor)


def crear_mosaico(num_trozos):
    """Dibuja una casilla gris por trozo (COLUMNAS_MOSAICO por fila).
    Parámetros: num_trozos (int; 0 deja el mosaico vacío). Resultado: ninguno."""
    lienzo_mosaico.delete('all')
    casillas_mosaico.clear()
    ancho = ANCHO_VISOR / COLUMNAS_MOSAICO
    filas = max(1, -(-num_trozos // COLUMNAS_MOSAICO))        # Redondeo hacia arriba
    lienzo_mosaico.config(height=filas * ALTO_CASILLA)
    for i in range(num_trozos):
        x, y = (i % COLUMNAS_MOSAICO) * ancho, (i // COLUMNAS_MOSAICO) * ALTO_CASILLA
        casillas_mosaico.append(lienzo_mosaico.create_rectangle(
            x, y, x + ancho - 1, y + ALTO_CASILLA - 1, fill=C['trozo_falta'], outline=''))



#  FUNCIONES DE LOS BOTONES

#  Botón: Parar / Reanudar T/H 
def boton_th():
    """Para o reanuda el envío de temperatura/humedad.
    Parámetros: ninguno. Resultado: ninguno."""
    global th_activo, ultimo_dato_th
    th_activo = not th_activo
    enviar(P.cmd_toggle_th(th_activo))
    if th_activo:
        btn_th.config(text="Parar T/H")
        ultimo_dato_th = time.time()
    else:
        btn_th.config(text="Reanudar T/H")
        anadir_hueco()



#  Botón: Parar / Reanudar distancia 
def boton_dist():
    """Para o reanuda el envío de distancias.
    Parámetros: ninguno. Resultado: ninguno."""
    global dist_activo
    dist_activo = not dist_activo
    enviar(P.cmd_toggle_dist(dist_activo))
    btn_dist.config(text="Parar distancia" if dist_activo else "Reanudar distancia")



#  Botón: Parar / Reanudar posición 
def boton_pos():
    """Para o reanuda el envío de la posición del satélite.
    Parámetros: ninguno. Resultado: ninguno."""
    global pos_activo
    pos_activo = not pos_activo
    enviar(P.cmd_toggle_pos(pos_activo))
    btn_pos.config(text="Parar posición" if pos_activo else "Reanudar posición")



#  Botón: Media en TIERRA / SATÉLITE 
def boton_media():
    """Cambia dónde se calcula la media (tierra o satélite).
    Parámetros: ninguno. Resultado: ninguno."""
    global media_en_satelite
    media_en_satelite = not media_en_satelite
    enviar(P.cmd_origen_media(media_en_satelite))
    btn_media.config(text="Media en: SATÉLITE" if media_en_satelite else "Media en: TIERRA")



#  Botón: Modo rastreo 
def boton_rastreo():
    """Vuelve al modo rastreo (barrido automático).
    Parámetros: ninguno. Resultado: ninguno."""
    enviar(P.cmd_modo_auto())



#  Botón: Aplicar periodo T/H 
def boton_periodo_th():
    """Envía el nuevo periodo de temperatura/humedad (en segundos).
    Parámetros: ninguno (lee la casilla ent_per_th). Resultado: ninguno."""
    global periodo_th
    try:
        per = float(ent_per_th.get())
    except ValueError:
        messagebox.showerror("Error", "El periodo debe ser un número")
        return
    if not 1 <= per <= 60:
        messagebox.showerror("Error", "T/H: entre 1 y 60 s")
        return
    periodo_th = per
    enviar(P.cmd_periodo_th(per * 1000))



#  Botón: Aplicar periodo distancia 
def boton_periodo_dist():
    """Envía el nuevo periodo de medida de distancia (en segundos).
    Parámetros: ninguno (lee la casilla ent_per_dist). Resultado: ninguno."""
    try:
        per = float(ent_per_dist.get())
    except ValueError:
        messagebox.showerror("Error", "El periodo debe ser un número")
        return
    if not 0.05 <= per <= 5:
        messagebox.showerror("Error", "Distancia: entre 0.05 y 5 s")
        return
    enviar(P.cmd_periodo_dist(per * 1000))



#  Botón: Aplicar periodo posición 
def boton_periodo_pos():
    """Envía el nuevo periodo de envío de la posición (en segundos).
    Parámetros: ninguno (lee la casilla ent_per_pos). Resultado: ninguno."""
    try:
        per = float(ent_per_pos.get())
    except ValueError:
        messagebox.showerror("Error", "El periodo debe ser un número")
        return
    if not 0.5 <= per <= 10:
        messagebox.showerror("Error", "Posición: entre 0.5 y 10 s")
        return
    enviar(P.cmd_periodo_pos(per * 1000))



#  Botón: Fijar ángulo 
def boton_angulo():
    """Orienta el radar al ángulo escrito (0-359).
    Parámetros: ninguno (lee la casilla ent_angulo). Resultado: ninguno."""
    try:
        ang = int(ent_angulo.get())
    except ValueError:
        messagebox.showerror("Error", "El ángulo debe ser un número entero")
        return
    if not 0 <= ang <= 359:
        messagebox.showerror("Error", "El ángulo debe estar entre 0 y 359")
        return
    enviar(P.cmd_angulo_fijo(ang))



#  Botón: Aplicar umbral 
def boton_umbral():
    """Cambia el umbral de la alarma de temperatura (no se envía al satélite).
    Parámetros: ninguno (lee la casilla ent_umbral). Resultado: ninguno."""
    global umbral, medias_altas
    try:
        umbral = float(ent_umbral.get())
    except ValueError:
        messagebox.showerror("Error", "El umbral debe ser un número")
        return
    medias_altas = 0
    poner_alarma(lbl_alarma_temp, False, "Temperatura alta")



#  Botón: Probar checksum (corromper) 
def boton_corromper():
    """Activa en el satélite la prueba de checksum: altera 1 de cada N
    mensajes después de calcular su checksum (0 = desactivada).
    Parámetros: ninguno (lee la casilla ent_corromper). Resultado: ninguno."""
    try:
        cada = int(ent_corromper.get())
    except ValueError:
        messagebox.showerror("Error", "Escribe un número entero (0 = desactivado)")
        return
    if not 0 <= cada <= 1000:
        messagebox.showerror("Error", "Debe estar entre 0 y 1000")
        return
    enviar(P.cmd_corromper(cada))



#  Botón: Pedir foto 
def boton_foto():
    """Pide una foto a la cámara del satélite (solo si no hay otra en curso).
    Parámetros: ninguno. Resultado: ninguno."""
    if estado_foto == FOTO_LIBRE:
        pedir_foto_nueva()



#  Botón: Añadir observación 
def boton_observacion():
    """Guarda en el registro la observación escrita por el usuario.
    Parámetros: ninguno (lee la casilla ent_observacion). Resultado: ninguno."""
    texto = ent_observacion.get().strip()
    if not texto:
        messagebox.showerror("Error", "Escribe primero la observación")
        return
    registrar_evento(R.OBSERVACION, texto)
    ent_observacion.delete(0, tk.END)
    lbl_ultima_obs.config(text=f"Guardada: {texto[:40]}")



#  Botones: vistas de la órbita 
def vista_orbita(elev, azim):
    """Coloca la cámara de la gráfica 3D.
    Parámetros: elev, azim (grados). Resultado: ninguno."""
    ax_o.view_init(elev=elev, azim=azim)
    actualizar_orbita()



def boton_borrar_orbita():
    """Borra la trayectoria dibujada (no envía nada al satélite).
    Parámetros: ninguno. Resultado: ninguno."""
    orb_x.clear()
    orb_y.clear()
    orb_z.clear()
    actualizar_orbita()



#  Menú lateral 
def mostrar_vista(nombre):
    """Enseña una vista (gráfica, datos y botones) y oculta las demás.
    Parámetros: nombre (clave de 'vistas'). Resultado: ninguno."""
    global vista_actual
    vista_actual = nombre
    vistas[nombre].tkraise()
    for clave, boton in botones_menu.items():
        boton.config(bg=C['menu_activo'] if clave == nombre else C['menu'])
    if nombre == 'orbita':
        actualizar_orbita()
    elif nombre == 'registro':
        mostrar_registro()
    else:
        dibujar()



#  Registro 
def leer_hora(entrada, segundos):
    """Convierte el texto HH:MM de un filtro en hora (None si está vacío).
    Parámetros: entrada (Entry), segundos (int). Resultado: time o None."""
    texto = entrada.get().strip()
    if not texto:
        return None
    return datetime.strptime(texto, "%H:%M").time().replace(second=segundos)



def mostrar_registro():
    """Aplica los filtros y muestra los eventos que los cumplen.
    Parámetros: ninguno. Resultado: ninguno."""
    try:
        texto_dia = ent_dia.get().strip()
        dia = datetime.strptime(texto_dia, "%Y-%m-%d").date() if texto_dia else None
        desde = leer_hora(ent_desde, 0)
        hasta = leer_hora(ent_hasta, 59)
    except ValueError:
        messagebox.showerror("Error", "Formato: día AAAA-MM-DD, horas HH:MM")
        return
    tipo = None if var_tipo.get() == "TODOS" else var_tipo.get()
    eventos = R.filtrar(R.leer_eventos(FICHERO_EVENTOS), dia, desde, hasta, tipo)

    txt_registro.config(state='normal')
    txt_registro.delete('1.0', tk.END)
    for e in eventos:
        linea = f"{e['momento']:%Y-%m-%d %H:%M:%S}   {e['tipo']:<12} {e['descripcion']}\n"
        txt_registro.insert(tk.END, linea, e['tipo'])
    txt_registro.config(state='disabled')
    txt_registro.see(tk.END)
    lbl_total.config(text=f"{len(eventos)} eventos")



def quitar_filtros():
    """Vacía los filtros y muestra todos los eventos.
    Parámetros: ninguno. Resultado: ninguno."""
    for entrada in (ent_dia, ent_desde, ent_hasta):
        entrada.delete(0, tk.END)
    var_tipo.set("TODOS")
    mostrar_registro()



#  Cerrar ventana 
def cerrar():
    """Cierra el puerto serie y la ventana.
    Parámetros: ninguno. Resultado: ninguno."""
    ser.close()
    ventana.destroy()






#  TEMAS DE COLOR


colores_widgets = []      # (widget, {opción de Tkinter: nombre del color})

def pintar(widget, **colores):
    """Pone a un widget colores del tema y los apunta para poder cambiarlos.
    Ejemplo: pintar(etiqueta, bg='panel', fg='texto').
    Parámetros: widget, colores (opción=nombre en TEMAS). Resultado: el widget."""
    widget.config(**{opcion: C[nombre] for opcion, nombre in colores.items()})
    colores_widgets.append((widget, colores))
    return widget


def cambiar_tema(nombre_tema):
    """Cambia todos los colores sin parar el programa ni perder datos.
    Parámetros: nombre_tema (clave de TEMAS). Resultado: ninguno."""
    # 1) Apuntar en qué estado está lo que cambia de color mientras funciona
    estados = [(e, nombre_del_color(e.cget('bg'), ('ok', 'fallo', 'aviso', 'neutro')))
               for e in (lbl_alarma_th, lbl_alarma_dist, lbl_alarma_temp, lbl_enlace_sat,
                         lbl_enlace_esp, lbl_cmd, lbl_corruptos, lbl_estado_foto)]
    trozos = [nombre_del_color(lienzo_mosaico.itemcget(c, 'fill'),
                               ('trozo_falta', 'trozo_llegado', 'trozo_pedido'))
              for c in casillas_mosaico]

    # 2) Cambiar los colores
    C.update(TEMAS[nombre_tema])
    for widget, colores in colores_widgets:
        if widget.winfo_exists():
            widget.config(**{opcion: C[nombre] for opcion, nombre in colores.items()})

    # 3) Devolver cada cosa a su estado con los colores nuevos
    for etiqueta, estado in estados:
        etiqueta.config(bg=C[estado])
    for casilla, estado in zip(casillas_mosaico, trozos):
        lienzo_mosaico.itemconfig(casilla, fill=C[estado])
    poner_visor_vacio()
    dibujar_foto()
    pintar_graficas()
    mostrar_vista(vista_actual)
    guardar_tema(nombre_tema)                   # v4.6: se recuerda para la próxima vez


def nombre_del_color(color, posibles):
    """Busca a qué nombre del tema actual corresponde un color.
    Parámetros: color ("#RRGGBB"), posibles (nombres). Resultado: str."""
    return next((n for n in posibles if C[n] == color), posibles[0])


def pintar_graficas():
    """Aplica el tema a las tres gráficas y al texto del registro.
    Parámetros: ninguno. Resultado: ninguno."""
    global superficie_tierra

    # ---- Gráficas planas (temperatura y radar) ----
    for figura, ax in ((fig_t, ax_t), (fig_r, ax_r)):
        figura.set_facecolor(C['panel'])
        ax.set_facecolor(C['panel'])
        ax.tick_params(colors=C['texto'])
        ax.grid(True, color=C['rejilla'])
        for borde in ax.spines.values():
            borde.set_color(C['borde'])
    ax_t.xaxis.label.set_color(C['texto'])
    for linea, nombre in ((linea_t, 'temperatura'), (linea_h, 'humedad'), (linea_m, 'media'),
                          (linea_umbral, 'umbral'), (puntero, 'radar_barrido'),
                          (puntero_tras, 'radar_barrido'), (linea_radar, 'radar_objetos'),
                          (linea_ecuador, 'tierra_lineas'), (linea_orbita, 'orbita'),
                          (linea_oculta, 'orbita'), (punto_sat, 'satelite')):
        linea.set_color(C[nombre])
    ax_t.legend(loc='upper left', facecolor=C['panel'], edgecolor=C['borde'],
                labelcolor=C['texto'])

    # ---- Órbita 3D ----
    fig_o.set_facecolor(C['panel'])
    ax_o.set_facecolor(C['panel'])
    ax_o.tick_params(colors=C['texto_suave'], labelsize=8)
    for eje in (ax_o.xaxis, ax_o.yaxis, ax_o.zaxis):
        eje.label.set_color(C['texto'])
        eje.line.set_color(C['borde'])
        eje._axinfo['grid']['color'] = C['rejilla']
    if superficie_tierra is not None:
        superficie_tierra.remove()              # La esfera se vuelve a dibujar
    u, v = np.meshgrid(np.linspace(0, 2 * np.pi, 37), np.linspace(0, np.pi, 19))
    superficie_tierra = ax_o.plot_surface(
        R_TIERRA_KM * np.cos(u) * np.sin(v), R_TIERRA_KM * np.sin(u) * np.sin(v),
        R_TIERRA_KM * np.cos(v), color=C['tierra'], edgecolor=C['tierra_lineas'],
        linewidth=0.3, rstride=1, cstride=1, zorder=1)

    # ---- Texto del registro ----
    for tipo, nombre in ((R.COMANDO, 'humedad'), (R.ALARMA, 'fallo'),
                         (R.OBSERVACION, 'radar_barrido'), (R.FOTO, 'orbita')):
        txt_registro.tag_config(tipo, foreground=C[nombre])

    for lienzo in (canvas_t, canvas_r, canvas_o):
        lienzo.draw_idle()


#  PIEZAS DE LA INTERFAZ (para que todo tenga el mismo aspecto)
FUENTE = ('Segoe UI', 10)
FUENTE_NEGRITA = ('Segoe UI', 10, 'bold')
FUENTE_TITULO = ('Segoe UI', 15, 'bold')
FUENTE_DATO = ('Segoe UI', 17, 'bold')


def crear_tarjeta(padre, titulo):
    """Crea un panel con borde y título.
    Parámetros: padre (widget), titulo (str). Resultado: Frame donde poner cosas."""
    marco = pintar(tk.Frame(padre, highlightthickness=1), bg='panel', highlightbackground='borde',
                   highlightcolor='borde')
    marco.pack(fill='x', pady=(0, 10))
    pintar(tk.Label(marco, text=titulo, font=FUENTE_NEGRITA), bg='panel',
           fg='texto_suave').pack(anchor='w', padx=12, pady=(8, 2))
    dentro = pintar(tk.Frame(marco), bg='panel')
    dentro.pack(fill='x', padx=12, pady=(0, 10))
    return dentro


def crear_dato(padre, nombre):
    """Crea una fila "nombre ........ VALOR".
    Parámetros: padre (widget), nombre (str). Resultado: Label del valor."""
    fila = pintar(tk.Frame(padre), bg='panel')
    fila.pack(fill='x', pady=1)
    pintar(tk.Label(fila, text=nombre, font=FUENTE), bg='panel', fg='texto').pack(side='left')
    valor = pintar(tk.Label(fila, text="--", font=FUENTE_DATO), bg='panel', fg='texto')
    valor.pack(side='right')
    return valor


def crear_boton(padre, texto, orden, **opciones):
    """Crea un botón plano con los colores del tema.
    Parámetros: padre, texto (str), orden (función), opciones de tk.Button.
    Resultado: Button."""
    return pintar(tk.Button(padre, text=texto, command=orden, relief='flat', bd=0,
                            highlightthickness=0, padx=10, pady=5, cursor='hand2', font=FUENTE,
                            **opciones), bg='boton', fg='texto_boton',
                            activebackground='menu_activo', activeforeground='texto_menu')


def crear_entrada(padre, inicial, ancho=6):
    """Crea una casilla de escritura.
    Parámetros: padre, inicial (str), ancho (int). Resultado: Entry."""
    entrada = pintar(tk.Entry(padre, width=ancho, font=FUENTE, relief='flat',
                              highlightthickness=1), bg='entrada', fg='texto',
                              insertbackground='texto', highlightbackground='borde')
    entrada.insert(0, inicial)
    return entrada


def crear_ajuste(padre, texto, inicial, texto_boton, orden):
    """Crea una línea "texto [casilla] [botón]"; Enter hace lo mismo que el botón.
    Parámetros: padre, texto, inicial (str), texto_boton (str), orden (función).
    Resultado: Entry."""
    pintar(tk.Label(padre, text=texto, font=FUENTE), bg='panel', fg='texto').pack(anchor='w',
                                                                                  pady=(6, 2))
    fila = pintar(tk.Frame(padre), bg='panel')
    fila.pack(fill='x')
    entrada = crear_entrada(fila, inicial, 8)
    entrada.pack(side='left', ipady=3)
    entrada.bind('<Return>', lambda evento: orden())
    crear_boton(fila, texto_boton, orden).pack(side='right')
    return entrada


def crear_vista(nombre, titulo, con_panel=True):
    """Crea una vista vacía: a la izquierda la gráfica y a la derecha el
    panel de datos y botones. Todas ocupan el mismo sitio.
    Parámetros: nombre (clave), titulo (str), con_panel (bool).
    Resultado: tupla (marco de la gráfica, marco del panel o None)."""
    vista = pintar(tk.Frame(zona_vistas), bg='fondo')
    vista.grid(row=0, column=0, sticky='nsew')
    vistas[nombre] = vista
    pintar(tk.Label(vista, text=titulo, font=FUENTE_TITULO), bg='fondo',
           fg='texto').pack(anchor='w', pady=(0, 8))

    panel = None
    if con_panel:
        panel = pintar(tk.Frame(vista, width=px(290)), bg='fondo')
        panel.pack(side='right', fill='y', padx=(10, 0))
        panel.pack_propagate(False)

    grafica = pintar(tk.Frame(vista, highlightthickness=1), bg='panel',
                     highlightbackground='borde', highlightcolor='borde')
    grafica.pack(side='left', fill='both', expand=True)
    return grafica, panel


def crear_lienzo(figura, padre):
    """Mete una figura de matplotlib dentro de un marco.
    Parámetros: figura (Figure), padre (widget). Resultado: FigureCanvasTkAgg."""
    lienzo = FigureCanvasTkAgg(figura, master=padre)
    widget = lienzo.get_tk_widget()
    widget.config(highlightthickness=0)
    pintar(widget, bg='panel')
    widget.pack(fill='both', expand=True, padx=4, pady=4)
    return lienzo


#  INTERFAZ

#  Puerto y ventana 
try:
    ser = serial.Serial(PUERTO, BAUDIOS, timeout=0.1)
except serial.SerialException:
    messagebox.showerror("Error", f"No se puede abrir el puerto {PUERTO}")
    raise SystemExit

ventana = tk.Tk()
ventana.title("Estación de tierra")

# v4.6: medidas en píxeles a la escala de la pantalla (1 con escala 100 %,
# 1.5 con 150 %...). Los textos ya se agrandan solos; los tamaños en
# píxeles (anchos, visor, mosaico) hay que multiplicarlos por ESCALA.
ESCALA = max(1.0, ventana.winfo_fpixels('1i') / 96)


def px(pixeles):
    """Convierte píxeles "de pantalla al 100 %" a píxeles reales.
    Parámetros: pixeles (número). Resultado: int."""
    return int(round(pixeles * ESCALA))


ANCHO_VISOR, ALTO_VISOR, ALTO_CASILLA = px(ANCHO_VISOR), px(ALTO_VISOR), px(ALTO_CASILLA)
# (Las gráficas no hace falta: matplotlib ya se ajusta solo a la escala.)

ventana.geometry(f"{px(1240)}x{px(760)}")
ventana.minsize(px(1180), px(660))
try:
    ventana.state('zoomed')          # En Windows: arrancar maximizada
except tk.TclError:
    pass
pintar(ventana, bg='fondo')
ventana.protocol("WM_DELETE_WINDOW", cerrar)

ventana.rowconfigure(1, weight=1)
ventana.columnconfigure(1, weight=1)


#  BARRA SUPERIOR: título y alarmas 
f_barra = pintar(tk.Frame(ventana), bg='barra')
f_barra.grid(row=0, column=0, columnspan=2, sticky='ew')

pintar(tk.Label(f_barra, text="ESTACIÓN DE TIERRA", font=FUENTE_TITULO), bg='barra',
       fg='texto_barra').pack(side='left', padx=(10, 8), pady=10)

pintar(tk.Label(f_barra, text="Tema:", font=FUENTE), bg='barra',
       fg='texto_barra').pack(side='left', padx=(0, 4))
var_tema = tk.StringVar(value=tema_actual)
menu_tema = tk.OptionMenu(f_barra, var_tema, *TEMAS, command=cambiar_tema)
menu_tema.config(relief='flat', highlightthickness=0, width=17, font=FUENTE, cursor='hand2')
pintar(menu_tema, bg='boton', fg='texto_boton', activebackground='menu_activo',
       activeforeground='texto_menu')
menu_tema.pack(side='left')

f_alarmas = pintar(tk.Frame(f_barra), bg='barra')
f_alarmas.pack(side='right', padx=4)

lbl_alarma_th, lbl_alarma_dist, lbl_alarma_temp = [
    pintar(tk.Label(f_alarmas, width=19, pady=4, font=('Segoe UI', 9, 'bold')),
           fg='texto_estado')
    for _ in range(3)]

# (v4.6: la alarma "Comunicación" pasa al bloque ENLACES del menú, con más detalle)
for lbl, nombre in [(lbl_alarma_th, "Sensor T/H"), (lbl_alarma_dist, "Sensor distancia"),
                    (lbl_alarma_temp, "Temperatura alta")]:
    lbl.pack(side='left', padx=2)
    poner_alarma(lbl, False, nombre)



#  MENÚ LATERAL 
f_menu = pintar(tk.Frame(ventana, width=px(200)), bg='menu')
f_menu.grid(row=1, column=0, sticky='ns')
f_menu.pack_propagate(False)

for clave, texto in [('th', "Temperatura y humedad"), ('radar', "Radar"),
                     ('orbita', "Órbita 3D"), ('camara', "Cámara"),
                     ('registro', "Registro de eventos")]:
    boton = pintar(tk.Button(f_menu, text=texto, anchor='w', relief='flat', bd=0,
                             highlightthickness=0, padx=16, pady=11, font=FUENTE_NEGRITA,
                             cursor='hand2', command=lambda c=clave: mostrar_vista(c)),
                             bg='menu', fg='texto_menu', activebackground='menu_activo',
                             activeforeground='texto_menu')
    boton.pack(fill='x')
    botones_menu[clave] = boton


# ---- Abajo del menú: prueba del checksum ----

f_checksum = pintar(tk.Frame(f_menu), bg='menu')
f_checksum.pack(side='bottom', fill='x', padx=12, pady=12)

lbl_corruptos = pintar(tk.Label(f_checksum, text="Mensajes corruptos: 0", font=FUENTE, pady=3),
                       bg='neutro', fg='texto_estado')
lbl_corruptos.pack(fill='x')

pintar(tk.Label(f_checksum, text="Corromper 1 de cada (0 = no):", font=('Segoe UI', 8)),
       bg='menu', fg='texto_menu').pack(anchor='w', pady=(8, 2))
ent_corromper = crear_entrada(f_checksum, "5")
ent_corromper.pack(fill='x', ipady=2)
crear_boton(f_checksum, "Probar checksum", boton_corromper).pack(fill='x', pady=(5, 0))


# ---- v4.6: estado de los enlaces (latido doble) ----

f_enlaces = pintar(tk.Frame(f_menu), bg='menu')
f_enlaces.pack(side='bottom', fill='x', padx=12, pady=(12, 0))

pintar(tk.Label(f_enlaces, text="ENLACES", font=('Segoe UI', 8, 'bold')),
       bg='menu', fg='texto_menu').pack(anchor='w', pady=(0, 2))


def crear_enlace(nombre):
    """Crea una fila "● nombre: estado" del bloque ENLACES.
    Parámetros: nombre (str). Resultado: (Label del estado, Label del punto)."""
    fila = pintar(tk.Frame(f_enlaces), bg='menu')
    fila.pack(fill='x', pady=1)
    punto = pintar(tk.Label(fila, text="●", font=('Segoe UI', 11)), bg='menu', fg='borde')
    punto.pack(side='left', padx=(0, 4))
    estado = pintar(tk.Label(fila, font=('Segoe UI', 9, 'bold'), pady=3, anchor='w', padx=6),
                    fg='texto_estado')
    estado.pack(side='left', fill='x', expand=True)
    poner_enlace(estado, nombre, P.ENLACE_SIN_DATOS)
    return estado, punto


lbl_enlace_sat, lbl_latido_sat = crear_enlace("Satélite")
lbl_enlace_esp, lbl_latido_esp = crear_enlace("ESP32")
pintar(tk.Label(f_enlaces, text="Naranja: falla la ida\nRojo: no llega nada",
                font=('Segoe UI', 7), wraplength=px(176), justify='left'),
       bg='menu', fg='texto_menu').pack(anchor='w', pady=(2, 0))



#  VISTAS 

zona_vistas = pintar(tk.Frame(ventana), bg='fondo')
zona_vistas.grid(row=1, column=1, sticky='nsew', padx=12, pady=10)
zona_vistas.rowconfigure(0, weight=1)
zona_vistas.columnconfigure(0, weight=1)


#  Vista: Temperatura y humedad 

marco_graf, panel = crear_vista('th', "Temperatura y humedad")

fig_t = Figure(figsize=(5, 4), layout='constrained')
ax_t = fig_t.add_subplot(111)
ax_t.set_xlabel("Tiempo (s)")
linea_t, = ax_t.plot([], [], '-', lw=2, label="Temperatura (°C)")
linea_h, = ax_t.plot([], [], '-', lw=2, label="Humedad (%)")
linea_m, = ax_t.plot([], [], '--', label=f"Media últimas {N_MEDIA} (°C)")
linea_umbral = ax_t.axhline(umbral, ls=':', label="Umbral (°C)")
canvas_t = crear_lienzo(fig_t, marco_graf)

datos = crear_tarjeta(panel, "DATOS")
lbl_temp = crear_dato(datos, "Temperatura")
lbl_hum = crear_dato(datos, "Humedad")
lbl_media = crear_dato(datos, "Media")

ctrl = crear_tarjeta(panel, "CONTROLES")
btn_th = crear_boton(ctrl, "Parar T/H", boton_th)
btn_th.pack(fill='x', pady=2)
btn_media = crear_boton(ctrl, "Media en: TIERRA", boton_media)
btn_media.pack(fill='x', pady=2)
ent_per_th = crear_ajuste(ctrl, "Periodo T/H (s)", "3", "Aplicar", boton_periodo_th)
ent_umbral = crear_ajuste(ctrl, "Umbral temperatura (°C)", "30", "Aplicar", boton_umbral)



#  Vista: Radar 

marco_graf, panel = crear_vista('radar', "Radar (cm)")

fig_r = Figure(figsize=(5, 4), layout='constrained')
ax_r = fig_r.add_subplot(111, projection='polar')
ax_r.set_ylim(0, DIST_MAX)
puntero, = ax_r.plot([], [], '-', lw=2)          # Sensor frontal
puntero_tras, = ax_r.plot([], [], '--', lw=1)    # Sensor trasero
linea_radar, = ax_r.plot([], [], 'o-', markersize=5)  # Objetos
canvas_r = crear_lienzo(fig_r, marco_graf)

datos = crear_tarjeta(panel, "DATOS")
lbl_dist = crear_dato(datos, "Distancia")
lbl_angulo = crear_dato(datos, "Ángulo")
lbl_modo = crear_dato(datos, "Modo")

ctrl = crear_tarjeta(panel, "CONTROLES")
btn_dist = crear_boton(ctrl, "Parar distancia", boton_dist)
btn_dist.pack(fill='x', pady=2)
btn_rastreo = crear_boton(ctrl, "Modo rastreo", boton_rastreo)
btn_rastreo.pack(fill='x', pady=2)
ent_per_dist = crear_ajuste(ctrl, "Periodo distancia (s)", "0.1", "Aplicar", boton_periodo_dist)
ent_angulo = crear_ajuste(ctrl, "Ángulo fijo (0-359)", "90", "Fijar", boton_angulo)



#  Vista: Órbita 3D 

marco_graf, panel = crear_vista('orbita', "Órbita en 3D")

fig_o = Figure(figsize=(5, 4))
canvas_o = crear_lienzo(fig_o, marco_graf)     # El lienzo antes que los ejes 3D:
ax_o = fig_o.add_subplot(111, projection='3d', computed_zorder=False)   # así gira con el ratón
fig_o.subplots_adjust(left=0, right=1, bottom=0, top=1)
ax_o.set_proj_type('ortho')
ax_o.set_box_aspect((1, 1, 1), zoom=0.95)
poner_limites_orbita(LIM_ORBITA_KM)
for eje, nombre in [(ax_o.xaxis, "X (km)"), (ax_o.yaxis, "Y (km)"), (ax_o.zaxis, "Z (km)")]:
    eje.set_pane_color((0, 0, 0, 0))
    eje.set_label_text(nombre)

# ---- La Tierra (una esfera) y su ecuador ----
superficie_tierra = None       # La dibuja pintar_graficas() con el color del tema
_ang = np.linspace(0, 2 * np.pi, 181)
ECUADOR = np.column_stack((np.cos(_ang), np.sin(_ang), 0 * _ang)) * R_TIERRA_KM * 1.002
linea_ecuador, = ax_o.plot([], [], [], lw=1.5, zorder=2)

linea_oculta, = ax_o.plot([], [], [], ':', lw=1.2, alpha=0.5, zorder=3)
linea_orbita, = ax_o.plot([], [], [], '-', lw=2.2, zorder=4)
punto_sat, = ax_o.plot([], [], [], 'o', markersize=9, zorder=5)
ax_o.view_init(elev=25, azim=45)
canvas_o.mpl_connect('motion_notify_event',                  # Al girar con el ratón
                     lambda e: actualizar_orbita() if e.button else None)

datos = crear_tarjeta(panel, "DATOS")
lbl_x = crear_dato(datos, "X")
lbl_y = crear_dato(datos, "Y")
lbl_z = crear_dato(datos, "Z")
lbl_altura = crear_dato(datos, "Altura")

ctrl = crear_tarjeta(panel, "CONTROLES")
btn_pos = crear_boton(ctrl, "Parar posición", boton_pos)
btn_pos.pack(fill='x', pady=2)
ent_per_pos = crear_ajuste(ctrl, "Periodo posición (s)", "1", "Aplicar", boton_periodo_pos)

camara_3d = crear_tarjeta(panel, "PUNTO DE VISTA")
fila = pintar(tk.Frame(camara_3d), bg='panel')
fila.pack(fill='x', pady=2)
for texto, elev, azim in [("3D", 25, 45), ("Polo norte", 90, -90), ("Ecuador", 0, -90)]:
    crear_boton(fila, texto, lambda e=elev, a=azim: vista_orbita(e, a)).pack(
        side='left', fill='x', expand=True, padx=1)
crear_boton(camara_3d, "Borrar trayectoria", boton_borrar_orbita).pack(fill='x', pady=2)



#  Vista: Cámara 

marco_graf, panel = crear_vista('camara', "Cámara del satélite")

centro = pintar(tk.Frame(marco_graf), bg='panel')
centro.place(relx=0.5, rely=0.5, anchor='center')

lbl_foto = pintar(tk.Label(centro, bd=0), bg='visor')                  # Visor
lbl_foto.pack(pady=(0, 8))

lienzo_mosaico = pintar(tk.Canvas(centro, width=ANCHO_VISOR, height=ALTO_CASILLA,
                                  highlightthickness=0), bg='panel')   # Mosaico de trozos
lienzo_mosaico.pack()

datos = crear_tarjeta(panel, "ESTADO")
lbl_estado_foto = pintar(tk.Label(datos, text="Sin foto", font=FUENTE, wraplength=px(250), height=3),
                         bg='neutro', fg='texto_estado')
lbl_estado_foto.pack(fill='x')

ctrl = crear_tarjeta(panel, "CONTROLES")
btn_foto = crear_boton(ctrl, "Pedir foto", boton_foto)
btn_foto.pack(fill='x', pady=2)

leyenda = crear_tarjeta(panel, "TROZOS DE LA FOTO")
for color, texto in [('trozo_llegado', "Llegado"), ('trozo_falta', "Falta"),
                     ('trozo_pedido', "Pedido otra vez")]:
    fila = pintar(tk.Frame(leyenda), bg='panel')
    fila.pack(anchor='w', pady=2)
    pintar(tk.Frame(fila, width=px(14), height=px(14)), bg=color).pack(side='left')
    pintar(tk.Label(fila, text=texto, font=FUENTE), bg='panel', fg='texto').pack(side='left',
                                                                                 padx=6)

limpiar_visor()



#  Vista: Registro 

marco_graf, _ = crear_vista('registro', "Registro de eventos", con_panel=False)

f_filtros = pintar(tk.Frame(marco_graf), bg='panel')
f_filtros.pack(fill='x', padx=10, pady=8)


def crear_filtro(texto, inicial, ancho):
    """Añade "texto [casilla]" a la fila de filtros. Resultado: Entry."""
    pintar(tk.Label(f_filtros, text=texto, font=FUENTE), bg='panel', fg='texto').pack(side='left',
                                                                                      padx=(0, 3))
    entrada = crear_entrada(f_filtros, inicial, ancho)
    entrada.pack(side='left', padx=(0, 10), ipady=3)
    entrada.bind('<Return>', lambda evento: mostrar_registro())
    return entrada


ent_dia = crear_filtro("Día (AAAA-MM-DD)", date.today().isoformat(), 11)
ent_desde = crear_filtro("Desde (HH:MM)", "", 6)
ent_hasta = crear_filtro("Hasta (HH:MM)", "", 6)

var_tipo = tk.StringVar(value="TODOS")
menu_tipo = tk.OptionMenu(f_filtros, var_tipo, "TODOS", *R.TIPOS)
menu_tipo.config(relief='flat', highlightthickness=0, width=12)
pintar(menu_tipo, bg='entrada', fg='texto')
menu_tipo.pack(side='left')

f_botones_reg = pintar(tk.Frame(marco_graf), bg='panel')
f_botones_reg.pack(fill='x', padx=10)
crear_boton(f_botones_reg, "Filtrar / actualizar", mostrar_registro).pack(side='left')
crear_boton(f_botones_reg, "Ver todos", quitar_filtros).pack(side='left', padx=8)
lbl_total = pintar(tk.Label(f_botones_reg, text="", font=FUENTE), bg='panel', fg='texto_suave')
lbl_total.pack(side='right')

f_lista = pintar(tk.Frame(marco_graf), bg='panel')
f_lista.pack(fill='both', expand=True, padx=10, pady=10)
txt_registro = pintar(tk.Text(f_lista, width=60, height=10, font=('Consolas', 9), relief='flat',
                              wrap='word'), bg='panel', fg='texto')
barra = tk.Scrollbar(f_lista, command=txt_registro.yview)
txt_registro.config(yscrollcommand=barra.set)
barra.pack(side='right', fill='y')
txt_registro.pack(side='left', fill='both', expand=True)


#  BARRA INFERIOR: observaciones y último comando 

f_pie = pintar(tk.Frame(ventana), bg='barra')
f_pie.grid(row=2, column=0, columnspan=2, sticky='ew')

pintar(tk.Label(f_pie, text="Observación:", font=FUENTE), bg='barra',
       fg='texto_barra').pack(side='left', padx=(14, 6), pady=8)
ent_observacion = crear_entrada(f_pie, "", 45)
ent_observacion.pack(side='left', ipady=3)
ent_observacion.bind('<Return>', lambda evento: boton_observacion())   # Enter = guardar
crear_boton(f_pie, "Añadir", boton_observacion).pack(side='left', padx=6)

lbl_ultima_obs = pintar(tk.Label(f_pie, text="", font=FUENTE), bg='barra', fg='texto_barra')
lbl_ultima_obs.pack(side='left', padx=6)

lbl_cmd = pintar(tk.Label(f_pie, text="Comando: --", width=40, pady=3, font=FUENTE), bg='neutro',
                 fg='texto_estado')
lbl_cmd.pack(side='right', padx=10)

pintar_graficas()
mostrar_vista('th')



#  ARRANQUE

ventana.after(2000, leer_puerto)        # Esperamos a que el Arduino de tierra arranque
ventana.after(2000, revisar_comandos)
ventana.after(2000, revisar_foto)
ventana.mainloop()
