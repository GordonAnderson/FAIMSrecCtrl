# FAIMSrec I2C Hub — Design Notes

Status: **DEFERRED.** Rev 0.1, Dec 3, 2026.

> The selected module-bus solution is one LTC4316 address translator per
> module cable (docs/Translator_Design.md). That covers every expected system
> (3–5 modules) with at most two translators, and later moves onto the
> controller at its respin. This document is kept for reference, in case
> systems ever need more modules than the translator scheme supports. The
> firmware still supports hub mode automatically if a TCA9548A answers at
> 0x70.

## 1. Why the hub exists

The R1.0 boards (FAIMSrecCtrlR1.0, PSmoduleR1.0, FETswitchModuleR1.0) are
built. The module I2C bus cannot work with more than one remote module:

- Every module uses an **AD5593R**, which has one address pin (A0), so only
  **0x10 or 0x11**.
- The controller's own AD5593R (IC11, CV/Bias) is on the same logical bus.
  Its local SDA0/SCL0 go through ISO1540 (IC4) and PCA9615 (IC10) to *both*
  RJ45s (J14 and J15), which are wired in parallel.
- So the controller + one module use up both addresses. "Multiple PS and
  multiple FET modules" is not possible as built.

The hub fixes this **without rework on any built board**. Each module gets its
own I2C segment behind a TCA9548A mux, so all modules can share one address.
The only rework is one resistor swap on the controller (section 6).

When the controller is respun, this circuit moves onto the controller board.
The firmware does not change as long as the mux address and the
port-to-channel numbering stay the same (section 8).

## 2. Existing cable / connector facts (from the R1.0 schematics)

RJ45 (RJHSE3381) pinout, the same on the controller (J14, J15) and the modules
(PS J6/J7, FET J13/J14):

| Pin | Signal | Notes |
|---|---|---|
| 1 | I2C SDA − (PCA9615 DSDAM) | |
| 2 | I2C SDA + (DSDAP) | |
| 3 | I2C SCL + (DSCLP) | |
| 4 | I2C SCL − (DSCLM) | |
| 5 | Digital line A (SN65MLVD204) | M-LVDS, half duplex |
| 6 | Digital line B | |
| 7 | +3V3 isolated | Tied to every board's isolated 3.3 V converter |
| 8 | GNDA (isolated ground) | Also pin 9 and shield on the controller |
| 9–12 | RJ45 LEDs | Local to each board. **Not in the cable.** |

What the digital line does:

- **J14 (FET port), D1:** the controller transmits the FAIMS waveform
  (Teensy pin 23, D1OUT). On the FET module it feeds a DS1100 delay line and
  gates that make the two non-overlapping gate drives. **This is a
  timing-critical signal.**
- **J15 (PS port), D2:** on the PS module the received signal only drives the
  BLINK LED. On the controller, D2IN goes through jumper JP2 to Teensy pin 4,
  which it shares with the external Pulse In BNC. **Its purpose is an open
  question** (section 9).

Each module has two RJ45s wired in parallel (meant for daisy-chaining). With
the hub, each module uses one RJ45 and the second is left unused.

Termination already exists on the boards:
- controller: JP5/JP6 (I2C), JP3/JP4 (digital);
- modules: JP2/JP3 (I2C), JP1 (digital).

## 3. Topology

```
 Controller J14 ──RJ45── [UP-A]  I2C pairs + D1 + 3V3/GNDA
 Controller J15 ──RJ45── [UP-B]  D2 only (I2C pins 1-4 NOT connected)

                 HUB
   UP-A I2C ─ PCA9615 ─┬─ TCA9548A (0x70) ─ CH0 ─ PCA9615 ─ RJ45 P0 ─ module
                        │                    CH1 ─ PCA9615 ─ RJ45 P1 ─ module
                        │                     ...
                        │                    CH7 ─ PCA9615 ─ RJ45 P7 ─ module
   UP-A D1 ─ M-LVDS rx ─┴─ fan-out ─ M-LVDS driver per port ─┐
   UP-B D2 ─ M-LVDS rx ──── fan-out ─ M-LVDS driver per port ─┤ per-port jumper
                                                              └ selects D1 or D2
```

- **One hub, 8 ports.** Any mix of PS and FET modules, for example 4 + 4.
- **More than 8 modules:** add a second TCA9548A at 0x71 on the same board
  (16 ports). Firmware reserves 0x71 for ports 8–15.
- **UP-B's I2C pins must stay unconnected.** The controller already parallels
  J14 and J15, so connecting both would create an I2C loop through two cables.

## 4. Circuit blocks

### 4.1 Upstream I2C
- One PCA9615 on UP-A, set up as the far end of the controller link.
- Termination at the hub end of the link, matching what the modules use. Set
  the controller's JP5/JP6 for a point-to-point link.

### 4.2 Mux
- TCA9548A with A2..A0 = 000, so address **0x70**. No conflict with 0x10/0x11.
- Pull-ups on the upstream side and on **each** downstream channel, to the
  isolated 3.3 V. The TCA9548A doesn't pass pull-ups between segments.
- Its RESET pin is pulled up. A hub-side reset button or test point is useful
  for bring-up. (The controller has no spare cable pin to drive it.)
- Bring every channel's SDA/SCL out to a test point.

### 4.3 Downstream ports (×8)
- One PCA9615 per channel feeds the RJ45 pins 1–4.
- Each port is a point-to-point link, terminated at both ends (hub end, plus
  the module's JP2/JP3).
- One M-LVDS driver per port (SN65MLVD204, DE tied high, receiver disabled)
  feeds pins 5–6, terminated at the module (JP1).
- A port jumper chooses whether the driver carries D1 or D2.
- Pin 7/8: decide whether isolated 3.3 V/GNDA are passed to each port. See
  section 5.
- Two LEDs per port are optional (hub-side power and selected/activity).

### 4.4 Digital line fan-out — re-drive, don't split passively
- D1 sets the gate timing on every FET module. Each module's dead time comes
  from its own DS1100, so any edge distortion or skew between ports goes
  straight to the FETs.
- **Recommendation:** receive D1 once (SN65MLVD204, DE low), buffer it, and
  drive each port with its own M-LVDS driver. D2 gets the same treatment.
- Keep the D1 receive-to-drive path short and equal in length for all ports,
  so the skew between ports stays small.
- If board space is tight, at minimum lay out the re-drive footprints and test
  passive fan-out first.

## 5. Power

- All hub logic is on the **isolated** domain (GNDA). Nothing on the hub may
  reference chassis/Teensy ground.
- Today pin 7 ties together the isolated 3.3 V converters of the controller
  and every module (paralleled outputs).
- The hub load is about 9 × PCA9615 differential drivers, up to 10 × M-LVDS
  drivers, and the TCA9548A. That **may exceed** the controller's 1 W isolated
  converter. **TODO:** total it from the PCA9615/SN65MLVD204 datasheets
  (driver current with the bus held low and terminated).
- Options:
  1. Run the hub from pin 7 if the budget allows.
  2. Give the hub its own isolated 3.3 V converter (24 V in, from a controller
     aux 24 V output, Teensy pins 7/8 enable), with its ground tied to GNDA.
     If the hub has its own supply, decide whether to break pin 7 per port or
     keep paralleling.
- Paralleling isolated converters through the cable should be reviewed either
  way. That isn't introduced by the hub, but the hub makes it worse.

## 6. Address and numbering plan (firmware contract)

| Item | Value |
|---|---|
| TCA9548A | 0x70 (ports 0–7); 0x71 reserved for ports 8–15 |
| Module AD5593R | **0x11** on every module, as built: A0 high (R3 fitted, R4 DNP in the PS and FET BOMs) |
| Controller AD5593R (IC11) | **0x10**: **rework** by removing R40 (pull-up) and fitting R41 (pull-down, 4.7k). As built, R40 is fitted, so it is 0x11 |
| Port number | = TCA9548A channel number = silkscreen port label |
| Module type | set per port by command (`SMTYPE,port,PS|FET`) and saved |

The BOMs show every AD5593R on every board strapped to 0x11. Moving the
controller to 0x10 means one resistor swap on one board, instead of
re-strapping every module. The mux disconnects the modules from each other,
and it never isolates the controller's own IC11, so IC11 just has to differ
from the module address. **VERIFY** the straps on the built boards before
relying on the BOMs.

Both addresses are firmware settings (`SCTRLADD`, `SMADDR`). So option B also
works with the hub: leave the controller at 0x11, re-strap the modules to 0x10,
and set the port addresses to 10. See Translator_Design.md section 2.

Firmware writes `1 << port` to 0x70 before each module access and 0x00 to
deselect (`Hub.cpp`). Only one channel is ever enabled at a time.

## 7. Testing without a hub (address mode)

When no TCA9548A answers at 0x70, the firmware runs in **address mode**:
modules are told apart only by their saved I2C address (`SMADDR`), and the
controller IC11 address is a setting too (`SCTRLADD`). With the R1.0 boards
this allows:

- **One module at a time** with only the strap change (option A or B), or
- **The full set (controller + PS + FET)** with the inline address translator
  on the FET cable. See **docs/Translator_Design.md**, which has the address
  plan, both options and the command sequences.

Safety interlocks in the firmware:
- If IC11 doesn't answer at its saved address, all module and CV/Bias access
  is blocked. A module write landing on IC11 could switch on the ±250 V
  converter, because module DO bit 5 is IC11's PSENA.
- A module address equal to IC11's address, or (without a hub) a duplicate
  address, makes that port unusable.

Hardware notes: a FET module must be on **J14** (the D1 waveform). Terminate
both ends of every point-to-point link. When a hub is fitted later, `RESCAN`
or a reboot switches to hub mode automatically. In hub mode all modules may
use the same address.

## 8. Bring-up / test plan (with hub)

1. Hub alone on the controller, no modules. `DEBUG` reports the hub found and
   no AD5593R on any port.
2. After the R40 to R41 rework, check that IC11 answers at 0x10. Then fit one
   PS module on port 0. Check `GMODS`, then probe at 100 kHz and 400 kHz
   I2C (`Wire.setClock` in setup). Scope the SDA/SCL edges at the module end.
3. Fill all 8 ports. Confirm every port answers at 0x11 and IC11 still
   answers at 0x10 whatever channel is selected.
4. D1: scope at the far end of each FET port cable, at 1 kHz and 100 kHz, 50%
   duty. Measure the edge rate and the skew from port to port. Compare passive
   fan-out with re-driven, if both are on the board.
5. Measure the current on the isolated 3.3 V with all ports active and the
   buses held low. Compare it to the converter rating.
6. Hot-unplug one module: firmware must flag the port as not responding and
   fault if the system is enabled.

## 9. Moving the hub onto the controller (respin)

- Keep: one ISO1540, then TCA9548A at 0x70, then one PCA9615 per port, and the
  same port numbering. Putting the mux on the Teensy side would need an
  isolator per port.
- Per-port M-LVDS drivers on the controller. Drop the second (D2) connector if
  D2 turns out not to be needed.
- Consider moving IC11 to its own I2C bus (Wire2, pins 24/25 on the Teensy
  4.0) so it is never on the module bus.
- With that, `Hub.cpp` and the constants in `FAIMSrecCtrl.h` are the only
  firmware touch points.

## 10. Open questions

1. What is the D2 (PS port) digital line for? If it isn't needed, drop UP-B and
   the per-port D1/D2 jumpers, and every port carries D1.
2. Number of ports actually needed: 8 or 16?
3. Hub power: from pin 7 or its own converter? (section 5)
4. Enclosure: is the hub a separate box or inside the controller chassis?
   This affects cable lengths and therefore the D1 skew.
5. Address straps: confirm on the built boards that the modules have R3
   fitted (0x11), and rework the controller's R40 to R41 (0x10).
