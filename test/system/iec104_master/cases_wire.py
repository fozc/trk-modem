"""Real-device negative commands and explicitly withheld IEC104 ACKs."""
import datetime
import json
import re
import socket
import time

import apdu
import console_io
import oracle as oracle_mod
from wire_master import WireMaster

BROADCAST_CA = 65535


def _open(ctx, auto_ack=True):
    if not getattr(ctx.master, "is_stopped", True):
        # Suit basinda c104 bos bir soket acar (Init.NONE). 2026-12-08 kosusunda
        # hic veri tasimamis soketin kapanisi ancak ~60 s sonra RTU bosta
        # denetimiyle goruldu; STARTDT sonrasi kapanis birkac saniyede gorulur.
        ctx.master.connect(timeout_s=20.0)
    ctx.master.stop()
    wait_listener(ctx)
    wire = WireMaster(ctx.master.host, ctx.master.port, ctx.oracle["ca"],
                      ctx.master.evidence, auto_ack=auto_ack)
    if not wire.connect():
        wire.stop()
        raise RuntimeError("Wire master STARTDT_CON missing")
    return wire


def wait_listener(ctx):
    if getattr(ctx, "console", None) is not None:
        # A local TCP close does not prove the GSM listener has rearmed.
        deadline = time.monotonic() + 30
        while time.monotonic() < deadline:
            status = console_io.run_cmd(ctx.console, "gsm status", settle_s=2)
            if re.search(r"IEC104\s+LISTENING\s+IDLE", status):
                break
        else:
            raise RuntimeError("DUT IEC104 listener did not rearm")


def j01_negative_commands(ctx):
    """Unsupported controls and invalid reset requests must not execute."""
    ca = ctx.oracle["ca"]
    # Genel adres (65535) reset icin kabul edilir; yanlis CA olarak secilirse
    # asagidaki IOA=0, QRP=1 istegi cihazi gercekten yeniden baslatir.
    wrong_ca = 2 if ca == 1 else 1
    # Reset IOA=0 veya yapilandirilmis ModemReset adresiyle kabul edilir;
    # "gecersiz" adres ikisinden de farkli olmalidir.
    reset_ioa = ctx.oracle.get("reset_ioa", 0)
    invalid_ioa = 0xFFFFFD if reset_ioa != 0xFFFFFD else 0xFFFFFC
    if wrong_ca in (ca, BROADCAST_CA) or invalid_ioa in (0, reset_ioa):
        return "FAIL", ["Negative reset fixture would address the device"]
    wire = _open(ctx)
    single_rejection = 47 if ctx.oracle.get("local_io") else 44
    checks = [(45, bytes(4), 6, None, single_rejection),
              (46, bytes(4), 6, None, 44),
              (48, bytes(6), 6, None, 44),
              (49, bytes(6), 6, None, 44),
              (50, bytes(8), 6, None, 44),
              (105, bytes((0, 0, 0, 2)), 6, None, 7),
              (105, bytes((0, 0, 0, 255)), 6, None, 7),
              (105, invalid_ioa.to_bytes(3, "little") + b"\x01", 6, None, 7),
              (105, bytes((0, 0, 0, 1)), 20, None, 45),
              (105, bytes((0, 0, 0, 1)), 6, wrong_ca, 46)]
    for qoi in (20, 21, 22, 23, 24):
        checks.append((100, bytes((1, 0, 0, qoi)), 6, None, 47))
    # Desteklenmeyen QOI (20..24 disi) olumsuz ACT_CON alir.
    for qoi in (19, 25):
        checks.append((100, bytes((0, 0, 0, qoi)), 6, None, 7))
    clock = bytes((1, 0, 0, 0, 0, 23, 12, 11, 3, 26))
    checks.append((103, clock, 6, None, 47))
    lines = []
    try:
        for type_id, payload, cot, ca, rejection in checks:
            start = time.monotonic()
            wire.command(type_id, payload, cot=cot, ca=ca)
            ok, frame = wire.wait(lambda f: f[1] == "rx" and
                                 (f[3].get("asdu") or {}).get("type") ==
                                 type_id, 15, t0=start)
            if not ok:
                return "FAIL", lines + ["type=%d response missing" % type_id]
            asdu = frame[3]["asdu"]
            if asdu["pn"] != 1 or asdu["cot"] != rejection:
                return "FAIL", lines + ["Unexpected positive/wrong rejection: " +
                                        str(asdu)]
            lines.append("type=%d request COT=%d: PN=1 COT=%d" %
                         (type_id, cot, rejection))
        return "PASS", lines
    finally:
        wire.stop()


def _status(ctx):
    state = console_io.parse_evtlog_status(console_io.run_cmd(
        ctx.console, "iec104evtlog status", settle_s=2))
    if state is None or state["next_seq"] is None or state["unsent"] is None:
        raise RuntimeError("Event-log status unavailable")
    return state


def _fixture_record(ctx, seq):
    """iec104_event_log_test() kaydinin beklenen IOA ve degerleri.

    Fider, faz, sinif ve durumlar sira numarasindan turetilir. Kullanimda
    hat yoksa firmware butun hatlari sirayla kullanir.
    """
    feeders = [line for line in ctx.oracle["lines"] if line["in_use"]] or \
        ctx.oracle["lines"]
    line = feeders[seq % len(feeders)]
    first = (oracle_mod.fault_block_start(line, seq % 2 == 1) +
             (seq % 3) * oracle_mod.FAULT_IOAS_PER_PHASE)
    return {"seq": seq, "ca": ctx.oracle["ca"], "oa": ctx.oracle["oa"],
            "values": {first: 100 + seq % 900 / 10,
                       first + 1: 100 + seq % 50 * 20},
            "points": {first + 2: seq % 2,
                       first + 3: 1 if seq % 3 == 0 else 0}}


def _is_record_asdu(frame, record, type_id):
    """Kendiliginden gonderim basligi: COT 3, P/N=0, T=0, istasyonun CA ve
    OA degeri. Nesne sayisi iki ve govde tam olmalidir."""
    asdu = frame[3].get("asdu") or {}
    return (frame[1] == "rx" and asdu.get("type") == type_id and
            asdu.get("cot") == 3 and asdu.get("pn") == 0 and
            asdu.get("test") == 0 and asdu.get("ca") == record["ca"] and
            asdu.get("oa") == record["oa"] and
            len(asdu.get("objects", [])) == 2)


def _matching_fault(frame, record):
    """Kaydin ilk ASDU'su: akim ve sure, kaydin kendi IOA'larinda."""
    if not _is_record_asdu(frame, record, apdu.TYPE_M_ME_TF_1):
        return False
    got = {obj["ioa"]: obj["value"] for obj in frame[3]["asdu"]["objects"]}
    first = min(record["values"])
    return (set(got) == set(record["values"]) and
            abs(got[first] - record["values"][first]) < 0.051 and
            abs(got[first + 1] - record["values"][first + 1]) < 0.5)


def _matching_states(frame, record):
    """Kaydin ikinci ASDU'su: enerji ve yuk akimi durumu."""
    return (_is_record_asdu(frame, record, apdu.TYPE_M_SP_TB_1) and
            {obj["ioa"]: obj["siq"]["value"]
             for obj in frame[3]["asdu"]["objects"]} == record["points"])


def _time_tag_error(*frames):
    """Kaydin ASDU'lari kaydin tek zaman etiketini tasir; farkli etiket,
    karenin baska bir kayda ya da baska bir gonderime ait oldugunu gosterir."""
    tags = [obj.get("time") for frame in frames
            for obj in frame[3]["asdu"]["objects"]]
    if any(tag != tags[0] for tag in tags):
        return "record ASDUs carry different time tags"
    return None


def _acknowledge_through(wire, frame):
    """Yalniz verilen kareye kadar onaylar. wire.acknowledge() alinan her
    seyi onaylar; ayni TCP parcasinda gelmis kayit karelerini de kapsardi."""
    control = ((frame[3]["vs"] + 1) & 0x7fff) << 1
    wire._send(bytes((0x68, 4, 1, 0, control & 255, control >> 8)))


def _wait_unacked(wire, predicate, timeout_s, t0):
    """Beklenen kareyi onaylamadan bekler; ondan once gelenleri onaylar.

    Onaysiz kalan ilgisiz kareler (acilis goruntusu, komut yaniti) kucuk K
    penceresini doldurur ve beklenen karenin gonderimini durdurur.
    """
    deadline = time.monotonic() + timeout_s
    acknowledged = None
    while True:
        ok, frame = wire.wait(predicate, 1, t0=t0)
        if ok or time.monotonic() >= deadline or not wire.is_connected:
            return ok, frame
        if wire.receive_sn != acknowledged:
            wire.acknowledge()
            acknowledged = wire.receive_sn


def _ack_retention(ctx, disconnect):
    if not ctx.args.mutate_eventlog or ctx.console is None:
        return "SKIP", ["Requires --mutate-eventlog and --console"]
    if not ctx.expected["station"]:
        return "SKIP", ["No active IEC104 lines"]
    ctx.master.stop()
    before = _status(ctx)
    if before["unsent"] != 0:
        return "SKIP", ["Drain existing backlog first: %d" % before["unsent"]]
    console_io.run_cmd(ctx.console, "iec104evtlog test 1", settle_s=2)
    added = _status(ctx)
    if (added["next_seq"] != console_io.evtlog_seq_add(before["next_seq"], 1)
            or added["unsent"] != 1):
        return "FAIL", ["Synthetic fixture was not persisted"]
    seq = before["next_seq"]
    record = _fixture_record(ctx, seq)
    wire = _open(ctx, auto_ack=False)
    try:
        start = time.monotonic()
        # Acknowledge initialization so its t1 does not overlap fallback.
        ok, initialization = wire.wait(lambda f: f[1] == "rx" and
            (f[3].get("asdu") or {}).get("type") == 70, 10, t0=start - 5)
        if not ok:
            return "FAIL", ["Initialization ASDU missing"]
        _acknowledge_through(wire, initialization)
        # Kayit, baslatma karesiyle ayni TCP parcasinda gelmis olabilir;
        # arama _open() donusunden degil baslatma karesinden baslar.
        ok, measured = _wait_unacked(
            wire, lambda f: _matching_fault(f, record), 40, initialization[0])
        if not ok:
            return "FAIL", ["Automatic replay: measurement ASDU missing or "
                            "content mismatch"]
        if _status(ctx)["unsent"] != 1:
            return "FAIL", ["Record consumed before complete master ACK"]
        if disconnect:
            # K=1 iken durum ASDU'su olcum onaylanmadan gonderilmez; ilk
            # baglantida yalniz olcum ASDU'su aranir.
            wire.stop()
            if _status(ctx)["unsent"] != 1:
                return "FAIL", ["Unacknowledged record lost at disconnect"]
            wire = _open(ctx)
            start = time.monotonic()
            # Both ASDUs must come again; the auto-ACK then consumes them.
            ok, replayed = wire.wait(lambda f: _matching_fault(f, record),
                                     45, t0=start - 5)
            if not ok:
                return "FAIL", ["Unacknowledged record replay: measurement "
                                "ASDU missing or content mismatch"]
            ok, states = wire.wait(lambda f: _matching_states(f, record),
                                   10, t0=replayed[0])
            if not ok:
                return "FAIL", ["Unacknowledged record replay: state ASDU "
                                "missing or content mismatch"]
            # Kayit zamani kalici gunlukten gelir; yeniden gonderimde
            # degismemelidir.
            error = _time_tag_error(measured, replayed, states)
            if error:
                return "FAIL", ["Unacknowledged record replay: " + error]
        else:
            # Yalniz ilk ASDU'yu onayla: kayit son ASDU onaylanmadan
            # tuketilmemelidir. K=1 iken durum ASDU'su ancak bu onaydan
            # sonra gelir.
            _acknowledge_through(wire, measured)
            ok, states = _wait_unacked(
                wire, lambda f: _matching_states(f, record), 15, measured[0])
            if not ok:
                return "FAIL", ["Automatic replay: state ASDU missing or "
                                "content mismatch"]
            error = _time_tag_error(measured, states)
            if error:
                return "FAIL", ["Automatic replay: " + error]
            if _status(ctx)["unsent"] != 1:
                return "FAIL", ["Record consumed after ACK of its first ASDU only"]
            # QRP=2 durum ASDU'sunu onaylamadan gonderilir. Pencere doluysa
            # (kucuk K veya bekleyen baska kareler) ret yaniti son onaydan
            # sonra gelir; bu yuzden yanit en sonda aranir.
            requested = time.monotonic()
            wire.command(105, bytes((0, 0, 0, 2)),
                         acknowledge_sn=states[3]["vs"])
            wire.wait(lambda f: apdu.frame_is_i_asdu(f, "rx", 105), 3,
                      t0=requested)
            if _status(ctx)["unsent"] != 1:
                return "FAIL", ["QRP=2 dropped the pending record"]
            wire.auto_ack = True
            wire.acknowledge()
            rejected, _ = wire.wait(lambda f: apdu.frame_is_i_asdu(
                f, "rx", 105, cot=7, pn=1), 15, t0=requested)
            if not rejected:
                return "FAIL", ["QRP=2 was not rejected"]
        deadline = time.monotonic() + 15
        while time.monotonic() < deadline:
            if _status(ctx)["unsent"] == 0:
                return "PASS", ["seq=%d retained without ACK; %s; unsent=0" %
                                (seq, "replayed after link loss with the "
                                 "same time tag" if disconnect
                                 else "consumed only after explicit ACK")]
        return "FAIL", ["Record still pending after ACK"]
    finally:
        wire.stop()


def j02_withheld_ack(ctx):
    return _ack_retention(ctx, False)


def j03_lost_ack_reconnect(ctx):
    return _ack_retention(ctx, True)


def j04_invalid_clock(ctx):
    if ctx.console is None:
        return "SKIP", ["RTC preservation check requires --console"]
    wire = _open(ctx)
    try:
        before = console_io.observe_console_time(ctx.console)
        if before is None:
            return "SKIP", ["RTC baseline unavailable"]
        started = time.monotonic()
        invalid = (bytes((0, 0, 0x80, 12, 19, 10, 26)),
                   bytes((0, 0, 0, 24, 19, 10, 26)),
                   bytes((0, 0, 0, 12, 19, 0, 26)),
                   bytes((0, 0, 0, 12, 31, 2, 26)))
        for timestamp in invalid:
            start = time.monotonic()
            payload = bytes(3) + timestamp
            wire.command(103, payload)
            ok, frame = wire.wait(lambda f: f[1] == "rx" and
                                 (f[3].get("asdu") or {}).get("type") == 103,
                                 15, t0=start)
            if not ok:
                return "FAIL", ["Invalid clock response missing"]
            asdu = frame[3]["asdu"]
            # Gecersiz zaman adres/tip hatasi degildir: istasyon adresiyle
            # olumsuz ACT_CON ve istegin govdesi beklenir.
            if (asdu["pn"] != 1 or asdu["cot"] != 7 or
                    asdu["ca"] != ctx.oracle["ca"] or
                    frame[2][12:] != payload):
                return "FAIL", ["Invalid clock not rejected by a negative "
                                "ACT_CON: " + str(asdu)]
        after = console_io.observe_console_time(ctx.console)
        if after is None:
            return "FAIL", ["RTC closing observation missing"]
        advance = (datetime.datetime(*after) -
                   datetime.datetime(*before)).total_seconds()
        if not -2 <= advance <= time.monotonic() - started + 10:
            return "FAIL", ["RTC changed after invalid clock: %s -> %s" %
                            (before, after)]
        return "PASS", ["Four invalid clocks rejected; RTC advanced %.0f s" %
                        advance]
    finally:
        wire.stop()


def j05_start_stop_sequences(ctx):
    """Duplicate STARTDT and STOPDT must preserve the TCP session state."""
    wire = _open(ctx, auto_ack=False)
    try:
        start = time.monotonic() - 5
        initialized, _ = wire.wait(lambda f: f[1] == "rx" and
            (f[3].get("asdu") or {}).get("type") == 70, 10, t0=start)
        if not initialized:
            return "FAIL", ["Initialization missing"]
        duplicate_at = time.monotonic()
        wire._send(bytes.fromhex("680407000000"))
        confirmed, _ = wire.wait(lambda f: f[1] == "rx" and
            f[3].get("u") == "STARTDT_CON", 10, t0=duplicate_at)
        if not confirmed:
            return "FAIL", ["Duplicate STARTDT confirmation missing"]
        stop_at = time.monotonic()
        wire._send(bytes.fromhex("680413000000"))
        early, _ = wire.wait(lambda f: f[1] == "rx" and
            f[3].get("u") == "STOPDT_CON", 1, t0=stop_at)
        if early:
            return "FAIL", ["STOPDT confirmed before pending I-frame ACK"]
        wire.acknowledge()
        stopped, _ = wire.wait(lambda f: f[1] == "rx" and
            f[3].get("u") == "STOPDT_CON", 10, t0=stop_at)
        if not stopped:
            return "FAIL", ["STOPDT did not complete after ACK"]
        wire.auto_ack = True
        restart_at = time.monotonic()
        wire._send(bytes.fromhex("680407000000"))
        started, _ = wire.wait(lambda f: f[1] == "rx" and
            f[3].get("u") == "STARTDT_CON", 10, t0=restart_at)
        if not started:
            return "FAIL", ["STARTDT after STOPDT failed"]
        wire.interrogate(21)
        done, _ = wire.wait(lambda f: apdu.frame_is_i_asdu(
            f, "rx", 100, cot=10, pn=0), 30, t0=restart_at)
        if not done:
            return "FAIL", ["GI after STOPDT/STARTDT did not complete"]
        return "PASS", ["Duplicate STARTDT, pending ACK then STOPDT_CON, "
                        "restart and GI; all received N(S) continuous"]
    finally:
        wire.stop()


def j06_malformed_frame_headers(ctx):
    """Malformed headers must close the session without command execution."""
    ca = ctx.oracle["ca"]
    command = bytes((105, 0, 6, 0, ca & 255, ca >> 8, 0, 0, 0, 2))
    invalid = [bytes.fromhex("55"), bytes.fromhex("6803"),
               bytes.fromhex("680400000200"),
               bytes.fromhex("6809000002006401060001"),
               bytes.fromhex("68050700000000")]
    for vsq in (0, 2, 0x82):
        body = bytes((command[0], vsq)) + command[2:]
        invalid.append(bytes((0x68, 14, 0, 0, 2, 0)) + body)
    for raw in invalid:
        wire = _open(ctx)
        try:
            initialized, _ = wire.wait(lambda f: f[1] == "rx" and
                (f[3].get("asdu") or {}).get("type") == 70,
                10, t0=time.monotonic() - 5)
            if not initialized:
                return "FAIL", ["Initialization missing before malformed input"]
            sent_at = time.monotonic()
            # Intentionally invalid input cannot pass the master's APDU decoder.
            wire.sock.sendall(raw)
            if wire.evidence is not None:
                wire.evidence.write({"dir": "tx", "apdu_hex": raw.hex(), "frame": None, "asdu": None})
            wire.wait(lambda f: False, 15, t0=sent_at)
            if wire.is_connected:
                return "FAIL", ["Malformed frame did not close: " + raw.hex()]
            if any(f[1] == "rx" and f[3].get("kind") == "I"
                   for f in wire.since(sent_at)):
                return "FAIL", ["Malformed input produced an ASDU reply"]
        finally:
            wire.stop()
    return "PASS", ["%d malformed header/VSQ inputs closed cleanly" % len(invalid)]


def j07_coalesced_startdt_interrogation(ctx):
    ctx.master.stop()
    wait_listener(ctx)
    wire = WireMaster(ctx.master.host, ctx.master.port, ctx.oracle["ca"],
                      ctx.master.evidence)
    try:
        wire.sock = socket.create_connection((wire.host, wire.port), 30)
        ca = wire.ca
        start = bytes.fromhex("680407000000")
        query = bytes((0x68, 14, 0, 0, 0, 0, 100, 1, 6, 0,
                       ca & 255, ca >> 8, 0, 0, 0, 20))
        sent_at = time.monotonic()
        wire.sock.sendall(start + query)
        wire._record("tx", start)
        wire._record("tx", query)
        wire.send_sn = 1
        done, _ = wire.wait(lambda f: apdu.frame_is_i_asdu(
            f, "rx", 100, cot=10, pn=0), 30, t0=sent_at)
        if not done:
            return "FAIL", ["GI coalesced with STARTDT was lost"]
        data = [f for f in wire.since(sent_at) if f[1] == "rx" and
                (f[3].get("asdu") or {}).get("cot") == 20]
        ioas = [obj["ioa"] for f in data
                for obj in f[3]["asdu"].get("objects", [])]
        if set(ioas) != ctx.expected["station"] or len(ioas) != len(set(ioas)):
            return "FAIL", ["Coalesced GI IOA set incomplete or repeated"]
        return "PASS", ["One TCP send: STARTDT + GI; %d unique IOAs" % len(ioas)]
    finally:
        wire.stop()


def j08_window_and_reset(ctx):
    """Full window cannot trigger reboot before ACT_CON is accepted."""
    if not getattr(ctx.args, "reset_test", False) or ctx.console is None:
        return "SKIP", ["Requires --reset-test and --console"]
    status, body = ctx.web.request("/config/iec104")
    if status != 200:
        raise RuntimeError("Window test configuration unavailable")
    saved = json.loads(body)
    (ctx.outdir / "window-config-before.json").write_text(body, encoding="utf-8")
    status, body = ctx.web.request("/config/device")
    if status != 200:
        raise RuntimeError("Device timezone unavailable")
    timezone = int(json.loads(body)["TimeZone"])
    ctx.master.stop()
    wait_listener(ctx)
    wire = None
    try:
        if ctx.web.request("/config/iec104", dict(saved, K=1, W=1,
                                                  PeriodicSend=0))[0] != 200:
            raise RuntimeError("Window test configuration rejected")
        wire = _open(ctx, auto_ack=False)
        initialized, _ = wire.wait(lambda f: apdu.frame_is_i_asdu(
            f, "rx", 70), 10, t0=time.monotonic() - 5)
        if not initialized:
            return "FAIL", ["Initialization missing"]
        blocked_at = time.monotonic()
        wire.command(105, bytes((0, 0, 0, 2)), acknowledge_sn=0)
        wire.wait(lambda f: False, 8, t0=blocked_at)
        if not wire.is_connected or any(apdu.frame_is_i_asdu(
                f, "rx", 105) for f in wire.since(blocked_at)):
            return "FAIL", ["Full window produced reset reply or reboot"]
        wire.auto_ack = True
        wire.acknowledge()
        replied, _ = wire.wait(lambda f: apdu.frame_is_i_asdu(
            f, "rx", 105, cot=7, pn=1), 15, t0=blocked_at)
        if not replied:
            return "FAIL", ["Deferred reset rejection missing after K opened"]
        gi_at = time.monotonic()
        wire.interrogate(20)
        done, _ = wire.wait(lambda f: apdu.frame_is_i_asdu(
            f, "rx", 100, cot=10, pn=0), 75, t0=gi_at)
        data = [f for f in wire.since(gi_at) if f[1] == "rx" and
                (f[3].get("asdu") or {}).get("cot") == 20]
        ioas = [obj["ioa"] for f in data
                for obj in f[3]["asdu"].get("objects", [])]
        if (not done or set(ioas) != ctx.expected["station"] or
                len(ioas) != len(set(ioas))):
            return "FAIL", ["K=1 GI incomplete or repeated"]
        if getattr(ctx.args, "mutate_eventlog", False):
            # The shell fixture only writes storage. A fresh STARTDT
            # arms the normal replay fallback after the fixture exists.
            wire.stop()
            console_io.run_cmd(ctx.console, "iec104evtlog test 1", settle_s=2)
            snapshot_at = time.monotonic()
            wire = _open(ctx)
            expected_snapshot = ctx.expected["snapshot"]
            def snapshot_ioas():
                return [obj["ioa"] for f in wire.since(snapshot_at)
                        if apdu.frame_is_i_asdu(f, "rx", 30, cot=3)
                        for obj in f[3]["asdu"].get("objects", [])
                        if obj["ioa"] in expected_snapshot]
            closed, _ = wire.wait(lambda f:
                bool(expected_snapshot) and
                expected_snapshot <= set(snapshot_ioas()), 45, t0=snapshot_at)
            if not closed or len(snapshot_ioas()) != len(expected_snapshot):
                return "FAIL", ["K=1 replay closing snapshot missing/repeated"]
        for qoi in (23, 24):
            query_at = time.monotonic()
            wire.interrogate(qoi)
            complete, _ = wire.wait(lambda f: apdu.frame_is_i_asdu(
                f, "rx", 100, cot=10, pn=0) and
                f[3]["asdu"]["objects"][0]["qoi"] == qoi,
                120, t0=query_at)
            if not complete:
                return "FAIL", ["K=1 fault query %d did not finish" % qoi]
        with ctx.console.lock:
            mark = len(ctx.console.lines)
        reset_at = time.monotonic()
        wire.command(105, bytes((0, 0, 0, 1)))
        confirmed, _ = wire.wait(lambda f: apdu.frame_is_i_asdu(
            f, "rx", 105, cot=7, pn=0), 10, t0=reset_at)
        if not confirmed:
            return "FAIL", ["Reset ACT_CON missing"]
        wire.wait(lambda f: False, 20, t0=reset_at)
        if wire.is_connected:
            return "FAIL", ["Confirmed reset did not close the connection"]
        from check_ntp_reset import ADJUSTED, verify_ntp
        if not ctx.console.wait_for(ADJUSTED, timeout_s=120, since=mark):
            return "FAIL", ["Fresh NTP synchronization after reset missing"]
        ctx.console.drain(3)
        result = verify_ntp([line for _, line in
            ctx.console.new_lines(since=mark)], timezone)
        (ctx.outdir / "reset-ntp.json").write_text(json.dumps(result, indent=2))
        return "PASS", ["K=1 retains reply until ACK opens window; %d unique GI IOAs; "
                        "QOI 23/24 complete; accepted reset followed by fresh NTP and RTC proof" % len(ioas)]
    finally:
        if wire is not None:
            wire.stop()
        # Reset clears the device's authentication session.
        from oracle import derive_admin_password
        ctx.web.token = None
        ctx.web.login(ctx.args.user, ctx.args.password or
                      derive_admin_password(ctx.master.host))
        status, _ = ctx.web.request("/config/iec104", saved)
        read_status, body = ctx.web.request("/config/iec104")
        if status != 200 or read_status != 200 or json.loads(body) != saved:
            raise RuntimeError("Window test configuration restoration failed")



def j09_flagged_commands(ctx):
    """Test/negative requests must not change RTC or reboot the device."""
    if ctx.console is None:
        return "SKIP", ["RTC preservation check requires --console"]
    wire = _open(ctx)
    try:
        before = console_io.observe_console_time(ctx.console)
        if before is None:
            return "FAIL", ["RTC baseline unavailable"]
        started = time.monotonic()
        timestamp = bytes((0, 0, 15, 10, 1, 1, 20))
        checks = [(105, bytes((0, 0, 0, 1)), 0x86, 7),
                  (105, bytes((0, 0, 0, 1)), 0x46, 7),
                  (103, bytes(3) + timestamp, 0x86, 7),
                  (103, bytes(3) + timestamp, 0x46, 7),
                  (103, bytes(3) + timestamp, 3, 45)]
        for type_id, payload, cause, expected_cot in checks:
            sent_at = time.monotonic()
            wire.command(type_id, payload, cot=cause)
            ok, frame = wire.wait(lambda f: apdu.frame_is_i_asdu(
                f, "rx", type_id), 15, t0=sent_at)
            if not ok:
                return "FAIL", ["Flagged command response missing"]
            asdu = frame[3]["asdu"]
            if (asdu["pn"] != 1 or asdu["cot"] != expected_cot or
                    asdu["test"] != (cause >> 7) or frame[2][12:] != payload):
                return "FAIL", ["Flagged command echoed wrong fields: " + str(asdu)]
        after = console_io.observe_console_time(ctx.console)
        if after is None:
            return "FAIL", ["RTC closing observation missing"]
        elapsed = (datetime.datetime(*after) - datetime.datetime(*before)).total_seconds()
        if not -2 <= elapsed <= time.monotonic() - started + 10:
            return "FAIL", ["Flagged clock changed RTC"]
        wire.interrogate(21)
        ok, _ = wire.wait(lambda f: apdu.frame_is_i_asdu(
            f, "rx", 100, cot=10, pn=0), 45)
        if not ok:
            return "FAIL", ["Device did not remain usable after flagged reset"]
        return "PASS", ["Five requests rejected, T flag/payload preserved, RTC unchanged, GI healthy"]
    finally:
        wire.stop()


def j10_stopped_connection_liveness(ctx):
    """STOPDT ends data transfer; TCP liveness and sequence state survive."""
    wire = _open(ctx)
    try:
        wire.wait(lambda f: apdu.frame_is_i_asdu(f, "rx", 70), 10,
                  t0=time.monotonic() - 5)
        stopped_at = time.monotonic()
        wire._send(bytes.fromhex("680413000000"))
        ok, _ = wire.wait(lambda f: f[1] == "rx" and
                         f[3].get("u") == "STOPDT_CON", 15, t0=stopped_at)
        if not ok:
            return "FAIL", ["STOPDT_CON missing"]
        ok, _ = wire.wait(lambda f: f[1] == "rx" and
                         f[3].get("u") == "TESTFR_ACT",
                         ctx.oracle["t3"] + 15, t0=stopped_at)
        if not ok:
            return "FAIL", ["Stopped connection did not send TESTFR_ACT"]
        restarted_at = time.monotonic()
        wire._send(bytes.fromhex("680407000000"))
        ok, _ = wire.wait(lambda f: f[1] == "rx" and
                         f[3].get("u") == "STARTDT_CON", 15, t0=restarted_at)
        if not ok:
            return "FAIL", ["Stopped connection did not resume"]
        wire.interrogate(21)
        ok, _ = wire.wait(lambda f: apdu.frame_is_i_asdu(
            f, "rx", 100, cot=10, pn=0), 45, t0=restarted_at)
        if not ok or any(apdu.frame_is_i_asdu(f, "rx", 70)
                         for f in wire.since(restarted_at)):
            return "FAIL", ["Resume lost GI or repeated initialization"]
        return "PASS", ["STOPDT -> TESTFR -> STARTDT -> GI, no duplicate Type 70"]
    finally:
        wire.stop()



def j11_partial_ack_deadline(ctx):
    """A partial ACK must not grant another T1 to the remaining frame."""
    if not getattr(ctx.args, "reset_test", False) or ctx.console is None:
        return "SKIP", ["Requires --reset-test and --console for temporary windows"]
    status, body = ctx.web.request("/config/iec104")
    if status != 200:
        return "FAIL", ["Window configuration unavailable"]
    saved = json.loads(body)
    ctx.master.stop()
    wait_listener(ctx)
    wire = None
    try:
        status, _ = ctx.web.request("/config/iec104",
                                   dict(saved, K=2, W=1, T1=20, T2=10, PeriodicSend=0))
        if status != 200:
            return "FAIL", ["Temporary window configuration rejected"]
        wire = _open(ctx)
        wire.wait(lambda f: False, 3)
        wire.acknowledge()
        wire.auto_ack = False
        base_ack = wire.receive_sn
        responses = []
        for index in range(2):
            sent_at = time.monotonic()
            wire.command(105, bytes((0, 0, 0, 2)), acknowledge_sn=base_ack)
            ok, frame = wire.wait(lambda f: apdu.frame_is_i_asdu(
                f, "rx", 105, cot=7, pn=1), 10, t0=sent_at)
            if not ok:
                return "FAIL", ["Missing pending-frame fixture"]
            responses.append(frame)
            if index == 0:
                wire.wait(lambda f: False, 2)
        wire.wait(lambda f: False, 12)
        if not wire.is_connected:
            return "FAIL", ["Connection closed before oldest frame deadline"]
        partial = ((responses[0][3]["vs"] + 1) & 0x7fff) << 1
        ack_at = time.monotonic()
        wire._send(bytes((0x68, 4, 1, 0, partial & 255, partial >> 8)))
        # Five seconds is an observation allowance for tick and network delivery,
        # not an extension of the device's configured T1.
        remaining = responses[1][0] + 25 - time.monotonic()
        wire.wait(lambda f: False, max(0, remaining))
        elapsed = time.monotonic() - responses[1][0]
        if wire.is_connected:
            return "FAIL", ["Partial ACK extended remaining frame T1"]
        return "PASS", ["Second frame closed after %.1f s; partial ACK at age %.1f s; T1=20" %
                        (elapsed, ack_at - responses[1][0])]
    finally:
        if wire is not None:
            wire.stop()
        status, _ = ctx.web.request("/config/iec104", saved)
        read_status, body = ctx.web.request("/config/iec104")
        if status != 200 or read_status != 200 or json.loads(body) != saved:
            raise RuntimeError("Partial-ACK configuration restoration failed")



def j12_deferred_clock_confirmation(ctx):
    """A clock confirmation survives a full K=1 window and preserves its ASDU."""
    if not (getattr(ctx.args, "reset_test", False) and
            getattr(ctx.args, "clock_sync", False)) or ctx.console is None:
        return "SKIP", ["Requires --reset-test, --clock-sync and --console"]
    status, body = ctx.web.request("/config/iec104")
    if status != 200:
        return "FAIL", ["Window configuration unavailable"]
    saved = json.loads(body)
    ctx.master.stop()
    wait_listener(ctx)
    wire = None
    try:
        if ctx.web.request("/config/iec104",
                           dict(saved, K=1, W=1, PeriodicSend=0))[0] != 200:
            return "FAIL", ["Temporary K=1 configuration rejected"]
        wire = _open(ctx, auto_ack=False)
        ok, _ = wire.wait(lambda f: apdu.frame_is_i_asdu(f, "rx", 70), 10,
                          t0=time.monotonic() - 5)
        if not ok:
            return "FAIL", ["Initialization fixture missing"]
        instant = datetime.datetime.now(datetime.timezone.utc)
        millis = instant.second * 1000 + instant.microsecond // 1000
        stamp = bytes((millis & 255, millis >> 8, instant.minute, instant.hour,
                       instant.day | ((instant.weekday() + 1) << 5),
                       instant.month, instant.year - 2000))
        payload = bytes(3) + stamp
        started = time.monotonic()
        wire.command(103, payload, acknowledge_sn=0)
        wire.wait(lambda f: False, 3, t0=started)
        if not wire.is_connected or any(apdu.frame_is_i_asdu(
                f, "rx", 103) for f in wire.since(started)):
            return "FAIL", ["Full K window was not respected"]
        wire.auto_ack = True
        wire.acknowledge()
        ok, frame = wire.wait(lambda f: apdu.frame_is_i_asdu(
            f, "rx", 103, cot=7, pn=0), 15, t0=started)
        if not ok or frame[2][12:] != payload:
            return "FAIL", ["Deferred clock confirmation missing or payload changed"]
        actual = console_io.observe_console_time(ctx.console)
        expected = instant.replace(tzinfo=None) + datetime.timedelta(
            seconds=time.monotonic() - started)
        if actual is None or abs((datetime.datetime(*actual) - expected).total_seconds()) > 10:
            return "FAIL", ["Deferred clock RTC application not observed"]
        return "PASS", ["K=1 held ACT_CON until ACK; original CP56 preserved; RTC application observed"]
    finally:
        if wire is not None:
            wire.stop()
        status, _ = ctx.web.request("/config/iec104", saved)
        read_status, body = ctx.web.request("/config/iec104")
        if status != 200 or read_status != 200 or json.loads(body) != saved:
            raise RuntimeError("Deferred-clock configuration restoration failed")



def _initialized(wire):
    ok, frame = wire.wait(lambda f: f[1] == "rx" and
                          (f[3].get("asdu") or {}).get("type") == 70,
                          10, t0=time.monotonic() - 5)
    return frame if ok else None


def _wait_close(wire, timeout_s, sent_at):
    """DUT oturumunun kapanma ani; baglanti surerse None."""
    wire.wait(lambda f: False, timeout_s, t0=sent_at)
    return None if wire.is_connected else time.monotonic()


def j13_silent_master_t1(ctx):
    """Hic ACK gondermeyen master T1 ile kapatilir ve yeniden baglanabilir."""
    t1 = ctx.oracle["t1"]
    wire = _open(ctx, auto_ack=False)
    try:
        initialization = _initialized(wire)
        if initialization is None:
            return "FAIL", ["Initialization missing"]
        sent_at = initialization[0]
        closed_at = _wait_close(wire, t1 + 15, sent_at)
        if closed_at is None:
            return "FAIL", ["Unacknowledged I-frame kept the session beyond T1+15 s"]
        elapsed = closed_at - sent_at
        # Alim yoklamasi 1 s'dir; GSM gecikmesi kapanisi yalniz geciktirir.
        if elapsed < t1 - 3:
            return "FAIL", ["Session closed before T1: %.1f s < %d s" % (elapsed, t1)]
    finally:
        wire.stop()
    wire = _open(ctx)
    try:
        if _initialized(wire) is None:
            return "FAIL", ["Listener did not accept a new master after T1 close"]
    finally:
        wire.stop()
    return "PASS", ["No ACK: closed %.1f s after the I-frame (T1=%d s); reconnect OK" %
                    (elapsed, t1)]


def j14_sequence_errors(ctx):
    """Yanlis N(S) ve gonderilmemis kareye ACK oturumu yanitsiz kapatir."""
    lines = []
    for name in ("wrong N(S)", "future ACK"):
        wire = _open(ctx)
        try:
            if _initialized(wire) is None:
                return "FAIL", ["Initialization missing before " + name]
            sent_at = time.monotonic()
            if name == "wrong N(S)":
                wire.send_sn = (wire.send_sn + 5) & 0x7fff
                wire.interrogate(20)
            else:
                control = ((wire.receive_sn + 10) & 0x7fff) << 1
                wire._send(bytes((0x68, 4, 1, 0, control & 255, control >> 8)))
            if _wait_close(wire, 15, sent_at) is None:
                return "FAIL", [name + " did not close the session"]
            if any(apdu.frame_is_i_asdu(f, "rx", 100) for f in wire.since(sent_at)):
                return "FAIL", [name + " interrogation was answered"]
            lines.append(name + ": session closed, no reply")
        finally:
            wire.stop()
    wire = _open(ctx)
    try:
        if _initialized(wire) is None:
            return "FAIL", lines + ["Listener did not recover after sequence errors"]
    finally:
        wire.stop()
    return "PASS", lines + ["reconnect OK"]


def j15_test_command(ctx):
    """C_TS_TA_1 TSC ve CP56 degerini olumlu ACT_CON ile aynen dondurur."""
    now = datetime.datetime.now()
    milliseconds = now.second * 1000 + now.microsecond // 1000
    timestamp = bytes((milliseconds & 255, milliseconds >> 8, now.minute, now.hour,
                       now.day, now.month, now.year % 100))
    payload = bytes(3) + bytes((0x34, 0x12)) + timestamp
    wire = _open(ctx)
    try:
        sent_at = time.monotonic()
        wire.command(107, payload)
        ok, frame = wire.wait(lambda f: apdu.frame_is_i_asdu(f, "rx", 107), 15, t0=sent_at)
        if not ok:
            return "FAIL", ["C_TS_TA_1 confirmation missing"]
        asdu = frame[3]["asdu"]
        if asdu["pn"] != 0 or asdu["cot"] != 7 or frame[2][12:] != payload:
            return "FAIL", ["C_TS_TA_1 confirmation changed: " + str(asdu)]
        wire.interrogate(21)
        done, _ = wire.wait(lambda f: apdu.frame_is_i_asdu(f, "rx", 100, cot=10, pn=0),
                            45, t0=sent_at)
        if not done:
            return "FAIL", ["Session unusable after the test command"]
        return "PASS", ["TSC 0x1234 and CP56 echoed with COT 7; GI21 completed"]
    finally:
        wire.stop()


CASES = {
    "j01_negative_commands": (j01_negative_commands, "Unsupported/invalid commands"),
    "j02_withheld_ack": (j02_withheld_ack, "No consumption before explicit ACK"),
    "j03_lost_ack_reconnect": (j03_lost_ack_reconnect, "Missing ACK plus reconnect"),
    "j04_invalid_clock": (j04_invalid_clock, "Invalid clocks preserve RTC"),
    "j05_start_stop_sequences": (j05_start_stop_sequences,
                                "STARTDT/STOPDT and pending ACK sequence"),
    "j06_malformed_frame_headers": (j06_malformed_frame_headers,
                                    "Short/oversized headers and invalid VSQ"),
    "j07_coalesced_startdt_interrogation": (j07_coalesced_startdt_interrogation,
                                           "STARTDT and GI in one TCP send"),
    "j08_window_and_reset": (j08_window_and_reset,
                            "K=1 deferred reply, accepted reboot and NTP (--reset-test)"),
    "j09_flagged_commands": (j09_flagged_commands, "Test/negative commands preserve RTC and do not reboot"),
    "j10_stopped_connection_liveness": (j10_stopped_connection_liveness, "STOPDT keeps TESTFR and resume state"),
    "j11_partial_ack_deadline": (j11_partial_ack_deadline, "Partial ACK preserves original T1 (--reset-test)"),
    "j12_deferred_clock_confirmation": (j12_deferred_clock_confirmation, "K=1 preserves clock ACT_CON (--clock-sync/--reset-test)"),
    "j13_silent_master_t1": (j13_silent_master_t1, "Missing ACK closes at T1; listener accepts again"),
    "j14_sequence_errors": (j14_sequence_errors, "Wrong N(S) and future ACK close without reply"),
    "j15_test_command": (j15_test_command, "C_TS_TA_1 echoes TSC/CP56; session stays usable"),
}
