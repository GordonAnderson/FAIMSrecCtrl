# FAIMSrecCtrl — Bring-up checklist

Bring the system up one piece at a time, so each failure has one suspect.
Don't go to the next stage until the current one passes. Record the
measurements marked **Record** in TODO.md (or straight into the code, where
noted), because several firmware constants are placeholders until then.

Translator hardware details are in
[Translator_Design.md §8](Translator_Design.md); this list covers the
firmware side.

## Useful commands

| Command | Use |
|---|---|
| `I2CSCAN` | Every address that answers, with its role, plus SDA/SCL levels |
| `GI2CSTAT` | kHz, SDA, SCL, module drops, recoveries, last recovery OK |
| `I2CRD,addr,ptr` | Raw 16-bit read (hex). AD5593R pointers: `7n` config register n readback, `40` ADC result, `5n` DAC n readback, `60` GPIO inputs |
| `I2CWR,addr,ptr,val` | Raw 16-bit write (system off; GPIO output register `09` refused) |
| `I2CRESET` | Stuck-bus recovery now |
| `SI2CCLK,100\|400` | Bus clock. **Starts at 100 kHz**; go to 400 only after stage 5 |
| `GMODS` | Mode, IC11 found or not, then port,type,addr,name,present,ready |
| `GFAULT` / `CLRFAULT` | Latched fault reason / clear it |

AD5593R configuration readback values after a successful init (`I2CRD,addr,7n`):

| Register (ptr) | IC11 (0x11) | PS module | FET module |
|---|---|---|---|
| ADC config (`74`) | `000A` | `000C` | `0006` |
| DAC config (`75`) | `00C5` | `0003` | `0001` |
| GPIO out config (`78`) | `0020` | `0030` | `0018` |
| Power-down / ref (`7B`) | `0200` | `0200` | `0200` |

## Stage 0 — Bare Teensy 4.0

Procedure, check list and results are in [TODO.md](../TODO.md) ("Bare
Teensy 4.0 test"). In short: `python3 tools/bare_teensy_test.py` runs the
automatic checks (command processor, I2C commands with nothing attached,
save/restore, the missing-module fault, enable limits); `--manual` adds the
power cycle, the pin 18 → GND stuck-bus jumper and the pin 23 scope checks.

The first boot of a build with a new `SIGNATURE` resets all settings.

## Stage 1 — Controller board, no modules

### 1a — No HV parts (DCDC2, IC12, IC13 not fitted)

Run `~/.platformio/penv/bin/python tools/controller_board_test.py`
(interactive; `--only B3,B7` for some sections). It sets each output and
says where to put the meter or scope; you answer y/n or type the reading.
Sections: B1 IC11 on the bus and its registers (table above), B2 rails,
B3 LEDs, B4 buzzer J12, B5 RF ON light J13, B6 aux 24 V J7 / J8, B7 Trig
out J9, B8 Trig in J10 / Pulse in J11, B9 PS port J15, B10 Mode button and
enable sequence, B11 FET port J14 waveform, B12 CV / Bias DACs at the
IC12 / IC13 IN pads, B13 monitor ADCs, B14 fault LED and buzzer. Log:
`controller_board_test.log`.

Tips:
- B13: feed the IC12 / IC13 **MON** pads (or jumper IN to MON on each amp
  footprint); check the pad against the HVAMP-250 pin-out first.
- J10 / J11: use 3.3 V, not 5 V (see the R1.0 notes).
- B9 / J15 level depends on JP4: about ±2.5 V open, ±1.1 V with JP4,
  about ±0.55 V with a terminated module on the far end.

**Results, first R1.0 board, 2026-12-09:** everything passes after the
rework below (details in [TODO.md](../TODO.md), "Controller board test").
IC11 configured; rails in range; DACs within 15 mV of the expected IN pad
voltage from −200 to +200 V; monitors read back through IN-to-MON
jumpers within 2.1 V of the setting on the default cal; Mode button enables after the
3-flash sequence (0.85 s) and disables; fault lights STATUS and gives a
0.5 s, 12 V pulse on J12; FET port waveform clean at 10 kHz / 33 % and
100 kHz / 10 %.

**R1.0 board notes** (rework or settings each board needs):

| Item | Fitted / drawn | Do |
|---|---|---|
| DC2 (isolated +3V3 for IC14, IC15, PCA9615) | 5 V NME part; SN65MLVD204 is 3.6 V max | Fit the 3.3 V part. Measured 3.46 V unloaded |
| R18, R19 (STATUS, RF ON LEDs) | 10k from 3.3 V: ~0.13 mA, not visible | Fit 330R |
| IC3 (Trig out buffer) | 74LVC1G14 (marked C14), inverting; schematic says 1G17 | Firmware `TRIGOUT_INVERT` (default true). Set false for a 1G17 |
| JP2 (Pulse in / D2IN) | Pin 1 = J11, 2 = D2IN, 3 = Teensy pin 4: no jumper joins J11 to pin 4 | 2–3 for D2IN. For Pulse in, wire pin 1 to pin 3, middle open |
| J10 (Trig in) | 1.2k / 3.3k: 5 V in gives 3.67 V at pin 3 | Use 3.3 V triggers until the respin |
| J11 (Pulse in) | 1k straight to pin 4 | Use 3.3 V until the respin |
| dI2C SDA termination (controller JP5; PS JP2, FET JP3, translator JP1 / JP3) | Bias reversed: DSDAM to the +3V3 resistor, DSDAP to GNDA, so SDA idles low and the far PCA9615 never passes traffic | No jumpers; wire pin 1 to pin 4 and pin 3 to pin 2. SCL header as drawn |
| DC3 (±5 V for the HVAMPs) | ±5.9 / −6.0 V unloaded; labelled "24 V in", fed 12 V | Confirm the part; recheck in 1b |

### 1b — With the ±250 V converter and HVAMP-250s fitted

1. ±5 V isolated rail loaded (B2.7 / B2.8 limits).
2. CV/Bias: enable at low settings, then `CALCV` / `CALBIAS` against a meter.
   Check `SCVMODE,DIFF` drives the amps to Bias ± CV/2.
3. **Record:** aux 24 V outputs (pins 7/8) — when should they be on?

## Stage 2 — Translator, then one module, no HV

1. Translator on J14 with nothing behind it: `I2CSCAN` unchanged (the
   LTC4316 has no address of its own), READY LED on.
2. One FET module behind it, **JP5 (pass-through) fitted**: the module also
   answers at 0x11, so `I2CSCAN` shows only `0x11` (two devices, one
   address). Don't enable or write anything in this state.
3. Remove JP5: `I2CSCAN` shows `0x19 FET1 address ... no port assigned`, and
   0x11 is IC11 alone again. A PS module on J15 with JP6 fitted shows `0x1B`.
4. Assign the port (Translator_Design.md §7), `RESCAN`, `GMODS` shows
   present TRUE, ready TRUE. Check its config registers with `I2CRD`.
5. Unplug the module cable while running: `GI2CSTAT` drops goes up by 1, a
   recovery runs, `GMODS` shows the port not ready, and enabling faults with
   `not responding`. Plug back in: the port comes back by itself within a
   second (hot-plug retry).

## Stage 3 — FET module, no HV

1. `GFETT,p` reads room temperature (≈20–25 °C). Warm the RTD: it rises.
2. Open the RTD connector: `GFAULT` after enable shows `RTD open`. Short it:
   `RTD shorted`.
3. `SFETHT,p,30` (temporarily) and warm the RTD past 30 °C: the gate drive
   should stop (TL331) while the firmware still reads the temperature.
   **Record:** does it chatter near the threshold? Restore `SFETHT`.
4. Flow: for each mode you'll use, `SFETFM` then check `GFETFS` with coolant
   off and on (or the switch open / closed). **Record:** analog sensor volts
   at no flow and normal flow, then set `SFETFL`.
5. With the PS module **not** connected: enable, scope the gate drives at
   1 kHz and 100 kHz, several duty values. **Record:** waveform polarity
   through the M-LVDS path (`WAVEFORM_INVERT` in Waveform.cpp) and RJ45
   status LED polarity.

## Stage 4 — PS module, resistive dummy load, low voltage

1. PS module with no supply output connected to a FET module. `SPSV,p,100`
   (manual setpoint, not on a driver), enable, meter on the supply sense
   output.
2. `CALPSV` at two points ≥ 50 V apart, then `CALPSI` with a known load.
   **Record:** whether I/O2 really is the voltage monitor and I/O3 the
   current monitor (swap shows as a nonsense `GPSVM`).
3. `SAVE`.

## Stage 5 — PS + FET together, low voltage first

1. `SPSDRV,ps,fet`, `SDRVV,fet,100`, set `SDRVLC` to the load estimate.
2. Enable at 1 kHz, then raise frequency. `GDRV,fet` against a scope on the
   output. **Record:** +peak / −peak polarity matches `GDRV` (assumes high
   for Duty % of the period), including on an inverted driver.
3. **Record:** measured driver power against `LoadC·Vpp²·f`, to set
   `FIXEDPWR` / `ERRPWR` in Protection.cpp (they are 4.x values for a 10 W
   supply).
4. Scope SCL/SDA at the far module: try `SI2CCLK,400`, check ACK timing
   margin with one, then two, modules on a chain. Keep 100 kHz if marginal.
   `SAVE` once settled.

## Stage 6 — Full system

Dual PS on one driver (`SPSTRIM` to balance `GPSSHARE`), or two drivers
with one inverted, `SCVMODE,DIFF`. Raise voltage in steps, watching
`GPWR`, `GDRV`, and the heatsink temperature.
