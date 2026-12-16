"""Tests unitarios del protocolo de aplicación de la versión 3 (protocolos.py).
Ejecutar desde la carpeta de v3:  python -m unittest discover tests
"""

import os
import sys
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(__file__), '..'))
import protocolos as P  # noqa: E402


class TestComandos(unittest.TestCase):
    """Comandos Tierra -> Satélite."""

    def test_periodos(self):
        self.assertEqual(P.cmd_periodo_th(3000), "1:3000")
        self.assertEqual(P.cmd_periodo_dist(150.0), "6:150")
        self.assertEqual(P.cmd_periodo_pos(500), "10:500")

    def test_modo_y_joystick(self):
        self.assertEqual(P.cmd_modo_auto(), "3:")
        self.assertEqual(P.cmd_joystick(-1), "2:-1")

    def test_toggles(self):
        self.assertEqual(P.cmd_toggle_th(False), "4:0")
        self.assertEqual(P.cmd_toggle_dist(True), "5:1")
        self.assertEqual(P.cmd_toggle_pos(False), "9:0")
        self.assertEqual(P.cmd_origen_media(True), "8:1")

    def test_angulo(self):
        self.assertEqual(P.cmd_angulo_fijo(90), "7:90")
        self.assertEqual(P.cmd_angulo_fijo(270.4), "7:270")
        self.assertEqual(P.cmd_angulo_fijo(360), "7:0")

    def test_corromper(self):
        self.assertEqual(P.cmd_corromper(5), "11:5")
        self.assertEqual(P.cmd_corromper(0), "11:0")

    def test_valor_comando(self):
        self.assertEqual(P.valor_comando("6:200"), ("6", 200))
        self.assertEqual(P.valor_comando("2:-1"), ("2", -1))
        self.assertEqual(P.valor_comando("3:"), ("3", 0))

    def test_describir(self):
        self.assertIn("3 s", P.describir_comando("1:3000"))
        self.assertIn("izquierda", P.describir_comando("2:-1"))
        self.assertIn("derecha", P.describir_comando("2:1"))
        self.assertIn("90", P.describir_comando("7:90"))
        self.assertIn("satélite", P.describir_comando("8:1"))
        self.assertIn("tierra", P.describir_comando("8:0"))
        self.assertIn("desconocido", P.describir_comando("99:1"))


class TestChecksum(unittest.TestCase):
    """Checksum *HH (punto 6.1)."""

    def test_ejemplo_documentado(self):
        self.assertEqual(P.anadir_checksum("1:23.4:45.0"), "1:23.4:45.0*33")

    def test_calculo(self):
        self.assertEqual(P.calcular_checksum(""), 0)
        self.assertEqual(P.calcular_checksum("A"), 65)
        self.assertEqual(P.calcular_checksum("A" * 4), 4 * 65 % 256)   # Se trunca a un byte

    def test_verificar_correcto(self):
        ok, msg = P.verificar_checksum("1:23.4:45.0*33")
        self.assertTrue(ok)
        self.assertEqual(msg, "1:23.4:45.0")

    def test_ida_y_vuelta(self):
        for m in ("4:", "7:6771000:0:0", "2:35:-1:120:0", "8:11:5"):
            ok, msg = P.verificar_checksum(P.anadir_checksum(m))
            self.assertTrue(ok)
            self.assertEqual(msg, m)

    def test_detecta_corrupcion(self):
        self.assertFalse(P.verificar_checksum("1:23.5:45.0*33")[0])   # Un dígito cambiado
        self.assertFalse(P.verificar_checksum("1:23.4:45.0*34")[0])   # Checksum cambiado

    def test_mal_formado(self):
        self.assertFalse(P.verificar_checksum("1:23.4:45.0")[0])      # Sin checksum
        self.assertFalse(P.verificar_checksum("1:23.4:45.0*3")[0])    # Una sola cifra
        self.assertFalse(P.verificar_checksum("1:23.4:45.0*ZZ")[0])   # No hexadecimal


class TestTramas(unittest.TestCase):
    """Tramas Satélite -> Tierra."""

    def test_parsear_trama(self):
        self.assertEqual(P.parsear_trama("1:23.5:40.0\r\n"), ("1", ["23.5", "40.0"]))
        self.assertEqual(P.parsear_trama("4:"), ("4", [""]))
        self.assertEqual(P.parsear_trama(""), ("", []))

    def test_codigos(self):
        self.assertEqual(P.parsear_trama("10:")[0], P.MSG_CORRUPTO)
        self.assertEqual(P.parsear_trama("0:")[0], P.SILENCIO)
        self.assertEqual(P.parsear_trama("7:1:2:3")[0], P.POSICION)

    def test_th(self):
        self.assertEqual(P.parsear_th(["23.5", "40.0"]), (23.5, 40.0))
        with self.assertRaises(ValueError):
            P.parsear_th(["abc", "40"])

    def test_distancia(self):
        codigo, campos = P.parsear_trama("2:35:-1:120:0")
        self.assertEqual(codigo, P.DISTANCIA)
        self.assertEqual(P.parsear_distancia(campos), (35.0, -1.0, 120.0, P.MODO_RASTREO))

    def test_distancia_parada_y_fijo(self):
        _, campos = P.parsear_trama("2:-2:-2:45:2")
        dF, dT, ang, modo = P.parsear_distancia(campos)
        self.assertEqual((dF, dT, modo), (P.DIST_PARADA, P.DIST_PARADA, P.MODO_FIJO))

    def test_distancia_mal_formada(self):
        with self.assertRaises(ValueError):
            P.parsear_distancia(["35", "120", "0"])
        with self.assertRaises(ValueError):
            P.parsear_distancia(["35", "20", "120", "7"])

    def test_angulo_trasero(self):
        self.assertEqual(P.angulo_trasero(0), 180)
        self.assertEqual(P.angulo_trasero(90), 270)
        self.assertEqual(P.angulo_trasero(180), 0)

    def test_posicion(self):
        _, campos = P.parsear_trama("7:6771000:-120:0")
        self.assertEqual(P.parsear_posicion(campos), (6771000.0, -120.0, 0.0))
        with self.assertRaises(ValueError):
            P.parsear_posicion(["1", "2"])

    def test_ack(self):
        _, campos = P.parsear_trama("8:6:200")
        self.assertEqual(P.parsear_ack(campos), ("6", 200))
        with self.assertRaises(ValueError):
            P.parsear_ack(["6"])


if __name__ == '__main__':
    unittest.main()
