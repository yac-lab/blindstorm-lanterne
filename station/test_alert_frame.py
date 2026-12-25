"""Vérifions le contrat binaire et la resynchronisation Série."""

from dataclasses import replace
import unittest

from alert_frame import (
    AlertClass, AlertFrameStream, AlertFrameType, AlertFrameV2, AlertState,
    crc16_ccitt_false, decode_alert_frame, encode_alert_frame,
)
from test_contract import PROTOCOL


GOLDEN = bytes.fromhex(PROTOCOL["alert_frames"]["knock"]["hex"])
FRAME = AlertFrameV2(
    type=AlertFrameType.ALERT, seq=0x1234, uptime_ms=0x89ABCDEF,
    dist_cm=0x0467, piezo_shock=0x5678, tinyml_class=AlertClass.STRUCTURAL_KNOCK,
    tinyml_state=AlertState.CONFIRMED, confidence_pct=99, flags=11,
    radar_state=3, ble_count=255, node_id=42,
)


def change_byte(offset: int, value: int) -> bytes:
    data = bytearray(GOLDEN[:22])
    data[offset] = value
    return bytes(data) + crc16_ccitt_false(data).to_bytes(2, "little")


class AlertFrameTests(unittest.TestCase):
    def test_crc_reference(self):
        self.assertEqual(crc16_ccitt_false(b"123456789"), 0x29B1)

    def test_golden_frame(self):
        self.assertEqual(encode_alert_frame(replace(FRAME, crc=123)), GOLDEN)
        decoded = decode_alert_frame(GOLDEN)
        self.assertEqual(decoded, FRAME)
        self.assertEqual(decoded.crc, 0xB623)
        self.assertIs(decoded.type, AlertFrameType.ALERT)
        self.assertIs(decoded.tinyml_class, AlertClass.STRUCTURAL_KNOCK)
        self.assertIs(decoded.tinyml_state, AlertState.CONFIRMED)

    def test_reserved_bytes_are_ignored_but_covered_by_crc(self):
        for offset in (19, 20, 21):
            with self.subTest(offset=offset):
                self.assertEqual(encode_alert_frame(decode_alert_frame(change_byte(offset, 255))), GOLDEN)
        damaged = bytearray(GOLDEN)
        damaged[19] = 1
        with self.assertRaisesRegex(ValueError, "CRC"):
            decode_alert_frame(damaged)

    def test_wrong_size_and_crc_are_rejected(self):
        for data in (None, b"", GOLDEN[:-1], GOLDEN + b"\x00"):
            with self.subTest(data=data), self.assertRaisesRegex(ValueError, "24 octets"):
                decode_alert_frame(data)
        with self.assertRaisesRegex(ValueError, "CRC"):
            decode_alert_frame(GOLDEN[:-1] + b"\x00")

    def test_invalid_wire_fields_with_valid_crc_are_rejected(self):
        for offset, value in ((0, 3), (1, 0), (12, 5), (13, 3), (14, 101), (15, 16), (16, 4)):
            with self.subTest(offset=offset), self.assertRaises(ValueError):
                decode_alert_frame(change_byte(offset, value))

    def test_invalid_python_fields_are_rejected(self):
        for field, value in (
            ("version", 3), ("type", 0), ("seq", 65536), ("uptime_ms", -1),
            ("dist_cm", True), ("piezo_shock", 1.0), ("tinyml_class", 5),
            ("tinyml_state", 3), ("confidence_pct", 101), ("flags", 128),
            ("radar_state", 4), ("ble_count", 256), ("node_id", -1),
        ):
            with self.subTest(field=field), self.assertRaises(ValueError):
                encode_alert_frame(replace(FRAME, **{field: value}))

    def test_stream_recovers_after_noise_and_corruption(self):
        stream = AlertFrameStream()
        heartbeat = AlertFrameV2()
        wire_heartbeat = encode_alert_frame(heartbeat)
        damaged = GOLDEN[:-1] + b"\x00"
        self.assertEqual(stream.feed(b"\x00\x02\xf0" + damaged + GOLDEN[:9]), [])
        self.assertEqual(stream.feed(GOLDEN[9:] + wire_heartbeat + GOLDEN[:1]), [FRAME, heartbeat])
        self.assertEqual(stream.feed(GOLDEN[1:]), [FRAME])
