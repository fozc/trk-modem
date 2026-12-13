#!/usr/bin/env python3
"""Console helpers for the IEC104 master suite (COM16-style shell).

The interactive session lives in tools/hwtest/serial_io.py (same helper
the RF HIL harness uses); this module adds the shell commands and output
parsers the IEC104 suite needs: gsm status (IP + listener rows), rf
status (hub online), iec104evtlog status/test and console wall-clock
timestamp prefixes for the clock-sync apply check.
"""

import re
import sys
import time
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(REPO_ROOT / "tools" / "hwtest"))


def run_cmd(console, line, settle_s=3.0):
    """Send a shell command and return ONLY the lines it produced."""
    with console.lock:
        start = len(console.lines)
    console.send(line)
    time.sleep(settle_s)
    with console.lock:
        produced = console.lines[start:]
    return "\n".join(text for _, text in produced)


def parse_gsm_ip(text):
    """Extract 'IP : a.b.c.d' from gsm status output."""
    match = re.search(r"IP\s*:\s*(\d+\.\d+\.\d+\.\d+)", text)
    return match.group(1) if match else None


# spi_flash_log.c seq_next(): sira numarasi 0..65534 arasinda doner; 65535
# bos slot icin ayrilmistir.
EVTLOG_SEQ_MODULO = 65535


def evtlog_seq_add(seq, delta):
    """Olay gunlugu sira numarasina sarma kuraliyla delta ekler."""
    return (seq + delta) % EVTLOG_SEQ_MODULO


def parse_evtlog_status(text):
    """Parse iec104evtlog status -> dict or None on missing output."""
    if "next_seq" not in text:
        return None
    result = {"next_seq": None, "stored": None, "unsent": None,
              "unsent_low": None, "unsent_high": None}
    match = re.search(r"next_seq\s*:\s*(\d+)", text)
    if match:
        result["next_seq"] = int(match.group(1))
    match = re.search(r"kayitli\s*:\s*(\d+)", text)
    if match:
        result["stored"] = int(match.group(1))
    match = re.search(r"unsent\s*:\s*(\d+)(?:\s*\[(\d+)\.\.(\d+)\])?",
                      text)
    if match:
        result["unsent"] = int(match.group(1))
        if match.group(2) is not None:
            result["unsent_low"] = int(match.group(2))
            result["unsent_high"] = int(match.group(3))
    return result


def parse_rf_online(text):
    """Observed MH response, or unknown; not per-phase LIVE freshness.

    rf_shell prints BOSTA/MESGUL from scp_is_free(): command occupancy
    does not prove that RF is offline. Missing hub output is unknown.
    """
    if re.search(r"hub\s+up=\d+s", text, re.IGNORECASE):
        return True
    return None


# Console log lines carry a wall-clock prefix when cslog prints them.
# The format is YY/MM/DD (verified live: 26/10/09 15:34:08 on
# 2026-10-09), not DD/MM/YY.
TIMESTAMP_RE = re.compile(r"(\d{2})/(\d{2})/(\d{2}) (\d{2}):(\d{2}):(\d{2})")


def _newest_stamp(entries):
    latest = None
    for _, text in entries:
        for match in TIMESTAMP_RE.finditer(text):
            year, month, day, hour, minute, sec = (
                int(part) for part in match.groups())
            latest = (2000 + year, month, day, hour, minute, sec)
    return latest


def latest_console_time(console, window_lines=80):
    """Newest device wall-clock timestamp seen on console (or None)."""
    return _newest_stamp(console.lines[-window_lines:])


def observe_console_time(console, command="rf status", timeout_s=8.0):
    """Bu cagridan SONRA basilan satirdaki en yeni RTC zaman damgasi.

    latest_console_time() eski bir satiri dondurebilir; once/sonra cifti ayni
    eski satiri karsilastirip RTC gozlenmeden gecebilir. Yalniz `command`
    sonrasi uretilen satirlar sayilir; satir gelmezse None doner.
    """
    with console.lock:
        start = len(console.lines)
    console.send(command)
    deadline = time.monotonic() + timeout_s
    while True:
        with console.lock:
            stamp = _newest_stamp(console.lines[start:])
        if stamp is not None or time.monotonic() >= deadline:
            return stamp
        time.sleep(0.25)


def open_console(port, logfile=None):
    """Open a ConsoleSession; caller must close()."""
    from serial_io import ConsoleSession

    return ConsoleSession(port, baud=230400, timeout=0.1, logfile=logfile)
