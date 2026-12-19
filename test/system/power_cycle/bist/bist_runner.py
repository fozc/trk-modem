#!/usr/bin/env python3
"""Guc kesintisi BIST kosturucusu: USB role ile karti keser, sonuclari denetler.

Kartta bist.elf calisir (bootloader'siz). Firmware her acilista test
bolgesini kendisi dogrular ve sonucu "R"/"S" satiriyla bildirir; sonra
guc kesilene kadar yazar ve her dogrulanmis yazmayi bildirir:
  A<n>/B<n>  gunluk kaydi n sayaciyla yazildi
  G<n>/H<n>  blok n nesliyle kaydedildi

Bu betik her dongude:
  1. Beslemeyi verir, firmware'in acilis satirini bekler.
  2. Acilis satirini denetler: bits=0 ve onceki acilistan PC'nin aldigi
     onaylar kaybolmamis olmali (A/B en yeni sayaci ve G/H nesli >=
     onaylanan).
  3. Rastgele bir sure sonra beslemeyi keser. Dongulerin --blind-ratio
     kadari acilis satiri beklenmeden, acilistan hemen sonra kesilir;
     bunlar firmware'in kendi dogrulama ve kayit asamasini da sinar.

Kullanim:
  python test/system/power_cycle/bist/bist_runner.py --relay-port COM8
  python test/system/power_cycle/bist/bist_runner.py --relay-port COM8 --cycles 20000

Konsol varsayilan olarak Modbus RS-485 hattidir (COM10, 115200): FTDI karti
besledigi icin guc testinde baglanamaz. Firmware ayrica onaylanan son
degerleri RTC pilli yedek register'lara yazar ve her acilista denetler
(bkp=1); konsol koparsa bu denetim yine calisir.

Kayitlar .temp_files/hw_bist/<zaman>/ altina yazilir (cycles.jsonl, console.log).
Ctrl+C beslemeyi geri verip ozet yazar.
"""

import argparse
import json
import os
import random
import re
import sys
import time

import serial

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
from power_cycle_test import RelayCutter  # noqa: E402

BOOT_LINE = re.compile(r"^(R|S|HALT) boot=")
FIELD = re.compile(r"(\w+)=(\d+)(?:/(\d+))?")
SECOND = {"a": "a_count", "b": "b_count", "na": "na_health", "nb": "nb_health"}
RESET_BOR = 0x04  # board_reset_flags(): RCC_CSR BORRSTF
CONFIRM = re.compile(r"^([ABGH])(\d+)$")


def parse_state(line):
    """Acilis satirini sozluge cevirir; a=x/y gibi alanlar iki anahtar verir."""
    state = {"halt": line.startswith("HALT")}
    for key, first, second in FIELD.findall(line):
        state[key] = int(first)
        if second and key in SECOND:
            state[SECOND[key]] = int(second)
    return state


def is_full_cut(state):
    """Onceki kesinti tam miydi: MCU BOR ile, Flash kendi guc acilisiyla sifirlandi."""
    return bool(state.get("rst", 0) & RESET_BOR) and (state.get("fp") == 1)


class Console:
    """Kart beslemesi kesilince FTDI da kaybolur; port her dongude yeniden acilir."""

    def __init__(self, port, baud, log):
        self.port = port
        self.baud = baud
        self.ser = None
        self.log = log
        self.buffer = ""

    def close(self):
        if self.ser is not None:
            try:
                self.ser.close()
            except serial.SerialException:
                pass
        self.ser = None
        self.buffer = ""

    def lines(self, timeout_s):
        """timeout_s boyunca gelen tam satirlari dondurur; port yoksa acmayi dener.

        Satir gelmeyen turlarda None verir; cagiran kesme zamanini kacirmaz.
        """
        deadline = time.monotonic() + timeout_s
        while time.monotonic() < deadline:
            if self.ser is None:
                try:
                    self.ser = serial.Serial(self.port, self.baud, timeout=0.05)
                except serial.SerialException:
                    time.sleep(0.05)
                    yield None
                    continue
            try:
                data = self.ser.read(4096)
            except serial.SerialException:
                self.close()
                yield None
                continue
            if not data:
                yield None
                continue
            self.buffer += data.decode("ascii", "replace")
            while "\n" in self.buffer:
                line, self.buffer = self.buffer.split("\n", 1)
                line = line.strip()
                if line:
                    self.log.write("%.3f %s\n" % (time.time(), line))
                    yield line


class Runner:
    def __init__(self, args, relay, console, out_dir):
        self.args = args
        self.relay = relay
        self.console = console
        self.rng = random.Random(args.seed)
        self.results = open(os.path.join(out_dir, "cycles.jsonl"), "a", encoding="utf-8")
        self.confirmed = {"A": None, "B": None, "G": None, "H": None}
        self.last_boot = None
        self.cycle = 0
        self.failures = 0
        self.unchecked = 0
        self.full_cuts = 0
        self.partial_cuts = 0
        self.should_stop = False
        self.off_time = 0.0

    def check_boot(self, state):
        errors = []
        if state["halt"] or state["bits"] != 0:
            errors.append("firmware bits=%d" % state["bits"])
        if state["werr"] != 0:
            errors.append("yazma hatasi werr=%d" % state["werr"])
        for key, newest, count in (("A", state["a"], state["a_count"]), ("B", state["b"], state["b_count"])):
            confirmed = self.confirmed[key]
            if (confirmed is not None) and ((count == 0) or (newest < confirmed)):
                errors.append("%s kaybi: en yeni %d, onaylanan %d" % (key, newest, confirmed))
        # Ust sinir yok: PC okumayi biraktiktan sonra kart besleme dusene kadar
        # birkac kayit daha yazabilir. Kesin ust siniri kart yedek register
        # ile kendisi denetler (bits).
        for key, gen in (("G", state["g"]), ("H", state["h"])):
            confirmed = self.confirmed[key]
            if (confirmed is not None) and (gen < confirmed):
                errors.append("%s nesli %d, onaylanan %d" % (key, gen, confirmed))
        if (self.last_boot is not None) and (state["boot"] != self.last_boot + 1):
            errors.append("acilis numarasi %d, beklenen %d" % (state["boot"], self.last_boot + 1))
        return errors

    def run_cycle(self):
        """Bir dongu: besle, acilisi denetle, rastgele kes."""
        self.cycle += 1
        self.off_time = self.rng.uniform(*self.args.off_time)
        is_blind = self.rng.random() < self.args.blind_ratio
        self.relay.power_on()
        start = time.monotonic()
        cut_at = start + self.rng.uniform(*self.args.blind_cut) if is_blind else None
        state = None
        record = {"cycle": self.cycle, "blind": is_blind}
        for line in self.console.lines(self.args.boot_timeout):
            if (cut_at is not None) and (time.monotonic() >= cut_at):
                break
            if line is None:
                continue
            match = BOOT_LINE.match(line)
            if match and (state is None):
                state = parse_state(line)
                errors = self.check_boot(state)
                full = is_full_cut(state)
                record.update(state=state, errors=errors, prev_cut_full=full)
                if self.cycle > 1:
                    if full:
                        self.full_cuts += 1
                    else:
                        self.partial_cuts += 1
                        print("EKSIK KESINTI dongu %d: rst=%d fp=%d" % (self.cycle, state.get("rst", -1),
                                                                         state.get("fp", -1)))
                if errors:
                    self.failures += 1
                    print("HATA dongu %d: %s" % (self.cycle, "; ".join(errors)))
                    if not self.args.keep_going:
                        # Besleme acik kalir; kart yazmayi durdurdu, Flash incelenebilir.
                        self.should_stop = True
                        break
                self.last_boot = state["boot"]
                self.confirmed = {"A": None, "B": None, "G": None, "H": None}
                if cut_at is None:
                    cut_at = time.monotonic() + self.rng.uniform(*self.args.cut_after)
            confirm = CONFIRM.match(line)
            if confirm and (state is not None):
                self.confirmed[confirm.group(1)] = int(confirm.group(2))
        if state is None:
            self.unchecked += 1
            record["errors"] = None
            # Acilis satiri gorulmediyse onaylar bilinmiyor; bir sonraki
            # acilis yalniz firmware'in kendi denetimiyle degerlendirilir.
            self.confirmed = {"A": None, "B": None, "G": None, "H": None}
            self.last_boot = None
        record["confirmed"] = dict(self.confirmed)
        record["off_s"] = self.off_time
        if self.should_stop:
            self.results.write(json.dumps(record) + "\n")
            self.results.flush()
            return
        self.relay.power_off()
        record["on_s"] = round(time.monotonic() - start, 3)
        self.results.write(json.dumps(record) + "\n")
        self.results.flush()
        self.console.close()
        time.sleep(self.off_time)
        if (self.cycle % 50) == 0:
            self.summary()

    def summary(self):
        print("%s  %d dongu, %d hatali, %d denetlenemeyen, tam kesinti %d, eksik kesinti %d" % (
            time.strftime("%H:%M:%S"), self.cycle, self.failures, self.unchecked,
            self.full_cuts, self.partial_cuts))


def run_sweep(args, runner):
    """Her kapali kalma suresi icin tam/eksik kesinti oranini olcer.

    Bir acilis satiri onceki kesintiyi anlatir; bu yuzden her suredeki ilk
    acilis bir onceki surenin sonucudur ve sayilmaz.
    """
    durations = [float(v) for v in args.sweep.split(",")]
    args.blind_ratio = 0.0
    results = []
    for duration in durations:
        args.off_time = [duration, duration]
        full_before, partial_before = runner.full_cuts, runner.partial_cuts
        runner.run_cycle()
        full_before, partial_before = runner.full_cuts, runner.partial_cuts
        for _ in range(args.sweep_cycles):
            if runner.should_stop:
                return
            runner.run_cycle()
        full = runner.full_cuts - full_before
        partial = runner.partial_cuts - partial_before
        results.append((duration, full, partial))
        print("TARAMA kapali=%.3f s: tam %d, eksik %d" % (duration, full, partial))
    print("TARAMA SONUC:")
    for duration, full, partial in results:
        print("  %.3f s  tam %d  eksik %d" % (duration, full, partial))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--port", default="COM10", help="BIST konsolu (Modbus RS-485 ya da FTDI)")
    parser.add_argument("--baud", type=int, default=115200, help="RS-485 115200, FTDI 230400")
    parser.add_argument("--relay-port", required=True)
    parser.add_argument("--relay-on-hex", default="A0 01 01 A2")
    parser.add_argument("--relay-off-hex", default="A0 01 00 A1")
    parser.add_argument("--cut-when", choices=["on", "off"], default="off",
                        help="off: role birakilinca besleme kesilir (NO kontak)")
    parser.add_argument("--cycles", type=int, default=0, help="0: Ctrl+C'ye kadar")
    parser.add_argument("--cut-after", type=float, nargs=2, default=[0.05, 1.5], metavar=("MIN", "MAX"),
                        help="acilis satirindan sonra kesme gecikmesi, s")
    parser.add_argument("--blind-ratio", type=float, default=0.3, help="acilis beklenmeden kesilen dongu orani")
    parser.add_argument("--blind-cut", type=float, nargs=2, default=[0.0, 1.0], metavar=("MIN", "MAX"),
                        help="kor dongude beslemeden sonra kesme gecikmesi, s")
    parser.add_argument("--off-time", type=float, nargs=2, default=[1.0, 2.0], metavar=("MIN", "MAX"),
                        help="kapali kalma suresi, s (kart kondansatorleri bosalmali)")
    parser.add_argument("--boot-timeout", type=float, default=8.0, help="acilis satiri icin en uzun bekleme, s")
    parser.add_argument("--seed", type=int, default=None)
    parser.add_argument("--keep-going", action="store_true",
                        help="hatada durma (varsayilan: dur, beslemeyi acik birak)")
    parser.add_argument("--sweep", type=str, default=None, metavar="S1,S2,...",
                        help="kapali kalma suresi taramasi: her sure icin --sweep-cycles dongu")
    parser.add_argument("--sweep-cycles", type=int, default=100)
    args = parser.parse_args()
    if args.seed is None:
        args.seed = int(time.time())

    out_dir = os.path.join(".temp_files", "hw_bist", time.strftime("%Y%m%d_%H%M%S"))
    os.makedirs(out_dir, exist_ok=True)
    log = open(os.path.join(out_dir, "console.log"), "a", encoding="utf-8")
    relay = RelayCutter(args.relay_port, args.relay_on_hex, args.relay_off_hex, args.cut_when,
                        lambda text: log.write("%.3f %s\n" % (time.time(), text)))
    runner = Runner(args, relay, Console(args.port, args.baud, log), out_dir)
    print("Kayitlar: %s (seed=%d). Bitirmek icin Ctrl+C." % (out_dir, args.seed))
    try:
        if args.sweep:
            run_sweep(args, runner)
        else:
            while ((args.cycles == 0) or (runner.cycle < args.cycles)) and not runner.should_stop:
                runner.run_cycle()
    except KeyboardInterrupt:
        pass
    if runner.should_stop:
        print("Hata nedeniyle duruldu; besleme acik, kart yazmayi durdurdu.")
        relay.ser.close()
    else:
        relay.close()
    runner.console.close()
    runner.summary()
    log.close()
    return 0 if runner.failures == 0 else 2


if __name__ == "__main__":
    sys.exit(main())
