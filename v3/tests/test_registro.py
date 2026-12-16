"""Tests unitarios del registro de eventos (registro.py, punto 6.4).
Ejecutar desde la carpeta de v3:  python -m unittest discover tests
"""

import os
import sys
import tempfile
import unittest
from datetime import date, datetime, time

sys.path.insert(0, os.path.join(os.path.dirname(__file__), '..'))
import registro as R  # noqa: E402


class TestFormato(unittest.TestCase):

    def test_formatear(self):
        m = datetime(2026, 12, 4, 10, 31, 5)
        self.assertEqual(R.formatear_evento(m, R.COMANDO, "Parar T/H"),
                         "2026-12-04 10:31:05;COMANDO;Parar T/H")

    def test_limpia_separadores_y_saltos(self):
        m = datetime(2026, 12, 4, 10, 0, 0)
        linea = R.formatear_evento(m, R.OBSERVACION, "a;b\nc")
        self.assertEqual(linea, "2026-12-04 10:00:00;OBSERVACION;a,b c")

    def test_parsear_ida_y_vuelta(self):
        m = datetime(2026, 12, 4, 10, 33, 40)
        e = R.parsear_evento(R.formatear_evento(m, R.ALARMA, "Sensor T/H: FALLO"))
        self.assertEqual(e, {'momento': m, 'tipo': R.ALARMA, 'descripcion': 'Sensor T/H: FALLO'})

    def test_parsear_lineas_malas(self):
        self.assertIsNone(R.parsear_evento("basura"))
        self.assertIsNone(R.parsear_evento("fecha mala;ALARMA;x"))
        self.assertIsNone(R.parsear_evento("2026-12-04 10:00:00;OTRO;x"))


class TestFichero(unittest.TestCase):

    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.ruta = os.path.join(self.dir.name, "eventos.txt")

    def tearDown(self):
        self.dir.cleanup()

    def test_fichero_inexistente(self):
        self.assertEqual(R.leer_eventos(self.ruta), [])

    def test_registrar_y_leer_acumula(self):
        R.registrar(self.ruta, R.COMANDO, "uno", datetime(2026, 12, 4, 9, 0, 0))
        R.registrar(self.ruta, R.ALARMA, "dos", datetime(2026, 12, 4, 9, 5, 0))
        ev = R.leer_eventos(self.ruta)
        self.assertEqual([e['descripcion'] for e in ev], ["uno", "dos"])

    def test_tipo_invalido(self):
        with self.assertRaises(ValueError):
            R.registrar(self.ruta, "NOEXISTE", "x")
        self.assertFalse(os.path.exists(self.ruta))

    def test_ignora_lineas_mal_formadas(self):
        R.registrar(self.ruta, R.COMANDO, "bien", datetime(2026, 12, 4, 9, 0, 0))
        with open(self.ruta, 'a', encoding='utf-8') as f:
            f.write("esto no es un evento\n")
        self.assertEqual(len(R.leer_eventos(self.ruta)), 1)


class TestFiltros(unittest.TestCase):

    def setUp(self):
        d = datetime
        self.ev = [
            {'momento': d(2026, 12, 3, 23, 59, 0), 'tipo': R.COMANDO, 'descripcion': 'a'},
            {'momento': d(2026, 12, 4, 9, 0, 0), 'tipo': R.ALARMA, 'descripcion': 'b'},
            {'momento': d(2026, 12, 4, 10, 30, 0), 'tipo': R.OBSERVACION, 'descripcion': 'c'},
            {'momento': d(2026, 12, 4, 10, 30, 59), 'tipo': R.COMANDO, 'descripcion': 'd'},
        ]

    def nombres(self, lista):
        return [e['descripcion'] for e in lista]

    def test_sin_filtros(self):
        self.assertEqual(len(R.filtrar(self.ev)), 4)

    def test_por_dia(self):
        self.assertEqual(self.nombres(R.filtrar(self.ev, dia=date(2026, 12, 3))), ['a'])

    def test_por_tipo(self):
        self.assertEqual(self.nombres(R.filtrar(self.ev, tipo=R.COMANDO)), ['a', 'd'])

    def test_por_horas_inclusivo(self):
        r = R.filtrar(self.ev, dia=date(2026, 12, 4), desde=time(9, 0, 0), hasta=time(10, 30, 59))
        self.assertEqual(self.nombres(r), ['b', 'c', 'd'])

    def test_combinado(self):
        r = R.filtrar(self.ev, dia=date(2026, 12, 4), desde=time(10, 0), tipo=R.COMANDO)
        self.assertEqual(self.nombres(r), ['d'])


if __name__ == '__main__':
    unittest.main()
