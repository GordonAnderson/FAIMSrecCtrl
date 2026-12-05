#!/usr/bin/env python3
"""
bare_teensy_test.py — FAIMSrecCtrl firmware checks on a bare Teensy 4.0

Checks that need no controller board or modules. Two modes:

  automatic (default)   no human needed; steps that need a jumper, a power
                        cycle or a scope are reported as SKIP
  --manual              also runs those steps, pausing for you at each one

    pip install pyserial
    python3 tools/bare_teensy_test.py                # auto-detects the Teensy
    python3 tools/bare_teensy_test.py --port /dev/cu.usbmodem12345601
    python3 tools/bare_teensy_test.py --manual

Output: one line per check, "PASS|FAIL|SKIP  <id> <name>  (detail)", then a
"RESULT:" line. Exit code 0 when nothing failed. The check ids (T1.1 ...)
match the table in TODO.md.

The test leaves the Teensy with default settings saved (bus 100 kHz, name
FAIMSrecCtrl, port 0 unassigned, no fault latched).
"""
import argparse
import sys
import time

try:
    import serial
    from serial.tools import list_ports
except ImportError:
    sys.exit("pyserial is not installed: pip install pyserial")

ACK, NAK = "\x06", "\x15"
TEENSY_VID = 0x16C0
results = []


def find_port():
    ports = [p.device for p in list_ports.comports() if p.vid == TEENSY_VID]
    if len(ports) == 1:
        return ports[0]
    if not ports:
        sys.exit("No Teensy found (USB VID 16C0). Is it plugged in and running FAIMSrecCtrl?")
    sys.exit(f"Several Teensys found, pick one with --port: {', '.join(ports)}")


class Teensy:
    def __init__(self, port):
        self.port = port
        self.open()

    def open(self):
        for _ in range(40):                      # up to 20 s for USB to come back
            try:
                self.s = serial.Serial(self.port, 115200, timeout=0.005)
                time.sleep(0.3)
                self.s.reset_input_buffer()
                return
            except serial.SerialException:
                time.sleep(0.5)
        sys.exit(f"Cannot open {self.port}")

    def close(self):
        self.s.close()

    def cmd(self, line, quiet=0.3, limit=5.0):
        """Send one command; return (ok, text). ok: True=ACK, False=NAK, None=no reply."""
        self.s.reset_input_buffer()
        self.s.write((line + "\n").encode())
        buf, t_last, t0 = "", time.time(), time.time()
        while time.time() - t0 < limit:
            b = self.s.read(max(1, self.s.in_waiting)).decode(errors="replace")  # returns as soon as bytes arrive
            if b:
                buf += b
                t_last = time.time()
            elif buf and time.time() - t_last > quiet:
                break
        ok = True if buf.startswith(ACK) else False if buf.startswith(NAK) else None
        return ok, buf.lstrip(ACK).strip()


def report(tid, name, status, detail=""):
    results.append((tid, name, status))
    print(f"{status:4}  {tid:5} {name}" + (f"  ({detail})" if detail else ""), flush=True)


def check(tid, name, cond, detail=""):
    report(tid, name, "PASS" if cond else "FAIL", detail)


def pause(msg):
    input(f"\n  >>> {msg}\n      Press Enter when done... ")


def ask(tid, name, question):
    a = input(f"  {question} [y/n] ").strip().lower()
    check(tid, name, a.startswith("y"), "operator")


def fields(v, n):
    f = v.split(",")
    return f if len(f) == n else None


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port", help="serial port (default: auto-detect)")
    ap.add_argument("--manual", action="store_true", help="also run jumper / power-cycle / scope steps")
    args = ap.parse_args()
    port = args.port or find_port()
    print(f"Teensy on {port}, {'manual' if args.manual else 'automatic'} mode\n", flush=True)
    t = Teensy(port)

    # ── T1: identification and command processor ──────────────────────────
    ok, v = t.cmd("GVER")
    check("T1.1", "GVER answers with FAIMSrecCtrl", ok and "FAIMSrecCtrl" in v, v)
    ok, _ = t.cmd("NOSUCHCMD")
    check("T1.2", "unknown command NAKs", ok is False)
    n, t0 = 20, time.time()
    for _ in range(n):
        t.cmd("GVER", quiet=0.02)
    ms = (time.time() - t0) / n * 1000
    check("T1.3", "command round trip < 50 mS (idle)", ms < 50, f"{ms:.1f} mS incl. 20 mS quiet time")

    # ── T2: I2C with nothing attached ────────────────────────────────────
    # Wire's 22k internal pull-ups hold the lines high on a bare Teensy.
    ok, v = t.cmd("GI2CSTAT")
    f = fields(v, 6) if ok else None
    check("T2.1", "GI2CSTAT returns 6 fields", f is not None, v)
    check("T2.2", "SDA and SCL high", bool(f) and f[1] == "1" and f[2] == "1", v)
    check("T2.3", "default bus clock 100 kHz", bool(f) and f[0] == "100", v)
    t0 = time.time()
    ok, v = t.cmd("I2CSCAN", limit=10)
    dt = time.time() - t0
    check("T2.4", "I2CSCAN finds no devices", ok and "No devices answered" in v, v.replace("\n", " | "))
    check("T2.5", "I2CSCAN completes in < 2 s", dt < 2.0, f"{dt:.2f} s")
    ok, v = t.cmd("GMODS")
    check("T2.6", "GMODS reports IC11 not found", ok and "NOT FOUND" in v)
    ok, v = t.cmd("I2CRESET")
    check("T2.7", "I2CRESET on an idle bus reports OK", ok and v.startswith("OK"), v)
    ok, _ = t.cmd("I2CRD,11,70")
    check("T2.8", "I2CRD to an absent device NAKs", ok is False)
    ok, _ = t.cmd("I2CWR,11,09,0001")
    check("T2.9", "I2CWR to GPIO output register refused", ok is False)
    ok, _ = t.cmd("SI2CCLK,250")
    check("T2.10", "SI2CCLK rejects 250", ok is False)
    ok, _ = t.cmd("SI2CCLK,400")
    ok2, v = t.cmd("GI2CCLK")
    check("T2.11", "SI2CCLK,400 takes effect", ok and ok2 and v == "400", v)
    ok, v = t.cmd("I2CSCAN", limit=10)
    check("T2.12", "I2CSCAN at 400 kHz still clean", ok and "No devices answered" in v)
    t.cmd("SI2CCLK,100")

    # ── T3: settings save / restore ──────────────────────────────────────
    t.cmd("SI2CCLK,400")
    t.cmd("SNAME,BenchTest")
    ok, _ = t.cmd("SAVE")
    check("T3.1", "SAVE ACKs", ok is True)
    t.cmd("SI2CCLK,100")
    t.cmd("SNAME,Changed")
    ok, _ = t.cmd("RESTORE")
    check("T3.2", "RESTORE ACKs", ok is True)
    _, v1 = t.cmd("GI2CCLK")
    _, v2 = t.cmd("GNAME")
    check("T3.3", "RESTORE brings back saved clock and name", v1 == "400" and v2 == "BenchTest", f"{v1}, {v2}")
    if args.manual:
        t.close()
        pause("Unplug the Teensy USB cable, wait 2 s, plug it back in")
        t.open()
        _, v1 = t.cmd("GI2CCLK")
        _, v2 = t.cmd("GNAME")
        check("T3.4", "settings survive a power cycle", v1 == "400" and v2 == "BenchTest", f"{v1}, {v2}")
    else:
        report("T3.4", "settings survive a power cycle", "SKIP", "needs --manual")
    t.cmd("SI2CCLK,100")
    t.cmd("SNAME,FAIMSrecCtrl")
    t.cmd("SAVE")

    # ── T4: fault path (a configured module that does not answer) ────────
    t.cmd("CLRFAULT")
    ok1, _ = t.cmd("SMTYPE,0,FET")
    ok2, _ = t.cmd("SMADDR,0,19")
    check("T4.1", "SMTYPE / SMADDR accepted", ok1 and ok2)
    ok, _ = t.cmd("SMADDR,1,11")
    check("T4.2", "SMADDR equal to IC11 address refused", ok is False)
    if args.manual:
        pause("Watch pin 1 (status LED, active low) and pin 11 (buzzer) on a scope or LEDs; the fault comes next")
    t.cmd("SFMENA,TRUE")
    time.sleep(2.0)                              # enable flashes, then the fault
    ok, v = t.cmd("GFAULT")
    check("T4.3", "fault latched for missing module", ok and "not responding" in v, v)
    ok, v = t.cmd("GFMENA")
    check("T4.4", "system disabled by the fault", ok and v == "FALSE", v)
    ok, _ = t.cmd("SFMENA,TRUE")
    check("T4.5", "enable refused while fault latched", ok is False)
    if args.manual:
        ask("T4.6", "status LED / buzzer on fault", "Did pin 1 go low and pin 11 pulse high for ~0.5 s?")
    else:
        report("T4.6", "status LED / buzzer on fault", "SKIP", "needs --manual and a scope or LEDs")
    t.cmd("CLRFAULT")
    t.cmd("SMTYPE,0,NONE")
    ok, v = t.cmd("GFAULT")
    check("T4.7", "fault cleared", ok and v == "NONE", v)

    # ── T5: enable / waveform (no modules configured) ────────────────────
    t.cmd("SFREQ,10000")
    t.cmd("SDUTY,33")
    t.cmd("SFMENA,TRUE")
    time.sleep(1.5)                              # ~0.9 s enable flash sequence
    ok, v = t.cmd("GFMENA")
    check("T5.1", "enable completes with no modules configured", ok and v == "TRUE", v)
    _, v = t.cmd("GFAULT")
    check("T5.2", "no fault while running with no modules", v == "NONE", v)
    t.cmd("SFMENA,FALSE")
    time.sleep(0.2)
    ok, v = t.cmd("GFMENA")
    check("T5.3", "disable", ok and v == "FALSE", v)
    ok, _ = t.cmd("SFREQ,500")
    check("T5.4", "SFREQ below 1000 refused", ok is False)
    ok, _ = t.cmd("SDUTY,100")
    check("T5.5", "SDUTY 100 refused", ok is False)
    if args.manual:
        for i, (freq, duty) in enumerate(((1000, 50), (10000, 33), (100000, 10), (100000, 90))):
            t.cmd(f"SFREQ,{freq}")
            t.cmd(f"SDUTY,{duty}")
            t.cmd("SFMENA,TRUE")
            time.sleep(1.5)
            ask(f"T5.{6 + i}", f"pin 23 waveform {freq} Hz {duty} %",
                f"Scope pin 23: {freq} Hz, high for {duty} % of the period, 0-3.3 V, pin 22 high?")
            t.cmd("SFMENA,FALSE")
        time.sleep(0.2)
        ask("T5.10", "pin 23 low when disabled", "Pin 23 now steady low?")
        t.cmd("SFREQ,10000")
        t.cmd("SDUTY,33")
    else:
        report("T5.6", "pin 23 waveform frequency / duty", "SKIP", "needs --manual and a scope")

    # ── T6: stuck bus (needs a jumper) ───────────────────────────────────
    if args.manual:
        pause("Jumper Teensy pin 18 (SDA) to GND")
        ok, v = t.cmd("GI2CSTAT")
        f = fields(v, 6) if ok else None
        check("T6.1", "SDA reads low", bool(f) and f[1] == "0", v)
        n0 = int(f[4]) if f else 0
        time.sleep(3.2)
        ok, v = t.cmd("GI2CSTAT")
        f = fields(v, 6) if ok else None
        n1 = int(f[4]) if f else 0
        check("T6.2", "auto recovery about once a second", 2 <= n1 - n0 <= 4, f"{n1 - n0} in 3.2 s")
        ok, v = t.cmd("I2CRESET")
        check("T6.3", "I2CRESET reports FAILED while held low", ok and "FAILED" in v, v)
        ok, _ = t.cmd("GVER")
        check("T6.4", "command processor still responsive", ok is True)
        ok, v = t.cmd("I2CSCAN", limit=10)
        check("T6.5", "I2CSCAN reports the stuck line", ok and "SDA LOW" in v)
        pause("Remove the jumper")
        time.sleep(1.5)
        ok, v = t.cmd("GI2CSTAT")
        f = fields(v, 6) if ok else None
        check("T6.6", "bus back to idle, last recovery OK", bool(f) and f[1] == "1" and f[5] == "OK", v)
    else:
        report("T6", "stuck-bus recovery", "SKIP", "needs --manual and a jumper")

    # ── Summary ──────────────────────────────────────────────────────────
    n = {s: sum(1 for r in results if r[2] == s) for s in ("PASS", "FAIL", "SKIP")}
    print(f"\nRESULT: {n['PASS']} passed, {n['FAIL']} failed, {n['SKIP']} skipped")
    for tid, name, s in results:
        if s == "FAIL":
            print(f"  FAILED {tid} {name}")
    sys.exit(1 if n["FAIL"] else 0)


if __name__ == "__main__":
    main()
