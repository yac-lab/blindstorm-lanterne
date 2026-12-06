"""Décodons les bilans de balayage RF passif (BLE + Wi-Fi) relayés par la Passerelle
et préparons la commande du QG (miroir de `src/core/rf_scan_frame.h`), sans toucher
aux contrats AlertFrameV2, FE 4D, FE 4E ni FE 52."""

from dataclasses import dataclass
from struct import Struct

from alert_frame import crc16_ccitt_false


MAGIC0 = 0xFE
RESULT_MAGIC = bytes((MAGIC0, 0x4F))  # RfScanFrame (Sonde -> QG / téléphone)
CMD_MAGIC = bytes((MAGIC0, 0x50))     # RfScanCmdFrame (QG -> Sonde)
RELAY_MAGIC = bytes((MAGIC0, 0x53))   # RfScanRelay (USB de la Passerelle)
FRAME_SIZE = 16
CMD_SIZE = 7
RELAY_HEADER = 5                      # magic, rssi_dbm (int16 LE), snr_qdb (int8)
RELAY_SIZE = RELAY_HEADER + FRAME_SIZE
RSSI_NONE = -127
MAX_CHANNEL = 14

FLAG_FULL = 0x01
FLAG_BLE_OK = 0x02
FLAG_WIFI_OK = 0x04
FLAG_FROM_QG = 0x08
FLAG_PARTIAL = 0x10
FLAG_MASK = 0x1F

MODES = {"fast": 0, "full": 1}
MODE_NAMES = {value: name for name, value in MODES.items()}

_FRAME = Struct("<2sBBBBBBbBBbBBH")
_CMD = Struct("<2sBBBH")
_RELAY_HEAD = Struct("<2shb")
assert _FRAME.size == FRAME_SIZE and _CMD.size == CMD_SIZE


@dataclass(frozen=True)
class RfScanResult:
    node_id: int
    scan_seq: int
    flags: int
    duration_s: int
    ble_count: int
    ble_close_count: int
    ble_max_rssi: int
    wifi_clients: int
    wifi_close_clients: int
    wifi_max_rssi: int
    wifi_aps: int
    channels_scanned: int
    rssi_dbm: int | None = None
    snr_db: float | None = None

    @property
    def mode(self) -> str:
        return "full" if self.flags & FLAG_FULL else "fast"

    @property
    def triggered_by(self) -> str:
        return "qg" if self.flags & FLAG_FROM_QG else "probe"

    def to_data(self, timestamp_ms: int) -> dict:
        """Charge utile WebSocket `rf_scan_result` (RSSI absents -> None)."""
        return {
            "node_id": self.node_id, "scan_seq": self.scan_seq,
            "mode": self.mode, "triggered_by": self.triggered_by,
            "ble_ok": bool(self.flags & FLAG_BLE_OK),
            "wifi_ok": bool(self.flags & FLAG_WIFI_OK),
            "partial": bool(self.flags & FLAG_PARTIAL),
            "duration_s": self.duration_s, "channels_scanned": self.channels_scanned,
            "ble_count": self.ble_count, "ble_close_count": self.ble_close_count,
            "ble_max_rssi": None if self.ble_max_rssi == RSSI_NONE else self.ble_max_rssi,
            "wifi_clients": self.wifi_clients, "wifi_close_clients": self.wifi_close_clients,
            "wifi_max_rssi": None if self.wifi_max_rssi == RSSI_NONE else self.wifi_max_rssi,
            "wifi_aps": self.wifi_aps,
            "timestamp_ms": timestamp_ms, "rssi": self.rssi_dbm, "snr": self.snr_db,
        }


def _validate(flags: int, ble: int, ble_close: int, wifi: int, wifi_close: int,
              channels: int) -> None:
    if flags & ~FLAG_MASK or ble_close > ble or wifi_close > wifi or channels > MAX_CHANNEL:
        raise ValueError("Champ de bilan RF invalide")


def encode_rf_scan(result: RfScanResult) -> bytes:
    _validate(result.flags, result.ble_count, result.ble_close_count, result.wifi_clients,
              result.wifi_close_clients, result.channels_scanned)
    body = _FRAME.pack(RESULT_MAGIC, result.node_id, result.scan_seq, result.flags,
                       result.duration_s, result.ble_count, result.ble_close_count,
                       result.ble_max_rssi, result.wifi_clients, result.wifi_close_clients,
                       result.wifi_max_rssi, result.wifi_aps, result.channels_scanned, 0)
    crc = crc16_ccitt_false(body[:FRAME_SIZE - 2])
    return body[:FRAME_SIZE - 2] + crc.to_bytes(2, "little")


def decode_rf_scan(data: bytes | bytearray | memoryview) -> RfScanResult:
    """Bilan FE 4F : taille, magic, CRC puis champs (même ordre que le firmware)."""
    data = bytes(data)
    if len(data) != FRAME_SIZE:
        raise ValueError("Taille de bilan RF invalide")
    (magic, node_id, scan_seq, flags, duration_s, ble, ble_close, ble_rssi, wifi, wifi_close,
     wifi_rssi, aps, channels, crc) = _FRAME.unpack(data)
    if magic != RESULT_MAGIC:
        raise ValueError("Magic de bilan RF invalide")
    if crc != crc16_ccitt_false(data[:FRAME_SIZE - 2]):
        raise ValueError("CRC de bilan RF invalide")
    _validate(flags, ble, ble_close, wifi, wifi_close, channels)
    return RfScanResult(node_id, scan_seq, flags, duration_s, ble, ble_close, ble_rssi,
                        wifi, wifi_close, wifi_rssi, aps, channels)


def encode_rf_scan_cmd(target_node_id: int, cmd_seq: int, mode: str) -> bytes:
    body = _CMD.pack(CMD_MAGIC, target_node_id, cmd_seq, MODES[mode], 0)[:CMD_SIZE - 2]
    return body + crc16_ccitt_false(body).to_bytes(2, "little")


def decode_rf_scan_cmd(data: bytes | bytearray | memoryview) -> tuple[int, int, str]:
    data = bytes(data)
    if len(data) != CMD_SIZE:
        raise ValueError("Taille de commande RF invalide")
    magic, target, cmd_seq, mode, crc = _CMD.unpack(data)
    if magic != CMD_MAGIC:
        raise ValueError("Magic de commande RF invalide")
    if crc != crc16_ccitt_false(data[:CMD_SIZE - 2]):
        raise ValueError("CRC de commande RF invalide")
    if mode not in MODE_NAMES:
        raise ValueError("Mode de commande RF invalide")
    return target, cmd_seq, MODE_NAMES[mode]


def encode_rf_scan_relay(frame: bytes, rssi_dbm: int, snr_qdb: int) -> bytes:
    decode_rf_scan(frame)
    return _RELAY_HEAD.pack(RELAY_MAGIC, rssi_dbm, snr_qdb) + bytes(frame)


def decode_rf_scan_relay(data: bytes | bytearray | memoryview) -> RfScanResult:
    data = bytes(data)
    if len(data) != RELAY_SIZE:
        raise ValueError("Taille d'enveloppe RF invalide")
    magic, rssi_dbm, snr_qdb = _RELAY_HEAD.unpack_from(data)
    if magic != RELAY_MAGIC:
        raise ValueError("Magic d'enveloppe RF invalide")
    result = decode_rf_scan(data[RELAY_HEADER:])
    return RfScanResult(**{**result.__dict__, "rssi_dbm": rssi_dbm, "snr_db": snr_qdb / 4})


def relay_size(buffer: bytearray) -> int | None:
    """Taille de l'enveloppe FE 53 en tête du tampon ; 0 si contredite par les octets
    déjà reçus, None s'il faut attendre la suite."""
    checks = ((1, RELAY_MAGIC[1]), (5, RESULT_MAGIC[0]), (6, RESULT_MAGIC[1]))
    for offset, expected in checks:
        if len(buffer) <= offset:
            return None
        if buffer[offset] != expected:
            return 0
    return RELAY_SIZE


def scan_command(mode: object) -> bytes:
    """Ligne lue par la Passerelle sur son USB : `SCAN_RF:FAST` ou `SCAN_RF:FULL` + LF."""
    if mode not in MODES:
        raise ValueError("Mode de balayage inconnu (fast ou full)")
    return f"SCAN_RF:{str(mode).upper()}\n".encode("ascii")


class RfScanDeduplicator:
    """Ignorons la seconde émission LoRa d'un bilan : même (node_id, scan_seq) reçu
    moins de `window_s` secondes après le premier."""

    def __init__(self, window_s: float = 5.0) -> None:
        self.window_s = window_s
        self.seen: dict[tuple[int, int], float] = {}

    def accept(self, result: RfScanResult, now: float) -> bool:
        self.seen = {key: stamp for key, stamp in self.seen.items()
                     if now - stamp < self.window_s}
        key = (result.node_id, result.scan_seq)
        if key in self.seen:
            return False
        self.seen[key] = now
        return True
