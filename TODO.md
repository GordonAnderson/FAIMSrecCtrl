# FAIMSrecCtrl — TODO

The one list of open work. The sources mark unconfirmed items with `VERIFY`;
each one is listed here too. Bench steps that settle them are in
[docs/Bringup.md](docs/Bringup.md).

## Now

- [ ] Push FAIMSrecCtrl (`main` is ahead of origin) and GAACE_Core (include
      case fix). After pushing GAACE_Core, `pio pkg update` in FAIMSrecCtrl so
      PlatformIO pulls the fix.
- [ ] Bare Teensy 4.0 test — automatic checks pass (2026-12-05); manual
      checks still to do. See the next section.
- [ ] KiCad ERC / DRC on I2CxlateR1.0 before ordering boards.
- [ ] Controller board test (stage 1) — run 1 and retest 2026-12-09.
      Open: +-5 V iso loaded (HVAMPs fitted). See "Controller board test".

## Bare Teensy 4.0 test (Bringup.md stage 0)

Written so Claude Code in this PlatformIO project can run it and record the
results here.

**Setup:** a bare Teensy 4.0 on USB, nothing else wired. On the Mac:
`pip3 install pyserial` if `python3 -c "import serial"` fails.

**Procedure**
1. `pio run` — must build with no errors. Record the RAM/flash summary line.
2. `pio run -t upload`. If the upload waits for the board, ask Gordon to press
   the Teensy's program button. After upload the Teensy re-enumerates; wait
   ~3 s. First boot resets settings to defaults (new `SIGNATURE`) — expected.
3. `pio device list` — the Teensy shows as `/dev/cu.usbmodem…` (USB VID 16C0).
   Don't keep a `pio device monitor` open; the test needs the port.
4. `python3 tools/bare_teensy_test.py` (auto-detects the port; `--port` if
   several Teensys are connected). Runs in ~30 s, no human needed. Steps that
   need a jumper, power cycle or scope print `SKIP`.
5. Paste the full output under **Results** below, tick each row in the
   table that passed, and for each `FAIL` add a line under **Findings** with
   the check id, what was printed, and the likely cause in the source.
6. Manual checks (T3.4, T4.6, T5.6–T5.10, T6.x) need Gordon at the bench:
   he runs `python3 tools/bare_teensy_test.py --manual` in a terminal (it
   pauses for the jumper, the power cycle and the scope). Record those too.
7. Fixing failures: one small commit per fix, rebuild and re-run the test,
   update this section. Do not push — Gordon pushes. Do not change
   `SIGNATURE` or the `Data` layout without saying so in the commit message.

**What the checks cover** (ids match the script output)

| Id | Check | Auto | Passed |
|---|---|---|---|
| T1.1–T1.3 | `GVER`, unknown command NAKs, round trip < 50 mS | yes | [x] |
| T2.1–T2.3 | `GI2CSTAT`: 6 fields, SDA/SCL high (Wire's internal 22k pull-ups), 100 kHz default | yes | [x] |
| T2.4–T2.5 | `I2CSCAN`: no devices, < 2 s | yes | [x] |
| T2.6 | `GMODS`: IC11 NOT FOUND | yes | [x] |
| T2.7 | `I2CRESET` on an idle bus: OK | yes | [x] |
| T2.8–T2.10 | `I2CRD` to absent device NAKs; `I2CWR` to ptr 09 refused; `SI2CCLK,250` refused | yes | [x] |
| T2.11–T2.12 | 400 kHz takes effect, scan still clean | yes | [x] |
| T3.1–T3.3 | `SAVE`, change, `RESTORE` brings values back | yes | [x] |
| T3.4 | Settings survive a USB power cycle | manual | [ ] |
| T4.1–T4.5 | Port configured but absent → enable faults "not responding", system off, enable refused while latched; `SMADDR` = IC11 address refused | yes | [x] |
| T4.6 | Status LED (pin 1) low, buzzer (pin 11) 0.5 s pulse on fault | manual | [ ] |
| T4.7 | `CLRFAULT` | yes | [x] |
| T5.1–T5.5 | Enable/disable with no modules, no fault; `SFREQ`/`SDUTY` limits | yes | [x] |
| T5.6–T5.10 | Pin 23 at 1 k/50 %, 10 k/33 %, 100 k/10 %, 100 k/90 %; low when off; pin 22 high | manual (scope) | [ ] |
| T6.1–T6.6 | Pin 18 jumpered to GND: SDA low, auto recovery ~1/s, `I2CRESET` FAILED, commands still work, scan reports it; jumper removed → recovers | manual (jumper) | [ ] |

Notes for interpreting results:
- On a bare Teensy every I2C transfer NACKs immediately; nothing should take
  long. A slow `I2CSCAN` (T2.5) means transfers are hitting the Wire
  library's 16 mS busy-bus timeout — suspect the line levels.
- T5.1 relies on enable being allowed without IC11 (decided: it stays allowed).
- The script leaves the Teensy at defaults with settings saved.

**Results**

2026-12-05, bare Teensy 4.0 (USB serial 16937360), automatic mode, after the
two fixes below. Build: FLASH code 96056 / data 49336, RAM1 free 366720,
RAM2 free 511872; no warnings.

Re-run 2026-12-05 at d30b9da (after the RESCAN and enable-flash changes):
same result, 29 passed, 0 failed, 4 skipped; T1.3 25.4 mS. Build: FLASH code
96120 / data 49336, no warnings.

```
PASS  T1.1  GVER answers with FAIMSrecCtrl  (FAIMSrecCtrl, version 0.1 Dec 3, 2026)
PASS  T1.2  unknown command NAKs
PASS  T1.3  command round trip < 50 mS (idle)  (25.2 mS incl. 20 mS quiet time)
PASS  T2.1  GI2CSTAT returns 6 fields  (100,1,1,0,0,OK)
PASS  T2.2  SDA and SCL high  (100,1,1,0,0,OK)
PASS  T2.3  default bus clock 100 kHz  (100,1,1,0,0,OK)
PASS  T2.4  I2CSCAN finds no devices  (Bus 100 kHz, SDA high, SCL high | No devices answered)
PASS  T2.5  I2CSCAN completes in < 2 s  (0.32 s)
PASS  T2.6  GMODS reports IC11 not found
PASS  T2.7  I2CRESET on an idle bus reports OK  (OK)
PASS  T2.8  I2CRD to an absent device NAKs
PASS  T2.9  I2CWR to GPIO output register refused
PASS  T2.10 SI2CCLK rejects 250
PASS  T2.11 SI2CCLK,400 takes effect  (400)
PASS  T2.12 I2CSCAN at 400 kHz still clean
PASS  T3.1  SAVE ACKs
PASS  T3.2  RESTORE ACKs
PASS  T3.3  RESTORE brings back saved clock and name  (400, BenchTest)
SKIP  T3.4  settings survive a power cycle  (needs --manual)
PASS  T4.1  SMTYPE / SMADDR accepted
PASS  T4.2  SMADDR equal to IC11 address refused
PASS  T4.3  fault latched for missing module  (Port 0 (FET0) not responding)
PASS  T4.4  system disabled by the fault  (FALSE)
PASS  T4.5  enable refused while fault latched
SKIP  T4.6  status LED / buzzer on fault  (needs --manual and a scope or LEDs)
PASS  T4.7  fault cleared  (NONE)
PASS  T5.1  enable completes with no modules configured  (TRUE)
PASS  T5.2  no fault while running with no modules  (NONE)
PASS  T5.3  disable  (FALSE)
PASS  T5.4  SFREQ below 1000 refused
PASS  T5.5  SDUTY 100 refused
SKIP  T5.6  pin 23 waveform frequency / duty  (needs --manual and a scope)
SKIP  T6    stuck-bus recovery  (needs --manual and a jumper)

RESULT: 29 passed, 0 failed, 4 skipped
```

Manual checks (T3.4, T4.6, T5.6–T5.10, T6.x): not run yet — Gordon at the
bench with `--manual`.

**Findings**

First run: 27 passed, 2 failed.
- **T2.2 FAIL** `100,0,0,0,11,OK`: SDA/SCL read 0 on an idle, pulled-up bus,
  and the recovery count climbed ~1/s. `i2cSDA()`/`i2cSCL()` read the GPIO
  input register while the pins are muxed to LPI2C, assuming SION makes the
  pad readable. A probe sketch showed GPIO1_PSR and GPIO6_PSR both read 0 in
  that state (lines read 1 as GPIO). So `i2cService()` saw a stuck bus every
  tick and ran `i2cRecover()` once a second — with modules attached that would
  reset LPI2C and the hub every second. Fixed: read by switching the pin to
  GPIO input for ~100 nS and restoring Wire's mux (probe: LPI2C MSR unchanged,
  no busy-bus wait on the next transfer). Low-level detection through this
  path is still to be confirmed by T6 (jumper).
- **T1.3 FAIL** 107 mS: a test-script artifact. `read(256)` with a 50 mS
  timeout always waits the full timeout, so each command cost ≥ 100 mS.
  Fixed in the script (read what is waiting); firmware round trip is ~5 mS.
- Upload: `teensy-cli` often reports "error writing to Teensy" on the first
  attempt and succeeds on the retry.
- The system Python on the Mac has the unrelated `serial` package, not
  pyserial (`import serial` works but `serial.tools` is missing). Run the
  script with `~/.platformio/penv/bin/python`, which has pyserial 3.5.

## Controller board test (Bringup.md stage 1)

`tools/controller_board_test.py`: interactive, for a controller board with
the Teensy fitted and no DCDC2 (+-250 V), no HVAMP-250s (IC12, IC13), no
modules. Sections B1-B14 are listed in the script header. Log goes to
`controller_board_test.log` (git-ignored).

**Run 1, 2026-12-09**, firmware bf802f2: 60 passed, 24 failed, 1 skipped.
Passed: IC11 found and configured (B1), 24 / 12 / 5 / 3.3 / 2.5 V rails,
buzzer J12, RF ON light J13, aux 24 V J7 / J8, Trig in J10, J15 jack LEDs,
FET port waveform on J14 at 10 kHz / 33 % and 100 kHz / 10 %, CV and Bias
DACs at the IC12 / IC13 IN pads within 15 mV at -200..+200 V (one CV point
excepted, below), DIFF mode, fault latched for an absent module.

Findings:
- **B2.6 isolated "+3V3" is 5 V.** DC2 is an NME 5 V part; SN65MLVD204
  (IC14, IC15) is 3.0-3.6 V, 4 V abs max. Gordon fitting a 3.3 V converter.
- **B3, B10.4, B14.2 RF ON / STATUS LEDs not visible.** Anodes on 3.3 V
  through 10k (R19, R18): ~0.13 mA. Gordon changing them to 330R.
- **B2.7 / B2.8 +-5 V iso reads +5.9 / -6.0 V** with no HVAMPs fitted
  (unregulated, unloaded). DC3 is labelled "24V in" but fed from 12 V:
  confirm the fitted part. Recheck loaded.
- **B12.R1 REVCVB did not swap the amps** until CV or Bias changed.
  Fixed in cbf667e (both amps rewritten when RevCVbias changes). Confirmed
  2026-12-09: CV +100 moves to I/O2 (0xAEC) and back.
- **B13 monitors stuck near -262 V: test connection, not a fault.** The
  voltage was on the wrong pad. With IN-to-MON jumpers on IC12 / IC13
  (2026-12-09): CV -100 reads -101.0, Bias +100 reads +102.0, 0 reads
  +0.6 (default cal constants; CALCV / CALBIAS with the HVAMPs fitted).
  The IC11 ADC also reads its own DAC pin I/O0 within 5 counts.
- Rework 2026-12-09: DC2 changed to a 3.3 V part, R18 / R19 to 330R.

**Retest 2026-12-09** (failed checks only, driven by Claude, after the
rework and cbf667e):
- B2.6 isolated +3V3: 3.46 V on J14 pin 7 to pin 8. Pass (near the
  SN65MLVD204 3.6 V limit with no load; recheck with modules).
- B3 RF ON / STATUS LEDs: on with pins 0 / 1 low, off with them high. Pass.
- B12.C0 CV -200 V at IC12 IN: 0.32 V. Pass (run 1 was a meter slip).
- B10 Mode button: release enabled after 0.85 s (3 flashes, RF ON stays
  on, PSENA 0x20); second press disabled (PSENA 0). Pass (run 1 was prompt
  timing).
- B14 fault: STATUS LED on while latched, J12 12 V pulse ~0.5 s on the
  scope. Pass.
- B7 Trig out J9: inverted because IC3 is a 74LVC1G14 (marked C14), not
  the 1G17 in the schematic. Firmware now inverts (`TRIGOUT_INVERT`, default
  true, FAIMSrecCtrl.h). Confirmed: J9 idles at 0 V and a CV `TOGGLE`
  switches it 0 / 5 V every second. Pass.
- B8.5 Pulse in J11: JP2 was on 2-3, which joins D2IN (IC8 OUTD) to
  pin 4; J11 is on pin 1, so no single jumper reaches pin 4 (1-2 would tie
  J11 onto IC8's output). With a wire from JP2 pin 1 to pin 3 (middle open):
  3.3 V on J11 -> pin 4 HIGH, open -> LOW. The J11 input works. With 2-3,
  pin 4 reads LOW with no module (receiver failsafe). JP2 put back on 2-3.
- B9.3 / B9.4 D2 line driver, J15 pin 5 to pin 6, JP4 (R27 termination)
  not fitted: D2OUT low -2.5 V, high +2.5 V (pin 5 positive for D2OUT
  high). Polarity pass; the large swing is the unterminated current-mode
  driver. Receive (pin 16 low): ~0 V (run 1). With JP4 fitted (R27 across
  the pair, assumed 100R): -1.1 / +1.1 V. Pass: 0.48-0.65 V is specified
  into 50R (both ends terminated); one 100R end doubles it. Expect ~0.55 V
  with a module's termination on the far end.
- Not retested: B2.7 / B2.8 (+-5 V iso, needs the HVAMPs as load).
- **B7 Trig out J9 inverted**: 5 V with pin 2 low, 0 V with it high. Check
  the IC3 marking (1G17 expected; a 1G14 inverts) and remeasure.
- **B8.5 Pulse in J11 does not reach pin 4.** Schematic JP2: pin 1 = J11,
  pin 2 (middle) = D2IN, pin 3 = Teensy pin 4, so no single jumper joins
  J11 to pin 4. Confirm on the board.
- **B10 Mode button**: pin 5 reads correctly and the button did enable the
  system, but late against the prompts; likely prompt timing (the script
  now waits for the change instead of Enter). Retest.
- **B12.C0 CV -200 V read 0 V**; the other nine CV / Bias points passed.
  Probably a meter slip; retest.
- **B9.3 / B9.4 D2 line driver**: low reading skipped, high read 2.5 V
  (expect ~0.5 V differential, pin 5 to pin 6). Retest after the DC2 change.
- J10: 5 V in gives 3.67 V at pin 3 (1.2k / 3.3k), over the Teensy 4.0
  3.6 V limit. J11: 1k straight into pin 4 (via JP2). Consider for the
  respin.

## PS module link test (2026-12-14)

PS module cabled straight to J15 (no translator). Its AD5593R never
answered (`I2CSCAN` showed only IC11 at 0x11). Fixed by two changes; with
both, it answers at **0x10** and reads back power-up defaults (`74`/`75`/
`78`/`7B` = `0000`, DAC readback `50` = `8000`, `51` = `9000`). IC11 at
0x11 still reads its correct config, so no clash.

- **dI2C SDA termination bias reversed** (schematic error, all boards).
  Measured at the PS module, idle, jumpers as drawn: DSDAM 1.85 V, DSDAP
  1.58 V, but DSCLP 1.85 V, DSCLM 1.58 V. The SDA pair idles at logic low,
  so the far PCA9615 never sees an idle bus and passes nothing (signal on
  IC8's differential side, nothing on its SDA / SCL side). The netlists
  show the same wiring on every board: the SDA header joins DSDAM to the
  +3V3 bias resistor and DSDAP to the GNDA one; the SCL header is the right
  way round.
  R1.0 rework: on the SDA termination header, no jumpers; wire pin 1
  (DSDAM) to pin 4 and pin 3 (DSDAP) to pin 2. Done on controller JP5 and
  PS module JP2. Needed too on FET module JP3 and translator JP1 / JP3.
- **PS module address strap changed to 0x10.** As built (0x11) it clashes
  with IC11 on an untranslated cable.
- **Vprog / Iprog drive (IC4 / IC5, OP1177, gain 2): pass.** Raw writes
  with the system off: reference on (`0B` = `0200`), I/O0 and I/O1 as DACs
  (`05` = `0003`), GPIO config left at `0000` so the UltraVolt ENABLE (I/O4)
  stayed undriven and pulled low. DAC 0 / 1.0 / 2.0 V gave 0 / 2.00 / 4.00 V
  at both op-amp outputs (into RADJ and IPROG). DACs left at 0.
- **Voltage monitor is I/O3, not I/O2** (Modules.h had them swapped; fixed).
  RADJ (pin 6) looped to EOUT_MON (pin 14), UltraVolt not fitted. Vprog 0 /
  2.0 / 4.0 V read 0 / 0.636 / 1.273 V on I/O3 (expected x 47k/147k: 0 /
  0.639 / 1.279 V); I/O2 stayed at 0. The R20 / R18 divider checks out.
- **Current monitor is I/O2.** IPROG (pin 13) looped to IOUT_MON (pin 3).
  Iprog 0 / 1.0 / 2.0 / 2.5 V read 0.002 / 0.906 / 1.813 / 2.269 V on I/O2
  (expected x 100k/110k: 0 / 0.909 / 1.818 / 2.273 V); I/O3 stayed at 0.
  The R19 / R17 divider checks out. At full scale (EOUT_MON 5 V, 62 mA =
  ~1.19 V IOUT_MON) the ADC sees 1.60 V and 1.08 V, inside its 2.5 V range.
- **Enable and status LED: pass.** New firmware (monitor channels swapped),
  `SMTYPE,0,PS`, `SMADDR,0,10`, `SPSV,0,0`, `RESCAN`: port 0 ready, config
  readback `000C / 0003 / 0030 / 0200` as in Bringup.md, DAC1 at full scale
  (`9FFF`). Not saved. `SFMENA,TRUE` for ~20 s, twice: DC/DC2 pin 4
  (ENABLE) 0 -> 5 V while enabled and back to 0 on `SFMENA,FALSE`; RJ45
  status LED on while enabled (active low, as assumed); no fault. Remove the
  IPROG-IOUT_MON loop first: Iprog full scale reads ~62 mA and would trip.
- **Status LED on while disabled.** Setting up a port wrote all module
  outputs to 0, and the PS status LED is active low, so the jack LED came
  on at `RESCAN` with the system off. Fixed in `configPort` (LED bit high);
  confirmed 2026-12-15: the LED stays off until enable.
- **BLINK LED (link indicator): IC6 is the wrong part.** The LED is driven
  by the J15 D2 line: controller pin 17 -> IC15 -> cable 5/6 -> IC9 R ->
  IC6 channel D (reverse) -> LED cathode, on while D2 is low. Firmware now
  transmits on D2 and flashes it at 1 Hz while every PS port is linked
  (`psLinkLed`, Modules.cpp); `DIN,17` shows it toggling. The LED stayed
  dark and IC9 R (pin 1) showed contention: the PS BOM has IC6 as
  ISO7740DWR (4 forward, 0 reverse), so channel D drives against IC9 R and
  the LED side is an input. Controller and FET module use ISO7741DWR
  (3 / 1), which matches the ISO7241 symbol. R1.0 rework: replace PS IC6
  with ISO7741DWR (pin compatible).
  **2026-12-15, IC6 swapped to ISO7741DWR: pass.** BLINK flashes at 1 Hz
  with the module on J15 (on J14 it stays on solid: I2C still links, but
  J14 carries D1, not D2). Pull the J15 cable: it stops; plug back in: it
  flashes again within about a second.

## Needs bench measurements

- [ ] **I2C at 400 kHz** through ISO1540 → PCA9615 → cable → LTC4316 →
      PCA9615, one and two modules per chain. Default is 100 kHz until then
      (`SI2CCLK`).
- [ ] **Strap resistors** on the built boards: R3/R4 on the modules, R40/R41
      on the controller.
- [ ] **PS monitor scaling.** Run `CALPSV` / `CALPSI` on every supply; the
      scalings are placeholders until then. (Channels settled 2026-12-14:
      I/O3 = voltage, I/O2 = current; see "PS module link test".)
- [ ] **Power check constants** `FIXEDPWR` / `ERRPWR` (Protection.cpp) are 4.x
      values for a 10 W supply. Set from measured driver power against
      `LoadC·Vpp²·f`. Expect nuisance trips until then.
- [ ] **Peak polarity**: `GDRV` assumes high for Duty % of the period
      (+peak = Vpp·(1−D)). Confirm on a scope, normal and inverted driver
      (Modules.cpp).
- [ ] **FET module IC4 delay line supply.** BOM part DS1100Z-75+ (5 V
      family, as far as known; the 3.3 V part is DS1100L) runs from the
      module 3.3 V rail (NCP1117-3.3). Check the datasheet, and scope the
      gate-drive timing / non-overlap at 1 kHz and 100 kHz. Before the FET
      test: strap to 0x10 (R3 off, R4 on), rewire JP3 SDA bias, RTD
      resistor (~1.1k) on J5.
- [ ] **Waveform polarity** through the M-LVDS path (`WAVEFORM_INVERT`,
      Waveform.cpp).
- [ ] **RJ45 status LED polarity** on the FET module, assumed active low
      (Modules.h). PS module confirmed active low 2026-12-14.
- [ ] **TL331 hardware trip**: how much it chatters near the threshold;
      whether `HWTRIP_MARGIN` (5 °C) is enough.
- [ ] **Analog flow sensor**: volts at no flow / normal flow → `SFETFL`.
- [ ] **Enable sequencing** waveform → FET → PS → CV/Bias, and disable in
      reverse (Modules.cpp, FAIMSrecCtrl.cpp).
- [ ] **Aux 24 V outputs** (pins 7/8): when to switch them on. Held off now.
- [ ] **Pulse In / D2IN** (pin 4, JP2). The PS-port D2 line now transmits
      (BLINK link LED, 2026-12-14), so D2IN has nothing to receive; pin 4 is
      only useful as Pulse In (JP2 pin 1 to 3 on R1.0).

## Firmware gaps (no hardware needed)

- [ ] `I2CRD` / `I2CWR` in hub mode go to whatever channel is selected. Add a
      channel argument if the hub is ever built.
- [ ] Script slot persistence (reuse USBrepeater's LittleFS_Program code).
- [ ] **Settings space is nearly full.** `Data` is 1064 of the 1080 bytes of
      Teensy 4.0 EEPROM emulation (`static_assert` catches overflow). One more
      4-byte field per port won't fit. Before adding settings: move to
      LittleFS_Program (USBrepeater has the code), or trim `PortConfig`
      (e.g. drop unused `dac[1]` on FET ports via a union). `HUB_CHANNELS=16`
      needs 1992 bytes.

## Hardware respin items

- [ ] **All boards: dI2C SDA termination bias reversed.** DSDAP must go to
      the +3V3 bias resistor and DSDAM to the GNDA one, as SCL already does.
      Controller JP5 (R28 / R30), PS module JP2 (R28 / R30), FET module JP3
      (R34 / R36), translator JP1 (R3 / R5) and JP3 (R11 / R13). Found
      2026-12-14 (see "PS module link test").
- [ ] PS module BOM: IC6 must be ISO7741DWR (3 forward / 1 reverse), not
      ISO7740DWR. Channel D carries D2 back to the BLINK LED.
- [ ] PS module: IC2 is drawn as an LT1129 3.3 V LDO (value "3.3V"), but
      the BOM part is UA78M05CDCYR and the board has it: the "3.3V" rail
      measures 5.0 V (2026-12-14). Keep 5 V: the AD5593R, IC3 74LVC1G17 and
      side 1 of IC6 / IC7 are rated to 5.5 V, the AD5593R uses its internal
      2.5 V reference, and the UltraVolt ENABLE (I/O4 -> IC3 -> R7 47R) gets
      more margin. Respin: change the IC2 value to 78M05 / 5 V and rename the
      "3.3V" net to +5V.
- [ ] Controller: IC3 is fitted as 74LVC1G14 (inverting); schematic says
      1G17. Make the schematic / BOM match the part chosen and set
      `TRIGOUT_INVERT` to match (true for 1G14).
- [ ] Controller: DC2 must be a 3.3 V output part (SN65MLVD204 on +3V3 iso).
- [ ] Controller: RF ON / STATUS LED resistors R19 / R18 10k -> 330R.
- [ ] Controller: JP2 has Teensy pin 4 on an outer pin (1 = J11, 2 = D2IN,
      3 = pin 4). Put pin 4 on the middle pin so 1-2 / 2-3 select J11 or
      D2IN. R1.0 workaround for Pulse in: wire JP2 pin 1 to pin 3.
- [ ] Controller: J10 divider keeps pin 3 under 3.6 V with 5 V in; J11
      input protection.

- [ ] FET module: add hysteresis to the TL331 trip comparator.
- [ ] FET module: route TEMPOK to a spare AD5593R I/O (I/O5–7) so the
      firmware can see a hardware trip.
- [ ] Controller: move the LTC4316 translators onto the board
      (Translator_Design.md §9).
- [ ] Modules: a powered (3-wire) flow sensor needs a supply pin on J6.

## Done

- [x] Address plan: per-cable LTC4316 translators (Translator_Design.md).
- [x] Translator board I2CxlateR1.0 schematic, placement, routing.
- [x] Per-PS records, PS calibration, drivers, paralleled supplies, trim.
- [x] Differential CV/Bias, inverted driver.
- [x] FET PT1000, hardware trip setting, coolant flow modes.
- [x] I2C bring-up commands, settable bus clock, stuck-bus recovery.
- [x] Bare Teensy automatic checks pass (manual checks still open above).
- [x] `RESCAN` configures IC11 if it turns up after boot.
- [x] Enable flash: three visible flashes (150 mS half periods), outputs on
      after ~0.9 s.
- [x] Decision (2026-12-05): enable stays allowed when IC11 isn't found.
      Modules are still blocked and fault; CV/Bias just don't run.
- [x] GAACE_Core `ringBuffer.h` include case (committed, not pushed).
