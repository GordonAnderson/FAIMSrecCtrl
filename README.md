# FAIMSrecCtrl

Controller firmware for the modular FAIMS rectangular waveform generator:
one FAIMSrecCtrlR1.0 controller (Teensy 4.0) plus N PSmoduleR1.0 and N
FETswitchModuleR1.0 modules connected through an I2C hub
([docs/Hub_Design.md](docs/Hub_Design.md)).

Built on GAACE_Core (Template layout) and GAACE_Script. Reference designs:
`Arduino/FAIMSrect/FAIMSrect4.x` and the *FAIMS Rectangular 4.0* manual.

## Build

```
pio run                 # build
pio run -t upload       # upload (teensy-cli)
```

Status: compiled and linked for Teensy 4.0 (arm-none-eabi-gcc 13, current
Teensy cores) outside PlatformIO. **Not yet built under PlatformIO and not run
on hardware.**

Note: GAACE_Core's `commandProcessor.h` includes `"ringBuffer.h"`, but the file
is `RingBuffer.h`. That's fine on macOS (case-insensitive) but fails on Linux
and CI. Worth fixing in GAACE_Core.

## Files

| File | Purpose |
|---|---|
| `include/FAIMSrecCtrl.h` | Pins, I2C addresses, channel maps, `Data` struct |
| `src/FAIMSrecCtrl.cpp` | Command table, settings (EEPROM), enable sequencing, `Update()` |
| `include/Hub.h`, `src/Hub.cpp` | TCA9548A hub and module AD5593R access. The only file that knows where the hub is |
| `include/Modules.h`, `src/Modules.cpp` | PS and FET module drivers, per-port commands |
| `src/Waveform.cpp` | Frequency/duty PWM on D1OUT (pin 23) |
| `src/CVbias.cpp` | CV/Bias on controller IC11 (ported from 4.x) |
| `src/Scan.cpp` | CV toggle / ramp, Trig In/Out |
| `src/Protection.cpp` | Power limits, module faults, buzzer/status LED |
| `src/Scripts.cpp` | GAACE_Script runtime and read-only syscalls |

## Module bus

**Selected plan:** one LTC4316 address translator per module cable
([docs/Translator_Design.md](docs/Translator_Design.md)):
- J14 (FET chain) uses XOR 0x08 and J15 (PS chain) uses XOR 0x0A.
- Up to two modules per chain, told apart by their A0 strap.
- Controller IC11 stays at 0x11.

| Module | Address |
|---|---|
| FET1 | 0x19 |
| FET2 | 0x18 |
| PS1 | 0x1B |
| PS2 | 0x1A |

This covers 3-, 4- and 5-module systems with no board respin. At the
controller respin the translators move onto the controller.

The firmware picks the mode automatically:
- **Address mode:** no hub. Modules are found by their saved address
  (`SMADDR`); IC11's address is `SCTRLADD`. The defaults (IC11 and every port
  at 0x11) leave every port unusable until `SMADDR` is set. Command sequences
  are in Translator_Design.md section 7.
- **Hub mode:** a TCA9548A answers at 0x70
  ([docs/Hub_Design.md](docs/Hub_Design.md), deferred).

If IC11 doesn't answer at its saved address, module and CV/Bias access is
blocked. A port whose address clashes with IC11 or another port is unusable.

## Template adaptations for Teensy

- Settings persist in Teensy EEPROM emulation, which survives uploads. There
  is a compile-time check that `Data` fits (1080 bytes). If you go to 16
  ports, it will need LittleFS_Program.
- `BLOAD` calls `_reboot_Teensyduino_()`.
- No I2C client: the controller is the master of the module bus.
- `threadCommands` (TLIST, ?TENA, ?TINT) and the GAACE_Script commands are
  registered.

## Commands

Waveform, CV and scan commands keep the 4.x names (`SFMENA`, `SFREQ`,
`SDUTY`, `SV`, `SCV`, `SBIAS`, `SCVALT`, `TOGGLE`, `SCAN`, `STOP`, ...).

New commands:

| Command | Description |
|---|---|
| `GMODS` | Mode, controller address, then per port: port, type, addr, name, present, ready |
| `SMADDR,p,hex` / `GMADDR,p` | Module I2C address for a port (FET1 19, FET2 18, PS1 1B, PS2 1A) |
| `SCTRLADD,hex` / `GCTRLADD` | Controller IC11 address: 11 as built, 10 after R40 → R41 |
| `RESCAN` | Re-probe the hub and all ports |
| `SMTYPE,p,NONE\|PS\|FET` / `GMTYPE,p` | Assign / read a port's module type |
| `SMNAME,p,name` / `GMNAME,p` | Port name |
| `SPSV,p,V` / `GPSV,p` / `GPSVM,p` | PS voltage setpoint / monitor |
| `SPSI,p,mA` / `GPSI,p` / `GPSIM,p` | PS current setpoint / monitor |
| `SFETTL,p,C` / `GFETT,p` | FET temperature limit / heatsink temperature |
| `SFETFL,p,v` / `GFETF,p` | FET minimum flow / flow |
| `SPCAL,p,D\|A,i,m,b` / `GPCAL,p,D\|A,i` | Per-port DAC/ADC calibration |
| `CALCV,1\|2,V` / `CALBIAS,1\|2,V` | Two-point CV / Bias calibration (setpoint and monitor) from a meter reading |
| `SCBCAL,CV\|BIAS,D\|A,m,b` / `GCBCAL,CV\|BIAS,D\|A` | CV / Bias DAC or ADC calibration, set / read directly |
| `GFAULT` / `CLRFAULT` | Latched fault reason / clear |
| `?MAXPWR` | Total power limit |

## Open items (search the sources for `VERIFY` and `TODO(`)

1. **Module bus hardware.** Build the translator boards
   (docs/Translator_Design.md). Confirm the strap resistors on the built
   boards (R3/R4 on the modules, R40/R41 on the controller).
2. **PS scaling.** I need the Ultravolt part (V/I range, polarity,
   programming/monitor scale). Calibrations and limits are placeholders. Also
   confirm whether PS I/O2 is the voltage monitor and I/O3 the current
   monitor, or the reverse.
3. **FET scaling.** I need the RTD type, temperature-threshold scaling and
   flow sensor part.
4. **Vpp to PS setpoints.** How `SV` (Vpp) and duty map onto the PS module
   voltages is not defined for the new system. For now each PS is set directly
   with `SPSV`, and `SV` is only used in the expected-power check.
5. **Waveform polarity** through the M-LVDS path (`WAVEFORM_INVERT`).
6. **RJ45 status LED polarity**, assumed active low.
7. **Enable sequencing** (waveform, then FET, then PS, then CV/Bias) and when
   to switch the aux 24 V outputs (pins 7/8).
8. **External Pulse In mode** (pin 4) and the D2 digital line purpose.
9. **I2C at 400 kHz** through ISO1540, PCA9615 and the hub.
10. **Script slot persistence** (reuse USBrepeater's LittleFS_Program code).
