"""
==================================================================
 ESTACIÓN DE TIERRA - Versión 3
==================================================================
 Interfaz gráfica que recibe los datos del satélite (a través del
 Arduino de tierra) y le envía comandos.

 - Gráfica de temperatura, humedad y media de las 10 últimas.
 - Radar de 360º.
 - Órbita del satélite (punto 6.2).
 - Alarmas: sensores, comunicación, temperatura alta.
 - Comandos: se envían UNA vez al Arduino de tierra, que se encarga de
   hacerlos llegar al satélite (protocolo de silencio, ver protocolos.py).
   La interfaz espera la confirmación 8:<cod>:<valor> y avisa si no llega.
 - Checksum (6.1): lo comprueba el Arduino de tierra; la interfaz cuenta
   los mensajes corruptos descartados (aviso 10:) y permite activar la
   prueba de corrupción en el satélite.
 - Registro de eventos (6.4): comandos, alarmas y observaciones se guardan
   en eventos.txt (ver registro.py) y se consultan con filtros por día,
   hora y tipo desde el botón "Ver registro".
==================================================================
"""










# ==================================================================
#  LIBRERÍAS
# ==================================================================

import os
import time
import tkinter as tk
from datetime import date, datetime
from tkinter import messagebox

import numpy as np
import serial
from matplotlib.backends.backend_tkagg import FigureCanvasTkAgg
from matplotlib.figure import Figure
from matplotlib.patches import Circle

import protocolos as P
import registro as R
from cola_circular import CircularQueue










# ==================================================================
#  CONFIGURACIÓN
# ==================================================================


# ------------------------------ Puerto serie ------------------------------

PUERTO = 'COM7'
BAUDIOS = 9600



# ------------------------- Temperatura y humedad --------------------------

MAX_PUNTOS = 60          # Puntos que se ven en la gráfica de temperatura
N_MEDIA = 10             # Temperaturas que se usan para la media



# --------------------------------- Radar ----------------------------------

DIST_MAX = 70            # Radio máximo del radar (cm)
MEMORIA_RADAR = 5        # Segundos que un punto se queda en el radar
SALTO_MAX = 0            # Si dos puntos están a más grados, no se unen con línea



# -------------------------------- Órbita ----------------------------------

R_TIERRA_KM = 6371       # Radio de la Tierra (km) para dibujarla
LIM_ORBITA_KM = 8000     # Límite inicial de los ejes de la gráfica de órbita
MAX_PUNTOS_ORBITA = 300  # Posiciones que se guardan en la gráfica



# ------------------------------- Comandos ---------------------------------

TIMEOUT_CMD = 12         # Segundos sin confirmación -> "SIN CONFIRMAR"



# -------------------------- Registro de eventos ---------------------------

# Fichero de texto junto a este programa (no se borra al cerrar)
FICHERO_EVENTOS = os.path.join(os.path.dirname(os.path.abspath(__file__)), "eventos.txt")










# ==================================================================
#  VARIABLES GLOBALES
# ==================================================================


# ------------------------- Temperatura y humedad --------------------------

tiempos, temps, hums, medias = [], [], [], []
cola_temps = CircularQueue(N_MEDIA)
t0 = time.time()
ultimo_dato_th = time.time()



# --------------------------------- Radar ----------------------------------

radar = np.full(360, np.nan)   # Distancia medida en cada grado (NaN = nada)
radar_t = np.zeros(360)        # Momento en que se midió cada grado
angulo = 90                    # Ángulo actual del servo



# -------------------------------- Órbita ----------------------------------

orb_x, orb_y = [], []          # Posiciones recibidas del satélite (km)



# ------------------------ Estado de los controles -------------------------

th_activo = True
dist_activo = True
pos_activo = True
media_en_satelite = False
periodo_th = 3.0
umbral = 30.0
medias_altas = 0               # Medias seguidas por encima del umbral



# ------------------------------- Comandos ---------------------------------

comandos_pendientes = {}       # Código -> [comando, momento de envío]



# ----------------------- Alarmas y checksum -------------------------------

estado_alarmas = {}            # Nombre de alarma -> activa (para registrar solo los cambios)
num_corruptos = 0              # Mensajes descartados por checksum










# ==================================================================
#  FUNCIONES DE COMUNICACIÓN
# ==================================================================


def enviar(comando):
    """Envía un comando al Arduino de tierra y lo deja pendiente de
    confirmación. El Arduino de tierra se encarga de repetirlo por radio
    (protocolo de silencio) hasta que el satélite lo confirma.
    Parámetros: comando (str). Resultado: ninguno."""
    codigo, _ = P.valor_comando(comando)
    comandos_pendientes[codigo] = [comando, time.time()]
    try:
        ser.write((comando + '\n').encode())
    except serial.SerialException:
        poner_alarma(lbl_alarma_com, True, "Comunicación")
    lbl_cmd.config(text=f"Comando {comando}: enviando...", bg='khaki')
    registrar_evento(R.COMANDO, f"{P.describir_comando(comando)}  [{comando}]")



def revisar_comandos():
    """Avisa de los comandos que no se han confirmado en TIMEOUT_CMD
    segundos. Se vuelve a llamar a sí misma cada 500 ms.
    Parámetros: ninguno. Resultado: ninguno."""
    ahora = time.time()
    for codigo, (comando, t_envio) in list(comandos_pendientes.items()):
        if ahora - t_envio > TIMEOUT_CMD:
            del comandos_pendientes[codigo]
            lbl_cmd.config(text=f"Comando {comando}: SIN CONFIRMAR", bg='red')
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
        lbl_cmd.config(text=f"Comando {pendiente[0]}: confirmado", bg='lightgreen')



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
        poner_alarma(lbl_alarma_com, True, "Comunicación")

    # Si hace rato que no llegan datos de T/H, dejamos un hueco en la gráfica
    if th_activo and time.time() - ultimo_dato_th > max(5, 1.5 * periodo_th):
        anadir_hueco()

    dibujar()
    ventana.after(100, leer_puerto)



def procesar_linea(linea):
    """Interpreta una trama recibida según su código (ver protocolos.py).
    Parámetros: linea (str). Resultado: ninguno."""
    global angulo, ultimo_dato_th
    codigo, campos = P.parsear_trama(linea)
    try:

        # ---- 0: el satélite se ha callado para recibir un comando ----
        if codigo == P.SILENCIO:
            if comandos_pendientes:
                lbl_cmd.config(text="Satélite en silencio: enviando comando...",
                               bg='khaki')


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
            lbl_temp.config(text=f"Temperatura: {t:.1f} °C")
            lbl_hum.config(text=f"Humedad: {h:.1f} %")
            poner_alarma(lbl_alarma_th, False, "Sensor T/H")


        # ---- 2: distancias del radar ----
        elif codigo == P.DISTANCIA:
            d_front, d_tras, angulo, modo = P.parsear_distancia(campos)
            lbl_angulo.config(text=f"Ángulo: {angulo:.0f}°")
            lbl_modo.config(text="Modo: " + ["RASTREO", "MANUAL", "FIJO"][modo])
            if d_front == P.DIST_PARADA:
                lbl_dist.config(text="Distancia: parada")
            else:
                guardar_distancia(d_front, angulo)
                guardar_distancia(d_tras, P.angulo_trasero(angulo))
                lbl_dist.config(text=f"Distancia: {d_front:.0f} / {d_tras:.0f} cm")
                if d_front >= 0 or d_tras >= 0:
                    poner_alarma(lbl_alarma_dist, False, "Sensor distancia")


        # ---- 3: fallo del DHT11 ----
        elif codigo == P.FALLO_TH:
            poner_alarma(lbl_alarma_th, True, "Sensor T/H")
            anadir_hueco()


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


        # ---- 9: estado del enlace (lo envía el Arduino de tierra) ----
        elif codigo == P.ESTADO_ENLACE:
            poner_alarma(lbl_alarma_com, campos[0] == '1', "Comunicación")


        # ---- 10: mensaje corrupto descartado (checksum incorrecto) ----
        elif codigo == P.MSG_CORRUPTO:
            mensaje_corrupto()

    except (ValueError, IndexError):
        pass                                    # Trama mal formada: se ignora










# ==================================================================
#  FUNCIONES DE DATOS
# ==================================================================


def anadir_punto(t, h, media):
    """Añade un punto a la gráfica de temperatura (máximo MAX_PUNTOS).
    Parámetros: t, h, media (float). Resultado: ninguno."""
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
        lbl_temp.config(text="Temperatura: --")
        lbl_hum.config(text="Humedad: --")



def guardar_distancia(d, direccion):
    """Guarda una distancia en el radar (si no hay eco, borra el punto).
    Parámetros: d (cm), direccion (grados). Resultado: ninguno."""
    i = int(round(direccion)) % 360
    radar[i] = d if d >= 0 else np.nan
    radar_t[i] = time.time()



def guardar_posicion(x, y, z):
    """Añade una posición a la gráfica de la órbita y la redibuja.
    Parámetros: x, y, z en metros. Resultado: ninguno."""
    orb_x.append(x / 1000)
    orb_y.append(y / 1000)
    if len(orb_x) > MAX_PUNTOS_ORBITA:
        del orb_x[0], orb_y[0]
    linea_orbita.set_data(orb_x, orb_y)
    punto_sat.set_data([orb_x[-1]], [orb_y[-1]])

    # Si el punto se sale de los ejes, se amplían (igual que el código del guion)
    lim = ax_o.get_xlim()[1]
    if max(abs(orb_x[-1]), abs(orb_y[-1])) > lim:
        lim = max(abs(orb_x[-1]), abs(orb_y[-1])) * 1.1
        ax_o.set_xlim(-lim, lim)
        ax_o.set_ylim(-lim, lim)

    altura = (x * x + y * y + z * z) ** 0.5 / 1000 - R_TIERRA_KM
    lbl_pos.config(text=f"Posición: ({x/1000:.0f}, {y/1000:.0f}, {z/1000:.0f}) km  "
                        f"| Altura: {altura:.0f} km")
    canvas_o.draw_idle()



def comprobar_umbral(media):
    """Activa la alarma si hay 3 medias seguidas por encima del umbral.
    Parámetros: media (float). Resultado: ninguno."""
    global medias_altas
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
        etiqueta.config(text=nombre + ": FALLO", bg='red')
    else:
        etiqueta.config(text=nombre + ": OK", bg='lightgreen')

    if estado_alarmas.get(nombre, False) != activa:
        estado_alarmas[nombre] = activa
        registrar_evento(R.ALARMA, f"{nombre}: " + ("FALLO" if activa else "recuperado"))



def mensaje_corrupto():
    """Cuenta un mensaje descartado por checksum, lo muestra en naranja
    durante 2 s y lo apunta en el registro.
    Parámetros: ninguno. Resultado: ninguno."""
    global num_corruptos
    num_corruptos += 1
    lbl_corruptos.config(text=f"Mensajes corruptos: {num_corruptos}", bg='orange')
    ventana.after(2000, lambda: lbl_corruptos.config(bg='lightgray'))
    registrar_evento(R.ALARMA, "Mensaje corrupto descartado (checksum incorrecto)")



def registrar_evento(tipo, descripcion):
    """Guarda un evento en el fichero de registro sin parar la interfaz
    si el fichero no se puede escribir.
    Parámetros: tipo (str de R.TIPOS), descripcion (str). Resultado: ninguno."""
    try:
        R.registrar(FICHERO_EVENTOS, tipo, descripcion)
    except OSError as e:
        print("No se ha podido escribir el registro:", e)



def dibujar():
    """Actualiza la gráfica de temperatura y el radar con los datos actuales.
    Parámetros: ninguno. Resultado: ninguno."""

    # ---- Temperatura, humedad y media ----
    linea_t.set_data(tiempos, temps)
    linea_h.set_data(tiempos, hums)
    linea_m.set_data(tiempos, medias)
    ax_t.relim()
    ax_t.autoscale_view()
    canvas_t.draw_idle()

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










# ==================================================================
#  FUNCIONES DE LOS BOTONES
# ==================================================================


# ---------------------- Botón: Parar / Reanudar T/H -----------------------

def boton_th():
    """Para o reanuda el envío de temperatura/humedad."""
    global th_activo, ultimo_dato_th
    th_activo = not th_activo
    enviar(P.cmd_toggle_th(th_activo))
    if th_activo:
        btn_th.config(text="Parar T/H")
        ultimo_dato_th = time.time()
    else:
        btn_th.config(text="Reanudar T/H")
        anadir_hueco()



# ------------------- Botón: Parar / Reanudar distancia --------------------

def boton_dist():
    """Para o reanuda el envío de distancias."""
    global dist_activo
    dist_activo = not dist_activo
    enviar(P.cmd_toggle_dist(dist_activo))
    btn_dist.config(text="Parar distancia" if dist_activo else "Reanudar distancia")



# -------------------- Botón: Parar / Reanudar posición --------------------

def boton_pos():
    """Para o reanuda el envío de la posición del satélite."""
    global pos_activo
    pos_activo = not pos_activo
    enviar(P.cmd_toggle_pos(pos_activo))
    btn_pos.config(text="Parar posición" if pos_activo else "Reanudar posición")



# ------------------- Botón: Media en TIERRA / SATÉLITE --------------------

def boton_media():
    """Cambia dónde se calcula la media (tierra o satélite)."""
    global media_en_satelite
    media_en_satelite = not media_en_satelite
    enviar(P.cmd_origen_media(media_en_satelite))
    btn_media.config(text="Media en: SATÉLITE" if media_en_satelite else "Media en: TIERRA")



# --------------------------- Botón: Modo rastreo --------------------------

def boton_rastreo():
    """Vuelve al modo rastreo (barrido automático)."""
    enviar(P.cmd_modo_auto())



# ------------------- Botón: Aplicar periodos (T/H y dist) -----------------

def boton_periodos():
    """Envía los nuevos periodos de T/H y distancia (en segundos)."""
    global periodo_th
    try:
        th = float(ent_per_th.get())
        dist = float(ent_per_dist.get())
    except ValueError:
        messagebox.showerror("Error", "Los periodos deben ser números")
        return
    if not (1 <= th <= 60 and 0.05 <= dist <= 5):
        messagebox.showerror("Error", "T/H: entre 1 y 60 s\nDistancia: entre 0.05 y 5 s")
        return
    periodo_th = th
    enviar(P.cmd_periodo_th(th * 1000))
    enviar(P.cmd_periodo_dist(dist * 1000))     # El Arduino de tierra los pone en cola



# --------------------- Botón: Aplicar periodo posición --------------------

def boton_periodo_pos():
    """Envía el nuevo periodo de envío de la posición (en segundos)."""
    try:
        per = float(ent_per_pos.get())
    except ValueError:
        messagebox.showerror("Error", "El periodo debe ser un número")
        return
    if not 0.5 <= per <= 10:
        messagebox.showerror("Error", "Posición: entre 0.5 y 10 s")
        return
    enviar(P.cmd_periodo_pos(per * 1000))



# --------------------------- Botón: Fijar ángulo --------------------------

def boton_angulo():
    """Orienta el radar al ángulo escrito (0-359)."""
    try:
        ang = int(ent_angulo.get())
    except ValueError:
        messagebox.showerror("Error", "El ángulo debe ser un número entero")
        return
    if not 0 <= ang <= 359:
        messagebox.showerror("Error", "El ángulo debe estar entre 0 y 359")
        return
    enviar(P.cmd_angulo_fijo(ang))



# -------------------------- Botón: Aplicar umbral -------------------------

def boton_umbral():
    """Cambia el umbral de la alarma de temperatura (no se envía al satélite)."""
    global umbral, medias_altas
    try:
        umbral = float(ent_umbral.get())
    except ValueError:
        messagebox.showerror("Error", "El umbral debe ser un número")
        return
    medias_altas = 0
    poner_alarma(lbl_alarma_temp, False, "Temperatura alta")



# ------------------- Botón: Probar checksum (corromper) -------------------

def boton_corromper():
    """Activa en el satélite la prueba de checksum: altera 1 de cada N
    mensajes después de calcular su checksum (0 = desactivada)."""
    try:
        cada = int(ent_corromper.get())
    except ValueError:
        messagebox.showerror("Error", "Escribe un número entero (0 = desactivado)")
        return
    if not 0 <= cada <= 1000:
        messagebox.showerror("Error", "Debe estar entre 0 y 1000")
        return
    enviar(P.cmd_corromper(cada))



# ----------------------- Botón: Añadir observación ------------------------

def boton_observacion():
    """Guarda en el registro la observación escrita por el usuario."""
    texto = ent_observacion.get().strip()
    if not texto:
        messagebox.showerror("Error", "Escribe primero la observación")
        return
    registrar_evento(R.OBSERVACION, texto)
    ent_observacion.delete(0, tk.END)
    lbl_ultima_obs.config(text=f"Guardada: {texto[:40]}")



# -------------------------- Botón: Ver registro ---------------------------

def boton_ver_registro():
    """Abre una ventana para consultar los eventos guardados, filtrando
    por día, franja horaria y tipo de evento."""
    win = tk.Toplevel(ventana)
    win.title("Registro de eventos")


    # ---- Filtros ----
    f_filtros = tk.LabelFrame(win, text="Filtros (vacío = sin filtro)")
    f_filtros.pack(fill='x', padx=5, pady=5)

    tk.Label(f_filtros, text="Día (AAAA-MM-DD):").grid(row=0, column=0, sticky='e')
    ent_dia = tk.Entry(f_filtros, width=12)
    ent_dia.insert(0, date.today().isoformat())
    ent_dia.grid(row=0, column=1, padx=3)

    tk.Label(f_filtros, text="Desde (HH:MM):").grid(row=0, column=2, sticky='e')
    ent_desde = tk.Entry(f_filtros, width=6)
    ent_desde.grid(row=0, column=3, padx=3)

    tk.Label(f_filtros, text="Hasta (HH:MM):").grid(row=0, column=4, sticky='e')
    ent_hasta = tk.Entry(f_filtros, width=6)
    ent_hasta.grid(row=0, column=5, padx=3)

    tk.Label(f_filtros, text="Tipo:").grid(row=0, column=6, sticky='e')
    var_tipo = tk.StringVar(value="TODOS")
    tk.OptionMenu(f_filtros, var_tipo, "TODOS", *R.TIPOS).grid(row=0, column=7, padx=3)


    # ---- Lista de eventos ----
    f_lista = tk.Frame(win)
    f_lista.pack(fill='both', expand=True, padx=5)
    txt = tk.Text(f_lista, width=110, height=25, font=('Courier', 9))
    barra = tk.Scrollbar(f_lista, command=txt.yview)
    txt.config(yscrollcommand=barra.set)
    txt.pack(side='left', fill='both', expand=True)
    barra.pack(side='right', fill='y')
    txt.tag_config(R.COMANDO, foreground='blue')
    txt.tag_config(R.ALARMA, foreground='red')
    txt.tag_config(R.OBSERVACION, foreground='darkgreen')

    lbl_total = tk.Label(win, text="")
    lbl_total.pack(anchor='w', padx=5)


    def leer_hora(entrada, segundos):
        """Convierte el texto HH:MM de un filtro en hora (None si está vacío)."""
        texto = entrada.get().strip()
        if not texto:
            return None
        return datetime.strptime(texto, "%H:%M").time().replace(second=segundos)


    def mostrar():
        """Aplica los filtros y muestra los eventos que los cumplen."""
        try:
            texto_dia = ent_dia.get().strip()
            dia = datetime.strptime(texto_dia, "%Y-%m-%d").date() if texto_dia else None
            desde = leer_hora(ent_desde, 0)
            hasta = leer_hora(ent_hasta, 59)
        except ValueError:
            messagebox.showerror("Error", "Formato: día AAAA-MM-DD, horas HH:MM", parent=win)
            return
        tipo = None if var_tipo.get() == "TODOS" else var_tipo.get()
        eventos = R.filtrar(R.leer_eventos(FICHERO_EVENTOS), dia, desde, hasta, tipo)

        txt.config(state='normal')
        txt.delete('1.0', tk.END)
        for e in eventos:
            linea = f"{e['momento']:%Y-%m-%d %H:%M:%S}   {e['tipo']:<12} {e['descripcion']}\n"
            txt.insert(tk.END, linea, e['tipo'])
        txt.config(state='disabled')
        txt.see(tk.END)
        lbl_total.config(text=f"{len(eventos)} eventos")


    def quitar_filtros():
        """Vacía los filtros y muestra todos los eventos."""
        for entrada in (ent_dia, ent_desde, ent_hasta):
            entrada.delete(0, tk.END)
        var_tipo.set("TODOS")
        mostrar()


    tk.Button(f_filtros, text="Filtrar", command=mostrar).grid(row=0, column=8, padx=5)
    tk.Button(f_filtros, text="Ver todos", command=quitar_filtros).grid(row=0, column=9, padx=5)
    tk.Button(f_filtros, text="Actualizar", command=mostrar).grid(row=0, column=10, padx=5)
    mostrar()



# ---------------------------- Cerrar ventana ------------------------------

def cerrar():
    """Cierra el puerto serie y la ventana."""
    ser.close()
    ventana.destroy()










# ==================================================================
#  INTERFAZ
# ==================================================================


# ---------------------------- Puerto y ventana ----------------------------

try:
    ser = serial.Serial(PUERTO, BAUDIOS, timeout=0.1)
except serial.SerialException:
    messagebox.showerror("Error", f"No se puede abrir el puerto {PUERTO}")
    raise SystemExit

ventana = tk.Tk()
ventana.title("Estación de tierra")
ventana.protocol("WM_DELETE_WINDOW", cerrar)






# ================= GRÁFICA 1: Temperatura, humedad y media ================

fig_t = Figure(figsize=(5, 3.5))
ax_t = fig_t.add_subplot(111)
ax_t.set_title("Temperatura y humedad")
ax_t.set_xlabel("Tiempo (s)")
linea_t, = ax_t.plot([], [], 'r-', label="Temperatura (°C)")
linea_h, = ax_t.plot([], [], 'b-', label="Humedad (%)")
linea_m, = ax_t.plot([], [], 'k--', label=f"Media últimas {N_MEDIA} (°C)")
ax_t.legend(loc='upper left')
canvas_t = FigureCanvasTkAgg(fig_t, master=ventana)
canvas_t.get_tk_widget().grid(row=0, column=0)






# ============================ GRÁFICA 2: Radar ============================

fig_r = Figure(figsize=(4, 3.5))
ax_r = fig_r.add_subplot(111, projection='polar')
ax_r.set_title("Radar (cm)")
ax_r.set_ylim(0, DIST_MAX)
puntero, = ax_r.plot([], [], 'g-', lw=2)          # Sensor frontal
puntero_tras, = ax_r.plot([], [], 'g--', lw=1)    # Sensor trasero
linea_radar, = ax_r.plot([], [], 'o-', color='r', markersize=3)  # Objetos detectados
fig_r.tight_layout()
canvas_r = FigureCanvasTkAgg(fig_r, master=ventana)
canvas_r.get_tk_widget().grid(row=0, column=1)






# ======================== GRÁFICA 3: Órbita (6.2) =========================

fig_o = Figure(figsize=(3.8, 3.5))
ax_o = fig_o.add_subplot(111)
ax_o.set_title("Órbita (vista desde el polo norte)")
ax_o.set_xlabel("X (km)")
ax_o.set_ylabel("Y (km)")
ax_o.set_xlim(-LIM_ORBITA_KM, LIM_ORBITA_KM)
ax_o.set_ylim(-LIM_ORBITA_KM, LIM_ORBITA_KM)
ax_o.set_aspect('equal', 'box')
ax_o.grid(True)
ax_o.add_patch(Circle((0, 0), R_TIERRA_KM, color='orange', fill=False, label="Tierra"))
linea_orbita, = ax_o.plot([], [], 'b.-', markersize=2, lw=1, label="Órbita")
punto_sat, = ax_o.plot([], [], 'ro', markersize=6, label="Satélite")
ax_o.legend(loc='upper right', fontsize=7)
fig_o.tight_layout()
canvas_o = FigureCanvasTkAgg(fig_o, master=ventana)
canvas_o.get_tk_widget().grid(row=0, column=2)






# ============================ DATOS ACTUALES ==============================

f_datos = tk.LabelFrame(ventana, text="Datos")
f_datos.grid(row=1, column=0, columnspan=3, sticky='ew', padx=5)

lbl_temp = tk.Label(f_datos, text="Temperatura: --", width=20)
lbl_hum = tk.Label(f_datos, text="Humedad: --", width=16)
lbl_dist = tk.Label(f_datos, text="Distancia: --", width=24)
lbl_angulo = tk.Label(f_datos, text="Ángulo: --", width=12)
lbl_modo = tk.Label(f_datos, text="Modo: --", width=16)
lbl_pos = tk.Label(f_datos, text="Posición: --", width=44)

for i, lbl in enumerate([lbl_temp, lbl_hum, lbl_dist, lbl_angulo, lbl_modo, lbl_pos]):
    lbl.grid(row=0, column=i, padx=5, pady=3)






# =============================== ALARMAS ==================================

f_alarmas = tk.LabelFrame(ventana, text="Alarmas")
f_alarmas.grid(row=2, column=0, columnspan=3, sticky='ew', padx=5)

lbl_alarma_th = tk.Label(f_alarmas, width=22)
lbl_alarma_dist = tk.Label(f_alarmas, width=22)
lbl_alarma_com = tk.Label(f_alarmas, width=22)
lbl_alarma_temp = tk.Label(f_alarmas, width=22)

for i, (lbl, nombre) in enumerate([(lbl_alarma_th, "Sensor T/H"),
                                   (lbl_alarma_dist, "Sensor distancia"),
                                   (lbl_alarma_com, "Comunicación"),
                                   (lbl_alarma_temp, "Temperatura alta")]):
    lbl.grid(row=0, column=i, padx=5, pady=3)
    poner_alarma(lbl, False, nombre)


# ---- Estado del último comando enviado ----
lbl_cmd = tk.Label(f_alarmas, text="Comando: --", width=40)
lbl_cmd.grid(row=0, column=4, padx=5, pady=3)


# ---- Mensajes descartados por checksum ----
lbl_corruptos = tk.Label(f_alarmas, text="Mensajes corruptos: 0", width=22, bg='lightgray')
lbl_corruptos.grid(row=0, column=5, padx=5, pady=3)






# =============================== CONTROLES ================================

f_ctrl = tk.LabelFrame(ventana, text="Controles")
f_ctrl.grid(row=3, column=0, columnspan=3, sticky='ew', padx=5, pady=5)



# ---- Fila 0: botones de parar / reanudar y modos ----

btn_th = tk.Button(f_ctrl, text="Parar T/H", width=16, command=boton_th)
btn_th.grid(row=0, column=0, padx=5, pady=3)

btn_dist = tk.Button(f_ctrl, text="Parar distancia", width=16, command=boton_dist)
btn_dist.grid(row=0, column=1, padx=5)

btn_media = tk.Button(f_ctrl, text="Media en: TIERRA", width=16, command=boton_media)
btn_media.grid(row=0, column=2, padx=5)

btn_rastreo = tk.Button(f_ctrl, text="Modo rastreo", width=16, command=boton_rastreo)
btn_rastreo.grid(row=0, column=3, padx=5)

btn_pos = tk.Button(f_ctrl, text="Parar posición", width=16, command=boton_pos)
btn_pos.grid(row=0, column=4, padx=5)



# ---- Fila 1: periodos de T/H y distancia ----

tk.Label(f_ctrl, text="Periodo T/H (s):").grid(row=1, column=0, sticky='e')
ent_per_th = tk.Entry(f_ctrl, width=6)
ent_per_th.insert(0, "3")
ent_per_th.grid(row=1, column=1, sticky='w')

tk.Label(f_ctrl, text="Periodo distancia (s):").grid(row=1, column=2, sticky='e')
ent_per_dist = tk.Entry(f_ctrl, width=6)
ent_per_dist.insert(0, "0.1")
ent_per_dist.grid(row=1, column=3, sticky='w')

btn_periodos = tk.Button(f_ctrl, text="Aplicar periodos", command=boton_periodos)
btn_periodos.grid(row=1, column=4, padx=5)



# ---- Fila 2: ángulo fijo y umbral de temperatura ----

tk.Label(f_ctrl, text="Ángulo fijo (0-359):").grid(row=2, column=0, sticky='e')
ent_angulo = tk.Entry(f_ctrl, width=6)
ent_angulo.insert(0, "90")
ent_angulo.grid(row=2, column=1, sticky='w')

btn_angulo = tk.Button(f_ctrl, text="Fijar ángulo", command=boton_angulo)
btn_angulo.grid(row=2, column=2, sticky='w')

tk.Label(f_ctrl, text="Umbral temperatura (°C):").grid(row=2, column=3, sticky='e')
ent_umbral = tk.Entry(f_ctrl, width=6)
ent_umbral.insert(0, "30")
ent_umbral.grid(row=2, column=4, sticky='w')

btn_umbral = tk.Button(f_ctrl, text="Aplicar umbral", command=boton_umbral)
btn_umbral.grid(row=2, column=5, padx=5)



# ---- Fila 3: periodo de la posición ----

tk.Label(f_ctrl, text="Periodo posición (s):").grid(row=3, column=0, sticky='e')
ent_per_pos = tk.Entry(f_ctrl, width=6)
ent_per_pos.insert(0, "1")
ent_per_pos.grid(row=3, column=1, sticky='w')

btn_periodo_pos = tk.Button(f_ctrl, text="Aplicar periodo posición", command=boton_periodo_pos)
btn_periodo_pos.grid(row=3, column=2, sticky='w', pady=3)



# ---- Fila 3 (derecha): prueba del checksum ----

tk.Label(f_ctrl, text="Corromper 1 de cada (0 = no):").grid(row=3, column=3, sticky='e')
ent_corromper = tk.Entry(f_ctrl, width=6)
ent_corromper.insert(0, "5")
ent_corromper.grid(row=3, column=4, sticky='w')

btn_corromper = tk.Button(f_ctrl, text="Probar checksum", command=boton_corromper)
btn_corromper.grid(row=3, column=5, padx=5)






# ========================== REGISTRO DE EVENTOS ===========================

f_registro = tk.LabelFrame(ventana, text="Registro de eventos")
f_registro.grid(row=4, column=0, columnspan=3, sticky='ew', padx=5, pady=5)


# ---- Observaciones del usuario ----

tk.Label(f_registro, text="Observación:").grid(row=0, column=0, sticky='e', padx=3)
ent_observacion = tk.Entry(f_registro, width=60)
ent_observacion.grid(row=0, column=1, padx=3, pady=3)
ent_observacion.bind('<Return>', lambda evento: boton_observacion())   # Enter = guardar

btn_observacion = tk.Button(f_registro, text="Añadir observación", command=boton_observacion)
btn_observacion.grid(row=0, column=2, padx=5)


# ---- Consulta del registro ----

btn_ver_registro = tk.Button(f_registro, text="Ver registro", width=16, command=boton_ver_registro)
btn_ver_registro.grid(row=0, column=3, padx=5)

lbl_ultima_obs = tk.Label(f_registro, text="", fg='darkgreen')
lbl_ultima_obs.grid(row=0, column=4, padx=5)










# ==================================================================
#  ARRANQUE
# ==================================================================

ventana.after(2000, leer_puerto)        # Esperamos a que el Arduino de tierra arranque
ventana.after(2000, revisar_comandos)
ventana.mainloop()


#          Fin :)))
