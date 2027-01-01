#!/usr/bin/env python3
"""Pruebas sin teclado ni broker del puente:  python3 -m unittest test_teclado  (en esta carpeta)."""
import asyncio
import types
import unittest

import teclado_mk16 as t


def mensaje(topic, payload, retain=False):
    return types.SimpleNamespace(topic=types.SimpleNamespace(value=topic),
                                 payload=payload.encode(), retain=retain)


class CuidarLaSamsung(unittest.IsolatedAsyncioTestCase):
    async def asyncSetUp(self):
        self.p = p = t.Puente()
        p.writer = object()
        self.emitidos = []

        async def emitir(*codigo):
            self.emitidos.append(codigo)
            return True

        async def nada(*_):
            pass
        p.emitir_ir, p.enviar = emitir, nada
        p.pc_online, p.pc_imagen = True, True
        p.pantallas_pc = {"GSM5C1A", "SAM0AD2"}
        p.luces["led"] = t.Luz()
        p.luces["led"].online = True

    def toca(self, ahora=1e9):
        return self.p.toca_prender("samsung", ahora)

    async def test_todo_en_orden_no_hace_nada(self):
        self.assertFalse(self.toca())

    async def test_tira_caida_con_el_pc_en_uso(self):
        self.p.luces["led"].online = False
        self.assertTrue(self.toca())
        self.p.proximo_intento["samsung"] = 1e9 + 1
        self.assertFalse(self.toca())
        self.assertTrue(self.toca(1e9 + 2))

    async def test_no_prende_si_no_corresponde(self):
        self.p.luces["led"].online = False
        for campo, valor in (("pc_imagen", False), ("pc_imagen", None), ("pc_online", False),
                             ("pantallas_pc", {"SNY5803"}), ("writer", None), ("fin_apagado", 1.0)):
            with self.subTest(campo=campo, valor=valor):
                antes = getattr(self.p, campo)
                setattr(self.p, campo, valor)
                self.assertFalse(self.toca())
                setattr(self.p, campo, antes)

    async def test_vuelve_la_imagen_aunque_la_tira_parezca_prendida(self):
        await self.p.al_mensaje(mensaje(t.T_IMAGEN, "OFF"))
        self.assertFalse(self.toca())
        await self.p.al_mensaje(mensaje(t.T_IMAGEN, "ON"))
        self.assertTrue(self.toca())
        await self.p.prender_tele("samsung")
        self.assertEqual(self.emitidos, [self.p.cfg["ir"]["samsung_prender"]])
        self.assertFalse(self.toca())

    async def test_el_retenido_al_reiniciar_no_cuenta(self):
        self.p.pc_imagen = None
        await self.p.al_mensaje(mensaje(t.T_IMAGEN, "ON", retain=True))
        self.assertFalse(self.toca())

    async def test_sin_enlace_queda_pendiente(self):
        w, self.p.writer = self.p.writer, None
        await self.p.prender_tele("samsung")
        self.assertFalse(self.toca())
        self.p.writer = w
        self.assertTrue(self.toca())

    async def test_enlace_que_se_cae_al_emitir_queda_pendiente(self):
        async def falla(*_):
            return False
        self.p.emitir_ir = falla
        await self.p.prender_tele("samsung")
        self.assertTrue(self.toca())

    async def test_orden_de_ha(self):
        await self.p.al_mensaje(mensaje(t.T_TELE + "/samsung/set", "ON"))
        await asyncio.gather(*self.p.tareas)
        self.assertEqual(self.emitidos, [self.p.cfg["ir"]["samsung_prender"]])


if __name__ == "__main__":
    unittest.main()
