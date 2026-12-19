#!/usr/bin/env python3
"""Gercek enerji kesintisi testi: kalici kayitlar yazilirken kart elle kapatilir.

Program cihaza surekli kalici kayit yazdirir. Operator karti rastgele anlarda
kapatip acar. Her acilista program cihaza baglanir, kesinti oncesi onaylanan ve
kesinti aninda yarida kalan islemlere gore kayitlarin tutarli kaldigini denetler.

Yazilan kayitlar:
  SYSTEM ayar blogu   config set timezone <-12..14>  (libnvram)
  7 fider gecmisi     fltlog test                    (libnvram, 7 blok)
  IEC104 olay gunlugu iec104evtlog test <1..5>       (spi_flash_log + replay)

Acilis denetimleri:
  - timezone onaylanan ya da yarida kalan degerdir.
  - Her fiderin 6 listesi ayni miktarda artmistir; artis onaylanan calistirma
    sayisi kadardir, yarida kalan calistirma yalniz ilk fiderlere eklenmis
    olabilir. Gosterilen kayit sayisi, sira ve icerik tutarlidir.
  - Olay gunlugunde next_seq beklenen araliktadir; yeni her sira numarasi bir
    kez bulunur ve icerigi sira numarasindan hesaplanan degerle aynidir.
  - ELOG'da yeni NVRAM_BLOCK kaydi ve watchdog reseti yoktur.

Kullanim:
  python test/system/power_cycle/power_cycle_test.py --port COM18
  python test/system/power_cycle/power_cycle_test.py --port COM18 --restore
  python test/system/power_cycle/power_cycle_test.py --port COM18 --relay-port COM20
  python test/system/power_cycle/power_cycle_test.py --relay-port COM20 --relay-test

USB role ile otomatik kesinti (--relay-port):
  Role modulu 9600 baud seri porttan 4 baytlik komutla surulur. Varsayilan
  komutlar LCUS-1 tipi modul icindir: ac A0 01 01 A2, kapat A0 01 00 A1;
  farkli modulde --relay-on-hex / --relay-off-hex ile verilir.
  Varsayilan baglanti NC kontaktir: role cekince besleme kesilir
  (--cut-when on). PC veya role kopsa kart beslenmeye devam eder. NO
  kontakla baglandiysa --cut-when off verilir.
  Program her yuklemede rastgele bir sure sonra (--cut-after) beslemeyi
  keser, rastgele bir sure kapali tutar (--off-time) ve geri verir.
  --relay-test yalniz bir kez kesip geri verir; baglantiyi denemek icindir.
  Program her cikista beslemeyi geri verir.

Parola DEV_PW ortam degiskeninden okunur; yoksa sorulur. Ctrl+C testi bitirir.
Kayitlar .temp_files/hw_power/<zaman>/ altina yazilir. --restore test
kayitlarini siler (fltlog clear, iec104evtlog clear) ve timezone degerini
--timezone ile verilen degere geri alir. Karttaki rolelere komut gonderilmez.
"""

import argparse
import getpass
import json
import os
import random
import re
import sys
import threading
import time

import serial

try:
    import winsound
except ImportError:  # Windows disinda ses yok
    winsound = None


def signal(kind):
    """Operator ekrana bakmadan kesme anini duysun diye sesli uyari.

    go : iki kisa ince ses -> kayit yaziliyor, istediginiz anda kesin
    """
    if winsound is None or os.environ.get("POWER_TEST_SILENT"):
        return
    tones = {"go": [(1500, 120), (1500, 120)]}
    for freq, ms in tones[kind]:
        winsound.Beep(freq, ms)
        time.sleep(0.08)

ANSI = re.compile(r"\x1b\[[0-9;]*m")
# Gercek kesintide USB seri port kart enerjilendikten sonra acilir ve
# bootloader satiri kacirilabilir; uygulamanin ilk satiri da acilis sayilir.
# FTDI karttan beslendigi icin port kopup yeniden acilirsa kart da yeniden
# acilmistir; bu olay da acilis sayilir.
PORT_REOPENED = "[port yeniden acildi]"
BOOT = re.compile(r"Bootloader started|Validating firmware|Firmware already approved|\[port yeniden acildi\]")
FLT_HEAD = re.compile(r"Phase (\d) - (TEMPORARY|PERMANENT) FAULTS \(total: (\d+), showing: (\d+)")
FLT_REC = re.compile(r"\[\s*(\d+)\] (\d\d)-(\d\d)-(\d{4}) (\d\d:\d\d:\d\d)\s+I=([\d.]+)A\s+T=(\d+)ms")
EVT_REC = re.compile(r"seq=\s*(\d+) sent=\d+\s+F\d+ Ph(\d) ([TP])\s+I=([\d.]+)A\s+T=(\d+)ms")
ELOG_REC = re.compile(r"^\s*(\d+)\s+(\w+)\s+\S+ \S+\s+(\S+)\s*(.*)$")
SEQ_LIMIT = 65535
LIST_COUNT = 42
FEEDER_COUNT = 7
SHOWN_MAX = 15
RUN_RECORDS = 5


class RelayCutter:
    """USB role ile karti keser ve geri acar (9600 baud, 4 baytlik komut)."""

    def __init__(self, port, on_hex, off_hex, cut_when, log):
        self.ser = serial.serial_for_url(port, 9600, timeout=0.1)
        self.on_cmd = bytes.fromhex(on_hex)
        self.off_cmd = bytes.fromhex(off_hex)
        self.cut_cmd = self.on_cmd if cut_when == "on" else self.off_cmd
        self.power_cmd = self.off_cmd if cut_when == "on" else self.on_cmd
        self.log = log
        self.lock = threading.Lock()
        self.thread = None
        self.cut_at = None
        self.cut_count = 0

    def send(self, data, name):
        with self.lock:
            self.ser.reset_input_buffer()
            self.ser.write(data)
            self.ser.flush()
            reply = self.ser.read(4)
        self.log("role %s: %s yanit=%s" % (name, data.hex(" "), reply.hex(" ") if reply else "-"))

    def power_off(self):
        self.cut_at = time.monotonic()
        self.cut_count += 1
        self.send(self.cut_cmd, "KES")

    def power_on(self):
        self.send(self.power_cmd, "VER")

    def schedule(self, cut_after_s, off_time_s):
        """Arka planda bekler, keser, kapali tutar ve geri verir."""
        if (self.thread is not None) and self.thread.is_alive():
            return

        def worker():
            time.sleep(cut_after_s)
            self.power_off()
            time.sleep(off_time_s)
            self.power_on()

        self.thread = threading.Thread(target=worker, daemon=True)
        self.thread.start()

    def restore_power(self):
        """Planlanan kesinti bitene kadar bekler ve beslemeyi geri verir."""
        if (self.thread is not None) and self.thread.is_alive():
            self.thread.join(timeout=30.0)
        self.power_on()

    def close(self):
        try:
            self.restore_power()
        finally:
            self.ser.close()


class Console:
    """Kopan ve yeniden gelen seri porta dayanikli konsol okuyucusu."""

    def __init__(self, port, baud, raw_log):
        self.port = port
        self.baud = baud
        self.raw = open(raw_log, "ab")
        self.lines = []
        self.lock = threading.Lock()
        self.ser = None
        self.was_lost = False
        self.lost_at = 0.0
        self.running = True
        self.reader = threading.Thread(target=self._read_loop, daemon=True)
        self.reader.start()

    def _open(self):
        try:
            self.ser = serial.Serial(self.port, self.baud, timeout=0.1)
            self._note("port acildi")
            if self.was_lost:
                with self.lock:
                    self.lines.append((time.monotonic(), PORT_REOPENED))
            self.was_lost = False
        except Exception:  # noqa: BLE001 - port yokken her hata yeniden denenir
            self.ser = None

    def _read_loop(self):
        pending = b""
        while self.running:
            if self.ser is None:
                self._open()
                if self.ser is None:
                    time.sleep(0.5)
                    continue
            try:
                data = self.ser.read(4096)
            except Exception:  # noqa: BLE001 - kopan port yeniden acilir
                self._note("port koptu")
                self.was_lost = True
                self.lost_at = time.monotonic()
                self._close_port()
                continue
            if not data:
                continue
            now = time.monotonic()
            self.raw.write(data)
            self.raw.flush()
            pending += data
            while b"\n" in pending:
                line, pending = pending.split(b"\n", 1)
                text = ANSI.sub("", line.decode("ascii", "replace").rstrip("\r"))
                with self.lock:
                    self.lines.append((now, text))
            if BOOT.search(ANSI.sub("", pending.decode("ascii", "replace"))):
                with self.lock:
                    self.lines.append((now, pending.decode("ascii", "replace")))
                pending = b""

    def _note(self, text):
        self.raw.write(("\r\n[power_cycle_test %s %s]\r\n" % (time.strftime("%H:%M:%S"), text)).encode("ascii"))
        self.raw.flush()

    def _close_port(self):
        try:
            if self.ser is not None:
                self.ser.close()
        except Exception:  # noqa: BLE001
            pass
        self.ser = None

    def send(self, text):
        try:
            if self.ser is not None:
                self.ser.write((text + "\r").encode("ascii"))
                return True
        except Exception:  # noqa: BLE001
            if not self.was_lost:
                self.lost_at = time.monotonic()
            self.was_lost = True
            self._close_port()
        return False

    def mark(self):
        with self.lock:
            return len(self.lines)

    def since(self, index):
        with self.lock:
            return list(self.lines[index:])

    def boot_seen(self, index):
        return any(BOOT.search(text) for _, text in self.since(index))

    def close(self):
        self.running = False
        self.reader.join(timeout=1.0)
        self._close_port()
        self.raw.close()


def command(con, text, until=None, timeout_s=5.0, quiet_s=None):
    """Komutu gonderir; `until` eslesene, sessizlik olana ya da sure dolana kadar bekler."""
    start = con.mark()
    sent_at = time.monotonic()
    con.send(text)
    deadline = sent_at + timeout_s
    pattern = re.compile(until) if until else None
    while time.monotonic() < deadline:
        lines = con.since(start)
        if pattern and any(pattern.search(t) for _, t in lines):
            return True, [t for _, t in lines]
        if any(BOOT.search(t) for _, t in lines):
            return False, [t for _, t in lines]
        if quiet_s and lines and ((time.monotonic() - lines[-1][0]) > quiet_s):
            return True, [t for _, t in lines]
        time.sleep(0.05)
    return (pattern is None and quiet_s is None), [t for _, t in con.since(start)]


def login(con, password):
    for _ in range(3):
        con.send("su admin")
        time.sleep(1.0)
        con.send(password)
        time.sleep(1.0)
        ok, lines = command(con, "whoami", until=r"\broot\b", timeout_s=2.0)
        if ok:
            return True
    return False


def read_timezone(con):
    _, lines = command(con, "config show", until=r"^timezone:", timeout_s=4.0)
    for text in lines:
        if text.startswith("timezone:"):
            return int(text.split(":")[1])
    return None


def read_fault_history(con):
    _, lines = command(con, "fltlog dump", timeout_s=25.0, quiet_s=1.5)
    history = {}
    feeder = 0
    key = None
    invalid = 0
    for text in lines:
        match = re.search(r"=== Feeder (\d) ===", text)
        if match:
            feeder = int(match.group(1))
            continue
        match = FLT_HEAD.search(text)
        if match:
            key = "%d/%s/%s" % (feeder, match.group(1), match.group(2)[0])
            history[key] = {"total": int(match.group(3)), "shown": int(match.group(4)), "recs": []}
            continue
        if "invalid record" in text:
            invalid += 1
        match = FLT_REC.search(text)
        if match and key:
            stamp = "%s%s%s %s" % (match.group(4), match.group(3), match.group(2), match.group(5))
            history[key]["recs"].append((stamp, float(match.group(6)), int(match.group(7))))
    return history, invalid


def read_event_next_seq(con):
    _, lines = command(con, "iec104evtlog status", until=r"next_seq", timeout_s=6.0)
    for text in lines:
        match = re.search(r"next_seq\s*:\s*(\d+)", text)
        if match:
            return int(match.group(1))
    return None


def read_event_records(con, first, last):
    _, lines = command(con, "iec104evtlog dump %d %d" % (first, last), timeout_s=20.0, quiet_s=1.5)
    records = []
    for text in lines:
        match = EVT_REC.search(text)
        if match:
            records.append((int(match.group(1)), int(match.group(2)), match.group(3),
                            float(match.group(4)), int(match.group(5))))
    return records


def read_new_elog(con, last_seq, count=40):
    _, lines = command(con, "elog dump %d" % count, timeout_s=20.0, quiet_s=1.0)
    records = []
    for text in lines:
        match = ELOG_REC.match(text)
        if match and int(match.group(1)) > last_seq:
            records.append({"seq": int(match.group(1)), "level": match.group(2),
                            "code": match.group(3), "text": match.group(4).strip()})
    newest = max([r["seq"] for r in records] + [last_seq])
    return records, newest


def check_fault_lists(base, cur, acked_runs, pending_runs):
    errors = []
    if len(cur) != LIST_COUNT:
        errors.append("fltlog liste sayisi %d" % len(cur))
        return errors
    feeder_delta = {}
    for key, lst in cur.items():
        feeder = int(key.split("/")[0])
        delta = lst["total"] - base[key]["total"]
        feeder_delta.setdefault(feeder, set()).add(delta)
        if (lst["shown"] != min(lst["total"], SHOWN_MAX)) or (len(lst["recs"]) != lst["shown"]):
            errors.append("%s gosterilen %d/%d toplam %d" % (key, len(lst["recs"]), lst["shown"], lst["total"]))
        # RTC kesintide sifirlanabilir; sira zaman damgasindan degil, her
        # 'fltlog test' calistirmasinin 5 kayitlik grubundan denetlenir.
        if (lst["total"] % RUN_RECORDS) == 0:
            for start in range(0, len(lst["recs"]) - (RUN_RECORDS - 1), RUN_RECORDS):
                group = lst["recs"][start:start + RUN_RECORDS]
                durations = [r[2] for r in group]
                if (durations != sorted(durations, reverse=True)) or \
                        ((durations[0] - durations[-1]) != 40) or (len({r[0] for r in group}) != 1):
                    errors.append("%s grup bozuk: %s" % (key, durations))
                    break
    extras = []
    for feeder in range(1, FEEDER_COUNT + 1):
        deltas = feeder_delta.get(feeder, set())
        if len(deltas) != 1:
            errors.append("fider %d listeleri farkli artti %s" % (feeder, sorted(deltas)))
            continue
        extras.append(min(deltas) - (acked_runs * RUN_RECORDS))
    # Yarida kalan her calistirma yalniz bastaki fiderlere 5 kayit ekleyebilir;
    # birden cok kesintinin toplami da fiderden fidere azalan olmalidir.
    bad = [e for e in extras if (e % RUN_RECORDS) or (e < 0) or (e > pending_runs * RUN_RECORDS)]
    if extras and (bad or extras != sorted(extras, reverse=True)):
        errors.append("fider artislari beklenenle uyusmuyor: fazla=%s onayli=%d yarida=%d"
                      % (extras, acked_runs, pending_runs))
    return errors


def event_expected(seq):
    amps = 100.0 + ((seq % 900) / 10.0)
    duration = 100 + ((seq % 50) * 20)
    phase = (seq % 3) + 1
    kind = "P" if (seq % 2) == 1 else "T"
    return phase, kind, amps, duration


def check_events(con, base_next, cur_next, acked, pending):
    errors = []
    if cur_next is None:
        return ["olay gunlugu next_seq okunamadi"]
    added = (cur_next - base_next) % SEQ_LIMIT
    if not (acked <= added <= (acked + pending)):
        errors.append("olay gunlugu artisi %d, beklenen %d..%d" % (added, acked, acked + pending))
    if added == 0:
        return errors
    first = base_next
    count = min(added, 300)
    first = (cur_next - count) % SEQ_LIMIT
    last = (cur_next - 1) % SEQ_LIMIT
    if first > last:
        return errors
    records = read_event_records(con, first, last)
    seen = {}
    for seq, phase, kind, amps, duration in records:
        seen[seq] = seen.get(seq, 0) + 1
        exp_phase, exp_kind, exp_amps, exp_duration = event_expected(seq)
        if (phase != exp_phase) or (kind != exp_kind) or (abs(amps - exp_amps) > 0.051) or \
                (duration != exp_duration):
            errors.append("olay seq=%d icerik farkli (Ph%d %s I=%.1f T=%d)" % (seq, phase, kind, amps, duration))
    missing = [s for s in range(first, last + 1) if seen.get(s, 0) == 0]
    doubled = [s for s, n in seen.items() if n > 1]
    if missing:
        errors.append("olay kaydi eksik: %s" % missing[:10])
    if doubled:
        errors.append("olay kaydi iki kez: %s" % doubled[:10])
    return errors


class PowerCycleTest:
    """Her acilista hizli denetim, her `full_every` dongude ve sonda tam denetim.

    Hizli denetim (~6 s): timezone ve olay gunlugu next_seq.
    Tam denetim (~20 s): 42 fider listesi, son tam denetimden beri eklenen
    olay kayitlarinin icerigi, ELOG'daki NVRAM_BLOCK ve watchdog kayitlari.
    Iki tam denetim arasindaki kesintilerde yarida kalan fider calistirmalari
    birikir; tam denetim bu birikime gore yapilir.
    """

    def __init__(self, con, password, out_dir, rng, full_every):
        self.con = con
        self.password = password
        self.out_dir = out_dir
        self.rng = rng
        self.full_every = full_every
        self.relay = None
        self.cut_after = (0.2, 4.0)
        self.off_time = (3.0, 6.0)
        self.results = open(os.path.join(out_dir, "cycles.jsonl"), "a", encoding="utf-8")
        self.cycle = 0
        self.failures = 0
        self.cut_ops = {}
        self.findings = []
        self.full = {}
        self.pending = None
        self.tz_acked = None
        self.evt_base = 0
        self.evt_acked = 0
        self.flt_acked = 0
        self.flt_pending = 0
        # Okuma hatasi olan dongulerde yarida kalan islemler sonraki
        # denetimde izinli sayilir.
        self.tz_extra = set()
        self.evt_slack = 0

    def report(self, text):
        stamp = time.strftime("%H:%M:%S")
        print("[%s] %s" % (stamp, text), flush=True)
        with open(os.path.join(self.out_dir, "summary.txt"), "a", encoding="utf-8") as handle:
            handle.write("[%s] %s\n" % (stamp, text))

    def fail(self, errors):
        self.failures += 1
        self.findings.append({"cycle": self.cycle, "errors": errors})

    def read_full(self):
        history, invalid = read_fault_history(self.con)
        next_seq = read_event_next_seq(self.con)
        elog, elog_seq = read_new_elog(self.con, self.full.get("elog_seq", 0), 200)
        errors = []
        if invalid:
            errors.append("fltlog gecersiz kayit %d" % invalid)
        if len(history) != LIST_COUNT:
            errors.append("fltlog %d liste okundu" % len(history))
        if next_seq is None:
            errors.append("olay gunlugu next_seq okunamadi")
        return {"flt": history, "evt_next": next_seq, "elog": elog, "elog_seq": elog_seq}, errors

    def reset_model(self, tz, full):
        self.full = full
        self.tz_acked = tz
        self.evt_base = full["evt_next"]
        self.evt_acked = 0
        self.flt_acked = 0
        self.flt_pending = 0
        self.pending = None

    def baseline(self):
        if not login(self.con, self.password):
            self.report("Baslangic durumu okunamadi: admin girisi yapilamadi")
            return False
        tz = read_timezone(self.con)
        full, errors = self.read_full()
        if errors or tz is None:
            self.report("Baslangic durumu okunamadi: %s" % "; ".join(errors or ["timezone okunamadi"]))
            return False
        self.reset_model(tz, full)
        self.report("Baslangic: timezone=%d, olay next_seq=%d, fltlog toplam=%d" % (
            tz, full["evt_next"], sum(v["total"] for v in full["flt"].values())))
        return True

    def full_check(self):
        """Son tam denetimden beri biriken degisiklikleri denetler."""
        full, errors = self.read_full()
        if errors:
            return errors, None
        errors += check_fault_lists(self.full["flt"], full["flt"], self.flt_acked, self.flt_pending)
        errors += check_events(self.con, self.full["evt_next"], full["evt_next"],
                               (full["evt_next"] - self.full["evt_next"]) % SEQ_LIMIT,
                               0)
        for rec in full["elog"]:
            if rec["code"] == "NVRAM_BLOCK":
                errors.append("ELOG NVRAM_BLOCK: %s %s" % (rec["level"], rec["text"]))
            if (rec["code"] == "RESET_CAUSE") and ("WDG" in rec["text"].upper()):
                errors.append("watchdog reseti: %s" % rec["text"])
        resets = sum(1 for r in full["elog"] if r["code"] == "RESET_CAUSE")
        return errors, (full, resets)

    def verify_after_boot(self, cut_info):
        """Hizli denetim; gerekiyorsa tam denetim. Denetim sirasinda yeni
        kesinti olursa 'interrupted' doner ve durum degismez."""
        is_full = ((self.cycle + 1) % self.full_every) == 0
        self.report("Acilis goruldu; denetleniyor (%s, bu sirada kesmeyin)..." % (
            "TAM denetim ~25 s" if is_full else "~8 s"))
        time.sleep(3.0)
        index = self.con.mark()
        errors = []
        tz = None
        next_seq = None
        full_result = None
        if not login(self.con, self.password):
            errors.append("admin girisi yapilamadi")
        else:
            tz = read_timezone(self.con)
            next_seq = read_event_next_seq(self.con)
            if is_full and (tz is not None) and (next_seq is not None):
                full_errors, full_result = self.full_check()
                errors += full_errors
        if self.con.boot_seen(index):
            self.report("Denetim sirasinda yeni kesinti; sonraki acilista tekrarlanacak.")
            return "interrupted"
        self.cycle += 1
        if tz is None or next_seq is None:
            errors.append("timezone/next_seq okunamadi")
            self.carry_pending()
            self.fail(errors)
            self.report("Dongu %d: HATA | okuma: %s" % (self.cycle, "; ".join(errors)))
            return "read_error"

        pending = self.pending or {}
        tz_allowed = {self.tz_acked} | self.tz_extra
        if pending.get("op") == "tz":
            tz_allowed.add(pending["value"])
        if tz not in tz_allowed:
            errors.append("timezone=%s, beklenen %s" % (tz, sorted(tz_allowed)))
        evt_pending = (pending.get("count", 0) if pending.get("op") == "evt" else 0) + self.evt_slack
        added = (next_seq - self.evt_base) % SEQ_LIMIT
        if not (self.evt_acked <= added <= (self.evt_acked + evt_pending)):
            errors.append("olay gunlugu artisi %d, beklenen %d..%d" % (
                added, self.evt_acked, self.evt_acked + evt_pending))
        if pending.get("op") == "flt":
            self.flt_pending += 1

        status = "GECTI" if not errors else "HATA"
        if errors:
            self.fail(errors)
        cut_op = cut_info.get("op", "bosta")
        self.cut_ops[cut_op] = self.cut_ops.get(cut_op, 0) + 1
        self.results.write(json.dumps({"cycle": self.cycle, "cut": cut_info, "status": status,
                                       "full": is_full, "errors": errors, "tz": tz, "evt_next": next_seq},
                                      ensure_ascii=True) + "\n")
        self.results.flush()
        extra = ""
        if full_result is not None:
            extra = " | TAM denetim: 42 liste, %d olay kaydi, %d reset kaydi" % (
                (full_result[0]["evt_next"] - self.full["evt_next"]) % SEQ_LIMIT, full_result[1])
        self.report("Dongu %d: %s | kesinti: %s%s%s" % (
            self.cycle, status, describe_cut(cut_info), extra,
            "" if not errors else "\n    " + "\n    ".join(errors)))

        # Model: hizli degerler her acilista, birikim tam denetimde sifirlanir.
        self.tz_acked = tz
        self.evt_base = next_seq
        self.evt_acked = 0
        self.tz_extra = set()
        self.evt_slack = 0
        self.pending = None
        if full_result is not None:
            self.full = full_result[0]
            self.flt_acked = 0
            self.flt_pending = 0
        self.report("Kayit yazimi basladi; istediginiz anda kesebilirsiniz.")
        signal("go")
        return "done"

    def carry_pending(self):
        pending = self.pending or {}
        if pending.get("op") == "tz":
            self.tz_extra.add(pending["value"])
        elif pending.get("op") == "evt":
            self.evt_slack += pending["count"]
        elif pending.get("op") == "flt":
            self.flt_pending += 1
        self.pending = None

    def final_check(self):
        """Ctrl+C sonrasi son tam denetim (kart acik olmali)."""
        self.report("Son tam denetim yapiliyor; karti acik tutun...")
        time.sleep(2.0)
        self.carry_pending()
        if not login(self.con, self.password):
            self.report("Son denetim yapilamadi: admin girisi yok.")
            return
        errors, result = self.full_check()
        if errors:
            self.fail(errors)
        self.report("Son tam denetim: %s%s" % (
            "GECTI" if not errors else "HATA",
            "" if not errors else "\n    " + "\n    ".join(errors)))

    def run_op(self):
        choice = self.rng.choice(["tz", "flt", "evt"])
        if choice == "tz":
            value = self.rng.choice([v for v in range(-12, 15) if v != self.tz_acked])
            op = {"op": "tz", "value": value, "text": "config set timezone %d" % value,
                  "until": r"Saved\.|Save failed", "ok": r"Saved\.", "timeout": 5.0}
        elif choice == "flt":
            op = {"op": "flt", "text": "fltlog test", "until": r"Test logs added|PARTIALLY|FAILED|failed",
                  "ok": r"Test logs added", "timeout": 10.0}
        else:
            count = self.rng.randint(1, 5)
            op = {"op": "evt", "count": count, "text": "iec104evtlog test %d" % count,
                  "until": r"evtlog test: .*kayit eklendi|add basarisiz", "ok": r"kayit eklendi",
                  "timeout": 10.0}
        op["sent_at"] = time.monotonic()
        self.pending = op
        ok, lines = command(self.con, op["text"], until=op["until"], timeout_s=op["timeout"])
        if not ok:
            return False
        if not any(re.search(op["ok"], t) for t in lines):
            # Kesintisiz kayit hatasi bulgudur; model cihazdan yeniden okunur.
            self.fail(["cihaz hata bildirdi: %s" % op["text"]])
            self.report("HATA: cihaz '%s' icin hata bildirdi: %s" % (
                op["text"], " | ".join(t for t in lines if re.search(op["until"], t))))
            tz = read_timezone(self.con)
            full, errors = self.read_full()
            if (tz is not None) and not errors:
                self.reset_model(tz, full)
            return True
        if op["op"] == "tz":
            self.tz_acked = op["value"]
        elif op["op"] == "flt":
            self.flt_acked += 1
        else:
            self.evt_acked += op["count"]
        self.pending = None
        return True

    def load_until_cut(self):
        """Kesinti gorulene kadar kayit yazdirir; kesinti anindaki islemi dondurur."""
        index = self.con.mark()
        if self.relay is not None:
            self.relay.schedule(self.rng.uniform(*self.cut_after), self.rng.uniform(*self.off_time))
        while True:
            if not self.run_op() or self.con.boot_seen(index):
                cut = dict(self.pending or {"op": "bosta"})
                if "sent_at" in cut:
                    if self.con.lost_at >= cut["sent_at"]:
                        cut["age_s"] = round(self.con.lost_at - cut["sent_at"], 2)
                    else:
                        cut["before_send"] = True
                return cut
            time.sleep(self.rng.uniform(0.0, 0.3))

    def wait_boot(self, index, timeout_s=600.0):
        deadline = time.monotonic() + timeout_s
        while time.monotonic() < deadline:
            if self.con.boot_seen(index):
                return True
            time.sleep(0.2)
        return False

    def summary(self):
        self.report("OZET: %d dongu, %d hatali. Kesinti aninda yurutulen islem: %s" % (
            self.cycle, self.failures, ", ".join("%s=%d" % kv for kv in sorted(self.cut_ops.items()))))
        with open(os.path.join(self.out_dir, "findings.json"), "w", encoding="utf-8") as handle:
            json.dump(self.findings, handle, ensure_ascii=False, indent=2)


def describe_cut(cut):
    names = {"tz": "SYSTEM kaydi", "flt": "fider kaydi", "evt": "olay gunlugu", "bosta": "kayit yokken"}
    text = names.get(cut.get("op"), str(cut.get("op")))
    if "age_s" in cut:
        text += " (komuttan %.2f s sonra)" % cut["age_s"]
    elif cut.get("before_send"):
        text += " (port komuttan once koptu; islem baslamamis olabilir)"
    return text


def restore(con, password, timezone):
    if not login(con, password):
        print("admin girisi yapilamadi")
        return 1
    for text, until in (("config set timezone %d" % timezone, r"Saved\.|failed"),
                        ("fltlog clear", r"Fault log clear"),
                        ("iec104evtlog clear", r"Temizlen")):
        ok, lines = command(con, text, until=until, timeout_s=10.0)
        print("%s -> %s" % (text, " | ".join(t for t in lines if re.search(until, t)) or "yanit yok"))
    print("timezone:", read_timezone(con))
    con.send("exit")
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--port", default="COM18")
    parser.add_argument("--baud", type=int, default=230400)
    parser.add_argument("--seed", type=int, default=None)
    parser.add_argument("--restore", action="store_true", help="test kayitlarini sil, timezone'u geri al")
    parser.add_argument("--timezone", type=int, default=3, help="--restore icin timezone degeri")
    parser.add_argument("--full-every", type=int, default=10, help="kac dongude bir tam denetim")
    parser.add_argument("--relay-port", default=None, help="USB role portu; verilirse kesinti otomatik")
    parser.add_argument("--relay-on-hex", default="A0 01 01 A2", help="role cek komutu")
    parser.add_argument("--relay-off-hex", default="A0 01 00 A1", help="role birak komutu")
    parser.add_argument("--cut-when", choices=["on", "off"], default="on",
                        help="beslemeyi kesen role durumu (NC baglantida on)")
    parser.add_argument("--cut-after", type=float, nargs=2, default=[0.2, 4.0], metavar=("MIN", "MAX"),
                        help="yuk basladiktan sonra kesme gecikmesi, s")
    parser.add_argument("--off-time", type=float, nargs=2, default=[3.0, 6.0], metavar=("MIN", "MAX"),
                        help="kapali kalma suresi, s")
    parser.add_argument("--relay-test", action="store_true", help="yalniz bir kez kes ve geri ver")
    parser.add_argument("--max-cycles", type=int, default=0, help="otomatik testte dongu siniri (0: sinirsiz)")
    args = parser.parse_args()

    relay = None
    if args.relay_port:
        relay = RelayCutter(args.relay_port, args.relay_on_hex, args.relay_off_hex, args.cut_when, print)
        relay.power_on()
        if args.relay_test:
            relay.power_off()
            time.sleep(args.off_time[0])
            relay.close()
            print("Role testi bitti: kart %.1f s kapali kaldi ve geri acildi." % args.off_time[0])
            return 0
    elif args.relay_test:
        print("--relay-test icin --relay-port gerekli.")
        return 1

    password = os.environ.get("DEV_PW") or getpass.getpass("admin parolasi: ")
    stamp = time.strftime("%Y%m%d_%H%M%S")
    out_dir = os.path.join(".temp_files", "hw_power", stamp)
    os.makedirs(out_dir, exist_ok=True)
    con = Console(args.port, args.baud, os.path.join(out_dir, "console_raw.log"))
    deadline = time.monotonic() + 5.0
    while (con.ser is None) and (time.monotonic() < deadline):
        time.sleep(0.2)
    if con.ser is None:
        print("%s acilamadi. Baska bir program (onceki test kopyasi, seri terminal) portu "
              "kullaniyor olabilir; onu kapatip yeniden deneyin." % args.port)
        con.close()
        return 1
    time.sleep(0.5)

    if args.restore:
        code = restore(con, password, args.timezone)
        con.close()
        return code

    seed = args.seed if args.seed is not None else int(time.time())
    test = PowerCycleTest(con, password, out_dir, random.Random(seed), max(1, args.full_every))
    if relay is not None:
        relay.log = test.report
        test.relay = relay
        test.cut_after = tuple(args.cut_after)
        test.off_time = tuple(args.off_time)
        os.environ["POWER_TEST_SILENT"] = "1"
    test.report("Kayitlar: %s (seed=%d)" % (out_dir, seed))
    if not test.baseline():
        con.close()
        return 1
    if relay is None:
        test.report("Hazir. Karti istediginiz anlarda kapatip acin; her kapali sure en az 3 s olsun. "
                    "Bitirmek icin Ctrl+C.")
        test.report("Iki kisa ince ses = kayit yaziliyor, istediginiz anda kesebilirsiniz. "
                    "Sesten once kesmeyin.")
    else:
        test.report("Hazir. Kesintiler role ile otomatik yapiliyor. Bitirmek icin Ctrl+C.")
    signal("go")
    try:
        while True:
            index = test.con.mark()
            cut = test.load_until_cut()
            test.report("Kesinti algilandi: %s. Acilis bekleniyor..." % describe_cut(cut))
            outcome = "interrupted"
            while outcome == "interrupted":
                if not test.wait_boot(index):
                    test.report("10 dakika icinde acilis gorulmedi; test duruyor.")
                    raise KeyboardInterrupt
                index = test.con.mark()
                outcome = test.verify_after_boot(cut)
            if (args.max_cycles > 0) and (test.cycle >= args.max_cycles):
                raise KeyboardInterrupt
    except KeyboardInterrupt:
        if relay is not None:
            relay.restore_power()
        try:
            test.final_check()
        except KeyboardInterrupt:
            test.report("Son denetim atlandi.")
    if relay is not None:
        relay.close()
        test.report("Role: %d kesinti yapildi." % relay.cut_count)
    test.summary()
    con.send("exit")
    con.close()
    return 0 if test.failures == 0 else 2


if __name__ == "__main__":
    sys.exit(main())
