#!/usr/bin/env python3
"""Pruebas sin radio del puente Beacon:  python3 -m unittest test_beacon  (en esta carpeta)."""
import os
import unittest

os.environ.setdefault("TB_ESTADO", "/tmp/test-beacon-estado.json")
import beacon_p2 as p2            # noqa: E402
import tuya_beacon_luz as luz     # noqa: E402

LOCAL = p2.key_from_string("0123456789abcdef")
BEACON = bytes(range(16))


class Bloques(unittest.TestCase):
    def test_ida_y_vuelta(self):
        f = p2.build_frame(b"\x80\x01", b"\x00\x03", 1234, p2.ON, LOCAL, BEACON)
        self.assertEqual(len(f), 26)
        d = p2.parse_frame(f, LOCAL, BEACON)
        self.assertEqual((d["dst"], d["seq"]), (b"\x00\x03", 1234))
        self.assertEqual(d["payload"].rstrip(b"\0"), p2.ON)
        self.assertIsNone(p2.parse_frame(f, LOCAL, bytes(16)))

    def test_anuncio_empieza_con_flags(self):
        ad = p2.advertisement(bytes(26))
        self.assertEqual(ad[:5], b"\x02\x01\x06\x1b\x03")
        self.assertEqual(len(ad), 31)

    def test_recupera_beacon_key(self):
        f = p2.build_frame(b"\x80\x01", b"\x00\x03", 7, p2.OFF, LOCAL, BEACON)
        self.assertEqual(p2.recover_beacon_key(f, p2.OFF, LOCAL), BEACON)


class DeHaADps(unittest.TestCase):
    def base(self, **kw):
        return dict(luz.ESTADO_INICIAL, **kw)

    def test_apagar_es_un_solo_dp(self):
        self.assertEqual(luz.dps_para(self.base(state="OFF"), self.base()),
                         [(luz.DP_POWER, p2.DP_BOOL, b"\x00")])
        # Apagar una que "ya estaba apagada" igual emite: no sabemos como esta.
        self.assertEqual(luz.dps_para(self.base(state="OFF"), self.base(state="OFF")),
                         [(luz.DP_POWER, p2.DP_BOOL, b"\x00")])

    def test_solo_lo_que_cambia(self):
        dps = luz.dps_para(self.base(brightness=128), self.base())
        self.assertEqual([d[0] for d in dps], [luz.DP_POWER, luz.DP_BRILLO])
        self.assertEqual(len(luz.empaquetar(dps)), 1)   # el encendido no suma bloques

    def test_prender_repite_el_modo(self):
        dps = luz.dps_para(self.base(), self.base(state="OFF"))
        self.assertEqual([d[0] for d in dps],
                         [luz.DP_POWER, luz.DP_MODO, luz.DP_BRILLO, luz.DP_TEMP])

    def test_color(self):
        n = self.base(color_mode="hs", hs=[270.0, 50.0], brightness=255)
        dps = luz.dps_para(n, self.base())
        self.assertEqual(dps[-1], (luz.DP_COLOR, p2.DP_RAW, bytes([1, 14, 50, 100])))

    def test_paquetes_de_16(self):
        dps = luz.dps_para(self.base(), None)
        paquetes = luz.empaquetar(dps)
        self.assertEqual(len(paquetes), 2)   # 3+3+6+6 = 18 bytes no caben en uno
        self.assertTrue(all(len(p) <= 16 for p in paquetes))

    def test_escalas(self):
        self.assertEqual((luz.brillo_blanco(1), luz.brillo_blanco(255)), (10, 1000))
        self.assertEqual((luz.temp_tuya(370), luz.temp_tuya(154)), (0, 1000))
        self.assertEqual(luz.brillo_color(255), 100)

    def test_fundir(self):
        e = self.base()
        luz.fundir(e, {"state": "ON", "color": {"h": 120, "s": 80}})
        self.assertEqual((e["color_mode"], e["hs"]), ("hs", [120.0, 80.0]))
        e["state"] = "OFF"
        luz.fundir(e, {"color_temp": 999})
        self.assertEqual(e["state"], "ON")
        self.assertEqual((e["color_mode"], e["color_temp"]), ("color_temp", 370))


class RadioFalsa(p2.Radio):
    def __init__(self):
        super().__init__("hci0")
        self.extended, self.ordenes = False, []

    def command(self, ocf, payload=b"", allow_disabled=False):
        self.ordenes.append(ocf)
        return b""


class PrenderEsBlanco(unittest.TestCase):
    """Prender sin pedir color vuelve al ultimo blanco (ver aplicar())."""
    def color(self, **kw):
        d = dict(luz.ESTADO_INICIAL, state="OFF", color_mode="hs", hs=[30.0, 100.0],
                 brightness=25, blanco_brillo=180, blanco_temp=300)
        d.update(kw)
        return d

    def test_prender_vuelve_al_blanco(self):
        n = luz.aplicar(self.color(), [{"state": "ON"}])
        self.assertEqual((n["color_mode"], n["color_temp"], n["brightness"]),
                         ("color_temp", 300, 180))

    def test_prender_con_brillo_es_blanco_con_ese_brillo(self):
        n = luz.aplicar(self.color(), [{"state": "ON", "brightness": 40}])
        self.assertEqual((n["color_mode"], n["brightness"], n["blanco_brillo"]),
                         ("color_temp", 40, 40))

    def test_prender_con_color_respeta_el_color(self):
        n = luz.aplicar(self.color(), [{"state": "ON", "color": {"h": 200, "s": 80}}])
        self.assertEqual(n["color_mode"], "hs")
        self.assertEqual(n["blanco_brillo"], 180)   # el color no pisa el ultimo blanco

    def test_ya_prendida_en_color_sigue_en_color(self):
        n = luz.aplicar(self.color(state="ON"), [{"brightness": 100}])
        self.assertEqual((n["color_mode"], n["brightness"], n["blanco_brillo"]), ("hs", 100, 180))

    def test_recien_energizada(self):
        n = luz.recien_prendida(self.color(state="ON"))
        self.assertEqual((n["state"], n["color_mode"], n["brightness"]), ("ON", "color_temp", 180))


class Radio(unittest.TestCase):
    def test_enciende_el_anuncio_una_vez(self):
        r = RadioFalsa()
        r.advertise([bytes(31)] * 3, hold=0)
        enciende = [i for i, o in enumerate(r.ordenes) if o == 0x0A]
        # apagar antes, encender una vez, apagar al final
        self.assertEqual(len(enciende), 3)
        self.assertEqual(r.ordenes.count(0x08), 3)


class EcosDelRele(unittest.TestCase):
    def test_eco_de_lo_pedido(self):
        e = luz.Ecos()
        e.pedir(False, 0)
        self.assertEqual(e.llega(False, 1), "nuestro")

    def test_on_ajeno_despues_de_nuestro_off(self):
        e = luz.Ecos()
        e.pedir(False, 0)
        self.assertEqual(e.llega(False, 0.5), "nuestro")
        self.assertEqual(e.llega(True, 3), "ajeno")

    def test_eco_tardio_se_ignora(self):
        e = luz.Ecos()
        e.pedir(True, 0)      # ON
        e.pedir(False, 3)     # OFF antes de que llegue el eco del ON
        self.assertEqual(e.llega(True, 4.6), "viejo")
        self.assertEqual(e.llega(False, 5), "nuestro")

    def test_vencido_es_ajeno(self):
        e = luz.Ecos()
        e.pedir(True, 0)
        self.assertEqual(e.llega(True, 20), "ajeno")


if __name__ == "__main__":
    unittest.main()
