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

Run `python3 tools/bare_teensy_test.py /dev/cu.usbmodemXXXX` (needs
`pip install pyserial`). It checks:
- the command processor;
- the I2C commands with nothing attached;
- stuck-bus recovery (asks for a jumper from pin 18 to GND);
- settings surviving a power cycle;
- the missing-module fault;
- the waveform on pin 23 at 1, 10 and 100 kHz (asks you to confirm on a scope).

The first boot of a build with a new `SIGNATURE` resets all settings.

## Stage 1 — Controller board, no modules

1. `I2CSCAN`: SDA and SCL high, `0x11 controller IC11`, nothing else.
2. `GMODS`: `Controller AD5593R 0x11 found`.
3. `I2CRD,11,74` etc. should match the table above.
4. Front panel: Mode button toggles enable (RF ON flashes 3 times first),
   RF ON light output. Buzzer and status LED are checked on the first fault
   (stage 2 step 5 makes one).
5. CV/Bias: enable at low settings, then `CALCV` / `CALBIAS` against a meter.
   Check `SCVMODE,DIFF` drives the amps to Bias ± CV/2.
6. **Record:** aux 24 V outputs (pins 7/8) — when should they be on?

## Stage 2 — Translator, then one module, no HV

1. Translator on J14 with nothing behind it: `I2CSCAN` unchanged (the
   LTC4316 has no address of its own), READY LED on.
2. One FET module behind it, **JP5 (pass-through) fitted**: the module also
   answers at 0x11, so `I2CSCAN` shows only `0x11` (two devices, one
   address). Don't enable or write anything in this state.
3. Remove JP5: `I2CSCAN` shows `0x19 FET1 address ... no port assigned`, and
   0x11 is IC11 alone again. A PS module on J15 with JP6 fitted shows `0x1B`.
4. Assign the port (Translator_Design.md §7), `RESCAN`, `GMODS` shows
   present 1, ready 1. Check its config registers with `I2CRD`.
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
