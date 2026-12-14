"""Self-test for the relay part of run_relay_din.py without hardware.

A fake device models the RTU command rules (SBO on: Select then Execute,
SBO off: direct Execute, Select rejected). The real check_relays() flow
runs against it; only the wire command and console read are replaced.
"""
import json
import unittest
from unittest import mock

import run_relay_din as relay_din

IOAS = relay_din.RELAY_IOAS


class FakeRelayDevice:
    def __init__(self, sbo, initial=(False, True)):
        self.sbo = sbo
        self.states = {1: initial[0], 2: initial[1]}
        self.selection = {}
        self.changes = 0
        self.reject_execute_after = None
        self.misread_after_change = False
        self.interrupt_after_change = False
        self.commands = []

    def send(self, wire, ioa, state, *, select):
        del wire
        self.commands.append(("select" if select else "execute", ioa, state))
        if ioa not in IOAS:
            # Uretim olumsuz yaniti COT 47 tasir; betik bunu hata sayar.
            raise RuntimeError("Unexpected Type 45 confirmation: unknown IOA")
        channel = IOAS.index(ioa) + 1
        if select:
            if not self.sbo:
                return False
            self.selection[channel] = state
            return True
        if self.sbo:
            if self.selection.get(channel) != state:
                return False
            del self.selection[channel]
        if (self.reject_execute_after is not None
                and self.changes >= self.reject_execute_after):
            return False
        if self.states[channel] != state:
            self.changes += 1
        self.states[channel] = state
        return True

    def read(self, console):
        del console
        if self.interrupt_after_change and self.changes > 0:
            self.interrupt_after_change = False
            raise KeyboardInterrupt
        if self.misread_after_change and self.changes > 0:
            self.misread_after_change = False
            return {1: not self.states[1], 2: not self.states[2]}
        return dict(self.states)


class FakeWeb:
    def __init__(self, status=200, config=None):
        self.status = status
        self.config = {"Relay1IOA": IOAS[0], "Relay2IOA": IOAS[1]} if config is None else config

    def request(self, path):
        assert path == "/config/iec104"
        return self.status, json.dumps(self.config)


class RelayAcceptance(unittest.TestCase):
    def run_check(self, device, mode, ioas=IOAS):
        with mock.patch.object(relay_din, "send_single_command", device.send), \
             mock.patch.object(relay_din, "relay_states", device.read), \
             mock.patch("builtins.print"):
            relay_din.check_relays(None, None, ioas, mode)

    def run_relay_test(self, device, mode, web, ioas=IOAS):
        with mock.patch.object(relay_din, "send_single_command", device.send), \
             mock.patch.object(relay_din, "relay_states", device.read), \
             mock.patch("builtins.print"):
            relay_din.run_relay_test(web, None, None, ioas, mode)

    def test_verified_ioa_mapping_runs_relay_test(self):
        device = FakeRelayDevice(sbo=False)
        self.run_relay_test(device, "direct", FakeWeb())
        self.assertEqual(4, device.changes)
        self.assertEqual({1: False, 2: True}, device.states)

    def test_reversed_ioas_with_correct_mode_never_touch_relays(self):
        # Ters sira ve ayni baslangic durumu IOA kontrolu olmadan yanlis
        # roleyi degistirip geri yukleyemiyordu.
        for device_sbo, mode in ((False, "direct"), (True, "sbo")):
            for initial in ((False, False), (True, True)):
                with self.subTest(mode=mode, initial=initial):
                    device = FakeRelayDevice(sbo=device_sbo, initial=initial)
                    with self.assertRaisesRegex(RuntimeError, "Relay IOA mapping mismatch"):
                        self.run_relay_test(device, mode, FakeWeb(), ioas=IOAS[::-1])
                    self.assertEqual([], device.commands)
                    self.assertEqual({1: initial[0], 2: initial[1]}, device.states)

    def test_unverifiable_mapping_never_touches_relays(self):
        for web in (FakeWeb(status=401), FakeWeb(config={"Relay1IOA": IOAS[0]}),
                    FakeWeb(config={"Relay1IOA": "x", "Relay2IOA": IOAS[1]})):
            with self.subTest(status=web.status, config=web.config):
                device = FakeRelayDevice(sbo=False)
                with self.assertRaisesRegex(RuntimeError, "Relay IOAs|/config/iec104"):
                    self.run_relay_test(device, "direct", web)
                self.assertEqual([], device.commands)

    def test_mode_probe_sends_only_select(self):
        for device_sbo, mode in ((False, "direct"), (True, "sbo")):
            with self.subTest(mode=mode):
                device = FakeRelayDevice(sbo=device_sbo)
                self.run_check(device, mode)
                self.assertEqual("select", device.commands[0][0])

    def test_initially_on_relays_are_switched_and_restored(self):
        for device_sbo, mode in ((False, "direct"), (True, "sbo")):
            with self.subTest(mode=mode):
                device = FakeRelayDevice(sbo=device_sbo, initial=(True, True))
                self.run_check(device, mode)
                self.assertEqual({1: True, 2: True}, device.states)
                self.assertEqual(4, device.changes)

    def test_wrong_mode_with_reversed_ioas_sends_no_execute(self):
        for device_sbo, mode in ((False, "sbo"), (True, "direct")):
            with self.subTest(device_sbo=device_sbo, mode=mode):
                device = FakeRelayDevice(sbo=device_sbo)
                with self.assertRaisesRegex(RuntimeError, "Relay mode mismatch"):
                    self.run_check(device, mode, ioas=IOAS[::-1])
                self.assertEqual(0, device.changes)
                self.assertEqual({1: False, 2: True}, device.states)
                self.assertNotIn("execute", [cmd[0] for cmd in device.commands])

    def test_unknown_ioa_is_not_taken_as_direct_mode(self):
        device = FakeRelayDevice(sbo=True)
        with self.assertRaisesRegex(RuntimeError, "Unexpected Type 45 confirmation"):
            self.run_check(device, "sbo", ioas=(20000, IOAS[1]))
        self.assertEqual(0, device.changes)

    def test_interrupt_after_change_restores_initial_states(self):
        device = FakeRelayDevice(sbo=False)
        device.interrupt_after_change = True
        with self.assertRaises(KeyboardInterrupt):
            self.run_check(device, "direct")
        self.assertEqual({1: False, 2: True}, device.states)

    def test_interrupt_and_restore_failure_are_both_reported(self):
        device = FakeRelayDevice(sbo=False)
        device.interrupt_after_change = True
        device.reject_execute_after = 1
        with self.assertRaisesRegex(RuntimeError, "KeyboardInterrupt; .*could not be restored"):
            self.run_check(device, "direct")

    def test_direct_mode_switches_each_relay_and_restores(self):
        device = FakeRelayDevice(sbo=False)
        self.run_check(device, "direct")
        self.assertEqual({1: False, 2: True}, device.states)
        self.assertEqual(4, device.changes)

    def test_sbo_mode_switches_each_relay_and_restores(self):
        device = FakeRelayDevice(sbo=True)
        self.run_check(device, "sbo")
        self.assertEqual({1: False, 2: True}, device.states)
        self.assertEqual(4, device.changes)

    def test_wrong_mode_is_reported_without_touching_outputs(self):
        for device_sbo, mode in ((False, "sbo"), (True, "direct")):
            with self.subTest(device_sbo=device_sbo, mode=mode):
                device = FakeRelayDevice(sbo=device_sbo)
                with self.assertRaisesRegex(RuntimeError, "Relay mode mismatch"):
                    self.run_check(device, mode)
                self.assertEqual(0, device.changes)
                self.assertEqual({1: False, 2: True}, device.states)

    def test_failure_after_change_restores_initial_states(self):
        for device_sbo, mode in ((False, "direct"), (True, "sbo")):
            with self.subTest(mode=mode):
                device = FakeRelayDevice(sbo=device_sbo)
                device.misread_after_change = True
                with self.assertRaisesRegex(RuntimeError, "did not change only relay 1"):
                    self.run_check(device, mode)
                self.assertEqual({1: False, 2: True}, device.states)

    def test_restore_failure_is_reported(self):
        device = FakeRelayDevice(sbo=False)
        device.reject_execute_after = 1
        with self.assertRaisesRegex(RuntimeError, "could not be restored"):
            self.run_check(device, "direct")
        self.assertEqual({1: True, 2: True}, device.states)

    def test_test_failure_and_restore_failure_are_both_reported(self):
        device = FakeRelayDevice(sbo=False)
        device.misread_after_change = True
        device.reject_execute_after = 1
        with self.assertRaisesRegex(RuntimeError,
                                    "did not change only relay 1.*could not be restored"):
            self.run_check(device, "direct")


if __name__ == "__main__":
    unittest.main()
