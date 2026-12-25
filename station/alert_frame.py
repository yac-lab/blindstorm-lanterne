"""Encodons et décodons les Trames d'alerte de la Passerelle."""

from binascii import crc_hqx
from dataclasses import dataclass, field, replace
from enum import IntEnum
from struct import Struct


FRAME_VERSION = 2
FRAME_SIZE = 24
DIST_UNKNOWN = 0xFFFF
FLAG_IMU_STABLE = 0x01
FLAG_BLE_DEVICES = 0x02
FLAG_RADAR_LOST = 0x04
FLAG_PIEZO_SHOCK = 0x08
FLAG_MASK = 0x0F
_PAYLOAD = Struct("<BBHIHH7B3x")
_CRC = Struct("<H")


class AlertFrameType(IntEnum):
    ALERT = 1
    HEARTBEAT = 2


class AlertClass(IntEnum):
    NONE = 0
    PRESENCE = 1
    VITAL_SIGN = 2
    STRUCTURAL_KNOCK = 3
    UNKNOWN = 4


class AlertState(IntEnum):
    IDLE = 0
    SUSPECT = 1
    CONFIRMED = 2


@dataclass(frozen=True)
class AlertFrameV2:
    version: int = FRAME_VERSION
    type: AlertFrameType = AlertFrameType.HEARTBEAT
    seq: int = 0
    uptime_ms: int = 0
    dist_cm: int = DIST_UNKNOWN
    piezo_shock: int = 0
    tinyml_class: AlertClass = AlertClass.NONE
    tinyml_state: AlertState = AlertState.IDLE
    confidence_pct: int = 0
    flags: int = 0
    radar_state: int = 0
    ble_count: int = 0
    node_id: int = 0
    crc: int = field(default=0, compare=False)


def crc16_ccitt_false(data: bytes) -> int:
    return crc_hqx(data, 0xFFFF)


def validate_alert_frame(frame: AlertFrameV2) -> None:
    if type(frame.version) is not int or frame.version != FRAME_VERSION:
        raise ValueError("Version de Trame d'alerte invalide")
    for name, enum in (
        ("type", AlertFrameType),
        ("tinyml_class", AlertClass),
        ("tinyml_state", AlertState),
    ):
        value = getattr(frame, name)
        if type(value) not in (int, enum) or value not in tuple(enum):
            raise ValueError(f"Champ {name} invalide")
    for name, maximum in (
        ("seq", 0xFFFF),
        ("uptime_ms", 0xFFFFFFFF),
        ("dist_cm", 0xFFFF),
        ("piezo_shock", 0xFFFF),
        ("confidence_pct", 100),
        ("flags", FLAG_MASK),
        ("radar_state", 3),
        ("ble_count", 255),
        ("node_id", 255),
    ):
        value = getattr(frame, name)
        if type(value) is not int or not 0 <= value <= maximum:
            raise ValueError(f"Champ {name} invalide")


def encode_alert_frame(frame: AlertFrameV2) -> bytes:
    validate_alert_frame(frame)
    payload = _PAYLOAD.pack(
        frame.version, frame.type, frame.seq, frame.uptime_ms, frame.dist_cm,
        frame.piezo_shock, frame.tinyml_class, frame.tinyml_state,
        frame.confidence_pct, frame.flags, frame.radar_state, frame.ble_count,
        frame.node_id,
    )
    return payload + _CRC.pack(crc16_ccitt_false(payload))


def decode_alert_frame(data: bytes | bytearray | memoryview) -> AlertFrameV2:
    if not isinstance(data, (bytes, bytearray, memoryview)) or len(data) != FRAME_SIZE:
        raise ValueError("Une Trame d'alerte doit contenir exactement 24 octets")
    data = bytes(data)
    payload = data[:_PAYLOAD.size]
    crc, = _CRC.unpack_from(data, _PAYLOAD.size)
    if crc != crc16_ccitt_false(payload):
        raise ValueError("CRC de Trame d'alerte invalide")
    frame = AlertFrameV2(*_PAYLOAD.unpack(payload), crc=crc)
    validate_alert_frame(frame)
    return replace(
        frame, type=AlertFrameType(frame.type),
        tinyml_class=AlertClass(frame.tinyml_class), tinyml_state=AlertState(frame.tinyml_state),
    )


class AlertFrameStream:
    """Retrouvons les trames valides dans les fragments reçus en série."""

    def __init__(self) -> None:
        self.buffer = bytearray()

    def feed(self, chunk: bytes) -> list[AlertFrameV2]:
        self.buffer.extend(chunk)
        frames = []
        while len(self.buffer) >= FRAME_SIZE:
            start = self.buffer.find(FRAME_VERSION)
            if start < 0:
                self.buffer.clear()
                break
            del self.buffer[:start]
            if len(self.buffer) < FRAME_SIZE:
                break
            try:
                frame = decode_alert_frame(self.buffer[:FRAME_SIZE])
            except ValueError:
                del self.buffer[0]
            else:
                frames.append(frame)
                del self.buffer[:FRAME_SIZE]
        return frames
