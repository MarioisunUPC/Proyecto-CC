"""Tests de la v4.1:  python -m unittest discover tests   (desde la raiz del repo)"""
import base64
import io
import os
import random
import sys
import tempfile
import unittest

RAIZ = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(RAIZ, "estacion_tierra"))
sys.path.insert(0, os.path.join(RAIZ, "tools"))

import protocolos_v4_0 as P
import registro_v4_0 as R
from cola_circular_v4_0 import CircularQueue
from foto_v4_0 import FotoEnTrozos
from PIL import Image


class TestProtocolo(unittest.TestCase):
    def test_checksum(self):
        self.assertEqual(P.anadir_checksum("1:23.4:45.0"), "1:23.4:45.0*33")
        self.assertEqual(P.verificar_checksum("1:23.4:45.0*33"), (True, "1:23.4:45.0"))
        self.assertFalse(P.verificar_checksum("1:23.5:45.0*33")[0])

    def test_comandos_de_camara(self):
        self.assertEqual(P.cmd_pedir_foto(7), "12:7")
        self.assertEqual(P.valor_comando(P.cmd_reenviar_trozo(12)), ("13", 12))

    def test_foto_info(self):
        self.assertEqual(P.parsear_foto_info(["90", "2"]), (90, 2))
        with self.assertRaises(ValueError):
            P.parsear_foto_info(["90", "3"])


class TestFoto(unittest.TestCase):
    def jpeg(self):
        imagen = Image.effect_noise((160, 120), 60).convert("RGB")
        b = io.BytesIO()
        imagen.save(b, "JPEG", quality=20)
        return b.getvalue()

    def test_montaje_desordenado_y_guardado(self):
        jpg = self.jpeg()
        n = -(-len(jpg) // P.TAM_TROZO)
        foto = FotoEnTrozos(len(jpg), n, P.TAM_TROZO)
        orden = list(range(n))
        random.shuffle(orden)
        for i in orden:
            linea = f"12:{i}:{base64.b64encode(jpg[i * 45:(i + 1) * 45]).decode()}"
            _, campos = P.parsear_trama(linea)
            foto.anadir(*P.parsear_trozo(campos))
        self.assertTrue(foto.completa())
        ruta = tempfile.mktemp(suffix=".jpg")
        foto.guardar(ruta)
        with open(ruta, "rb") as f:
            self.assertEqual(f.read(), jpg)

    def test_huecos_y_reenvio(self):
        jpg = self.jpeg()
        n = -(-len(jpg) // P.TAM_TROZO)
        foto = FotoEnTrozos(len(jpg), n, P.TAM_TROZO)
        for i in range(n):
            if i != 3:
                foto.anadir(i, jpg[i * 45:(i + 1) * 45])
        self.assertEqual(foto.huecos(), [3])
        self.assertFalse(foto.completa())
        foto.anadir(3, jpg[3 * 45:4 * 45])
        self.assertTrue(foto.completa())


class TestVarios(unittest.TestCase):
    def test_cola_circular(self):
        q = CircularQueue(3)
        for v in (1, 2, 3, 4):
            q.push(v)
        self.assertEqual(q.to_list(), [2, 3, 4])
        self.assertEqual(q.mean(), 3)

    def test_registro(self):
        fichero = tempfile.mktemp()
        R.registrar(fichero, R.FOTO, "a;b")
        self.assertEqual(R.leer_eventos(fichero)[0]["descripcion"], "a,b")


class TestCifrado(unittest.TestCase):
    def setUp(self):
        try:
            import cripto_referencia_v4_1 as C
            self.C = C
            self.clave, self.iv = C.leer_claves(os.path.join(RAIZ, "satelite_v4.1", "claves_v4_1.h"))
        except (ImportError, SystemExit, OSError):
            self.skipTest("Falta pycryptodome o claves_v4_1.h")

    def test_ida_y_vuelta(self):
        C = self.C
        for d in (1, 2):
            trama = C.cifrar_trama(self.clave, self.iv, d, 123456, "1:23.4:45.0*33\n" * 10)
            self.assertEqual(C.descifrar_trama(self.clave, self.iv, d, trama), (123456, "1:23.4:45.0*33\n" * 10))


if __name__ == "__main__":
    unittest.main()
