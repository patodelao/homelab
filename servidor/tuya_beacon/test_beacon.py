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


class Blanco(unittest.TestCase):
    ROJA = dict(luz.ESTADO_INICIAL, color_mode="hs", hs=[0.0, 100.0], brightness=30)

    def pedir(self, estado, cmd):
        e = dict(self.ROJA, state=estado)
        luz.fundir(e, cmd)
        return e["state"], e["color_mode"], e["color_temp"], e["brightness"]

    def test_prender_vuelve_a_blanco(self):
        self.assertEqual(self.pedir("OFF", {"state": "ON"}), ("ON", "color_temp", 250, 255))

    def test_prender_con_brillo_o_calida_se_respeta(self):
        self.assertEqual(self.pedir("OFF", {"state": "ON", "brightness": 26}),
                         ("ON", "color_temp", 250, 26))
        self.assertEqual(self.pedir("OFF", {"state": "ON", "brightness": 26, "color_temp": 370}),
                         ("ON", "color_temp", 370, 26))
        self.assertEqual(self.pedir("OFF", {"state": "ON", "color": {"h": 9, "s": 90}})[1], "hs")

    def test_ya_prendida_conserva_el_color(self):
        self.assertEqual(self.pedir("ON", {"state": "ON"})[1], "hs")
        self.assertEqual(self.pedir("ON", {"brightness": 80})[1::2], ("hs", 80))


class AmpFalsa:
    def __init__(self, state):
        self.estado = dict(luz.ESTADO_INICIAL, state=state)
        self.enviado, self.emitido = None, []

    def emitir(self, e):
        self.emitido.append(e["state"])
        self.enviado = dict(e)
        return True


class ConRele(unittest.TestCase):
    def setUp(self):
        self.t, self.rele = 1000.0, []
        self.amp = AmpFalsa("OFF")
        self.l = luz.Lampara(self.amp, self.rele.append, lambda: self.t)
        self.l.al_rele(False)

    def pedir(self, **cmd):
        n = dict(self.amp.estado)
        luz.fundir(n, cmd)
        self.l.ordenar(n)

    def pasar(self, s):
        fin = self.t + s
        while self.t < fin:
            self.l.tick()
            self.t += 0.25
        self.l.tick()

    def prender(self):
        self.pedir(state="ON")
        self.l.al_rele(True)

    def test_prender_cierra_y_despues_emite(self):
        self.pedir(state="ON")
        self.assertEqual((self.rele, self.amp.emitido), ([True], []))
        self.assertFalse(self.l.prendida())        # hasta que el rele confirme
        self.l.al_rele(True)
        self.assertTrue(self.l.prendida())
        self.pasar(1)
        self.assertEqual(self.amp.emitido, [])     # todavia arrancando
        self.pasar(10)
        self.assertEqual(self.amp.emitido, ["ON", "ON"])

    def test_brillo_mientras_arranca_va_en_la_emision(self):
        self.prender()
        self.pedir(brightness=26)
        self.pasar(3)
        self.assertEqual(self.amp.enviado["brightness"], 26)

    def test_apagar_corta_la_corriente(self):
        self.prender()
        self.pasar(60)
        self.pedir(state="OFF")
        self.assertEqual(self.rele, [True, False])
        self.assertFalse(self.l.prendida())
        self.l.al_rele(False)
        self.pasar(60)
        self.assertEqual(self.rele, [True, False])

    def test_toques_seguidos_no_ciclan_la_corriente(self):
        self.prender()
        for _ in range(6):
            self.pasar(1)
            self.pedir(state="OFF")
            self.pasar(1)
            self.pedir(state="ON")
        self.assertEqual(self.rele, [True])
        self.pedir(state="OFF")
        self.assertEqual(self.amp.emitido[-1], "OFF")   # se apago por Bluetooth
        self.pasar(40)
        self.assertEqual(self.rele, [True, False])

    def test_toques_antes_de_que_el_rele_confirme(self):
        self.pedir(state="ON")
        self.pedir(state="OFF")
        self.pedir(state="ON")
        self.pedir(state="OFF")
        self.assertEqual(self.rele, [True])
        self.l.al_rele(True)
        self.assertFalse(self.l.prendida())
        self.pasar(3)
        self.assertEqual(self.amp.emitido, ["OFF"])
        self.pasar(40)
        self.assertEqual(self.rele, [True, False])

    def test_el_rele_lo_mueve_otro(self):
        self.amp.estado.update(color_mode="hs")
        self.l.al_rele(True)
        self.assertTrue(self.l.prendida())
        self.assertEqual(self.amp.estado["color_mode"], "color_temp")
        self.pasar(3)
        self.assertEqual(self.amp.emitido, ["ON"])
        self.l.al_rele(False)
        self.assertFalse(self.l.prendida())
        self.pasar(10)
        self.assertEqual(self.amp.emitido, ["ON"])      # sin corriente no se emite

    def test_rele_que_no_contesta(self):
        self.pedir(state="ON")
        self.pasar(6)
        self.assertEqual(self.amp.estado["state"], "OFF")
        self.assertEqual(self.rele, [True, False])

    def test_eco_viejo_del_rele(self):
        self.pedir(state="ON")
        self.l.al_rele(False)
        self.l.al_rele(True)
        self.assertTrue(self.l.prendida())

    def test_reinicio_del_puente_con_la_lampara_prendida(self):
        amp = AmpFalsa("ON")
        l = luz.Lampara(amp, self.rele.append, lambda: self.t)
        l.al_rele(True)
        l.tick()
        self.assertEqual((l.prendida(), amp.emitido, self.rele), (True, [], []))


class RadioFalsa(p2.Radio):
    def __init__(self):
        super().__init__("hci0")
        self.extended, self.ordenes = False, []

    def command(self, ocf, payload=b"", allow_disabled=False):
        self.ordenes.append(ocf)
        return b""


class Radio(unittest.TestCase):
    def test_enciende_el_anuncio_una_vez(self):
        r = RadioFalsa()
        r.advertise([bytes(31)] * 3, hold=0)
        enciende = [i for i, o in enumerate(r.ordenes) if o == 0x0A]
        # apagar antes, encender una vez, apagar al final
        self.assertEqual(len(enciende), 3)
        self.assertEqual(r.ordenes.count(0x08), 3)


if __name__ == "__main__":
    unittest.main()
