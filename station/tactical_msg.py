"""Décodons les messages tactiques relayés par la Passerelle et préparons ceux du
QG (miroir de `src/core/tactical_msg.h`), sans toucher au contrat AlertFrameV2."""

from dataclasses import dataclass
from struct import Struct

from alert_frame import FRAME_SIZE, FRAME_VERSION, AlertFrameV2, crc16_ccitt_false, decode_alert_frame
import rf_scan
from rf_scan import RfScanResult


MAGIC0 = 0xFE                 # jamais présent en UTF-8, différent de FRAME_VERSION (2)
MSG_MAGIC = bytes((MAGIC0, 0x4D))     # TacticalMsgFrame Sonde -> QG (LoRa)
DOWN_MAGIC = bytes((MAGIC0, 0x4E))    # TacticalMsgFrame QG -> Sonde (émise par la Passerelle)
RELAY_MAGIC = bytes((MAGIC0, 0x52))   # TacticalRelay (USB de la Passerelle)
BROADCAST_NODE = 0x00                 # FE 4E : toutes les Sondes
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


def encode_tactical_msg(node_id: int, msg_seq: int, text: bytes, *, magic: bytes = MSG_MAGIC) -> bytes:
    if magic not in (MSG_MAGIC, DOWN_MAGIC):
        raise ValueError("Magic de message tactique invalide")
    if not 1 <= len(text) <= TEXT_MAX or not is_valid_text(text):
        raise ValueError("Texte de message tactique invalide")
    if not (0 <= node_id <= 255 and 0 <= msg_seq <= 255):
        raise ValueError("node_id ou msg_seq invalide")
    body = _MSG_HEAD.pack(magic, node_id, msg_seq, len(text)) + text
    return body + _CRC.pack(crc16_ccitt_false(body))


def decode_tactical_msg(data: bytes | bytearray | memoryview, *, magic: bytes = MSG_MAGIC) -> TacticalMessage:
    """Décode une trame du sens `magic` (FE 4D par défaut) : l'autre sens est refusé."""
    data = bytes(data)
    if not MSG_MIN <= len(data) <= MSG_MAX:
        raise ValueError("Taille de message tactique invalide")
    found, node_id, msg_seq, text_len = _MSG_HEAD.unpack_from(data)
    if found != magic:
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


def clean_operator_text(text: object) -> str:
    """Texte QG -> Sonde reçu du cockpit : une seule ligne, non vide, 48 octets UTF-8
    au plus. Comme sur la Sonde, les autres caractères de contrôle deviennent des
    espaces et les espaces de bord sont retirés ; rien n'est tronqué en silence."""
    if not isinstance(text, str):
        raise ValueError("Texte absent")
    if "\n" in text or "\r" in text:
        raise ValueError("Saut de ligne interdit")
    cleaned = "".join(" " if ord(char) < 0x20 or ord(char) == 0x7F else char for char in text).strip()
    if not cleaned:
        raise ValueError("Message vide")
    try:
        size = len(cleaned.encode("utf-8"))
    except UnicodeEncodeError as error:
        raise ValueError("Texte UTF-8 invalide") from error
    if size > TEXT_MAX:
        raise ValueError(f"Message trop long ({size} octets, {TEXT_MAX} au plus)")
    return cleaned


def operator_command(text: str) -> bytes:
    """Ligne lue par la Passerelle sur son USB : `MSG:<texte>` + LF."""
    return f"MSG:{clean_operator_text(text)}\n".encode("utf-8")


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
    """Retrouvons Trames d'alerte (24 octets), messages relayés (0xFE 0x52) et bilans
    de balayage RF relayés (0xFE 0x53) dans le flux USB de la Passerelle. Un candidat
    invalide n'écarte qu'un octet : la resynchronisation sur AlertFrameV2 reste celle
    d'`AlertFrameStream`."""

    def __init__(self) -> None:
        self.buffer = bytearray()

    def feed(self, chunk: bytes) -> list[AlertFrameV2 | TacticalMessage | RfScanResult]:
        self.buffer.extend(chunk)
        items: list[AlertFrameV2 | TacticalMessage | RfScanResult] = []
        while self.buffer:
            starts = [index for index in (self.buffer.find(FRAME_VERSION), self.buffer.find(MAGIC0))
                      if index >= 0]
            if not starts:
                self.buffer.clear()
                break
            del self.buffer[:min(starts)]
            if self.buffer[0] == MAGIC0 and len(self.buffer) >= 2                     and self.buffer[1] == rf_scan.RELAY_MAGIC[1]:
                size = rf_scan.relay_size(self.buffer)
                if size is None or (size and len(self.buffer) < size):
                    break
                if size:
                    try:
                        items.append(rf_scan.decode_rf_scan_relay(self.buffer[:size]))
                    except ValueError:
                        pass
                    else:
                        del self.buffer[:size]
                        continue
                del self.buffer[0]
                continue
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
