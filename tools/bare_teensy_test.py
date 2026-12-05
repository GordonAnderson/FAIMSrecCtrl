#!/usr/bin/env python3
"""
bare_teensy_test.py — FAIMSrecCtrl firmware checks on a bare Teensy 4.0

Runs the checks that need no controller board or modules: command processor,
I2C bus commands and recovery, settings save/restore, fault path, and the
waveform enable sequence. Steps that need a scope or a jumper wire pause and
tell you what to look at.

    pip install pyserial
    python3 tools/bare_teensy_test.py /dev/cu.usbmodemXXXX

Bare Teensy wiring: nothing, except where a step asks for a jumper.
Pins used by the steps: 23 waveform, 22 D1DIR, 18 SDA, 19 SCL, 1 status LED,
11 buzzer driver, 0 RF ON LED (active low).
"""
import sys
import time

import serial

ACK, NAK = "\x06", "\x15"
results = []


class Teensy:
    def __init__(self, port):
        self.port = port
        self.open()

    def open(self):
        for _ in range(40):                      # up to 20 s for USB to come back
            try:
                self.s = serial.Serial(self.port, 115200, timeout=0.05)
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
            b = self.s.read(256).decode(errors="replace")
            if b:
                buf += b
                t_last = time.time()
            elif buf and time.time() - t_last > quiet:
                break
        ok = True if buf.startswith(ACK) else False if buf.startswith(NAK) else None
        return ok, buf.lstrip(ACK).strip()


def check(name, cond, detail=""):
    results.append((name, cond))
    print(f"  [{'PASS' if cond else 'FAIL'}] {name}" + (f"  ({detail})" if detail else ""))


def pause(msg):
    input(f"\n  >>> {msg}\n      Press Enter when done... ")


def manual(name, question):
    a = input(f"  {question} [y/n] ").strip().lower()
    check(name, a.startswith("y"))


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    t = Teensy(sys.argv[1])

    print("\n1. Identification")
    ok, v = t.cmd("GVER")
    check("GVER answers", ok and "FAIMSrecCtrl" in v, v)

    print("\n2. I2C bus with nothing attached (Wire's 22k internal pull-ups hold the lines high)")
    ok, v = t.cmd("GI2CSTAT")
    f = v.split(",")
    check("GI2CSTAT answers", ok and len(f) == 6, v)
    if ok and len(f) == 6:
        check("SDA and SCL high", f[1] == "1" and f[2] == "1")
    t0 = time.time()
    ok, v = t.cmd("I2CSCAN", limit=10)
    check("I2CSCAN finds nothing", ok and "No devices answered" in v, v.replace("\n", " | "))
    check("I2CSCAN completes quickly (< 2 s)", time.time() - t0 < 2.0, f"{time.time() - t0:.2f} s")
    ok, v = t.cmd("GMODS")
    check("GMODS reports IC11 missing", ok and "NOT FOUND" in v)
    ok, v = t.cmd("I2CRESET")
    check("I2CRESET recovers an idle bus", ok and v.startswith("OK"), v)
    ok, _ = t.cmd("I2CRD,11,70")
    check("I2CRD to an absent device NAKs", ok is False)
    ok, _ = t.cmd("I2CWR,11,09,0001")
    check("I2CWR to GPIO output register refused", ok is False)
    ok, _ = t.cmd("SI2CCLK,250")
    check("SI2CCLK rejects 250 kHz", ok is False)

    print("\n3. Stuck bus (needs a jumper)")
    pause("Jumper Teensy pin 18 (SDA) to GND")
    ok, v = t.cmd("GI2CSTAT")
    check("SDA reads low", ok and v.split(",")[1] == "0", v)
    n0 = int(v.split(",")[4]) if ok else 0
    time.sleep(3.2)
    ok, v = t.cmd("GI2CSTAT")
    n1 = int(v.split(",")[4]) if ok else 0
    check("auto recovery retries about once a second", 2 <= n1 - n0 <= 4, f"{n1 - n0} in 3.2 s")
    ok, v = t.cmd("I2CRESET")
    check("I2CRESET reports FAILED while held low", ok and "FAILED" in v, v)
    ok, v = t.cmd("GVER")
    check("command processor still responsive", ok is True)
    pause("Remove the jumper")
    time.sleep(1.5)
    ok, v = t.cmd("GI2CSTAT")
    check("bus back to idle, last recovery OK", ok and v.endswith("OK") and v.split(",")[1] == "1", v)

    print("\n4. Settings persist across a power cycle")
    t.cmd("SI2CCLK,400")
    t.cmd("SNAME,BenchTest")
    ok, _ = t.cmd("SAVE")
    check("SAVE", ok is True)
    t.close()
    pause("Unplug the Teensy USB cable, wait 2 s, plug it back in")
    t.open()
    ok, v = t.cmd("GI2CCLK")
    check("bus clock restored (400)", ok and v == "400", v)
    ok, v = t.cmd("GNAME")
    check("name restored", ok and v == "BenchTest", v)
    t.cmd("SI2CCLK,100")
    t.cmd("SNAME,FAIMSrecCtrl")
    t.cmd("SAVE")

    print("\n5. Fault path (a configured module that does not answer)")
    t.cmd("SMTYPE,0,FET")
    t.cmd("SMADDR,0,19")
    t.cmd("SFMENA,TRUE")
    time.sleep(2.0)                              # 0.9 s enable flashes + a few ticks
    ok, v = t.cmd("GFAULT")
    check("fault latched for missing module", ok and "not responding" in v, v)
    ok, v = t.cmd("GFMENA")
    check("system disabled by the fault", ok and v.upper() in ("FALSE", "0"), v)
    manual("status LED / buzzer driven", "Did pin 1 go low and pin 11 pulse high for ~0.5 s? (scope or LED)")
    t.cmd("CLRFAULT")
    t.cmd("SMTYPE,0,NONE")
    ok, v = t.cmd("GFAULT")
    check("fault cleared", ok and v == "NONE", v)

    print("\n6. Waveform on pin 23 (scope on pin 23, ground on GND)")
    for freq, duty in ((1000, 50), (10000, 33), (100000, 10), (100000, 90)):
        t.cmd(f"SFREQ,{freq}")
        t.cmd(f"SDUTY,{duty}")
        t.cmd("SFMENA,TRUE")
        time.sleep(1.5)
        manual(f"waveform {freq} Hz {duty} %",
               f"Pin 23: {freq} Hz, {duty} % high time, 0-3.3 V? (pin 22 should be high)")
        t.cmd("SFMENA,FALSE")
    time.sleep(0.2)
    manual("waveform off when disabled", "Pin 23 now steady low?")
    t.cmd("SFREQ,10000")
    t.cmd("SDUTY,33")

    print("\nSummary")
    failed = [n for n, ok in results if not ok]
    print(f"  {len(results) - len(failed)} of {len(results)} passed")
    for n in failed:
        print(f"  FAILED: {n}")
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
