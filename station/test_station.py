"""Vérifions le WebSocket du rejeu, le flux Série et la cascade vocale."""

import asyncio
import json
import os
import subprocess
import sys
import unittest
from unittest.mock import MagicMock, patch

import requests
import serial
from websockets.asyncio.client import connect
from websockets.asyncio.server import serve

from alert_frame import AlertFrameV2, encode_alert_frame
from main import Station, read_serial
from test_alert_frame import GOLDEN
from train_model import STATION_DIR
from voice_service import VoiceService


class StationTests(unittest.IsolatedAsyncioTestCase):
    async def test_replay_cli_websocket(self):
        process = subprocess.Popen(
            [sys.executable, "-X", "utf8", str(STATION_DIR / "main.py"),
             "--mode", "replay", "--ws-port", "0"],
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
            env={**os.environ, "ELEVENLABS_API_KEY": ""}, text=True, encoding="utf-8",
        )
        try:
            line = await asyncio.wait_for(asyncio.to_thread(process.stdout.readline), timeout=20)
            self.assertIn("ws://127.0.0.1:", line)
            url = line.split()[-1]
            async with connect(url) as socket, asyncio.timeout(10):
                status = json.loads(await socket.recv())
                self.assertEqual(status["data"], {"scenario": "auto"})
                captures = []
                while len(captures) < 3:
                    event = json.loads(await socket.recv())
                    if event["type"] != "telemetry":
                        continue
                    self.assertEqual(event["version"], 1)
                    self.assertEqual(event["mode"], "replay")
                    self.assertIsInstance(event["timestamp_ms"], int)
                    data = event["data"]
                    self.assertEqual(data["capture"], "absent")
                    self.assertEqual(data["window_ms"], 3000)
                    self.assertEqual(len(data["gates"]), 16)
                    self.assertIn(data["classification"], ("absent", "static", "dynamic"))
                    captures.append(data["capture_ms"])
                self.assertEqual(captures, sorted(set(captures)))
                await socket.send('{"type":"set_scenario","scenario":"dynamic"}')
                alert_id = None
                switched = False
                while True:
                    event = json.loads(await socket.recv())
                    if event["type"] == "status":
                        switched = event["data"] == {"scenario": "dynamic"}
                    if event["type"] == "alert" and event["data"]["capture"] == "dynamic":
                        self.assertTrue(switched)
                        self.assertEqual(event["data"]["state"], "confirmed")
                        alert_id = event["data"]["alert_id"]
                    if event["type"] == "voice" and event["data"]["alert_id"] == alert_id:
                        self.assertIn(event["data"]["source"], ("local", "text"))
                        self.assertEqual(event["data"]["language"], "ht")
                        break
        finally:
            if process.poll() is None:
                process.terminate()
            await asyncio.to_thread(process.wait, timeout=5)
            process.stdout.close()

    async def test_serial_loopback_websocket(self):
        station = Station("serial", None)
        async with serve(station.handle, "127.0.0.1", 0) as server:
            port = server.sockets[0].getsockname()[1]
            async with connect(f"ws://127.0.0.1:{port}") as socket, asyncio.timeout(5):
                status = json.loads(await socket.recv())
                self.assertEqual(status["data"], {"scenario": None})
                with serial.serial_for_url("loop://", timeout=0.2) as connection:
                    connection.write(b"\xff" + GOLDEN + encode_alert_frame(AlertFrameV2()))
                    with patch("main.serial.Serial", return_value=connection):
                        task = asyncio.create_task(read_serial(station, "COM5", 115200))
                        try:
                            telemetry, alert, heartbeat = [json.loads(await socket.recv()) for _ in range(3)]
                            self.assertEqual([event["type"] for event in (telemetry, alert, heartbeat)],
                                             ["telemetry", "alert", "telemetry"])
                            self.assertEqual(alert["data"]["classification"], "structural_knock")
                            self.assertEqual(alert["data"]["seq"], 0x1234)
                            self.assertEqual(heartbeat["data"]["frame_type"], "heartbeat")
                            self.assertIsNone(heartbeat["data"]["dist_cm"])
                        finally:
                            task.cancel()
                            await asyncio.gather(task, return_exceptions=True)


class VoiceTests(unittest.TestCase):
    def setUp(self):
        self.audio_dir = STATION_DIR / "models"

    def test_local_clip_precedes_api(self):
        file = MagicMock()
        file.__enter__.return_value.read.return_value = b"MP3"
        with patch("voice_service.Path.open", return_value=file) as open_file, \
                patch("voice_service.requests.post") as post, \
                patch.dict(os.environ, ELEVENLABS_API_KEY="test"):
            message = VoiceService(self.audio_dir).prepare("static")
        self.assertEqual(open_file.call_args.args[0], "rb")
        self.assertEqual(message["source"], "local")
        self.assertEqual(message["audio_base64"], "TVAz")
        post.assert_not_called()

    def test_api_failure_falls_back_to_text(self):
        with patch("voice_service.requests.post", side_effect=requests.ConnectionError) as post, \
                patch.dict(os.environ, ELEVENLABS_API_KEY="test"):
            message = VoiceService(self.audio_dir).prepare("dynamic")
        post.assert_called_once()
        self.assertEqual(message["source"], "text")
        self.assertIsNone(message["audio_base64"])

    def test_successful_api_audio_is_cached(self):
        with patch("voice_service.requests.post") as post, patch.dict(os.environ, ELEVENLABS_API_KEY="test"):
            response = post.return_value.__enter__.return_value
            response.headers = {"Content-Type": "audio/mpeg"}
            response.iter_content.return_value = [b"MP3"]
            voice = VoiceService(self.audio_dir)
            first = voice.prepare("dynamic")
            self.assertEqual(voice.prepare("dynamic"), first)
        post.assert_called_once()
        self.assertEqual(first["source"], "elevenlabs")
        self.assertEqual(first["audio_base64"], "TVAz")
