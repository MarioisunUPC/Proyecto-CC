"""Tests de la v4.7:  python -m unittest discover tests   (desde la raiz del repo)"""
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

import protocolos_v4_7 as P
import registro_v4_7 as R
from cola_circular_v4_7 import CircularQueue
from foto_v4_7 import FotoEnTrozos
from PIL import Image


class TestProtocolo(unittest.TestCase):
    def test_checksum(self):
        self.assertEqual(P.anadir_checksum("1:23.4:45.0"), "1:23.4:45.0*33")
        self.assertEqual(P.verificar_checksum("1:23.4:45.0*33"), (True, "1:23.4:45.0"))
        self.assertFalse(P.verificar_checksum("1:23.5:45.0*33")[0])

    def test_comandos_de_camara(self):
        self.assertEqual(P.cmd_pedir_foto(7), "12:7")
        self.assertEqual(P.valor_comando(P.cmd_reenviar_trozo(12)), ("13", 12))

    def test_latido_doble(self):
        self.assertEqual(P.parsear_latido(["1", "0"]), (True, P.ENLACE_OK))
        self.assertEqual(P.parsear_latido(["0", "2"]), (False, P.ENLACE_FALLO_TOTAL))
        with self.assertRaises(ValueError):
            P.parsear_latido(["1"])
        with self.assertRaises(ValueError):
            P.parsear_latido(["1", "3"])          # El satélite nunca manda "no se sabe"

    def test_estado_enlace(self):
        self.assertEqual(P.parsear_estado_enlace(["1"]), P.ENLACE_FALLO_IDA)
        self.assertEqual(P.parsear_estado_enlace(["3"]), P.ENLACE_SIN_DATOS)
        with self.assertRaises(ValueError):
            P.parsear_estado_enlace(["7"])

    def test_foto_info(self):
        self.assertEqual(P.parsear_foto_info(["160", "2"]), (160, 2))      # 2 trozos de 80
        with self.assertRaises(ValueError):
            P.parsear_foto_info(["160", "3"])

    def test_error_camara_no_arranca(self):
        self.assertIn("no arrancó", P.parsear_error_foto(["4"])[1])


class TestFoto(unittest.TestCase):
    def jpeg(self):
        imagen = Image.effect_noise((160, 120), 60).convert("RGB")
        b = io.BytesIO()
        imagen.save(b, "JPEG", quality=20)
        return b.getvalue()

    def trozo(self, jpg, i):
        return jpg[i * P.TAM_TROZO:(i + 1) * P.TAM_TROZO]

    def test_montaje_desordenado_y_guardado(self):
        jpg = self.jpeg()
        n = -(-len(jpg) // P.TAM_TROZO)
        foto = FotoEnTrozos(len(jpg), n, P.TAM_TROZO)
        orden = list(range(n))
        random.shuffle(orden)
        for i in orden:
            linea = f"12:{i}:{base64.b64encode(self.trozo(jpg, i)).decode()}"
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
                foto.anadir(i, self.trozo(jpg, i))
        self.assertEqual(foto.huecos(), [3])
        self.assertFalse(foto.completa())
        foto.anadir(3, self.trozo(jpg, 3))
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


class TestCifradoYTramas(unittest.TestCase):
    # Trama real del satélite (sacada del simulador con las claves de ejemplo)
    # y las líneas que el Arduino de tierra mandó al PC al recibirla
    TRAMA = ("A5740000001005637A2C5F845AEB8502185337DFEA4CC66F8F6D85D2516EA3FBC75B08"
             "3E4FAD3B13E8B1847EBCC808008F3998A0ED0CB0480B175FA64D08E31FE12BF7EC27A8"
             "1E211F65A504A20B5AD22AE5B6A682874307BA9D44F5EDDF6AE20AF53D1D2FF50780A9"
             "1CCC73400CD810C6CC70728223E3")
    LINEAS_TIERRA = [
        "7:4634676:4936214:0", "5:", "4:1:0",
        "2:-1:-1:27:0", "2:-1:-1:24:0", "2:-1:-1:21:0", "2:-1:-1:17:0", "2:-1:-1:14:0",
        "12:0:/9gZ9kPTl2dcuY4XSFluKtqIp+ZEsH+HrABLN/oGE7wsv0U4mLe1cPu9wCI4yc4mBO6JV+PDSFOwAcCQdp9drFz8RxcK6SPAPYeXXPfglWQ=",
    ]

    def setUp(self):
        try:
            import cripto_referencia_v4_7 as C
            self.C = C
            self.clave, self.iv = C.leer_claves(os.path.join(RAIZ, "satelite_v4.7", "claves_v4_7.h"))
        except (ImportError, SystemExit, OSError):
            self.skipTest("Falta pycryptodome o claves_v4_7.h")

    def test_ida_y_vuelta(self):
        C, datos = self.C, bytes(range(150))
        for d in (1, 2):
            crudo = C.cifrar(self.clave, self.iv, d, 123456, datos)
            self.assertEqual(C.descifrar(self.clave, self.iv, d, crudo), (123456, datos))

    def test_clave_distinta_se_detecta(self):
        C = self.C
        crudo = C.cifrar(self.clave, self.iv, 1, 99, b"hola satelite")
        otra = bytes([self.clave[0] ^ 1]) + self.clave[1:]
        with self.assertRaises(ValueError):
            C.descifrar(otra, self.iv, 1, crudo)

    def test_checksum_de_trama(self):
        C = self.C
        trama = bytearray(C.montar_trama(C.SYNC_SATELITE, b"\x00\x00\x00\x07abc"))
        self.assertEqual(C.abrir_trama(bytes(trama))[0], C.SYNC_SATELITE)
        trama[4] ^= 0x10                                    # Un bit estropeado por la radio
        with self.assertRaises(ValueError):
            C.abrir_trama(bytes(trama))

    def test_trama_real_se_traduce_igual_que_tierra(self):
        if self.clave[:3] != bytes([0x00, 0x11, 0x22]):
            self.skipTest("La trama de ejemplo está cifrada con las claves de ejemplo")
        C = self.C
        sync, contenido = C.abrir_trama(bytes.fromhex(self.TRAMA))
        self.assertEqual(sync, C.SYNC_SATELITE)
        contador, datos = C.descifrar(self.clave, self.iv, C.DIR_SAT_A_TIERRA, contenido)
        self.assertEqual(contador, 16)
        self.assertEqual(C.traducir_satelite(datos), self.LINEAS_TIERRA)


if __name__ == "__main__":
    unittest.main()
