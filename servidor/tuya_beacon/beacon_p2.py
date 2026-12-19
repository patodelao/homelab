"""
beacon_p2.py — el protocolo Tuya Beacon Mesh "P2" y la radio HCI cruda.

Copiado (con un cambio) de tuya-beacon-linux, commit 61f71cf:
  https://github.com/oLucasAguilar/tuya-beacon-linux  (MIT, (c) 2026 Lucas Aguilar)
que a su vez adapta XXTEA, CRC-8 y la clase Radio de
  https://github.com/MadeinTaly/beacon-cooked  (MIT, (c) 2026 MadeinTaly)
Las dos licencias estan en LICENCIAS.md, al lado.

Va en un solo archivo, y no clonado, para que el servidor corra lo mismo que
el repo y se despliegue con un scp, como el resto de los puentes.

LOS CAMBIOS (los dos por el Broadcom BT 4.0 del Mac, probados el 19-12-2026):

1) Los anuncios salen NO CONECTABLES (ADV_NONCONN_IND, tipo 0x03)
cada 100 ms. El original usa ADV_IND, y el Broadcom del Mac lo rechaza con
"Command Disallowed" (status 0xc) mientras mantiene conectados la tira LED
(LE) y el teclado MK-16 (clasico). La ampolleta no se conecta nunca, asi que
le da lo mismo.

2) Una orden de varios bloques (prender + modo + brillo) enciende el anuncio
una sola vez y despues solo cambia los datos. Encenderlo de nuevo con el
anuncio andando tambien da 0xc en este adaptador.

Una orden P2 es un bloque de 26 bytes dentro de un anuncio BLE:

    byte 0       cabecera: (tipo << 3) | 3
    bytes 1-2    origen (usamos 0x8001, distinto del de la app)
    bytes 3-4    destino: el nodo de la ampolleta (la nuestra es 0x0003)
    bytes 5-6    secuencia, big-endian: tiene que crecer siempre
    byte 7       sub-comando (0x05 = escribir DPs)
    byte 8       CRC-8 del texto plano de 16 bytes
    bytes 9-24   XXTEA(texto plano, localKey) XOR beaconKey
    byte 25      CRC-8 de (cabecera & 0xFC) + bytes 1-24 antes del XOR

El anuncio TIENE que empezar con el elemento Flags 02 01 06: sin el, la
ampolleta ignora la orden en silencio.
"""
import os
import re
import secrets
import socket
import struct
import time


# --- XXTEA y CRC-8 ---------------------------------------------------------

MASK = 0xFFFFFFFF
DELTA = 0x9E3779B9


def xxtea(block: bytes, key: bytes, decrypt: bool = False) -> bytes:
    if len(block) != 16 or len(key) != 16:
        raise ValueError("block and key must each be 16 bytes")
    v = list(struct.unpack(">4I", block))
    k = struct.unpack(">4I", key)

    def mix(z, y, total, p, e):
        return (((z >> 5 ^ y << 2) + (y >> 3 ^ z << 4)) ^
                ((total ^ y) + (k[(p & 3) ^ e] ^ z))) & MASK

    if decrypt:
        total = 19 * DELTA & MASK
        y = v[0]
        for _ in range(19):
            e = total >> 2 & 3
            for p in range(3, 0, -1):
                z = v[p - 1]
                v[p] = (v[p] - mix(z, y, total, p, e)) & MASK
                y = v[p]
            z = v[-1]
            v[0] = (v[0] - mix(z, y, total, 0, e)) & MASK
            y = v[0]
            total = (total - DELTA) & MASK
    else:
        total = 0
        z = v[-1]
        for _ in range(19):
            total = (total + DELTA) & MASK
            e = total >> 2 & 3
            for p in range(3):
                y = v[p + 1]
                v[p] = (v[p] + mix(z, y, total, p, e)) & MASK
                z = v[p]
            y = v[0]
            v[-1] = (v[-1] + mix(z, y, total, 3, e)) & MASK
            z = v[-1]
    return struct.pack(">4I", *v)


def crc8(data: bytes) -> int:
    """CRC-8, polynomial 0x07, initial value 0."""
    value = 0
    for byte in data:
        value ^= byte << 8
        for _ in range(8):
            value = ((value ^ 0x8380) << 1 if value & 0x8000 else value << 1) & MASK
    return value >> 8 & 255


# --- bloques P2 y DPs -------------------------------------------------------

FLAGS = b"\x02\x01\x06"
FRAME_LEN = 26
DP_RAW, DP_BOOL, DP_VALUE, DP_STRING, DP_ENUM = 0, 1, 2, 3, 4
SET_DPS = 0x05


def key_from_string(key: str) -> bytes:
    """Tuya keys: 16 characters are used as ASCII, 32 hex characters are decoded."""
    if len(key) == 16:
        return key.encode()
    if len(key) == 32:
        return bytes.fromhex(key)
    raise ValueError("key must be 16 characters or 32 hex digits")


def dp_payload(dps) -> bytes:
    """dps: iterable of (dp_id, dp_type, value_bytes). Returns the TLV payload."""
    out = b"".join(bytes([dp_id, (dp_type << 4) | len(value)]) + value
                   for dp_id, dp_type, value in dps)
    if len(out) > 16:
        raise ValueError("DP payload is longer than 16 bytes")
    return out


def dp_parse(payload: bytes):
    dps, i = [], 0
    while i + 2 <= len(payload) and payload[i]:
        dp_id, kind = payload[i], payload[i + 1]
        size = kind & 0x0F
        dps.append((dp_id, kind >> 4, payload[i + 2:i + 2 + size]))
        i += 2 + size
    return dps


def build_frame(src: bytes, dst: bytes, seq: int, payload: bytes,
                local_key: bytes, beacon_key: bytes,
                frame_type: int = 1, sub_cmd: int = SET_DPS) -> bytes:
    plain = payload.ljust(16, b"\0")
    middle = src + dst + seq.to_bytes(2, "big") + bytes([sub_cmd, crc8(plain)])
    cipher = xxtea(plain, local_key)
    header = (frame_type << 3 | 3) & 0xFF
    check = crc8(bytes([header & 0xFC]) + middle + cipher)
    masked = bytes(c ^ m for c, m in zip(cipher, beacon_key))
    return bytes([header]) + middle + masked + bytes([check])


def parse_frame(frame: bytes, local_key: bytes, beacon_key: bytes):
    """Returns a dict, or None when the frame does not check out with these keys."""
    if len(frame) != FRAME_LEN:
        return None
    cipher = bytes(c ^ m for c, m in zip(frame[9:25], beacon_key))
    if crc8(bytes([frame[0] & 0xFC]) + frame[1:9] + cipher) != frame[25]:
        return None
    plain = xxtea(cipher, local_key, decrypt=True)
    if crc8(plain) != frame[8]:
        return None
    return {"src": frame[1:3], "dst": frame[3:5],
            "seq": int.from_bytes(frame[5:7], "big"),
            "sub_cmd": frame[7], "payload": plain}


def advertisement(frame: bytes) -> bytes:
    """31-byte advertising data: Flags, then the frame as a 16-bit UUID list."""
    return FLAGS + bytes([len(frame) + 1, 0x03]) + frame


ON = dp_payload([(1, DP_BOOL, b"\x01")])
OFF = dp_payload([(1, DP_BOOL, b"\x00")])


def recover_beacon_key(frame: bytes, payload: bytes, local_key: bytes) -> bytes:
    """beaconKey = XXTEA(known plaintext, localKey) XOR the masked bytes of a real frame."""
    cipher = xxtea(payload.ljust(16, b"\0"), local_key)
    return bytes(a ^ b for a, b in zip(cipher, frame[9:25]))


def find_frame(adv_data: bytes):
    """The 26-byte P2 frame inside advertising data, or None."""
    i = 0
    while i < len(adv_data):
        size = adv_data[i]
        if size == 0 or i + 1 + size > len(adv_data):
            return None
        if adv_data[i + 1] == 0x03 and size - 1 == FRAME_LEN:
            return adv_data[i + 2:i + 1 + size]
        i += size + 1
    return None


# --- radio HCI cruda (necesita CAP_NET_RAW) ---------------------------------

class Radio:
    def __init__(self, adapter=None):
        adapter = adapter or os.environ.get("TUYA_BEACON_ADAPTER", "hci0")
        if not re.fullmatch(r"hci\d+", adapter):
            raise ValueError("invalid adapter name: " + adapter)
        self.adapter = adapter
        self.index = int(adapter[3:])
        self.extended = None

    def command(self, ocf, payload=b"", allow_disabled=False):
        opcode = 0x2000 | ocf
        with socket.socket(socket.AF_BLUETOOTH, socket.SOCK_RAW, socket.BTPROTO_HCI) as channel:
            channel.bind((self.index,))
            channel.setsockopt(0, 2, struct.pack("<IIIH2x", 0x10, (1 << 14) | (1 << 15), 0, opcode))
            channel.settimeout(5)
            channel.send(b"\x01" + opcode.to_bytes(2, "little") + bytes([len(payload)]) + payload)
            deadline = time.monotonic() + 5
            while True:
                channel.settimeout(max(0.01, deadline - time.monotonic()))
                packet = channel.recv(512)
                if len(packet) >= 7 and packet[:2] == b"\x04\x0e" and packet[4:6] == opcode.to_bytes(2, "little"):
                    status, reply = packet[6], packet[7:]
                    break
                if (len(packet) >= 7 and packet[:2] == b"\x04\x0f"
                        and packet[5:7] == opcode.to_bytes(2, "little") and packet[3]):
                    status, reply = packet[3], b""
                    break
                if time.monotonic() >= deadline:
                    raise TimeoutError("Bluetooth command timed out")
        if status and not (allow_disabled and status == 0x0C):
            raise RuntimeError(f"Bluetooth command {ocf:#x}: status {status:#x}")
        return reply

    def detect_mode(self):
        if self.extended is None:
            self.command(0x03)
            try:
                supported = self.command(0x3B)
                self.extended = bool(supported and supported[0])
            except RuntimeError:
                self.extended = False

    def stop_advertising(self):
        self.detect_mode()
        if self.extended:
            self.command(0x39, b"\0\0", allow_disabled=True)
        else:
            self.command(0x0A, b"\0", allow_disabled=True)

    def advertise(self, ads, hold=0.5):
        """Broadcast each 31-byte advertising payload for `hold` seconds, from a random address."""
        self.detect_mode()
        self.stop_advertising()
        sender = bytes([0xC2]) + secrets.token_bytes(5)
        if self.extended:
            self.command(0x36, bytes.fromhex("011000A00000A00000070100000000000000007f0100010000"))
            self.command(0x35, b"\x01" + sender[::-1])
        else:
            self.command(0x05, sender[::-1])
            self.command(0x06, bytes.fromhex("A000A0000301000000000000000700"))
            self.command(0x09, b"\0" * 32)
        try:
            for i, ad in enumerate(ads):
                if self.extended:
                    self.command(0x37, bytes([1, 3, 1, len(ad)]) + ad)
                    self.command(0x39, bytes.fromhex("010101000000"))
                else:
                    self.command(0x08, bytes([len(ad)]) + ad.ljust(31, b"\0"))
                    # Se enciende UNA vez: los datos se pueden cambiar con el
                    # anuncio andando. Volver a encenderlo da "Command
                    # Disallowed" (0xc) en el Broadcom del Mac (BT 4.0); los
                    # controladores BT 5 lo ignoran, por eso el original lo hace.
                    if i == 0:
                        self.command(0x0A, b"\x01")
                time.sleep(hold)
        finally:
            self.stop_advertising()

    def scan(self, seconds):
        """Yield the advertising data of every report heard for `seconds`."""
        self.detect_mode()
        sock = socket.socket(socket.AF_BLUETOOTH, socket.SOCK_RAW, socket.BTPROTO_HCI)
        sock.bind((self.index,))
        sock.setsockopt(0, 2, struct.pack("<IIIH2x", 0x10, 0, 1 << 30, 0))
        self.stop_advertising()
        if self.extended:
            self.command(0x42, bytes(6), allow_disabled=True)
            self.command(0x41, bytes.fromhex("0000010110001000"))
            self.command(0x42, bytes.fromhex("010000000000"))
        else:
            self.command(0x0C, b"\0\0", allow_disabled=True)
            self.command(0x0B, bytes.fromhex("01100010000000"))
            self.command(0x0C, b"\x01\0")
        deadline = time.monotonic() + seconds
        try:
            while time.monotonic() < deadline:
                sock.settimeout(max(0.05, deadline - time.monotonic()))
                try:
                    pkt = sock.recv(4096)
                except (TimeoutError, socket.timeout):
                    break
                if len(pkt) < 6 or pkt[:2] != b"\x04\x3e":
                    continue
                if pkt[3] == 0x02 and len(pkt) > 13:      # legacy advertising report
                    size = pkt[13]
                    yield pkt[14:14 + size]
                elif pkt[3] == 0x0D and len(pkt) > 28:    # extended advertising report
                    size = pkt[28]
                    yield pkt[29:29 + size]
        finally:
            if self.extended:
                self.command(0x42, bytes(6), allow_disabled=True)
            else:
                self.command(0x0C, b"\0\0", allow_disabled=True)
            sock.close()
