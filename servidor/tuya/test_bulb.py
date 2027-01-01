#!/usr/bin/env python3
"""Pruebas sin red del puente Tuya:  python3 -m unittest test_bulb  (en esta carpeta)."""
import unittest

import tuya_bulb as t


def lectura(**kw):
    """Lo que informa la ampolleta: todos los DP, tambien los del modo que no usa."""
    d = {"20": True, "21": "white", "22": 1000, "23": 500, "24": "001e022603e8"}
    d.update({k[1:]: v for k, v in kw.items()})
    return d


class Puente(unittest.TestCase):
    def setUp(self):
        t.state.update(state="OFF", brightness=255, color_mode="color_temp",
                       color={"r": 255, "g": 255, "b": 255}, color_temp=300)
        t.blanco.update(brightness=255, color_temp=300)

    def test_en_color_el_brillo_es_la_v(self):
        # Ambar al 5 %, con el blanco guardado al 100 %: buenas_noches mira esto.
        t.dps_to_state(lectura(_21="colour", _24="001e02260033"))
        self.assertEqual(t.state["color_mode"], "rgb")
        self.assertLessEqual(t.state["brightness"], 15)
        self.assertEqual(t.state["color"]["r"], 255)
        self.assertEqual(t.blanco["brightness"], 255)

    def test_en_blanco_el_brillo_es_el_dp_22(self):
        t.dps_to_state(lectura(_22=300, _24="001e02260033"))
        self.assertEqual(t.state["brightness"], 76)

    def test_prender_tras_un_color_vuelve_al_ultimo_blanco(self):
        t.dps_to_state(lectura(_20=False, _21="colour", _22=800, _24="001e02260033"))
        t.aplicar([{"state": "ON"}])
        self.assertEqual(t.state["color_mode"], "color_temp")
        self.assertEqual(t.state["brightness"], 204)
        self.assertEqual(t.state["color_temp"], t.blanco["color_temp"])

    def test_prender_con_brillo_respeta_el_brillo(self):
        t.dps_to_state(lectura(_20=False, _21="colour"))
        t.aplicar([{"state": "ON", "brightness": 128}])
        self.assertEqual((t.state["color_mode"], t.state["brightness"]), ("color_temp", 128))

    def test_prender_pidiendo_color_da_ese_color(self):
        t.aplicar([{"state": "ON", "color": {"r": 255, "g": 0, "b": 0}}])
        self.assertEqual(t.state["color_mode"], "rgb")

    def test_cambiar_brillo_prendida_no_toca_el_color(self):
        t.dps_to_state(lectura(_21="colour"))
        t.aplicar([{"state": "ON", "brightness": 50}])
        self.assertEqual((t.state["color_mode"], t.state["brightness"]), ("rgb", 50))

    def test_orden_rara_no_tumba(self):
        t.aplicar([{"state": "ON", "brightness": "x"}])


if __name__ == "__main__":
    unittest.main()
