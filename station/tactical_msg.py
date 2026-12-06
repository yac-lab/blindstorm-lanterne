"""Décodons les messages tactiques relayés par la Passerelle (miroir de
`src/core/tactical_msg.h`), sans toucher au contrat AlertFrameV2."""

from dataclasses import dataclass
from struct import Struct

from alert_frame import FRAME_SIZE, FRAME_VERSION, AlertFrameV2, crc16_ccitt_false, decode_alert_frame


MAGIC0 = 0xFE                 # jamais présent en UTF-8, différent de FRAME_VERSION (2)
MSG_MAGIC = bytes((MAGIC0, 0x4D))     # TacticalMsgFrame (LoRa)
RELAY_MAGIC = bytes((MAGIC0, 0x52))   # TacticalRelay (USB de la Passerelle)
TEXT_MAX = 48
MSG_HEADER = 5                # magic, node_id, msg_seq, text_len
MSG_CRC = 2
MSG_MIN = MSG_HEADER + 1 + MSG_CRC
MSG_MAX = MSG_HEADER + TEXT_MAX + MSG_CRC
RELAY_HEADER = 5              # magic, rssi_dbm (int16 LE), snr_qdb (int8)
RELAY_MAX = RELAY_HEADER + MSG_MAX
_MSG_HEAD = Struct("<2sBBB")
_RELAY_HEAD = Struct("<2shb")
_CRC = Struct("<H")


@dataclass(frozen=True)
class TacticalMessage:
    node_id: int
    msg_seq: int
    text: str
    rssi_dbm: int | None = None
    snr_db: float | None = None


def is_valid_text(text: bytes) -> bool:
    """UTF-8 strict (comme le firmware), sans caractère de contrôle."""
    try:
        decoded = text.decode("utf-8", errors="strict")
    except UnicodeDecodeError:
        return False
    return not any(ord(char) < 0x20 or ord(char) == 0x7F for char in decoded)


def encode_tactical_msg(node_id: int, msg_seq: int, text: bytes) -> bytes:
    if not 1 <= len(text) <= TEXT_MAX or not is_valid_text(text):
        raise ValueError("Texte de message tactique invalide")
    if not (0 <= node_id <= 255 and 0 <= msg_seq <= 255):
        raise ValueError("node_id ou msg_seq invalide")
    body = _MSG_HEAD.pack(MSG_MAGIC, node_id, msg_seq, len(text)) + text
    return body + _CRC.pack(crc16_ccitt_false(body))


def decode_tactical_msg(data: bytes | bytearray | memoryview) -> TacticalMessage:
    data = bytes(data)
    if not MSG_MIN <= len(data) <= MSG_MAX:
        raise ValueError("Taille de message tactique invalide")
    magic, node_id, msg_seq, text_len = _MSG_HEAD.unpack_from(data)
    if magic != MSG_MAGIC:
        raise ValueError("Magic de message tactique invalide")
    if not 1 <= text_len <= TEXT_MAX or len(data) != MSG_HEADER + text_len + MSG_CRC:
        raise ValueError("Longueur de texte invalide")
    crc_offset = MSG_HEADER + text_len
    crc, = _CRC.unpack_from(data, crc_offset)
    if crc != crc16_ccitt_false(data[:crc_offset]):
        raise ValueError("CRC de message tactique invalide")
    text = data[MSG_HEADER:crc_offset]
    if not is_valid_text(text):
        raise ValueError("Texte de message tactique invalide")
    return TacticalMessage(node_id, msg_seq, text.decode("utf-8"))


def encode_tactical_relay(frame: bytes, rssi_dbm: int, snr_qdb: int) -> bytes:
    decode_tactical_msg(frame)
    return _RELAY_HEAD.pack(RELAY_MAGIC, rssi_dbm, snr_qdb) + bytes(frame)


def decode_tactical_relay(data: bytes | bytearray | memoryview) -> TacticalMessage:
    data = bytes(data)
    if len(data) < RELAY_HEADER + MSG_MIN:
        raise ValueError("Enveloppe de relais trop courte")
    magic, rssi_dbm, snr_qdb = _RELAY_HEAD.unpack_from(data)
    if magic != RELAY_MAGIC:
        raise ValueError("Magic de relais invalide")
    message = decode_tactical_msg(data[RELAY_HEADER:])
    return TacticalMessage(message.node_id, message.msg_seq, message.text,
                           rssi_dbm=rssi_dbm, snr_db=snr_qdb / 4)


def _relay_size(buffer: bytearray) -> int | None:
    """Taille de l'enveloppe en tête du tampon ; 0 si l'en-tête est contredit par
    les octets déjà reçus, None s'il faut attendre la suite."""
    checks = ((1, RELAY_MAGIC[1]), (5, MSG_MAGIC[0]), (6, MSG_MAGIC[1]))
    for offset, expected in checks:
        if len(buffer) <= offset:
            return None
        if buffer[offset] != expected:
            return 0
    text_offset = RELAY_HEADER + 4
    if len(buffer) <= text_offset:
        return None
    text_len = buffer[text_offset]
    if not 1 <= text_len <= TEXT_MAX:
        return 0
    return RELAY_HEADER + MSG_HEADER + text_len + MSG_CRC


class GatewayStream:
    """Retrouvons Trames d'alerte (24 octets) et messages relayés (0xFE 0x52) dans
    le flux USB de la Passerelle. Un candidat invalide n'écarte qu'un octet : la
    resynchronisation sur AlertFrameV2 reste celle d'`AlertFrameStream`."""

    def __init__(self) -> None:
        self.buffer = bytearray()

    def feed(self, chunk: bytes) -> list[AlertFrameV2 | TacticalMessage]:
        self.buffer.extend(chunk)
        items: list[AlertFrameV2 | TacticalMessage] = []
        while self.buffer:
            starts = [index for index in (self.buffer.find(FRAME_VERSION), self.buffer.find(MAGIC0))
                      if index >= 0]
            if not starts:
                self.buffer.clear()
                break
            del self.buffer[:min(starts)]
            if self.buffer[0] == MAGIC0:
                size = _relay_size(self.buffer)
                if size is None or (size and len(self.buffer) < size):
                    break
                if size:
                    try:
                        items.append(decode_tactical_relay(self.buffer[:size]))
                    except ValueError:
                        pass
                    else:
                        del self.buffer[:size]
                        continue
                del self.buffer[0]
                continue
            if len(self.buffer) < FRAME_SIZE:
                break
            try:
                frame = decode_alert_frame(self.buffer[:FRAME_SIZE])
            except ValueError:
                del self.buffer[0]
            else:
                items.append(frame)
                del self.buffer[:FRAME_SIZE]
        return items


class MessageDeduplicator:
    """Ignorons la répétition LoRa d'un message : même (node_id, msg_seq) reçu
    moins de `window_s` secondes après le premier."""

    def __init__(self, window_s: float = 5.0) -> None:
        self.window_s = window_s
        self.seen: dict[tuple[int, int], float] = {}

    def accept(self, message: TacticalMessage, now: float) -> bool:
        self.seen = {key: stamp for key, stamp in self.seen.items()
                     if now - stamp < self.window_s}
        key = (message.node_id, message.msg_seq)
        if key in self.seen:
            return False
        self.seen[key] = now
        return True
