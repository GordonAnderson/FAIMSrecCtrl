# FAIMSrecCtrl — TODO

The one list of open work. The sources mark unconfirmed items with `VERIFY`;
each one is listed here too. Bench steps that settle them are in
[docs/Bringup.md](docs/Bringup.md).

## Now

- [ ] Push FAIMSrecCtrl (`main` is ahead of origin) and GAACE_Core (include
      case fix). After pushing GAACE_Core, `pio pkg update` in FAIMSrecCtrl so
      PlatformIO pulls the fix.
- [ ] Bare Teensy 4.0 test — see the next section.
- [ ] KiCad ERC / DRC on I2CxlateR1.0 before ordering boards.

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
| T1.1–T1.3 | `GVER`, unknown command NAKs, round trip < 50 mS | yes | [ ] |
| T2.1–T2.3 | `GI2CSTAT`: 6 fields, SDA/SCL high (Wire's internal 22k pull-ups), 100 kHz default | yes | [ ] |
| T2.4–T2.5 | `I2CSCAN`: no devices, < 2 s | yes | [ ] |
| T2.6 | `GMODS`: IC11 NOT FOUND | yes | [ ] |
| T2.7 | `I2CRESET` on an idle bus: OK | yes | [ ] |
| T2.8–T2.10 | `I2CRD` to absent device NAKs; `I2CWR` to ptr 09 refused; `SI2CCLK,250` refused | yes | [ ] |
| T2.11–T2.12 | 400 kHz takes effect, scan still clean | yes | [ ] |
| T3.1–T3.3 | `SAVE`, change, `RESTORE` brings values back | yes | [ ] |
| T3.4 | Settings survive a USB power cycle | manual | [ ] |
| T4.1–T4.5 | Port configured but absent → enable faults "not responding", system off, enable refused while latched; `SMADDR` = IC11 address refused | yes | [ ] |
| T4.6 | Status LED (pin 1) low, buzzer (pin 11) 0.5 s pulse on fault | manual | [ ] |
| T4.7 | `CLRFAULT` | yes | [ ] |
| T5.1–T5.5 | Enable/disable with no modules, no fault; `SFREQ`/`SDUTY` limits | yes | [ ] |
| T5.6–T5.10 | Pin 23 at 1 k/50 %, 10 k/33 %, 100 k/10 %, 100 k/90 %; low when off; pin 22 high | manual (scope) | [ ] |
| T6.1–T6.6 | Pin 18 jumpered to GND: SDA low, auto recovery ~1/s, `I2CRESET` FAILED, commands still work, scan reports it; jumper removed → recovers | manual (jumper) | [ ] |

Notes for interpreting results:
- On a bare Teensy every I2C transfer NACKs immediately; nothing should take
  long. A slow `I2CSCAN` (T2.5) means transfers are hitting the Wire
  library's 16 mS busy-bus timeout — suspect the line levels.
- T5.1 relies on enable being allowed without IC11 (see Firmware gaps).
- The script leaves the Teensy at defaults with settings saved.

**Results**

_(not run yet)_

**Findings**

_(none yet)_

## Needs bench measurements

- [ ] **I2C at 400 kHz** through ISO1540 → PCA9615 → cable → LTC4316 →
      PCA9615, one and two modules per chain. Default is 100 kHz until then
      (`SI2CCLK`).
- [ ] **Strap resistors** on the built boards: R3/R4 on the modules, R40/R41
      on the controller.
- [ ] **PS monitor channels and scaling.** Confirm I/O2 = voltage monitor,
      I/O3 = current monitor (Modules.h). Run `CALPSV` / `CALPSI` on every
      supply; the scalings are placeholders until then (R19/R17, R20/R18
      dividers unverified).
- [ ] **Power check constants** `FIXEDPWR` / `ERRPWR` (Protection.cpp) are 4.x
      values for a 10 W supply. Set from measured driver power against
      `LoadC·Vpp²·f`. Expect nuisance trips until then.
- [ ] **Peak polarity**: `GDRV` assumes high for Duty % of the period
      (+peak = Vpp·(1−D)). Confirm on a scope, normal and inverted driver
      (Modules.cpp).
- [ ] **Waveform polarity** through the M-LVDS path (`WAVEFORM_INVERT`,
      Waveform.cpp).
- [ ] **RJ45 status LED polarity** on the modules, assumed active low
      (Modules.h).
- [ ] **TL331 hardware trip**: how much it chatters near the threshold;
      whether `HWTRIP_MARGIN` (5 °C) is enough.
- [ ] **Analog flow sensor**: volts at no flow / normal flow → `SFETFL`.
- [ ] **Enable sequencing** waveform → FET → PS → CV/Bias, and disable in
      reverse (Modules.cpp, FAIMSrecCtrl.cpp).
- [ ] **Aux 24 V outputs** (pins 7/8): when to switch them on. Held off now.
- [ ] **Pulse In / D2IN** (pin 4, JP2) and the purpose of the PS-port D2 line.

## Firmware gaps (no hardware needed)

- [ ] `RESCAN` re-checks IC11 but doesn't run `cvBiasInit()`, so if IC11 was
      missing at boot and found later, its DAC/ADC pins stay unconfigured until
      a reset or `SCTRLADD`. One-line fix in `rescan()`.
- [ ] Enable is allowed when IC11 isn't found. Modules are blocked and fault,
      but a system with no modules configured would run the waveform with
      CV/Bias dead. Decide: refuse `SFMENA,TRUE` without IC11? (The bare-Teensy
      waveform test relies on it being allowed.)
- [ ] Enable flash is too fast to see: `enableSeq` counts 6 `Update()` ticks
      of 25 mS, so the three RF ON flashes take 150 mS total. The 4.x manual
      behaviour needs ~150 mS per half period (count ticks per half period).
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
- [x] GAACE_Core `ringBuffer.h` include case (committed, not pushed).
