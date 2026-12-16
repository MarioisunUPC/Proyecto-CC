"""
Colores de la interfaz de la estación de tierra (v4.0).

TODOS los colores del programa están aquí. Hay tres temas, que se eligen
con el desplegable de arriba. Cada color es un código "#RRGGBB".
"""

TEMAS = {


    # ==================== A · Espacio profundo ====================
    "A · Espacio profundo": {
        # ---- Ventana ----
        'fondo':          '#0B1020',
        'barra':          '#070B17',
        'texto_barra':    '#E8ECF8',
        'menu':           '#101830',
        'texto_menu':     '#C7D0EA',
        'menu_activo':    '#2A3A6B',
        # ---- Paneles ----
        'panel':          '#151C33',
        'borde':          '#2A3558',
        'texto':          '#E8ECF8',
        'texto_suave':    '#93A0C4',
        # ---- Botones y casillas ----
        'boton':          '#4CC9F0',
        'texto_boton':    '#0B1020',
        'entrada':        '#0F1528',
        # ---- Estados (alarmas y avisos) ----
        'ok':             '#3DDC97',
        'fallo':          '#FF6B6B',
        'aviso':          '#FFD166',
        'neutro':         '#93A0C4',
        'texto_estado':   '#0B1020',
        # ---- Gráfica de temperatura y humedad ----
        'temperatura':    '#FFB703',
        'humedad':        '#4CC9F0',
        'media':          '#E8ECF8',
        'umbral':         '#FF6B6B',
        'rejilla':        '#2A3558',
        # ---- Radar ----
        'radar_barrido':  '#4CC9F0',
        'radar_objetos':  '#FFB703',
        # ---- Órbita 3D ----
        'tierra':         '#1D4E89',
        'tierra_lineas':  '#4C7FC0',
        'orbita':         '#FFB703',
        'satelite':       '#FF6B6B',
        # ---- Cámara ----
        'visor':          '#070B17',
        'trozo_falta':    '#2A3558',
        'trozo_llegado':  '#3DDC97',
        'trozo_pedido':   '#FFD166',
    },


    # ==================== B · Control de misión ====================
    "B · Control de misión": {
        # ---- Ventana ----
        'fondo':          '#101312',
        'barra':          '#090B0A',
        'texto_barra':    '#39D98A',
        'menu':           '#141917',
        'texto_menu':     '#C4D6CB',
        'menu_activo':    '#26372E',
        # ---- Paneles ----
        'panel':          '#1A201D',
        'borde':          '#2F3A35',
        'texto':          '#E3EFE7',
        'texto_suave':    '#8DA396',
        # ---- Botones y casillas ----
        'boton':          '#39D98A',
        'texto_boton':    '#08140E',
        'entrada':        '#121715',
        # ---- Estados (alarmas y avisos) ----
        'ok':             '#39D98A',
        'fallo':          '#FF5D5D',
        'aviso':          '#FFB020',
        'neutro':         '#8DA396',
        'texto_estado':   '#08140E',
        # ---- Gráfica de temperatura y humedad ----
        'temperatura':    '#FFB020',
        'humedad':        '#4DA3FF',
        'media':          '#E3EFE7',
        'umbral':         '#FF5D5D',
        'rejilla':        '#2F3A35',
        # ---- Radar ----
        'radar_barrido':  '#39D98A',
        'radar_objetos':  '#FFB020',
        # ---- Órbita 3D ----
        'tierra':         '#14573C',
        'tierra_lineas':  '#39D98A',
        'orbita':         '#FFB020',
        'satelite':       '#FF5D5D',
        # ---- Cámara ----
        'visor':          '#090B0A',
        'trozo_falta':    '#2F3A35',
        'trozo_llegado':  '#39D98A',
        'trozo_pedido':   '#FFB020',
    },


    # ==================== D · Marte ====================
    "D · Marte": {
        # ---- Ventana ----
        'fondo':          '#1C1210',
        'barra':          '#120B09',
        'texto_barra':    '#F7EBE4',
        'menu':           '#231714',
        'texto_menu':     '#E8D5CC',
        'menu_activo':    '#6B3524',
        # ---- Paneles ----
        'panel':          '#2A1C18',
        'borde':          '#4A332B',
        'texto':          '#F7EBE4',
        'texto_suave':    '#BFA297',
        # ---- Botones y casillas ----
        'boton':          '#E4572E',
        'texto_boton':    '#FFFFFF',
        'entrada':        '#1F1412',
        # ---- Estados (alarmas y avisos) ----
        'ok':             '#8FCB9B',
        'fallo':          '#FF6F59',
        'aviso':          '#F3A712',
        'neutro':         '#BFA297',
        'texto_estado':   '#1C1210',
        # ---- Gráfica de temperatura y humedad ----
        'temperatura':    '#E4572E',
        'humedad':        '#76B0A8',
        'media':          '#F7EBE4',
        'umbral':         '#F3A712',
        'rejilla':        '#4A332B',
        # ---- Radar ----
        'radar_barrido':  '#76B0A8',
        'radar_objetos':  '#F3A712',
        # ---- Órbita 3D ----
        'tierra':         '#9C4A2F',
        'tierra_lineas':  '#D98E6E',
        'orbita':         '#F3A712',
        'satelite':       '#F7EBE4',
        # ---- Cámara ----
        'visor':          '#120B09',
        'trozo_falta':    '#4A332B',
        'trozo_llegado':  '#8FCB9B',
        'trozo_pedido':   '#F3A712',
    },
}


# Tema con el que arranca el programa
TEMA_INICIAL = "A · Espacio profundo"
