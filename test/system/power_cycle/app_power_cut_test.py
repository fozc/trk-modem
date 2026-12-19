"""Uretim uygulamasinda gercek guc kesintisi testi (bootloader devrede).

Kart CONSOLE_OVER_MODBUS_PORT=1 ile derlenmis Release imajini calistirir;
konsol RS-485 hattindadir (COM10). USB role (COM8) beslemeyi keser.

Her dongu:
  1. Beslemeyi ver, shell hazir olana kadar bekle (bootloader + uygulama).
  2. Onceki kesintiden kalan durumu denetle:
       - SYSTEM ayari (ntp-port): onaylanan deger ya da yeni deger olmali.
       - Role durumu: onaylanan komut kalici olmali.
       - Fider gecmisi: fider icinde 6 liste ayni toplamda, toplam
         eski ya da +5 olmali; onaylandiysa +5.
       - ELOG: yeni ERROR/FATAL, NVRAM_BLOCK hatasi, HARDFAULT olmamali.
  3. Bir senaryo sec, komutu gonder, rastgele bir anda beslemeyi kes.

Hata gorulunce durur ve beslemeyi acik birakir.

Kullanim:
  python test/system/power_cycle/app_power_cut_test.py --cycles 1000
"""

import argparse
import json
import os
import random
import re
import sys
import time

import serial

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from power_cycle_test import RelayCutter  # noqa: E402

ANSI = re.compile(r"\x1b\[[0-9;]*m")
NTP_PORTS = (123, 1123, 2123, 3123)
FEEDER_COUNT = 7
FLTLOG_STEP = 5
BAD_NVRAM_RESULTS = ("CORRUPT", "READ", "UNCERTAIN", "VERSION", "PARAM")
# Kesintinin dogal izi olan kayitlar hata sayilmaz: guc karti acilista
# girisi dusuk gorur ve alarm bildirir.
EXPECTED_CUT_CODES = ("PWR_PANIC", "PWR_SCP_ALARM")
SCENARIOS = (("system", 25), ("fltlog", 20), ("relay", 20),
             ("evtlog", 10), ("bootcut", 15), ("idle", 10))


class Console:
    """RS-485 konsol: hat yari cift yonlu, karakterler yansima beklenerek gider."""

    def __init__(self, port, baud, log_path):
        self.ser = serial.Serial(port, baud, timeout=0.01)
        self.log = open(log_path, "a", encoding="utf-8")

    def read(self, duration_s):
        end = time.monotonic() + duration_s
        data = b""
        while time.monotonic() < end:
            data += self.ser.read(4096)
        text = ANSI.sub("", data.decode("ascii", "replace"))
        if text:
            self.log.write(text)
            self.log.flush()
        return text

    def send(self, cmd):
        self.ser.reset_input_buffer()
        self.log.write("\n>>> %s\n" % cmd)
        for ch in (cmd + "\r").encode("ascii"):
            self.ser.write(bytes([ch]))
            time.sleep(0.004)

    def run(self, cmd, wait_s, until=None):
        """Komutu gonderir; until gorulunce ya da sure dolunca doner."""
        self.send(cmd)
        end = time.monotonic() + wait_s
        text = ""
        while time.monotonic() < end:
            text += self.read(0.05)
            if (until is not None) and re.search(until, text):
                text += self.read(0.15)
                break
        return text


def wait_ready(con, timeout_s):
    """Shell kullanici duzeyinde yanit verene kadar bekler (saniye doner)."""
    start = time.monotonic()
    while time.monotonic() - start < timeout_s:
        text = con.run("whoami", 0.4, r"\b(user|root)\b")
        if re.search(r"\b(user|root)\b", text):
            return round(time.monotonic() - start, 2)
    return None


def read_approved(con):
    text = con.run("boot status", 1.5, r"approved: (YES|NO)")
    found = re.search(r"approved: (YES|NO)", text)
    return found.group(1) if found else None


def login(con, password):
    """Arka plan loglari yanitla carpisabilir; sonuc whoami ile dogrulanir."""
    text = ""
    for _ in range(3):
        con.run("su admin", 1.0, r"Password:")
        text = con.run(password, 1.5, r"Authentication (successful|failed)|denied")
        if "Authentication successful" in text:
            return True, text
        who = con.run("whoami", 0.6, r"\b(user|root)\b")
        if re.search(r"\broot\b", who):
            return True, text
    return False, text


def read_ntp_port(con):
    text = con.run("config show", 2.0, r"timezone:")
    found = re.search(r"ntp-port:\s*(\d+)\s*\n", text)
    if (found is None) or (int(found.group(1)) not in NTP_PORTS):
        return None
    return int(found.group(1))


def read_relays(con):
    text = con.run("relay status", 1.0, r"CH2: (ON|OFF)")
    states = re.findall(r"CH([12]): (ON|OFF)", text)
    if len(states) != 2:
        return None
    return [s == "ON" for _, s in sorted(states)]


def read_fltlog_totals(con):
    text = con.run("fltlog dump", 12.0, r"=== Feeder 7 ===[\s\S]*Phase 3 - PERMANENT[^\n]*\n")
    text += con.read(1.5)
    totals = []
    for feeder in range(1, FEEDER_COUNT + 1):
        part = re.search(r"=== Feeder %d ===([\s\S]*?)(=== Feeder|\Z)" % feeder, text)
        if part is None:
            return None, text
        values = [int(v) for v in re.findall(r"FAULTS \(total: (\d+)", part.group(1))]
        if len(values) != 6:
            return None, text
        totals.append(values)
    return totals, text


def read_elog_seq(con):
    text = con.run("elog info", 1.5, r"Next Seq\s*:\s*\d+")
    found = re.search(r"Next Seq\s*:\s*(\d+)", text)
    return int(found.group(1)) if found else None


def check_elog(con, old_seq, new_seq):
    """Yeni ELOG kayitlarinda hata arar; (hatalar, tek_kopya_sayisi) doner."""
    if (old_seq is None) or (new_seq is None) or (new_seq == old_seq):
        return [], 0
    count = (new_seq - old_seq) % 65536
    count = min(count, 60)
    text = con.run("elog dump %d" % count, 4.0, r"-{6}[\s\S]*\n=+\s*\n")
    errors = []
    single = 0
    for line in text.splitlines():
        if not re.match(r"\s*\d+\s+(INFO|WARN|ERROR|FATAL)\b", line):
            continue
        if "health=SINGLE_COPY" in line and "result=OK" in line:
            single += 1
        bad_nvram = ("NVRAM_BLOCK" in line) and any(("result=%s" % r) in line
                                                     for r in BAD_NVRAM_RESULTS)
        expected = any(code in line for code in EXPECTED_CUT_CODES)
        if bad_nvram or "HARDFAULT" in line or \
           (re.search(r"\b(ERROR|FATAL)\b", line) and not expected):
            errors.append(line.strip())
    return errors, single


def check_fltlog(totals, prev, pending, confirmed):
    """Fider blogu butun olmali; toplam eski ya da +5 olmali."""
    errors = []
    for index, values in enumerate(totals):
        if len(set(values)) != 1:
            errors.append("fider %d listeleri farkli: %s" % (index + 1, values))
            continue
        if prev is None:
            continue
        old = prev[index][0]
        new = values[0]
        if pending:
            allowed = (old + FLTLOG_STEP,) if confirmed else (old, old + FLTLOG_STEP)
        else:
            allowed = (old,)
        if new not in allowed:
            errors.append("fider %d toplam %d, beklenen %s" % (index + 1, new, allowed))
    return errors


def choose(rng):
    names = [n for n, _ in SCENARIOS]
    weights = [w for _, w in SCENARIOS]
    return rng.choices(names, weights)[0]


def act(con, rng, scenario, state):
    """Komutu gonderir ve kesme anina kadar okur. (kayit, metin) doner."""
    record = {}
    if scenario == "system":
        new = rng.choice([p for p in NTP_PORTS if p != state["ntp"]])
        cut_s = rng.uniform(0.0, 0.25)
        con.send("config set ntp-port %d" % new)
        text = con.read(cut_s)
        record = {"new": new, "cut_s": round(cut_s, 3), "confirmed": "Saved." in text}
        state["pending"] = ("system", state["ntp"], new, record["confirmed"])
    elif scenario == "fltlog":
        cut_s = rng.uniform(0.0, 1.2)
        con.send("fltlog test")
        text = con.read(cut_s)
        record = {"cut_s": round(cut_s, 3), "confirmed": "Test logs added" in text}
        state["pending"] = ("fltlog", None, None, record["confirmed"])
    elif scenario == "relay":
        # Iki bobin acilista birlikte cekince kart resetleniyor (ayri bulgu);
        # test yalniz bir kanali kullanir, digeri kapali kalir.
        channel = state["relay_channel"]
        turn_on = not state["relays"][channel - 1]
        cut_s = rng.uniform(0.0, 0.15)
        con.send("relay %d %s" % (channel, "on" if turn_on else "off"))
        # Shell komutlari sirayla isler: whoami yaniti geldiyse role komutu
        # donmus, yani durum kaydedilmistir; ret mesaji yoksa kabul edilmistir.
        con.send("whoami")
        text = con.read(cut_s)
        rejected = ("rejected" in text) or ("Permission denied" in text)
        record = {"channel": channel, "on": turn_on, "cut_s": round(cut_s, 3),
                  "rejected": rejected,
                  # "user" yaniti oturumun dustugunu gosterir (ornegin role
                  # acilis reseti); komutun uygulanip uygulanmadigi bilinemez.
                  "confirmed": (not rejected) and bool(re.search(r"\broot\b", text))}
        if not rejected:
            state["pending"] = ("relay", channel, turn_on, record["confirmed"])
    elif scenario == "evtlog":
        cut_s = rng.uniform(0.0, 0.4)
        con.send("iec104evtlog test 30")
        con.read(cut_s)
        record = {"cut_s": round(cut_s, 3)}
    else:
        cut_s = rng.uniform(0.0, 3.0)
        con.read(cut_s)
        record = {"cut_s": round(cut_s, 3)}
    return record


RELOGIN_PASSWORD = os.environ.get("DEV_PW", "admin")


def retry(func, con, tries=3):
    """Okuma basarisizsa tekrar dener. Role acilis reseti oturumu dusurebilir;
    bu nedenle denemeler arasinda shell hazirligi beklenir ve oturum yeniden acilir."""
    result = None
    for attempt in range(tries):
        result = func(con)
        value = result[0] if isinstance(result, tuple) else result
        if value is not None:
            break
        if attempt + 1 < tries:
            wait_ready(con, 15)
            login(con, RELOGIN_PASSWORD)
    return result


def verify(con, state, cycle, args):
    """Acilis sonrasi denetim; hata listesi doner."""
    errors = []
    pending = state.pop("pending", None)

    ntp = retry(read_ntp_port, con)
    if ntp is None:
        errors.append("ntp-port okunamadi")
    elif pending and pending[0] == "system":
        _, old, new, confirmed = pending
        allowed = (new,) if confirmed else (old, new)
        if ntp not in allowed:
            errors.append("ntp-port %d, beklenen %s" % (ntp, allowed))
    elif (state["ntp"] is not None) and (ntp != state["ntp"]):
        errors.append("ntp-port degisti: %s -> %d" % (state["ntp"], ntp))
    if ntp is not None:
        state["ntp"] = ntp

    relays = retry(read_relays, con)
    if relays is None:
        errors.append("role durumu okunamadi")
    else:
        expected = list(state["relays"]) if state["relays"] is not None else None
        if pending and pending[0] == "relay" and expected is not None:
            _, channel, turn_on, confirmed = pending
            if confirmed:
                expected[channel - 1] = turn_on
            elif relays[channel - 1] in (turn_on, expected[channel - 1]):
                expected[channel - 1] = relays[channel - 1]
        if (expected is not None) and (relays != expected):
            errors.append("role %s, beklenen %s" % (relays, expected))
        state["relays"] = relays

    flt_pending = bool(pending and pending[0] == "fltlog")
    if flt_pending or (state["flt"] is None) or (cycle % args.fltlog_every == 0):
        totals, _ = retry(read_fltlog_totals, con)
        if totals is None:
            errors.append("fltlog dump okunamadi")
        else:
            confirmed = bool(pending and pending[3]) if flt_pending else False
            errors += check_fltlog(totals, state["flt"], flt_pending, confirmed)
            state["flt"] = totals

    seq = retry(read_elog_seq, con)
    elog_errors, single = check_elog(con, state["elog_seq"], seq)
    errors += ["elog: " + e for e in elog_errors]
    state["single_copy"] += single
    if seq is not None:
        state["elog_seq"] = seq
    return errors


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--port", default="COM10")
    parser.add_argument("--baud", type=int, default=115200)
    parser.add_argument("--relay-port", default="COM8")
    parser.add_argument("--relay-on-hex", default="A0 01 01 A2")
    parser.add_argument("--relay-off-hex", default="A0 01 00 A1")
    parser.add_argument("--cycles", type=int, default=1000)
    parser.add_argument("--off-time", type=float, default=0.3)
    parser.add_argument("--approval-every", type=int, default=50)
    parser.add_argument("--relay-channel", type=int, choices=(1, 2), default=1)
    parser.add_argument("--boot-timeout", type=float, default=40.0)
    parser.add_argument("--fltlog-every", type=int, default=20)
    parser.add_argument("--seed", type=int, default=None)
    parser.add_argument("--keep-going", action="store_true")
    args = parser.parse_args()

    password = os.environ.get("DEV_PW", "admin")
    seed = args.seed if args.seed is not None else int(time.time())
    rng = random.Random(seed)
    out_dir = os.path.join(".temp_files", "hw_app_power", time.strftime("%Y%m%d_%H%M%S"))
    os.makedirs(out_dir, exist_ok=True)
    cycles_file = open(os.path.join(out_dir, "cycles.jsonl"), "a", encoding="utf-8")

    def note(msg):
        print(time.strftime("%H:%M:%S"), msg, flush=True)

    relay = RelayCutter(args.relay_port, args.relay_on_hex, args.relay_off_hex, "off",
                        lambda m: None)
    con = Console(args.port, args.baud, os.path.join(out_dir, "console.log"))
    state = {"ntp": None, "relays": None, "flt": None, "elog_seq": None, "single_copy": 0,
             "relay_channel": args.relay_channel}
    counts = {}
    failures = 0
    note("seed=%d kayit=%s" % (seed, out_dir))
    relay.power_on()

    for cycle in range(1, args.cycles + 1):
        boot_s = wait_ready(con, args.boot_timeout)
        record = {"cycle": cycle, "time": time.strftime("%H:%M:%S"), "boot_s": boot_s}
        errors = []
        if boot_s is None:
            errors.append("shell %d s icinde hazir olmadi" % args.boot_timeout)
        else:
            is_root, _ = login(con, password)
            if cycle == 1:
                # Arka plan loglari yari cift yonlu hatta yanitlarla carpisir;
                # ayar kalicidir, test sonunda geri acilir.
                con.run("cslog off", 1.5, r"(?i)stopped|could not")
            # Bootloader yedege donerse eski uygulama LPUART'ta kalir ve
            # shell yanit vermez; onay durumu seyrek sorgulanir.
            if (cycle == 1) or (cycle % args.approval_every == 0):
                record["approved"] = retry(read_approved, con)
            if not is_root:
                errors.append("admin oturumu acilamadi")
            elif record.get("approved", "YES") != "YES":
                errors.append("firmware onayli degil: %s" % record["approved"])
            else:
                errors += verify(con, state, cycle, args)
        record["errors"] = errors

        if errors:
            failures += 1
            note("HATA dongu %d: %s" % (cycle, "; ".join(errors)))
            cycles_file.write(json.dumps(record) + "\n")
            cycles_file.flush()
            if not args.keep_going:
                note("durdu; besleme acik birakildi")
                return 1

        scenario = choose(rng)
        if scenario == "bootcut":
            cut_s = rng.uniform(0.0, 4.0)
            relay.power_off()
            time.sleep(args.off_time)
            relay.power_on()
            con.read(cut_s)
            record["scenario"] = "bootcut"
            record["cut_s"] = round(cut_s, 3)
        else:
            record["scenario"] = scenario
            record.update(act(con, rng, scenario, state))
        counts[scenario] = counts.get(scenario, 0) + 1
        cycles_file.write(json.dumps(record) + "\n")
        cycles_file.flush()
        relay.power_off()
        time.sleep(args.off_time)
        relay.power_on()

        if cycle % 25 == 0:
            note("%d dongu, %d hatali, tek kopya uyarisi %d, %s"
                 % (cycle, failures, state["single_copy"], counts))

    boot_s = wait_ready(con, args.boot_timeout)
    if boot_s is not None:
        login(con, password)
        errors = verify(con, state, args.cycles + 1, args)
        if errors:
            failures += 1
            note("HATA son denetim: %s" % "; ".join(errors))
    con.run("cslog on", 1.5, r"(?i)started|could not")
    note("bitti: %d dongu, %d hatali, tek kopya uyarisi %d, %s"
         % (args.cycles, failures, state["single_copy"], counts))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
