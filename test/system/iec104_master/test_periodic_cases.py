"""Periodic case verdict and configuration restoration regressions."""
import json
import struct
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import Mock, patch

import apdu
import cases_periodic


class PeriodicCases(unittest.TestCase):
    def frame(self, ioa=1030, ca=1, oa=7):
        body = bytes((36, 1, 3, oa, ca, 0))
        body += ioa.to_bytes(3, "little") + struct.pack("<f", 12.5)
        body += bytes(1) + bytes((1, 0, 2, 3, 19, 10, 26))
        raw = bytes((0x68, len(body) + 4, 0, 0, 0, 0)) + body
        return (0, "rx", raw, apdu.parse_apdu(raw))

    def test_valid_periodic_measurement_is_counted(self):
        self.assertEqual({1030}, cases_periodic.validate_frame(
            self.frame(), {1030}, set(), 1, 7))

    def test_wrong_address_or_originator_cannot_pass(self):
        for frame in (self.frame(ca=2), self.frame(oa=0), self.frame(ioa=999)):
            with self.assertRaises(AssertionError):
                cases_periodic.validate_frame(frame, {1030}, set(), 1, 7)

    def test_missing_time_or_wrong_type_cannot_pass(self):
        frame = self.frame()
        del frame[3]["asdu"]["objects"][0]["time"]
        with self.assertRaises(AssertionError):
            cases_periodic.validate_frame(frame, {1030}, set(), 1, 7)
        with self.assertRaises(AssertionError):
            cases_periodic.validate_frame(self.frame(), set(), {1030}, 1, 7)

    def test_negative_or_test_flagged_publication_cannot_pass(self):
        for flag in (0x40, 0x80):       # P/N, T
            raw = bytearray(self.frame()[2])
            raw[8] |= flag
            frame = (0, "rx", bytes(raw), apdu.parse_apdu(bytes(raw)))
            with self.assertRaises(AssertionError):
                cases_periodic.validate_frame(frame, {1030}, set(), 1, 7)

    def test_mutation_requires_opt_in(self):
        ctx = SimpleNamespace(args=SimpleNamespace(periodic_test=False))
        self.assertEqual("SKIP", cases_periodic.p01_periodic(ctx)[0])

    def test_master_invalid_cot_cannot_be_counted_as_success(self):
        frame = (0, "unexpected", b"", {"unexpected": "Umc.INVALID_COT"})
        with self.assertRaises(AssertionError):
            cases_periodic.validate_frame(frame, {1030}, {1040}, 1, 7)

    def test_failed_connection_restores_full_configuration(self):
        saved = {"PeriodicSend": 900, "CommonAddr": 1, "Hatlar": {"inUse": [True]}}
        web = Mock()
        web.request.side_effect = [(200, json.dumps(saved)), (200, "OK"),
                                   (200, "OK"), (200, json.dumps(saved))]
        with tempfile.TemporaryDirectory() as folder:
            ctx = SimpleNamespace(args=SimpleNamespace(periodic_test=True),
                console=object(), expected={"group1": {1030}, "group2": {1040}},
                web=web, outdir=Path(folder), master=Mock(),
                oracle={"lines": [{"in_use": True, "ioa": {
                    "anlik": [1030], "enerji": [1040], "yuk": [], "rf": []}}]})
            ctx.master.connect.return_value = False
            with patch.object(cases_periodic, "wait_listener"):
                self.assertEqual("FAIL", cases_periodic.p01_periodic(ctx)[0])
        self.assertEqual(saved, web.request.call_args_list[-2].args[1])
        self.assertEqual(5, web.request.call_args_list[1].args[1]["PeriodicSend"])

    def state_frame(self, at, ioa=1040):
        body = bytes((30, 1, 3, 7, 1, 0)) + ioa.to_bytes(3, "little")
        body += bytes(1) + bytes((1, 0, 2, 3, 19, 10, 26))
        raw = bytes((0x68, len(body) + 4, 0, 0, 0, 0)) + body
        return (at, "rx", raw, apdu.parse_apdu(raw))

    def current_frame(self, at):
        frame = self.frame()
        return (at,) + frame[1:]

    def run_periodic(self, frames):
        saved = {"PeriodicSend": 900}
        web = SimpleNamespace(request=lambda path, data=None:
                              (200, json.dumps(saved)))
        master = Mock()
        master.connect.return_value = True
        master.since.return_value = frames
        with tempfile.TemporaryDirectory() as folder:
            ctx = SimpleNamespace(args=SimpleNamespace(periodic_test=True),
                console=object(), web=web, outdir=Path(folder), master=master,
                oracle={"ca": 1, "oa": 7, "lines": [{"in_use": True, "ioa": {
                    "anlik": [1030], "enerji": [1040], "yuk": [], "rf": []}}]})
            with patch.object(cases_periodic, "wait_listener"):
                return cases_periodic.p01_periodic(ctx)

    def cycle(self, at):
        return [self.current_frame(at), self.state_frame(at + 0.2)]

    def test_two_cycles_at_the_configured_interval_pass(self):
        self.assertEqual("PASS", self.run_periodic(
            self.cycle(1) + self.cycle(6))[0])

    def test_cycles_far_beyond_the_configured_interval_fail(self):
        # Eski denetimde yalniz alt sinir vardi: 5 s ayarda 20 s aralik geciyordu.
        verdict, lines = self.run_periodic(self.cycle(1) + self.cycle(21))
        self.assertEqual("FAIL", verdict)
        self.assertIn("configured 5 s", lines[0])
        self.assertEqual("FAIL", self.run_periodic(
            self.cycle(1) + self.cycle(3))[0])

    def test_incomplete_cycle_is_not_completed_by_the_next_one(self):
        frames = [self.current_frame(1)] + self.cycle(6) + self.cycle(11)
        verdict, lines = self.run_periodic(frames)
        self.assertEqual("FAIL", verdict)
        self.assertIn("missing=[1040]", lines[0])

    def test_state_frame_before_the_cycle_start_is_not_counted(self):
        # Kapanis goruntusu gibi erken bir durum karesi cevrimi tamamlamaz.
        frames = [self.state_frame(0.5), self.current_frame(1)] + \
            self.cycle(6) + self.cycle(11)
        self.assertEqual("FAIL", self.run_periodic(frames)[0])
        frames = [self.state_frame(0.5)] + self.cycle(1) + self.cycle(6)
        self.assertEqual("PASS", self.run_periodic(frames)[0])

    def test_cycle_split_across_publications_is_not_completed(self):
        # Yalniz akim, 5 s sonra yalniz durum, sonra tam cevrim: eski denetim
        # ilk ikisini tek cevrim sayiyordu.
        frames = [self.current_frame(1), self.state_frame(6)] + \
            self.cycle(11) + self.cycle(16)
        verdict, lines = self.run_periodic(frames)
        self.assertEqual("FAIL", verdict)
        self.assertIn("split", lines[0])
        # Ayni cevrimin kareleri sure siniri icinde kalirsa sayilir.
        frames = [self.current_frame(1), self.state_frame(4.9)] + \
            self.cycle(10)
        self.assertEqual("PASS", self.run_periodic(frames)[0])

    def web_config(self, ignore_disable=False):
        saved = {"PeriodicSend": 900, "Port": 2404, "CommonAddr": 1}
        state = dict(saved)

        def request(path, update=None):
            self.assertEqual("/config/iec104", path)
            if update is not None and not (ignore_disable and
                                            update.get("PeriodicSend") == 0):
                state.update(update)
            return 200, json.dumps(state)

        ctx = SimpleNamespace(args=SimpleNamespace(periodic_test=True),
                              web=SimpleNamespace(request=request))
        verdict = cases_periodic.p02_periodic_web_config(ctx)
        self.assertEqual(saved, state)
        return verdict

    def test_web_configuration_disables_preserves_enables_and_restores(self):
        self.assertEqual("PASS", self.web_config()[0])

    def test_positive_post_without_saved_zero_cannot_pass(self):
        self.assertEqual("FAIL", self.web_config(ignore_disable=True)[0])

    def test_web_configuration_requires_mutation_opt_in(self):
        ctx = SimpleNamespace(args=SimpleNamespace(periodic_test=False))
        self.assertEqual("SKIP", cases_periodic.p02_periodic_web_config(ctx)[0])


if __name__ == "__main__":
    unittest.main()
