#!/usr/bin/env python3
"""Regression checks for factory identity, staging and fail-closed playback."""
import importlib.machinery
import importlib.util
from pathlib import Path
import struct
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
loader = importlib.machinery.SourceFileLoader("speaker", str(ROOT / "rootfs/usr/lib/elish-speaker"))
spec = importlib.util.spec_from_loader(loader.name, loader)
speaker = importlib.util.module_from_spec(spec)
loader.exec_module(speaker)


def calibration():
    return {amp: dict(R=1000+n, AMBIENT=23, STATUS=1, CHECKSUM=1001+n)
            for n, (amp, _) in enumerate(speaker.AMPLIFIERS)}


class Mixer:
    def __init__(self):
        self.writes = []
        self.gains = {}
        self.bad_selected = False

    def get(self, name):
        if name.endswith("DSP1 Firmware"):
            return "9"
        if name.endswith("DSP1 Preload Switch"):
            return "on"
        value = calibration()[name.split()[0]]["R"] if name.endswith("CAL_R_SELECTED") else 0
        if self.bad_selected:
            value = 0
        return ",".join(f"0x{b:02x}" for b in struct.pack(">I", value))

    def set(self, name, value):
        self.writes.append((name, value))
        self.gains[name.split()[0]] = value

    def write_u32(self, name, value):
        self.writes.append((name, value))


class Tests(unittest.TestCase):
    def test_factory_order_and_binary_match(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            for n in range(1, 9):
                (root/f"cs35l41_cal_spk{n}.txt").write_text(
                    f"status=1, Impedance=6.62, cal_r={2000+n}, ambient=23, checksum={2001+n}")
                (root/f"cs35l41_cal_spk{n}.bin").write_bytes(struct.pack("<I", 2000+n))
            data = speaker.factory_calibration(root)
            self.assertEqual(data["TRL"]["R"], 2003)
            self.assertEqual(data["TLL"]["R"], 2004)
            self.assertEqual(data["BLL"]["R"], 2007)
            self.assertEqual(data["BRL"]["R"], 2008)
            (root/"cs35l41_cal_spk8.bin").write_bytes(struct.pack("<I", 9))
            with self.assertRaises(ValueError):
                speaker.factory_calibration(root)

    def test_invalid_last_amp_prevents_all_writes(self):
        data = calibration()
        data["BRL"]["CHECKSUM"] = 0
        mixer = Mixer()
        with self.assertRaises(ValueError):
            speaker.apply_calibration(mixer, data)
        self.assertEqual(mixer.writes, [])

    def test_big_endian_and_readback(self):
        mixer = speaker.Mixer("0")
        with patch.object(mixer, "set") as setter, patch.object(mixer, "get", return_value="1,2,3,4"):
            mixer.write_u32("test", 0x01020304)
            setter.assert_called_once_with("test", "0x01,0x02,0x03,0x04")
        with patch.object(mixer, "set"), patch.object(mixer, "get", return_value="0,0,0,0"):
            with self.assertRaises(ValueError):
                mixer.write_u32("test", 0x01020304)

    def test_cold_stages_all_values(self):
        mixer = Mixer()
        with patch.object(speaker, "running_flags", return_value=[False]*8):
            speaker.stage_calibration(mixer, calibration())
        self.assertEqual(len(mixer.writes), 32)

    def test_running_does_not_rewrite_inputs(self):
        mixer = Mixer()
        with patch.object(speaker, "running_flags", return_value=[True]*8):
            speaker.stage_calibration(mixer, calibration())
        self.assertEqual(mixer.writes, [])

    def state(self):
        mixer = Mixer()
        state = speaker.Playback(mixer, calibration(), {"test": "hash"})
        state.disarm()
        state.armed = True
        return mixer, state

    def test_no_adoption_read_before_running(self):
        mixer, state = self.state()
        with patch.object(speaker, "dsp_running", return_value=False), patch.object(mixer, "get", side_effect=AssertionError):
            state.tick()
        self.assertFalse(state.ready)

    def test_stop_mutes_and_restart_checks(self):
        mixer, state = self.state()
        with patch.object(speaker, "dsp_running", return_value=True), patch.object(speaker, "verify_loaded"), patch.object(speaker, "firmware_hashes", return_value={"test": "hash"}):
            state.tick()
            self.assertTrue(state.ready)
            self.assertTrue(all(v == str(speaker.PLAYBACK_DIGITAL_VOLUME) for v in mixer.gains.values()))
            with patch.object(speaker, "dsp_running", return_value=False):
                state.tick()
            self.assertTrue(all(v == "0" for v in mixer.gains.values()))
            state.tick()
            self.assertTrue(state.ready)

    def test_default_resistance_never_unmutes(self):
        mixer, state = self.state()
        mixer.bad_selected = True
        with patch.object(speaker, "dsp_running", return_value=True), patch.object(speaker, "verify_loaded"), patch.object(speaker, "firmware_hashes", return_value={"test": "hash"}):
            state.tick()
        self.assertFalse(state.ready)
        self.assertTrue(all(v == "0" for v in mixer.gains.values()))

    def test_wrong_coefficients_never_unmute(self):
        mixer, state = self.state()
        with patch.object(speaker, "dsp_running", return_value=True), patch.object(speaker, "verify_loaded", side_effect=ValueError("wrong bin")):
            state.tick()
        self.assertFalse(state.ready)
        self.assertTrue(all(v == "0" for v in mixer.gains.values()))


if __name__ == "__main__":
    unittest.main()
