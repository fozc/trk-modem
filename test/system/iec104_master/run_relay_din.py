"""Bench acceptance for IEC104 relay commands (direct or SBO) and timestamped digital inputs."""

import argparse
import datetime
import json
from pathlib import Path
import re
import time

import apdu
import console_io
from evidence import JsonlEvidence
import oracle
from oracle import DIN_IOAS
from wire_master import WireMaster


RELAY_IOAS = (10002, 10003)
SINGLE_COMMAND = 45


def receive_asdu(wire, matches, since, timeout=15):
    def matches_frame(frame):
        asdu = frame[3].get("asdu")
        return (frame[1] == "rx" and asdu and asdu["ca"] == wire.ca
                and matches(asdu))

    found, frame = wire.wait(matches_frame, timeout, t0=since)
    if not found:
        raise RuntimeError("Expected IEC104 ASDU did not arrive")
    return frame[0], frame[3]["asdu"]


def read_din(wire, ioas=DIN_IOAS):
    started = time.monotonic()
    wire.interrogate(20)

    def is_gi(asdu):
        return (asdu["type"] == apdu.TYPE_C_IC_NA_1
                and asdu.get("objects", []) == [{"ioa": 0, "qoi": 20}])

    confirmed_at, confirmation = receive_asdu(
        wire, lambda asdu: is_gi(asdu) and asdu["cot"] == 7, started)
    if confirmation["pn"]:
        raise RuntimeError("Station interrogation was rejected")
    terminated_at, _ = receive_asdu(
        wire, lambda asdu: is_gi(asdu) and asdu["cot"] == 10
        and not asdu["pn"], confirmed_at)

    states = {}
    for received_at, direction, _, frame in wire.since(confirmed_at):
        asdu = frame.get("asdu")
        if (direction != "rx" or received_at >= terminated_at or not asdu
                or asdu["cot"] != 20 or asdu["ca"] != wire.ca):
            continue
        for obj in asdu.get("objects", []):
            ioa = obj["ioa"]
            if ioa not in ioas:
                continue
            if (asdu["type"] != apdu.TYPE_M_SP_NA_1 or asdu["pn"]
                    or obj["siq"]["iv"] or ioa in states):
                raise RuntimeError(f"Invalid or duplicate DIN object at IOA {ioa}")
            states[ioa] = obj["siq"]["value"]
    if set(states) != set(ioas):
        raise RuntimeError(f"Missing DIN IOAs: {sorted(set(ioas) - states.keys())}")
    return {ioa: states[ioa] for ioa in ioas}


def check_din_changes(wire, states, timeout):
    for channel, (ioa, original) in enumerate(states.items(), start=1):
        for expected in (1 - original, original):
            started = time.monotonic()
            print(f"DIN{channel} (IOA {ioa}): set logical state to {expected}",
                  flush=True)

            def is_event(asdu):
                return (asdu["type"] == apdu.TYPE_M_SP_TB_1
                        and asdu["cot"] == 3
                        and any(obj["ioa"] == ioa for obj in asdu.get("objects", [])))

            _, event = receive_asdu(wire, is_event, started, timeout)
            point = next(obj for obj in event["objects"] if obj["ioa"] == ioa)
            stamp = point["time"]
            if (event["pn"] or point["siq"]["iv"] or stamp["iv"]
                    or point["siq"]["value"] != expected
                    or not 0 <= stamp["ms"] < 60000):
                raise RuntimeError(f"Invalid DIN event at IOA {ioa}: {point}")
            seconds, milliseconds = divmod(stamp["ms"], 1000)
            event_time = datetime.datetime(
                stamp["year"], stamp["month"], stamp["day"], stamp["hour"],
                stamp["min"], seconds, milliseconds * 1000)
            print(f"PASS DIN{channel}={expected}, RTU time {event_time}", flush=True)
    if read_din(wire, tuple(states)) != states:
        raise RuntimeError("DIN states after the test differ from the initial GI")


def relay_states(console):
    output = console_io.run_cmd(console, "relay status", settle_s=1)
    states = {int(ch): state == "ON" for ch, state in
              re.findall(r"\[RELAY\] CH([12]): (ON|OFF)\b", output)}
    if states.keys() != {1, 2}:
        raise RuntimeError("RTU console did not return both relay states")
    return states


RELAY_MODES = ("direct", "sbo")
RELAY_IOA_KEYS = ("Relay1IOA", "Relay2IOA")


def verify_relay_ioas(web, ioas):
    """Role IOA eslemesini cihazin /config/iec104 ayariyla dogrular.

    Eslemesi dogrulanamayan role testi baslatilmaz: ters sira yanlis roleyi
    degistirir ve ayni yanlis eslemeyle geri yuklenemez.
    """
    status, payload = web.request("/config/iec104")
    if status != 200:
        raise RuntimeError(f"/config/iec104 HTTP {status}; relay IOAs not verified")
    try:
        configured = tuple(int(json.loads(payload)[key]) for key in RELAY_IOA_KEYS)
    except (KeyError, TypeError, ValueError) as error:
        raise RuntimeError(f"Relay IOAs missing in /config/iec104: {error}") from error
    if configured != tuple(ioas):
        raise RuntimeError(f"Relay IOA mapping mismatch: device {configured}, "
                           f"--relay-ioas {tuple(ioas)}")


def send_single_command(wire, ioa, state, *, select):
    """Type 45 gonderir; olumlu ACT_CON ise True doner.

    Kabul edilen Execute ayni nesneyi tasiyan ACT_TERM ile tamamlanmalidir.
    """
    sco = int(state) | (0x80 if select else 0)
    started = time.monotonic()
    wire.command(SINGLE_COMMAND, ioa.to_bytes(3, "little") + bytes((sco,)))
    _, reply = receive_asdu(wire, lambda asdu: asdu["type"] == SINGLE_COMMAND,
                            started)
    expected_object = {"ioa": ioa, "raw_rest_hex": f"{sco:02x}"}
    if reply["cot"] != 7 or reply.get("objects") != [expected_object]:
        raise RuntimeError(f"Unexpected Type 45 confirmation: {reply}")
    accepted = not reply["pn"]
    if accepted and not select:
        _, termination = receive_asdu(
            wire, lambda asdu: asdu["type"] == SINGLE_COMMAND and asdu["cot"] == 10,
            started)
        if termination["pn"] or termination.get("objects") != [expected_object]:
            raise RuntimeError(f"Unexpected Type 45 termination: {termination}")
    return accepted


def relay_command(wire, ioa, state, *, select, negative=False):
    if send_single_command(wire, ioa, state, select=select) == negative:
        kind = "Select" if select else "Execute"
        raise RuntimeError(f"{kind} at IOA {ioa} was "
                           f"{'accepted' if negative else 'rejected'}")


def check_relay_mode(wire, ioa, current, mode):
    """Cikisi degistirmeden cihazin komut modunu dogrular.

    Yalniz SELECT gonderilir; SELECT hicbir modda cikisa dokunmaz. SBO acik
    cihaz gecerli SELECT'e olumlu, DIRECT cihaz olumsuz ACT_CON (COT 7)
    verir. Bilinmeyen IOA gibi baska hatalar COT 7 tasimaz ve
    send_single_command() tarafindan hata olarak raporlanir.
    """
    is_sbo_device = send_single_command(wire, ioa, current, select=True)
    if is_sbo_device and mode == "direct":
        raise RuntimeError("Relay mode mismatch: device accepts Select "
                           "(SBO enabled); rerun with --relay-mode sbo")
    if not is_sbo_device and mode == "sbo":
        raise RuntimeError("Relay mode mismatch: device rejects Select "
                           "(SBO disabled); rerun with --relay-mode direct")


def set_relay(wire, ioa, state, mode):
    if mode == "sbo":
        relay_command(wire, ioa, state, select=True)
    relay_command(wire, ioa, state, select=False)


def restore_relays(wire, console, initial, ioas, mode):
    try:
        current = relay_states(console)
        for channel, ioa in enumerate(ioas, start=1):
            if current[channel] != initial[channel]:
                set_relay(wire, ioa, initial[channel], mode)
        restored = relay_states(console)
    except (OSError, RuntimeError, ValueError) as error:
        raise RuntimeError(f"Initial relay states could not be restored: {error}") from error
    if restored != initial:
        raise RuntimeError("Initial relay states could not be restored: "
                           f"initial {initial}, now {restored}")


def exercise_relay(wire, console, initial, channel, ioa, mode):
    desired = not initial[channel]
    if mode == "sbo":
        relay_command(wire, ioa, desired, select=False, negative=True)
        if relay_states(console) != initial:
            raise RuntimeError("Unselected Execute changed a relay")
        relay_command(wire, ioa, desired, select=True)
        if relay_states(console) != initial:
            raise RuntimeError("Select changed a relay")
    else:
        relay_command(wire, ioa, desired, select=True, negative=True)
        if relay_states(console) != initial:
            raise RuntimeError("Rejected Select changed a relay")
    relay_command(wire, ioa, desired, select=False)
    if relay_states(console) != {**initial, channel: desired}:
        raise RuntimeError(f"Execute did not change only relay {channel}")
    if mode == "sbo":
        relay_command(wire, ioa, desired, select=False, negative=True)


def check_relays(wire, console, ioas=RELAY_IOAS, mode="direct"):
    if mode not in RELAY_MODES:
        raise ValueError(f"Unknown relay mode: {mode}")
    initial = relay_states(console)
    check_relay_mode(wire, ioas[0], initial[1], mode)
    if relay_states(console) != initial:
        raise RuntimeError("Relay mode probe changed a relay")
    for channel, ioa in enumerate(ioas, start=1):
        error = None
        try:
            exercise_relay(wire, console, initial, channel, ioa, mode)
        except BaseException as exc:
            # KeyboardInterrupt dahil her kesinti geri yuklemeye gider.
            error = exc
            raise
        finally:
            try:
                restore_relays(wire, console, initial, ioas, mode)
            except RuntimeError as restore_error:
                if error is None:
                    raise
                reason = str(error) or type(error).__name__
                raise RuntimeError(f"{reason}; {restore_error}") from error
        print(f"PASS relay {channel} {mode.upper()}, initial commanded state restored")


def run_relay_test(web, wire, console, ioas, mode):
    """Role testi: once IOA eslemesi, sonra cikis degistiren adimlar."""
    verify_relay_ioas(web, ioas)
    print(f"PASS relay IOA mapping: {tuple(ioas)}")
    check_relays(wire, console, ioas, mode)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--host", required=True)
    parser.add_argument("--port", type=int, default=2404)
    parser.add_argument("--ca", type=int, required=True)
    parser.add_argument("--console")
    parser.add_argument("--relay-ioas", nargs=2, type=int, default=RELAY_IOAS)
    parser.add_argument("--din-ioas", nargs=4, type=int, default=DIN_IOAS)
    parser.add_argument("--relay-test", action="store_true",
                        help="Change relay outputs on an isolated test bench")
    parser.add_argument("--relay-mode", choices=RELAY_MODES, default="direct",
                        help="Device IEC104 SBO setting: direct (SBO off, factory "
                             "default) or sbo (SBO on)")
    parser.add_argument("--user", default="admin",
                        help="Web user for the relay IOA check")
    parser.add_argument("--password", default=None,
                        help="Web password (default: IP-derived admin password)")
    parser.add_argument("--din-changes", action="store_true",
                        help="Observe manually toggled inputs on the test bench")
    parser.add_argument("--din-timeout", type=float, default=30)
    args = parser.parse_args()
    if args.relay_test and not args.console:
        parser.error("--relay-test requires an RTU --console")
    if not 1 <= args.ca <= 65534 or not 1 <= args.port <= 65535:
        parser.error("CA and TCP port must be valid")
    if args.din_timeout <= 0:
        parser.error("--din-timeout must be positive")
    ioas = {*args.relay_ioas, *args.din_ioas}
    if len(ioas) != 6 or any(not 1 <= ioa <= 0xffffff for ioa in ioas):
        parser.error("Relay and DIN IOAs must be unique 24-bit nonzero addresses")

    run_dir = (Path(__file__).resolve().parents[2] / "build" / "iec104-master"
               / datetime.datetime.now().strftime("relay-din-%Y%m%d-%H%M%S-%f"))
    evidence = JsonlEvidence(run_dir / "apdu.jsonl")
    wire = WireMaster(args.host, args.port, args.ca, evidence)
    console = None
    try:
        web = None
        if args.relay_test:
            web = oracle.WebDevice(args.host)
            web.login(args.user, args.password or oracle.derive_admin_password(args.host))
            # Ilk kontrol baglantidan once: ayar bu oturuma uygulanmis olmalidir.
            verify_relay_ioas(web, args.relay_ioas)
        if not wire.connect(timeout_s=15):
            raise RuntimeError("STARTDT_CON did not arrive")
        states = read_din(wire, args.din_ioas)
        print(f"PASS DIN general interrogation: {states}")
        if args.din_changes:
            check_din_changes(wire, states, args.din_timeout)
        if args.relay_test:
            console = console_io.open_console(args.console, run_dir / "console.log")
            run_relay_test(web, wire, console, args.relay_ioas, args.relay_mode)
    except (OSError, RuntimeError, ValueError) as error:
        print(f"FAIL: {error}")
        return 1
    finally:
        wire.stop()
        if console is not None:
            console.close()
        evidence.close()
        print(f"APDU evidence: {evidence.path}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
