"""
Montaje de una foto que llega por radio en trozos (cámara ESP32, v4.0).

La ESP32 parte el JPEG en trozos de TAM_TROZO bytes y el satélite los
envía uno por ventana. Aquí se van guardando en su sitio, se sabe cuáles
faltan y se dibuja lo que ya ha llegado.

Cómo se ve aparecer la foto: un JPEG se decodifica de arriba abajo, así
que con los primeros N bytes ya se pueden pintar las primeras filas con
su calidad final (lo que falta sale en gris). Solo se usan los bytes
SEGUIDOS desde el principio: si falta un trozo en medio, lo de después
no se puede colocar hasta que llegue (por eso se pide otra vez).
"""










# ==================================================================
#  LIBRERÍAS
# ==================================================================

import io

from PIL import Image, ImageFile


# Permite abrir un JPEG cortado: pinta lo que hay y deja el resto en gris
ImageFile.LOAD_TRUNCATED_IMAGES = True

MIN_BYTES_IMAGEN = 700         # Por debajo aún no ha llegado la cabecera del JPEG










# ==================================================================
#  FOTO EN TROZOS
# ==================================================================


class FotoEnTrozos:
    """Foto que se va completando trozo a trozo."""



    # ---------------------------- Creación ----------------------------

    def __init__(self, tamano, num_trozos, tam_trozo):
        """Prepara una foto vacía.
        Parámetros: tamano (bytes del JPEG), num_trozos (int),
          tam_trozo (bytes de cada trozo salvo el último).
        Resultado: ninguno."""
        self.tamano = tamano
        self.num_trozos = num_trozos
        self.tam_trozo = tam_trozo
        self._trozos = [None] * num_trozos
        self._recibidos = 0



    # ---------------------------- Escritura ---------------------------

    def anadir(self, n, datos):
        """Guarda un trozo en su sitio.
        Parámetros: n (int, número de trozo), datos (bytes).
        Resultado: True si es nuevo; False si ya estaba.
        Lanza ValueError si el número o el tamaño no cuadran con la foto."""
        if not 0 <= n < self.num_trozos:
            raise ValueError(f"Trozo {n} fuera de la foto")
        if len(datos) != self.bytes_del_trozo(n):
            raise ValueError(f"El trozo {n} tiene un tamaño incorrecto")
        if self._trozos[n] is not None:
            return False
        self._trozos[n] = datos
        self._recibidos += 1
        return True



    # ---------------------------- Consulta ----------------------------

    def bytes_del_trozo(self, n):
        """Bytes que debe tener el trozo n (el último puede ser más corto).
        Parámetros: n (int). Resultado: int."""
        return min(self.tam_trozo, self.tamano - n * self.tam_trozo)


    def tiene(self, n):
        """Indica si el trozo n ya ha llegado.
        Parámetros: n (int). Resultado: bool."""
        return self._trozos[n] is not None


    def recibidos(self):
        """Número de trozos recibidos. Resultado: int."""
        return self._recibidos


    def completa(self):
        """Indica si han llegado todos los trozos. Resultado: bool."""
        return self._recibidos == self.num_trozos


    def ultimo_recibido(self):
        """Número del trozo más alto recibido (-1 si no hay ninguno).
        Parámetros: ninguno. Resultado: int."""
        for i in range(self.num_trozos - 1, -1, -1):
            if self._trozos[i] is not None:
                return i
        return -1


    def huecos(self):
        """Números de los trozos que faltan, en orden.
        Parámetros: ninguno. Resultado: list de int."""
        return [i for i, t in enumerate(self._trozos) if t is None]


    def bytes_seguidos(self):
        """Bytes recibidos sin huecos desde el principio de la foto.
        Parámetros: ninguno. Resultado: bytes."""
        partes = []
        for t in self._trozos:
            if t is None:
                break
            partes.append(t)
        return b"".join(partes)



    # ----------------------------- Imagen -----------------------------

    def imagen_parcial(self):
        """Decodifica lo que ha llegado seguido (lo que falta sale en gris).
        Parámetros: ninguno.
        Resultado: PIL.Image, o None si aún no se puede dibujar nada."""
        datos = self.bytes_seguidos()
        if len(datos) < MIN_BYTES_IMAGEN:
            return None
        try:
            imagen = Image.open(io.BytesIO(datos))
            imagen.load()
            return imagen.convert('RGB')
        except (OSError, SyntaxError, ValueError):
            return None                         # Cabecera aún incompleta


    def guardar(self, ruta):
        """Guarda el JPEG completo en un fichero.
        Parámetros: ruta (str). Resultado: ninguno.
        Lanza ValueError si la foto no está completa."""
        if not self.completa():
            raise ValueError("La foto no está completa")
        with open(ruta, 'wb') as f:
            f.write(b"".join(self._trozos))
