#!/usr/bin/env python3
"""Uretimdeki libiec104 yiginini lib60870 tabanli c104 ile TCP uzerinden sinar.

Python yalniz soket G/C ve test akisini saglar. APCI, pencere, zamanlayici,
GI ve komut isleme derlenen uretim C dosyalarinda calisir. Pozitif uyum
c104 ile, c104'un uretmedigi bozuk veya sinir trafigi ham soketle sinanir.
Beklenen degerler IEC 60870-5-104 kurallarindan ve fixture'in sabit
verisinden gelir; uretim ciktisi beklenen deger olarak kullanilmaz.
"""

from __future__ import annotations

import ctypes
import importlib.util
import os
from pathlib import Path
import shutil
import socket
import struct
import subprocess
import sys
import threading
import time
import unittest

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "test/system/iec104_master"))
import apdu  # noqa: E402 - cihaz suitindeki bagimsiz APDU cozucusu

BUILD = ROOT / "test/build/iec104-legacy"
SOURCES = [ROOT / "Application/libiec104" / name for name in
           ("iec104.c", "iec104_config.c", "iec104_util.c", "cp56time2a.c")]
SOURCES += [ROOT / "test/support_sources" / name for name in
            ("iec104_platform_fake.c", "iec104_legacy_fixture.c",
             "settings_fake.c")]
EXCLUDED_DIRS = ("iec104_stack", "iec104_modem")

# Fixture sabitleri (test/support_sources/iec104_legacy_fixture.c).
COMMON_ADDRESS = 1
LINE_COUNT = 2
RELAY_IOAS = (10002, 10003)
DIN_IOAS = (10004, 10005, 10006, 10007)
STATE_CLOSE_REQUESTED = 0

# IEC 60870-5-104 / -101 kodlari.
STARTDT_ACT = bytes.fromhex("680407000000")
STARTDT_CON = bytes.fromhex("68040b000000")
STOPDT_ACT = bytes.fromhex("680413000000")
STOPDT_CON = bytes.fromhex("680423000000")
TESTFR_ACT = bytes.fromhex("680443000000")
TESTFR_CON = bytes.fromhex("680483000000")
M_SP_NA_1, M_SP_TB_1, M_ME_NC_1, M_EI_NA_1 = 1, 30, 13, 70
C_SC_NA_1, C_IC_NA_1, C_CS_NA_1, C_RP_NA_1, C_TS_TA_1 = 45, 100, 103, 105, 107
COT_SPONT, COT_INIT, COT_ACT, COT_ACTCON, COT_ACTTERM = 3, 4, 6, 7, 10
COT_INROGEN = 20
COT_UNKNOWN_TYPE, COT_UNKNOWN_COT, COT_UNKNOWN_CA, COT_UNKNOWN_IOA = 44, 45, 46, 47
PN_BIT = 0x40


def line_ioa(line, group, phase):
    """Fixture IOA plani: 1000 + 100*hat + 10*grup + faz."""
    return 1000 + 100 * line + 10 * group + phase


def get_compiler():
    """Python'a yuklenen kutuphane Python ile ayni ABI'de derlenmelidir."""
    return os.environ.get("IEC104_LEGACY_CC", os.environ.get("CC", "gcc"))


def build_library():
    BUILD.mkdir(parents=True, exist_ok=True)
    library = BUILD / ("iec104_legacy.dll" if os.name == "nt" else
                       "libiec104_legacy.so")
    includes = [ROOT / "test/support", ROOT / "Application"]
    includes += sorted(p for p in (ROOT / "Application").rglob("*")
                       if p.is_dir() and not any(x in p.parts for x in EXCLUDED_DIRS))
    includes += [ROOT / "contiki-kernel"]
    includes += sorted(p for p in (ROOT / "contiki-kernel").rglob("*")
                       if p.is_dir())
    # Ceedling ile ayni tanimlar ve uyari bayraklari (test/project.yml).
    command = [get_compiler(), "-shared", "-std=c11",
               "-pedantic", "-Wall", "-Wextra", "-Werror", "-Wshadow",
               "-Wconversion", "-Wdouble-promotion", "-Wformat=2", "-O2",
               "-DUNIT_TEST", "-DNO_CONSOLE_LOG", "-DNO_SHELL_LOG"]
    if os.name != "nt":
        command.append("-fPIC")
    command += [f"-I{path}" for path in includes]
    command += [str(path) for path in SOURCES] + ["-o", str(library)]
    subprocess.run(command, check=True, cwd=ROOT)
    return library


class Device:
    """Tek is parcacigi C girislerini uretimdeki 100 ms poll sirasiyla cagirir."""

    POLL_PERIOD_S = 0.01

    def __init__(self, library, k=12, w=8, t1=15, t2=10, t3=20):
        self.lib = ctypes.CDLL(str(library))
        byte_pointer = ctypes.POINTER(ctypes.c_uint8)
        self.lib.iec104_legacy_start.argtypes = [ctypes.c_uint8, ctypes.c_uint8,
                                                 ctypes.c_uint16, ctypes.c_uint16,
                                                 ctypes.c_uint16]
        self.lib.iec104_legacy_start.restype = ctypes.c_bool
        self.lib.iec104_legacy_feed.argtypes = [byte_pointer, ctypes.c_size_t,
                                                ctypes.c_uint32]
        self.lib.iec104_legacy_feed.restype = ctypes.c_size_t
        self.lib.iec104_legacy_pop.argtypes = [byte_pointer, ctypes.c_size_t]
        self.lib.iec104_legacy_pop.restype = ctypes.c_size_t
        self.lib.iec104_legacy_poll.argtypes = [ctypes.c_uint32]
        self.lib.iec104_legacy_poll.restype = None
        self.lib.iec104_legacy_close.restype = None
        self.lib.iec104_legacy_relay_state.argtypes = [ctypes.c_uint8]
        self.lib.iec104_legacy_relay_state.restype = ctypes.c_uint32
        self.lib.iec104_legacy_emit_din.argtypes = [ctypes.c_uint8, ctypes.c_bool]
        self.lib.iec104_legacy_emit_din.restype = ctypes.c_bool
        self.lib.iec104_legacy_set_sbo.argtypes = [ctypes.c_bool]
        self.lib.iec104_legacy_set_sbo.restype = ctypes.c_bool
        for name in ("state", "close_reason", "reboot_count", "clock_count",
                     "acked_events"):
            function = getattr(self.lib, "iec104_legacy_" + name)
            function.argtypes = []
            function.restype = ctypes.c_uint32
        if not self.lib.iec104_legacy_start(k, w, t1, t2, t3):
            raise RuntimeError("Legacy IEC104 start failed")
        self.listener = socket.socket()
        self.listener.bind(("127.0.0.1", 0))
        self.listener.listen(1)
        self.listener.settimeout(0.05)
        self.port = self.listener.getsockname()[1]
        self.stop = threading.Event()
        self.lock = threading.Lock()
        self.started = time.monotonic()
        self.offset_ms = 0
        self.error = None
        self.sent = []
        self.closed_by_device = threading.Event()
        self.thread = threading.Thread(target=self.run, daemon=True)
        self.thread.start()

    def invoke(self, name, *args):
        with self.lock:
            return getattr(self.lib, "iec104_legacy_" + name)(*args)

    def advance(self, milliseconds):
        """Test saatini ileri alir; tick'ler bir sonraki poll'da islenir."""
        with self.lock:
            self.offset_ms += milliseconds

    def now(self):
        return (int((time.monotonic() - self.started) * 1000) +
                self.offset_ms) & 0xFFFFFFFF

    def run(self):
        connection = None
        try:
            while not self.stop.is_set() and connection is None:
                try:
                    connection, _ = self.listener.accept()
                except socket.timeout:
                    self.invoke("poll", self.now())
            if connection is None:
                return
            connection.settimeout(self.POLL_PERIOD_S)
            buffer = (ctypes.c_uint8 * 255)()
            while not self.stop.is_set():
                try:
                    data = connection.recv(4096)
                    if not data:
                        break
                    raw = (ctypes.c_uint8 * len(data)).from_buffer_copy(data)
                    self.invoke("feed", raw, len(data), self.now())
                except socket.timeout:
                    pass
                self.invoke("poll", self.now())
                while True:
                    length = self.invoke("pop", buffer, len(buffer))
                    if not length:
                        break
                    frame = bytes(buffer[:length])
                    self.sent.append(frame)
                    connection.sendall(frame)
                if self.invoke("state") == STATE_CLOSE_REQUESTED:
                    self.closed_by_device.set()
                    break
        except (ConnectionResetError, ConnectionAbortedError, BrokenPipeError):
            pass
        except Exception as error:  # noqa: BLE001 - test hatasi olarak tasinir
            self.error = error
        finally:
            if connection is not None:
                connection.close()

    def close(self):
        self.stop.set()
        self.thread.join(timeout=2)
        self.listener.close()
        if self.thread.is_alive():
            raise AssertionError("Transport thread did not stop")
        if self.error:
            raise self.error


def wait_until(predicate, timeout=5.0, message="Condition timed out"):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if predicate():
            return
        time.sleep(0.01)
    raise AssertionError(message)


def i_frame_ns(frame):
    return int.from_bytes(frame[2:4], "little") >> 1


def asdu_frames(frames):
    return [f for f in frames if len(f) > 6 and (f[2] & 0x01) == 0]


class LegacyIntegration(unittest.TestCase):
    library = None

    def setUp(self):
        self.device = Device(self.library)
        self.client = None
        self.peer = None

    def tearDown(self):
        if self.client:
            self.client.stop()
        if self.peer:
            self.peer.close()
        self.device.close()

    def restart_device(self, **settings):
        self.device.close()
        self.device = Device(self.library, **settings)

    # ------------------------------------------------------------ c104
    def connect_c104(self, receive_window=1):
        import c104
        self.client = c104.Client(tick_rate_ms=50, command_timeout_ms=3000)
        self.connection = self.client.add_connection(
            "127.0.0.1", self.device.port, init=c104.Init.NONE)
        self.connection.originator_address = 0x3C
        self.connection.protocol_parameters.receive_window_size = receive_window
        self.connection.protocol_parameters.confirm_interval = 1
        self.connection.add_station(COMMON_ADDRESS)
        self.client.start()
        self.connection.connect()
        wait_until(lambda: self.connection.is_connected, timeout=20,
                   message=f"c104 TCP: {self.connection.state}")
        if self.connection.is_muted:
            self.assertTrue(self.connection.unmute(), "STARTDT rejected")
        wait_until(lambda: not self.connection.is_muted, timeout=20,
                   message=f"c104 STARTDT: frames={[f.hex() for f in self.device.sent]}")
        wait_until(lambda: any(f[6] == M_EI_NA_1 for f in asdu_frames(self.device.sent)),
                   message="End of initialization missing")

    # ------------------------------------------------------------ raw
    def raw_connect(self):
        self.peer = socket.create_connection(("127.0.0.1", self.device.port))
        self.peer.settimeout(3)
        self.rx = bytearray()

    def raw_receive(self):
        while len(self.rx) < 2 or len(self.rx) < self.rx[1] + 2:
            data = self.peer.recv(4096)
            if not data:
                raise EOFError("Device closed the connection")
            self.rx.extend(data)
        length = self.rx[1] + 2
        frame = bytes(self.rx[:length])
        del self.rx[:length]
        return frame

    def raw_start(self):
        self.raw_connect()
        self.peer.sendall(STARTDT_ACT)
        self.assertEqual(self.raw_receive(), STARTDT_CON)
        init = self.raw_receive()
        self.assertEqual((init[6], init[8] & 0x3F), (M_EI_NA_1, COT_INIT))
        self.ns = 0
        self.nr = i_frame_ns(init) + 1
        self.ack()

    def ack(self):
        self.peer.sendall(b"\x68\x04\x01\x00" + struct.pack("<H", self.nr << 1))

    def send_asdu(self, type_id, body, cause=COT_ACT, ca=COMMON_ADDRESS, vsq=1):
        asdu = bytes([type_id, vsq, cause, 0x3C]) + struct.pack("<H", ca) + body
        self.peer.sendall(bytes([0x68, len(asdu) + 4]) +
                          struct.pack("<HH", self.ns << 1, self.nr << 1) + asdu)
        self.ns = (self.ns + 1) & 0x7FFF

    def next_asdu(self, predicate, limit=256):
        for _ in range(limit):
            frame = self.raw_receive()
            if frame[2] & 0x01:
                continue
            self.nr = (i_frame_ns(frame) + 1) & 0x7FFF
            self.ack()
            if predicate(frame):
                return frame
        self.fail("Expected ASDU missing")

    def assert_device_closes(self, reason=None, timeout=5.0):
        wait_until(self.device.closed_by_device.is_set, timeout=timeout,
                   message="Device did not request socket close")
        self.peer.settimeout(2)
        self.assertEqual(self.peer.recv(1), b"")
        if reason is not None:
            self.assertEqual(self.device.invoke("close_reason"), reason)

    # ================================================================ c104 uyumu
    def test_c104_startdt_and_end_of_initialization(self):
        self.connect_c104()
        init = next(f for f in asdu_frames(self.device.sent) if f[6] == M_EI_NA_1)
        decoded = apdu.parse_apdu(init)["asdu"]
        self.assertEqual(decoded["cot"], COT_INIT)
        self.assertEqual(decoded["ca"], COMMON_ADDRESS)
        self.assertEqual([o["ioa"] for o in decoded["objects"]], [0])
        self.assertEqual(i_frame_ns(init), 0, "First I-frame must carry N(S)=0")

    def test_c104_station_interrogation_values_and_order(self):
        import c104
        self.connect_c104()
        station = self.connection.get_station(COMMON_ADDRESS)
        currents = {line_ioa(line, 0, phase): float(line * 10 + phase) + 0.5
                    for line in range(LINE_COUNT) for phase in range(3)}
        points = {ioa: station.add_point(io_address=ioa, type=c104.Type.M_ME_NC_1)
                  for ioa in currents}
        start = len(self.device.sent)
        self.assertTrue(self.connection.interrogation(
            COMMON_ADDRESS, qualifier=c104.Qoi.STATION, wait_for_response=True))
        wait_until(lambda: any(f[6] == C_IC_NA_1 and f[8] == COT_ACTTERM
                               for f in asdu_frames(self.device.sent[start:])))
        frames = asdu_frames(self.device.sent[start:])
        causes = [(f[6], f[8] & 0x3F) for f in frames]
        self.assertEqual(causes[0], (C_IC_NA_1, COT_ACTCON))
        self.assertEqual(causes[-1], (C_IC_NA_1, COT_ACTTERM))
        data = [f for f in frames[1:-1]]
        self.assertTrue(data, "GI20 returned no data objects")
        self.assertTrue(all((f[8] & 0x3F) == COT_INROGEN for f in data))
        # Proje karari: GI20 zaman etiketsiz Type 13/1 kullanir.
        self.assertTrue(all(f[6] in (M_ME_NC_1, M_SP_NA_1) for f in data))
        objects = [o for f in data for o in apdu.parse_apdu(f)["asdu"]["objects"]]
        ioas = [o["ioa"] for o in objects]
        self.assertEqual(len(ioas), len(set(ioas)), "Duplicate IOA in GI20")
        expected = {line_ioa(line, group, phase) for line in range(LINE_COUNT)
                    for group in range(4) for phase in range(3)} | set(DIN_IOAS)
        self.assertEqual(set(ioas), expected)
        for ioa, value in currents.items():
            wait_until(lambda p=points[ioa], v=value: p.value == v,
                       message=f"IOA {ioa} value mismatch")
        sequences = [i_frame_ns(f) for f in asdu_frames(self.device.sent)]
        self.assertEqual(sequences, list(range(len(sequences))))

    def test_c104_group_interrogation_21_and_22_sets(self):
        import c104
        self.connect_c104()
        groups = {21: {line_ioa(l, 0, p) for l in range(LINE_COUNT) for p in range(3)},
                  22: {line_ioa(l, g, p) for l in range(LINE_COUNT)
                       for g in (1, 2, 3) for p in range(3)}}
        for qoi, expected in groups.items():
            start = len(self.device.sent)
            self.assertTrue(self.connection.interrogation(
                COMMON_ADDRESS, qualifier=c104.Qoi(qoi), wait_for_response=True))
            wait_until(lambda: any(f[6] == C_IC_NA_1 and f[8] == COT_ACTTERM
                                   for f in asdu_frames(self.device.sent[start:])))
            data = [f for f in asdu_frames(self.device.sent[start:]) if f[8] == qoi]
            ioas = {o["ioa"] for f in data for o in apdu.parse_apdu(f)["asdu"]["objects"]}
            self.assertTrue(expected <= ioas, f"QOI {qoi} missing {expected - ioas}")

    def test_c104_clock_sync_and_test_command(self):
        self.connect_c104()
        self.assertTrue(self.connection.clock_sync(COMMON_ADDRESS, wait_for_response=True))
        wait_until(lambda: self.device.invoke("clock_count") == 1)
        self.assertTrue(self.connection.test(COMMON_ADDRESS, with_time=True,
                                             wait_for_response=True))
        replies = [f for f in asdu_frames(self.device.sent) if f[6] == C_TS_TA_1]
        self.assertEqual([r[8] for r in replies], [COT_ACTCON])
        self.assertEqual(self.device.invoke("clock_count"), 1, "Test command changed RTC")
        self.assertEqual(self.device.invoke("reboot_count"), 0)

    def transmit_relay(self, is_sbo_active, select_and_execute):
        """Cihaz modunu oturumdan once secer, c104 ile role 2'yi ON yapar."""
        import c104
        self.assertTrue(self.device.invoke("set_sbo", is_sbo_active))
        self.connect_c104()
        station = self.connection.get_station(COMMON_ADDRESS)
        mode = (c104.CommandMode.SELECT_AND_EXECUTE if select_and_execute
                else c104.CommandMode.DIRECT)
        point = station.add_point(io_address=RELAY_IOAS[1], type=c104.Type.C_SC_NA_1,
                                  command_mode=mode)
        point.value = True
        return point.transmit(cause=c104.Cot.ACTIVATION)

    def select_and_execute_relay(self):
        return self.transmit_relay(is_sbo_active=True, select_and_execute=True)

    def relay_replies(self):
        return [(f[8], f[15]) for f in asdu_frames(self.device.sent) if f[6] == C_SC_NA_1]

    def test_c104_relay_direct_execute_completes_in_master(self):
        # SBO kapali: tek EXECUTE ACT_CON ve ACT_TERM ile tamamlanir.
        self.assertTrue(self.transmit_relay(is_sbo_active=False, select_and_execute=False))
        wait_until(lambda: self.device.invoke("relay_state", 1) == 1)
        self.assertEqual(self.device.invoke("relay_state", 0), 0, "Wrong relay changed")
        self.assertEqual(self.relay_replies(), [(COT_ACTCON, 0x01), (COT_ACTTERM, 0x01)])

    def test_c104_relay_select_rejected_when_sbo_disabled(self):
        # SBO kapali cihaz SELECT'e olumsuz ACT_CON verir; master execute gondermez.
        self.assertFalse(self.transmit_relay(is_sbo_active=False, select_and_execute=True))
        self.assertEqual(self.relay_replies(), [(COT_ACTCON | PN_BIT, 0x81)])
        self.assertEqual(self.device.invoke("relay_state", 1), 0)

    def test_c104_relay_direct_execute_rejected_when_sbo_enabled(self):
        self.assertFalse(self.transmit_relay(is_sbo_active=True, select_and_execute=False))
        self.assertEqual(self.relay_replies(), [(COT_ACTCON | PN_BIT, 0x01)])
        self.assertEqual(self.device.invoke("relay_state", 1), 0)

    def test_c104_relay_select_and_execute_switches_only_target(self):
        self.select_and_execute_relay()
        wait_until(lambda: self.device.invoke("relay_state", 1) == 1)
        self.assertEqual(self.device.invoke("relay_state", 0), 0, "Wrong relay changed")
        replies = [f for f in asdu_frames(self.device.sent) if f[6] == C_SC_NA_1]
        self.assertEqual([f[8] for f in replies][:2], [COT_ACTCON, COT_ACTCON])
        self.assertEqual(replies[0][15], 0x81, "Select confirmation must echo S/E=1")
        self.assertEqual(replies[1][15], 0x01, "Execute confirmation must echo S/E=0")

    def test_c104_relay_select_and_execute_completes_in_master(self):
        # lib60870 SELECT_AND_EXECUTE komutunu execute ACT_TERM gelince
        # basarili sayar; ACT_TERM yalniz execute icin, ACT_CON'dan sonra gelir.
        self.assertTrue(self.select_and_execute_relay())
        replies = [f for f in asdu_frames(self.device.sent) if f[6] == C_SC_NA_1]
        self.assertEqual([(f[8], f[15]) for f in replies],
                         [(COT_ACTCON, 0x81), (COT_ACTCON, 0x01), (COT_ACTTERM, 0x01)])

    def test_raw_reset_process_confirms_before_reboot(self):
        self.raw_start()
        # QRP=2 kullanici karariyla desteklenmez: olumsuz onay, reboot yok.
        self.send_asdu(C_RP_NA_1, b"\0\0\0\x02")
        reply = self.next_asdu(lambda f: f[6] == C_RP_NA_1)
        self.assertEqual((reply[8], reply[15]), (COT_ACTCON | PN_BIT, 2))
        self.assertEqual(self.device.invoke("reboot_count"), 0)
        self.send_asdu(C_RP_NA_1, b"\0\0\0\x01")
        reply = self.next_asdu(lambda f: f[6] == C_RP_NA_1)
        self.assertEqual((reply[8], reply[15]), (COT_ACTCON, 1))
        wait_until(lambda: self.device.invoke("reboot_count") == 1,
                   message="General reset was confirmed but not requested")

    def test_c104_spontaneous_din_event_is_acked_once(self):
        import c104
        self.connect_c104()
        station = self.connection.get_station(COMMON_ADDRESS)
        point = station.add_point(io_address=DIN_IOAS[2], type=c104.Type.M_SP_TB_1)
        start = len(self.device.sent)
        self.assertTrue(self.device.invoke("emit_din", 2, True))
        wait_until(lambda: point.value is True, message="c104 did not apply DIN event")
        wait_until(lambda: self.device.invoke("acked_events") == 1,
                   message="Master ACK did not consume the tracked event")
        events = [f for f in asdu_frames(self.device.sent[start:]) if f[6] == M_SP_TB_1]
        self.assertEqual(len(events), 1)
        self.assertEqual(events[0][8] & 0x3F, COT_SPONT)

    def test_c104_k_one_long_session_keeps_sequence(self):
        import c104
        self.restart_device(k=1, w=1)
        self.connect_c104()
        for qoi in (20, 21, 22, 20):
            self.assertTrue(self.connection.interrogation(
                COMMON_ADDRESS, qualifier=c104.Qoi(qoi), wait_for_response=True))
        sequences = [i_frame_ns(f) for f in asdu_frames(self.device.sent)]
        self.assertEqual(sequences, list(range(len(sequences))))
        self.assertNotEqual(self.device.invoke("state"), STATE_CLOSE_REQUESTED)

    def test_c104_idle_link_is_probed_and_kept(self):
        self.connect_c104()
        start = len(self.device.sent)
        # t3=20 s: saat ileri alinir; c104 TESTFR_CON ile yanit vermelidir.
        self.device.advance(21000)
        wait_until(lambda: TESTFR_ACT in self.device.sent[start:],
                   message="Device did not send TESTFR_ACT after t3")
        time.sleep(0.5)
        self.assertNotEqual(self.device.invoke("state"), STATE_CLOSE_REQUESTED)
        self.assertTrue(self.connection.is_connected)

    # ================================================================ ham soket
    def test_raw_unacked_i_frame_closes_after_t1(self):
        self.raw_connect()
        self.peer.sendall(STARTDT_ACT)
        self.assertEqual(self.raw_receive(), STARTDT_CON)
        self.assertEqual(self.raw_receive()[6], M_EI_NA_1)
        # ACK verilmez; t1=15 s sonunda yigin oturumu kapatmalidir.
        self.device.advance(14000)
        time.sleep(0.3)
        self.assertNotEqual(self.device.invoke("state"), STATE_CLOSE_REQUESTED,
                            "Closed before t1")
        # 15,5 s'yi gecen saat bir sonraki poll'da kapanisa yol acmalidir;
        # kisa gercek zaman penceresi geciken t1'i de yakalar.
        self.device.advance(1500)
        self.assert_device_closes(timeout=1.0)

    def test_raw_negative_confirmations(self):
        self.raw_start()
        cases = [  # (type, body, cause, ca, beklenen COT)
            (C_IC_NA_1, b"\0\0\0\x14", COT_SPONT, COMMON_ADDRESS, COT_UNKNOWN_COT),
            (C_IC_NA_1, b"\0\0\0\x14", COT_ACT, 0x0202, COT_UNKNOWN_CA),
            (C_IC_NA_1, b"\1\0\0\x14", COT_ACT, COMMON_ADDRESS, COT_UNKNOWN_IOA),
            (C_SC_NA_1, b"\x99\x99\0\x01", COT_ACT, COMMON_ADDRESS, COT_UNKNOWN_IOA),
            (110, b"\0\0\0" + bytes(5), COT_ACT, COMMON_ADDRESS, COT_UNKNOWN_TYPE),
        ]
        for type_id, body, cause, ca, expected in cases:
            with self.subTest(type_id=type_id, cause=cause, ca=ca):
                self.send_asdu(type_id, body, cause, ca)
                reply = self.next_asdu(lambda f, t=type_id: f[6] == t)
                self.assertEqual(reply[8], expected | PN_BIT)
                self.assertEqual(reply[9], 0x3C, "Originator address not echoed")
                self.assertEqual(reply[12:15], body[:3], "IOA not echoed")
        self.assertEqual(self.device.invoke("reboot_count"), 0)
        self.assertEqual(self.device.invoke("relay_state", 0), 0)

    def test_raw_bytewise_and_coalesced_input(self):
        self.raw_connect()
        for byte in STARTDT_ACT:
            self.peer.sendall(bytes([byte]))
            time.sleep(0.005)
        self.assertEqual(self.raw_receive(), STARTDT_CON)
        init = self.raw_receive()
        self.nr = i_frame_ns(init) + 1
        # Iki gecerli GI21 komutu tek TCP gonderiminde birlesik gelir.
        frames = b""
        for ns in (0, 1):
            frames += (bytes([0x68, 0x0E]) + struct.pack("<HH", ns << 1, self.nr << 1) +
                       bytes([C_IC_NA_1, 1, COT_ACT, 0x3C, 1, 0, 0, 0, 0, 0x15]))
        self.peer.sendall(frames)
        self.ns = 2
        # Calisan GI sirasinda gelen ikinci GI olumsuz onaylanir; oturum
        # kapanmaz ve ilk GI eksiksiz tamamlanir. Yanit sirasi standartta
        # baglayici olmadigindan siralama degil, sayi denetlenir.
        replies = []
        while not replies or replies[-1][8] != COT_ACTTERM:
            replies.append(self.next_asdu(lambda f: f[6] == C_IC_NA_1))
        causes = sorted(f[8] for f in replies)
        self.assertEqual(causes, sorted([COT_ACTCON, COT_ACTCON | PN_BIT, COT_ACTTERM]))
        self.assertNotEqual(self.device.invoke("state"), STATE_CLOSE_REQUESTED)

    def test_raw_sequence_error_closes(self):
        self.raw_start()
        self.ns = 5  # Beklenen N(S)=0; atlanmis sira oturumu kapatmalidir.
        self.send_asdu(C_IC_NA_1, b"\0\0\0\x14")
        self.assert_device_closes()

    def test_raw_future_ack_closes(self):
        self.raw_start()
        self.peer.sendall(b"\x68\x04\x01\x00" + struct.pack("<H", (self.nr + 50) << 1))
        self.assert_device_closes()

    def test_raw_i_frame_before_startdt_closes(self):
        self.raw_connect()
        self.send_raw_ic_without_start()
        self.assert_device_closes()

    def send_raw_ic_without_start(self):
        self.ns, self.nr = 0, 0
        self.send_asdu(C_IC_NA_1, b"\0\0\0\x14")

    def test_raw_stopdt_waits_for_pending_ack(self):
        self.raw_start()
        self.send_asdu(C_IC_NA_1, b"\0\0\0\x15")
        confirmation = self.raw_receive()
        self.assertEqual((confirmation[6], confirmation[8]), (C_IC_NA_1, COT_ACTCON))
        self.peer.sendall(STOPDT_ACT)
        # Bekleyen I-frame onaylanmadan STOPDT_CON gelmemelidir.
        received = []
        self.peer.settimeout(0.5)
        try:
            while True:
                frame = self.raw_receive()
                received.append(frame)
                self.assertNotEqual(frame, STOPDT_CON, "STOPDT_CON before ACK")
        except (socket.timeout, TimeoutError):
            pass
        self.peer.settimeout(3)
        last = max([confirmation] + [f for f in received if not f[2] & 1],
                   key=i_frame_ns)
        self.nr = i_frame_ns(last) + 1
        self.ack()
        self.assertEqual(self.raw_receive(), STOPDT_CON)

    def test_raw_reconnect_restarts_sequence(self):
        self.raw_start()
        self.send_asdu(C_IC_NA_1, b"\0\0\0\x15")
        self.next_asdu(lambda f: f[6] == C_IC_NA_1 and f[8] == COT_ACTTERM)
        self.peer.close()
        self.peer = None
        wait_until(lambda: not self.device.thread.is_alive(),
                   message="Transport did not observe TCP close")
        # Uretimde soket kapanisi iec104_reset() cagirir; ayni yigin
        # yeni oturumda N(S)=0 ile baslamalidir.
        self.device.invoke("close")
        self.device.stop.clear()
        self.device.closed_by_device.clear()
        self.device.thread = threading.Thread(target=self.device.run, daemon=True)
        self.device.thread.start()
        self.raw_start()
        self.assertEqual(self.nr, 1)


def main():
    if importlib.util.find_spec("c104") is None:
        environment = ROOT / "test/system/iec104_master/.venv"
        candidates = (environment / "Scripts/python.exe", environment / "bin/python")
        for interpreter in candidates:
            if interpreter.exists() and interpreter.resolve() != Path(sys.executable).resolve():
                return subprocess.call([str(interpreter), str(Path(__file__).resolve())] +
                                       sys.argv[1:])
        raise SystemExit("c104 required: see test/system/iec104_master/README.md")
    if not shutil.which(get_compiler()):
        raise SystemExit("Native C compiler missing (IEC104_LEGACY_CC, CC or gcc)")
    LegacyIntegration.library = build_library()
    loader = unittest.defaultTestLoader
    names = sys.argv[1:]
    suite = (loader.loadTestsFromNames(names, LegacyIntegration) if names else
             loader.loadTestsFromTestCase(LegacyIntegration))
    result = unittest.TextTestRunner(verbosity=2).run(suite)
    return 0 if result.wasSuccessful() else 1


if __name__ == "__main__":
    raise SystemExit(main())
