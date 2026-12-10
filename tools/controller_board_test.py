#!/usr/bin/env python3
"""
controller_board_test.py — FAIMSrecCtrlR1.0 controller board I/O check (Bringup stage 1)

For a controller board with the Teensy fitted and NO +-250 V converter
(DCDC2), NO HVAMP-250 amplifiers (IC12, IC13) and no modules. Interactive:
the script sets each output and tells you where to put the meter or scope;
you answer y/n or type the reading. Automatic checks (IC11 registers, DAC
readback) run without asking.

    ~/.platformio/penv/bin/python tools/controller_board_test.py
    ... --only B4,B12          run some sections only
    ... --log FILE             log file (default controller_board_test.log)

Answers: y / n, a number for a meter reading, or just Enter to skip a check.
Ground reference is GND unless the prompt says GNDA (the isolated module
side: J14 / J15 pin 8).

Sections
  B1  IC11 on the bus, configuration registers (automatic)
  B2  Power rails (meter)
  B3  Front panel LEDs: POWER, RF ON (pin 0), STATUS (pin 1)
  B4  Buzzer output J12 (pin 11 -> Q5)
  B5  RF ON light output J13 (pin 12 -> Q6)
  B6  Aux 24 V outputs J7 (pin 8 -> Q3/Q1), J8 (pin 7 -> Q4/Q2)
  B7  Trigger out J9 (pin 2 -> 74LVC1G17)
  B8  Trigger in J10 (-> pin 3) and Pulse in J11 (-> JP2 -> pin 4)
  B9  PS port J15: status LEDs (pin 15), D2 line driver (pins 16/17)
  B10 Mode button S1 (pin 5) and the enable sequence
  B11 FET port J14: waveform on the M-LVDS pair, status LEDs (pin 21)
  B12 CV / Bias DACs at the IC12 / IC13 IN pads, PSENA (IC11 I/O5)
  B13 CV / Bias monitor ADCs at the IC12 / IC13 MON pads
  B14 Fault indication: status LED and buzzer

The script ends with the system disabled, outputs at their power-up states
and the saved settings restored (RESTORE); it does not SAVE.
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
CTRL = "11"                      # IC11 address (hex) as built
TRIGOUT_INVERT = True            # IC3 is a 74LVC1G14 on R1.0 boards (FAIMSrecCtrl.h)
results = []
logf = None


def out(s=""):
    print(s, flush=True)
    if logf:
        logf.write(s + "\n")
        logf.flush()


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
        for _ in range(40):
            try:
                self.s = serial.Serial(port, 115200, timeout=0.005)
                time.sleep(0.3)
                self.s.reset_input_buffer()
                return
            except serial.SerialException:
                time.sleep(0.5)
        sys.exit(f"Cannot open {port}")

    def cmd(self, line, quiet=0.15, limit=5.0):
        """Send one command; return (ok, text). ok: True=ACK, False=NAK, None=no reply."""
        self.s.reset_input_buffer()
        self.s.write((line + "\n").encode())
        buf, t_last, t0 = "", time.time(), time.time()
        while time.time() - t0 < limit:
            b = self.s.read(max(1, self.s.in_waiting)).decode(errors="replace")
            if b:
                buf += b
                t_last = time.time()
            elif buf and time.time() - t_last > quiet:
                break
        ok = True if buf.startswith(ACK) else False if buf.startswith(NAK) else None
        return ok, buf.lstrip(ACK).strip()

    def val(self, line):
        return self.cmd(line)[1]

    def reg(self, ptr):
        """IC11 16-bit read, or None."""
        ok, v = self.cmd(f"I2CRD,{CTRL},{ptr}")
        try:
            return int(v, 16) if ok else None
        except ValueError:
            return None

    def dout(self, pin, high):
        self.cmd(f"DOUT,{pin},{'HIGH' if high else 'LOW'}")


# ── result helpers ────────────────────────────────────────────────────────
def report(tid, name, status, detail=""):
    results.append((tid, name, status, detail))
    out(f"{status:4}  {tid:6} {name}" + (f"  ({detail})" if detail else ""))


def check(tid, name, cond, detail=""):
    report(tid, name, "PASS" if cond else "FAIL", detail)


def prompt(text):
    out(f"\n  >>> {text}")
    a = input("      ").strip()
    if logf:
        logf.write(f"      answer: {a}\n")
    return a


def pause(text):
    prompt(text + "  [Enter]")


def ask(tid, name, question):
    a = prompt(f"{question}  [y/n, Enter = skip]").lower()
    if not a:
        report(tid, name, "SKIP", "operator skipped")
    else:
        check(tid, name, a.startswith("y"), "operator")


def measure(tid, name, where, lo, hi, unit="V"):
    """Ask for a meter reading; PASS if lo <= reading <= hi. Returns the reading or None."""
    a = prompt(f"{where}\n      Expect {lo:g} to {hi:g} {unit}. Reading in {unit} (Enter = skip):")
    if not a:
        report(tid, name, "SKIP", "operator skipped")
        return None
    try:
        v = float(a)
    except ValueError:
        report(tid, name, "FAIL", f"not a number: {a}")
        return None
    check(tid, name, lo <= v <= hi, f"{v:g} {unit}, expect {lo:g}..{hi:g}")
    return v


def number(tid, name, where):
    """Ask for a reading with no pass range of its own. Returns it or None (SKIP)."""
    a = prompt(f"{where} (Enter = skip):")
    try:
        return float(a)
    except ValueError:
        report(tid, name, "SKIP", "operator skipped" if not a else f"not a number: {a}")
        return None


def wait_enabled(t, want, timeout=3.0):
    t0 = time.time()
    while time.time() - t0 < timeout:
        if t.val("GFMENA") == ("TRUE" if want else "FALSE"):
            return True
        time.sleep(0.1)
    return False


def enable(t, on):
    t.cmd(f"SFMENA,{'TRUE' if on else 'FALSE'}")
    return wait_enabled(t, on)


# ── DAC math (IC11 AD5593R, 2.5 V internal reference) ────────────────────
#  IC12/IC13 IN = coarse DAC through 100R summed with fine DAC through 15k
#  (R44/R46, R45/R47). With no HVAMP fitted the node is unloaded.
def dac_volts(t, coarse, fine):
    c, f = t.reg(f"5{coarse}"), t.reg(f"5{fine}")
    if c is None or f is None:
        return None, None
    vc, vf = (c & 0xFFF) * 2.5 / 4096, (f & 0xFFF) * 2.5 / 4096
    return c & 0xFFF, (vc * 15000 + vf * 100) / 15100


def cal(t, which):
    """GCBCAL -> (m, b) or None."""
    try:
        f = t.val(f"GCBCAL,{which}").split(",")
        return float(f[1]), float(f[2])
    except (ValueError, IndexError):
        return None


# =============================================================================
def b1_ic11(t):
    out("\n── B1 IC11 on the bus, configuration ──")
    ok, v = t.cmd("I2CSCAN", limit=10)
    check("B1.1", "I2CSCAN: SDA/SCL high, IC11 at 0x11 only",
          ok and "SDA high" in v and "SCL high" in v and "0x11" in v and v.count("0x") == 1, v.replace("\n", " | "))
    _, v = t.cmd("GMODS")
    check("B1.2", "GMODS: IC11 found", "0x11 found" in v)
    for ptr, want, name in (("74", 0x0A, "ADC pins I/O1, I/O3"), ("75", 0xC5, "DAC pins I/O0, 2, 6, 7"),
                            ("78", 0x20, "GPIO out pin I/O5 (PSENA)"), ("7B", 0x200, "internal reference on")):
        r = t.reg(ptr)
        check(f"B1.{ptr}", f"IC11 reg {ptr}: {name}", r == want, f"{r:#06x}" if r is not None else "no reply")
    r = t.reg("79")
    check("B1.3", "PSENA (I/O5) off while disabled", r is not None and not (r & 0x20), f"{r:#06x}" if r is not None else "no reply")


def b2_rails(t):
    out("\n── B2 Power rails ──")
    vin = measure("B2.1", "input supply J3", "Meter on J3 (input supply, nominally 24 V)", 20, 28)
    measure("B2.2", "12 V (DCDC1 out)", "Meter on the 12 V rail (e.g. J4 pin 2 or C8 +)", 11.4, 12.6)
    measure("B2.3", "5 V (IC2 out)", "Meter on the 5 V rail (IC2 OUT / Teensy VIN)", 4.75, 5.25)
    measure("B2.4", "3.3 V (IC1 out)", "Meter on the 3.3 V rail (IC1 OUT)", 3.2, 3.4)
    measure("B2.5", "2.5 V reference", "Meter on C43 (IC11 REFIN; internal reference on)", 2.49, 2.51)
    measure("B2.6", "isolated +3V3 (DC2)", "Meter J14 pin 7 to J14 pin 8 (GNDA)", 3.1, 3.6)
    measure("B2.7", "isolated +5 V (DC3)", "Meter IC12 +5 pad (or C54 +) to GND", 4.75, 5.25)
    measure("B2.8", "isolated -5 V (DC3)", "Meter IC12 -5 pad (or C46 -) to GND", -5.25, -4.75)
    return vin


def b3_leds(t):
    out("\n── B3 Front panel LEDs ──")
    ask("B3.1", "POWER LED (green) on", "Is the green POWER LED on?")
    t.dout(0, False)
    ask("B3.2", "RF ON LED (red) on with pin 0 low", "RF ON LED (red) now ON?")
    t.dout(0, True)
    ask("B3.3", "RF ON LED off with pin 0 high", "RF ON LED now OFF?")
    t.dout(1, False)
    ask("B3.4", "STATUS LED (yellow) on with pin 1 low", "STATUS LED (yellow) now ON?")
    t.dout(1, True)
    ask("B3.5", "STATUS LED off with pin 1 high", "STATUS LED now OFF?")


def b4_buzzer(t):
    out("\n── B4 Buzzer output J12 (12 V through R22 10R, switched by Q5) ──")
    pause("Meter across J12 (pin 1 +, pin 2 -), or plug the buzzer in")
    measure("B4.1", "J12 off", "Pin 11 LOW now. Reading across J12 (0 if a buzzer is fitted and silent)", -0.5, 0.5)
    t.dout(11, True)
    measure("B4.2", "J12 on", "Pin 11 HIGH now (buzzer sounds). Reading across J12", 10.5, 12.6)
    t.dout(11, False)


def b5_rflight(t):
    out("\n── B5 RF ON light output J13 (12 V through R23 1k, switched by Q6) ──")
    pause("Meter across J13 (pin 1 +, pin 2 -), or plug the light in")
    measure("B5.1", "J13 off", "Pin 12 LOW now. Reading across J13", -0.5, 0.5)
    t.dout(12, True)
    measure("B5.2", "J13 on", "Pin 12 HIGH now. Reading across J13 (no load ~12 V; less with a lamp, 1k in series)", 1.0, 12.6)
    t.dout(12, False)


def b6_aux(t, vin):
    out("\n── B6 Aux 24 V outputs (input supply switched by Q1 / Q2) ──")
    pause("Nothing that minds being powered on J7 or J8. Meter on J7")
    lo, hi = ((vin - 0.5, vin + 0.2) if vin else (20, 28))
    measure("B6.1", "J7 off", "Pin 8 LOW now. Reading on J7", -0.5, 1.0)
    t.dout(8, True)
    measure("B6.2", "J7 on (pin 8 -> Q3 -> Q1)", "Pin 8 HIGH now. Reading on J7", lo, hi)
    t.dout(8, False)
    measure("B6.3", "J7 off again", "Pin 8 LOW again. Reading on J7 (may decay slowly: 200 uF, no load)", -0.5, 3.0)
    pause("Meter on J8")
    measure("B6.4", "J8 off", "Pin 7 LOW now. Reading on J8", -0.5, 1.0)
    t.dout(7, True)
    measure("B6.5", "J8 on (pin 7 -> Q4 -> Q2)", "Pin 7 HIGH now. Reading on J8", lo, hi)
    t.dout(7, False)
    measure("B6.6", "J8 off again", "Pin 7 LOW again. Reading on J8", -0.5, 3.0)


def b7_trigout(t):
    out("\n── B7 Trigger out J9 (pin 2 -> IC3 at 5 V -> 47R) ──")
    out(f"  IC3 {'74LVC1G14, inverting' if TRIGOUT_INVERT else '74LVC1G17'} (TRIGOUT_INVERT = {TRIGOUT_INVERT}, as the firmware)")
    pause("Meter or scope on J9 (BNC centre)")
    t.dout(2, TRIGOUT_INVERT)
    measure("B7.1", "J9 low", f"Pin 2 {'HIGH' if TRIGOUT_INVERT else 'LOW'}. Reading on J9", -0.1, 0.4)
    t.dout(2, not TRIGOUT_INVERT)
    measure("B7.2", "J9 high", f"Pin 2 {'LOW' if TRIGOUT_INVERT else 'HIGH'}. Reading on J9", 4.5, 5.25)
    t.dout(2, TRIGOUT_INVERT)


def b8_trigin(t):
    out("\n── B8 Trigger in J10 and Pulse in J11 ──")
    out("  J10: 1.2k series, 3.3k to GND at pin 3. 5 V in gives 3.67 V at the pin,")
    out("  above the Teensy 4.0 3.6 V limit: use 3.3 V logic (2.4 V at the pin) for now.")
    _, v = t.cmd("DIN,3")
    check("B8.1", "J10 open: pin 3 LOW", v == "LOW", v)
    pause("Apply 3.3 V to J10 (centre +) and leave it on")
    _, v = t.cmd("DIN,3")
    check("B8.2", "J10 at 3.3 V: pin 3 HIGH", v == "HIGH", v)
    pause("Remove the 3.3 V from J10")
    _, v = t.cmd("DIN,3")
    check("B8.3", "J10 removed: pin 3 LOW", v == "LOW", v)
    out("  J11: 10k to GND, 1k to JP2 pin 1. Schematic: JP2 pin 2 = D2IN, pin 3 = Teensy pin 4.")
    out("  Check on the board which JP2 position connects J11 to pin 4 (VERIFY).")
    if not prompt("Is JP2 set so J11 reaches pin 4? [y = test J11, n = skip]").lower().startswith("y"):
        report("B8.4", "Pulse in J11 -> pin 4", "SKIP", "operator skipped")
        return
    _, v = t.cmd("DIN,4")
    check("B8.4", "J11 open: pin 4 LOW", v == "LOW", v)
    pause("Apply 3.3 V to J11 (not 5 V: 1k straight into the pin)")
    _, v = t.cmd("DIN,4")
    check("B8.5", "J11 at 3.3 V: pin 4 HIGH", v == "HIGH", v)
    pause("Remove the 3.3 V from J11 and put JP2 back as it was")


def b9_psport(t):
    out("\n── B9 PS port J15 (isolated side, reference GNDA = J15 pin 8) ──")
    t.dout(15, False)
    ask("B9.1", "J15 jack LEDs on with pin 15 low", "J15 RJ45 jack LEDs now ON?")
    t.dout(15, True)
    ask("B9.2", "J15 jack LEDs off with pin 15 high", "J15 RJ45 jack LEDs now OFF?")
    pause("Meter (DC V) from J15 pin 5 (+) to J15 pin 6 (-). A cable breakout helps")
    t.dout(17, False)
    t.dout(16, True)                             # D2DIR transmit
    v0 = number("B9.3", "D2 driver, D2OUT low", "Pin 16 HIGH (transmit), pin 17 LOW. Reading J15.5 - J15.6 (V)")
    t.dout(17, True)
    v1 = number("B9.4", "D2 driver, D2OUT high", "Pin 17 HIGH. Reading J15.5 - J15.6 (V)")
    if v0 is None or v1 is None:
        report("B9.4", "D2 driver: polarity flips, 0.25 - 0.8 V each way", "SKIP", "a reading was skipped")
    else:
        check("B9.4", "D2 driver: polarity flips, 0.25 - 0.8 V each way",
              (v0 > 0) != (v1 > 0) and all(0.25 <= abs(x) <= 0.8 for x in (v0, v1)), f"{v0:g} V, {v1:g} V")
    t.dout(17, False)
    t.dout(16, False)                            # back to receive, as at power-up
    measure("B9.5", "D2 driver off (receive)", "Pin 16 LOW (receive). Reading J15.5 - J15.6 (driver off, near 0)", -0.2, 0.2)


def b10_button(t):
    out("\n── B10 Mode button S1 and enable sequence ──")
    t.cmd("CLRFAULT")
    _, v = t.cmd("DIN,5")
    check("B10.1", "S1 released: pin 5 HIGH", v == "HIGH", v)
    pause("Press and HOLD the Mode button, then press Enter (still holding)")
    _, v = t.cmd("DIN,5")
    check("B10.2", "S1 pressed: pin 5 LOW", v == "LOW", v)
    out("  >>> Release the button now and watch the RF ON LED (waiting up to 15 s)")
    ok = wait_enabled(t, True, 15)
    check("B10.3", "release enables the system", ok, t.val("GFMENA"))
    ask("B10.4", "RF ON flashed 3 times, then stayed on", "Did RF ON flash 3 times and then stay on?")
    r = t.reg("79")
    check("B10.5", "PSENA (I/O5) on while enabled", r is not None and bool(r & 0x20), f"{r:#06x}" if r is not None else "no reply")
    measure("B10.6", "PSENA at IC11 I/O5", "Meter on IC11 I/O5 (R43, IC11 end) to GND; Q7 base load pulls it down", 1.5, 3.4)
    out("  >>> Press and release the Mode button again (waiting up to 15 s)")
    ok = wait_enabled(t, False, 15)
    check("B10.7", "second press disables", ok, t.val("GFMENA"))
    r = t.reg("79")
    check("B10.8", "PSENA off after disable", r is not None and not (r & 0x20), f"{r:#06x}" if r is not None else "no reply")
    measure("B10.9", "PSENA at IC11 I/O5 off", "Meter on IC11 I/O5 (R43) again", -0.1, 0.3)


def b11_fetport(t):
    out("\n── B11 FET port J14: waveform and status LEDs (reference GNDA = J14 pin 8) ──")
    t.cmd("SFREQ,10000")
    t.cmd("SDUTY,33")
    ask("B11.1", "J14 jack LEDs off while disabled", "J14 RJ45 jack LEDs OFF?")
    pause("Scope: ch1 J14 pin 5, ch2 J14 pin 6, both to GNDA (J14 pin 8); or a differential probe across 5-6")
    if not enable(t, True):
        report("B11.2", "enable", "FAIL", t.val("GFAULT"))
        return
    ask("B11.2", "J14 jack LEDs on while enabled", "J14 RJ45 jack LEDs now ON?")
    ask("B11.3", "J14 pair 10 kHz, 33 % duty",
        "Pins 5 / 6 complementary square waves at 10 kHz, one of them high 33 % of the period"
        " (M-LVDS, ~0.5 V differential)? Note which pin is high for 33 %")
    t.cmd("SFREQ,100000")
    t.cmd("SDUTY,10")
    ask("B11.4", "J14 pair 100 kHz, 10 % duty", "Now 100 kHz, 10 %? Edges clean, no ringing over ~30 %?")
    enable(t, False)
    ask("B11.5", "J14 static and LEDs off when disabled", "Waveform stopped and J14 LEDs OFF?")
    t.cmd("SFREQ,10000")
    t.cmd("SDUTY,33")


def b12_dacs(t):
    out("\n── B12 CV / Bias DACs (IC12 / IC13 IN pads, HVAMPs not fitted) ──")
    out("  IN = coarse DAC via 100R + fine DAC via 15k. Expected volts are worked out")
    out("  from the DAC registers read back from IC11; counts from the GCBCAL fit.")
    t.cmd("SCVMODE,SE")
    t.cmd("SREVCVB,FALSE")
    t.cmd("SCV,0")
    t.cmd("SBIAS,0")
    if not enable(t, True):
        report("B12.0", "enable", "FAIL", t.val("GFAULT"))
        return
    for name, setcmd, calname, coarse, fine, pad, tid in (
            ("CV", "SCV", "CV,D", 0, 6, "IC12 IN", "B12.C"), ("Bias", "SBIAS", "BIAS,D", 2, 7, "IC13 IN", "B12.B")):
        m_b = cal(t, calname)
        pause(f"Meter on the {pad} pad (junction of R44/R46 for CV, R45/R47 for Bias) to GND")
        pts = []
        for i, v in enumerate((-200, -100, 0, 100, 200)):
            t.cmd(f"{setcmd},{v}")
            time.sleep(0.3)
            code, vin = dac_volts(t, coarse, fine)
            want = int(v * m_b[0] + m_b[1]) >> 4 if m_b else None
            check(f"{tid}{i}r", f"{name} {v:+} V: DAC register", code is not None and want is not None and abs(code - want) <= 1,
                  f"{code} counts, expect {want}")
            if vin is None:
                continue
            lo, hi = round(vin - 0.015, 3), round(vin + 0.015, 3)
            got = measure(f"{tid}{i}", f"{name} {v:+} V at {pad}", f"{name} set to {v:+} V.", lo, hi)
            if got is not None and lo <= got <= hi:
                pts.append((v, got))
        if len(pts) >= 2:
            (v0, g0), (v1, g1) = pts[0], pts[-1]
            out(f"  {name}: {(g1 - g0) / (v1 - v0) * 1000:.3f} mV per volt set (nominal {m_b[0] * 2.5 / 65.536:.3f})")
        t.cmd(f"{setcmd},0")

    out("\n  DIFF mode: CV amp = Bias + CV/2, Bias amp = Bias - CV/2 (register checks)")
    t.cmd("SCVMODE,DIFF")
    t.cmd("SBIAS,50")
    t.cmd("SCV,100")
    time.sleep(0.3)
    cvc, bc = cal(t, "CV,D"), cal(t, "BIAS,D")
    for tid, ch, fine, cc, want_v in (("B12.D1", 0, 6, cvc, 100), ("B12.D2", 2, 7, bc, 0)):
        code, _ = dac_volts(t, ch, fine)
        want = int(want_v * cc[0] + cc[1]) >> 4 if cc else None
        check(tid, f"DIFF CV 100 Bias 50: amp on I/O{ch} = {want_v} V", code is not None and want is not None and abs(code - want) <= 1,
              f"{code} counts, expect {want}")
    t.cmd("SCVMODE,SE")
    t.cmd("SBIAS,0")

    out("\n  REVCVB: CV goes to the Bias amp (IC13) (register check)")
    t.cmd("SREVCVB,TRUE")
    t.cmd("SCV,100")
    time.sleep(0.3)
    code, _ = dac_volts(t, 2, 7)
    want = int(100 * bc[0] + bc[1]) >> 4 if bc else None
    check("B12.R1", "REVCVB: CV 100 on I/O2 (IC13)", code is not None and want is not None and abs(code - want) <= 1,
          f"{code} counts, expect {want}")
    t.cmd("SREVCVB,FALSE")
    t.cmd("SCV,0")
    enable(t, False)


def b13_monitors(t):
    out("\n── B13 CV / Bias monitor ADCs (IC12 / IC13 MON pads -> 10k -> I/O1 / I/O3) ──")
    out("  Feed each MON pad from a 0 - 2.5 V source (a bench supply, or jumper it to the")
    out("  IN pad of the same amp and set CV / Bias). Never above 2.5 V.")
    t.cmd("SCVMODE,SE")
    t.cmd("SREVCVB,FALSE")
    for name, getcmd, calname, pad in (("CV", "GCVV", "CV,A", "IC12 MON"), ("Bias", "GBIASV", "BIAS,A", "IC13 MON")):
        m_b = cal(t, calname)
        for i, hint in enumerate(("about 0.75 V", "about 1.75 V")):
            a = prompt(f"Apply {hint} to the {pad} pad, measure it there and type the reading in V (Enter = skip):")
            if not a:
                report(f"B13.{name[0]}{i}", f"{name} monitor ({hint})", "SKIP", "operator skipped")
                continue
            try:
                vm = float(a)
            except ValueError:
                report(f"B13.{name[0]}{i}", f"{name} monitor ({hint})", "FAIL", f"not a number: {a}")
                continue
            time.sleep(1.5)                      # monitor filter, 0.1 per 25 mS tick
            try:
                g = float(t.val(getcmd))
            except ValueError:
                g = None
            want = (vm * 65536 / 2.5 - m_b[1]) / m_b[0] if m_b else None
            check(f"B13.{name[0]}{i}", f"{name} monitor ({hint})",
                  g is not None and want is not None and abs(g - want) <= 3.0,
                  f"{getcmd} {g}, expect {want:.1f} from {vm:g} V" if want is not None else "no cal")
    pause("Remove the monitor connections")


def b14_fault(t):
    out("\n── B14 Fault indication ──")
    t.cmd("CLRFAULT")
    t.cmd("SMTYPE,0,FET")
    t.cmd("SMADDR,0,19")
    pause("Watch the STATUS LED and listen for the buzzer (J12); the fault comes ~1 s after this")
    t.cmd("SFMENA,TRUE")
    time.sleep(2.0)
    _, v = t.cmd("GFAULT")
    check("B14.1", "fault latched for absent FET0", "not responding" in v, v)
    ask("B14.2", "STATUS LED on, buzzer ~0.5 s", "STATUS LED on and buzzer sounded ~0.5 s?")
    t.cmd("CLRFAULT")
    t.cmd("SMTYPE,0,NONE")
    ask("B14.3", "STATUS LED off after CLRFAULT", "STATUS LED now OFF?")


def restore(t):
    t.cmd("SFMENA,FALSE")
    for pin, high in ((0, True), (1, True), (11, False), (12, False), (7, False), (8, False),
                      (2, TRIGOUT_INVERT), (15, True), (16, False), (17, False)):
        t.dout(pin, high)
    t.cmd("CLRFAULT")
    t.cmd("RESTORE")
    t.cmd("SFMENA,FALSE")


SECTIONS = ["B1", "B2", "B3", "B4", "B5", "B6", "B7", "B8", "B9", "B10", "B11", "B12", "B13", "B14"]


def main():
    global logf
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port", help="serial port (default: auto-detect)")
    ap.add_argument("--only", help="comma-separated sections, e.g. B3,B12")
    ap.add_argument("--log", default="controller_board_test.log", help="log file")
    args = ap.parse_args()
    only = [s.strip().upper() for s in args.only.split(",")] if args.only else SECTIONS
    logf = open(args.log, "w")
    port = args.port or find_port()
    t = Teensy(port)
    _, ver = t.cmd("GVER")
    out(f"Controller board test, {time.strftime('%Y-%m-%d %H:%M')}, {port}, {ver}")
    out(f"Sections: {','.join(only)}   log: {args.log}")

    a = prompt("Confirm: NO +-250 V converter (DCDC2), NO HVAMP-250 (IC12, IC13), no modules or cables on J14/J15"
               " except a breakout. [y/n]")
    if not a.lower().startswith("y"):
        sys.exit("Stopped: this test assumes no high-voltage parts are fitted.")

    t.cmd("SFMENA,FALSE")
    t.cmd("CLRFAULT")
    vin = None
    try:
        for s in only:
            if s == "B1": b1_ic11(t)
            elif s == "B2": vin = b2_rails(t)
            elif s == "B3": b3_leds(t)
            elif s == "B4": b4_buzzer(t)
            elif s == "B5": b5_rflight(t)
            elif s == "B6": b6_aux(t, vin)
            elif s == "B7": b7_trigout(t)
            elif s == "B8": b8_trigin(t)
            elif s == "B9": b9_psport(t)
            elif s == "B10": b10_button(t)
            elif s == "B11": b11_fetport(t)
            elif s == "B12": b12_dacs(t)
            elif s == "B13": b13_monitors(t)
            elif s == "B14": b14_fault(t)
            else: out(f"Unknown section {s}")
    except KeyboardInterrupt:
        out("\nInterrupted.")
    finally:
        restore(t)

    n = {s: sum(1 for r in results if r[2] == s) for s in ("PASS", "FAIL", "SKIP")}
    out(f"\nRESULT: {n['PASS']} passed, {n['FAIL']} failed, {n['SKIP']} skipped")
    for tid, name, s, d in results:
        if s == "FAIL":
            out(f"  FAILED {tid} {name}  ({d})")
    logf.close()
    sys.exit(1 if n["FAIL"] else 0)


if __name__ == "__main__":
    main()
