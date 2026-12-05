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

## Power supplies and drivers

- **Supply:** each PS module has its own record. That holds its ratings
  (defaults for the UltraVolt 2C24-P125: 2000 V, 62 mA, 125 W), the Iout
  monitor scale (52 mA/V), its calibrations, a trim voltage, and the FET
  driver it feeds (`SPSDRV`).
- **Driver:** a FET module plus the supplies assigned to it. `SDRVV,fet,Vpp`
  sets the driver voltage, and every supply on that driver is driven to
  Vpp + its own trim. This covers:
  - **One supply per driver:** the standard system.
  - **Two supplies on one driver:** in parallel, combined through diodes and
    resistors on the FET module. Use `SPSTRIM` to balance them, and check the
    balance with `GPSSHARE`.
  - **Two drivers:** for example a differential pair with one FET module built
    inverting (`SDRVINV`). Frequency and duty are shared, since there's one
    waveform line.
- **Limits and faults:** each driver has its own power limit (`SDRVPWR`) and
  load capacitance (`SDRVLC`, for the expected-power check). Each supply
  faults on over-current or over-power. `?MAXPWR` is the total for the whole
  system.
- **Compatibility:** `SV` and `SLOADC` set every driver at once, as on 4.x.
  `SPSV` is for a supply that isn't assigned to a driver (bench testing).
- **Current control:** the PS current-control DAC is held at full scale. The
  standard 2C24-P125 has no current-programming input.

Example: two supplies in parallel on one FET module, PS on ports 0/1, FET on
port 2:
```
SPSDRV,0,2
SPSDRV,1,2
SDRVV,2,1000
SFMENA,TRUE
GDRV,2
GPSSHARE,0
SPSTRIM,1,5
```
`GDRV,2` returns `Vpp,+peak,-peak,W,mA,supplies`.

### PS calibration (`SAVE` afterwards)
- **Voltage:** put a meter on the PS module HV output, with the system
  enabled. Set the supply near one end with `SDRVV`, or with `SPSV` if it isn't
  on a driver, and send `CALPSV,port,1,<meter V>`. Then set it near the other
  end and send `CALPSV,port,2,<meter V>`. That fits both the setpoint DAC and
  the voltage monitor. The two points must be at least 50 V apart.
- **Current:** put a meter on the UltraVolt Iout monitor (pin 3). Change the
  load with `SFREQ` and send `CALPSI,port,1|2,<monitor V>`. The firmware
  converts the reading with the supply's mA/V scale. Point 1 can be taken with
  the system off (0 V). The two points must be at least 2 mA apart.

The monitor scalings are placeholders until these are run. The setpoint
scaling is exact by design: DAC 0–2.5 V × op-amp gain 2 = Vprog 0–5 V = 0–2000 V.

## FET module cooling and protection

Each FET module has a PT1000 on its heatsink (J5) and a coolant flow input
(J6).
- **Temperature:** read directly from the PT1000 divider (1k pull-up to
  3.3 V, linear PT1000 math, no calibration). `GFETT` returns °C. An open or
  shorted RTD faults the system.
- **Two trips:**
  - **Software** (`SFETTL`, default 70 °C) shuts the whole system down and
    latches the fault.
  - **Hardware** (`SFETHT`, default 80 °C) is the TL331 comparator on the
    module, set from the firmware. It cuts that module's gate drive directly,
    even if the controller has stopped.

  The hardware trip has to be at least 5 °C above the software trip, so the
  firmware normally shuts down first. The hardware trip doesn't latch and the
  firmware can't see it.
- **Flow** (`SFETFM`):
  - `OFF`: air-cooled heatsink.
  - `CLOSED`: a flow switch that closes when coolant flows.
  - `OPEN`: a flow switch that opens when coolant flows.
  - `ANALOG`: a 2-wire or passive sensor. The value (volts by default, scale
    with `SPCAL,p,A,1,m,b`) must be at least `SFETFL`.

  No flow for 0.5 s faults the system. `GFETFS` returns OK, NOFLOW or OFF.
  J6 has only two pins, so a powered pulse (Hall turbine) flow sensor can't be
  used without a hardware change.

Water-cooled example, FET on port 2:
```
SFETFM,2,CLOSED
SFETTL,2,60
SFETHT,2,70
GFETT,2
GFETFS,2
SAVE
```

## CV / Bias modes

- `SCVMODE,SE`: the CV amplifier outputs CV and the Bias amplifier outputs
  Bias, as on 4.x.
- `SCVMODE,DIFF`: for a differential output. The CV amplifier outputs
  Bias + CV/2 and the Bias amplifier outputs Bias − CV/2. `GCVV` returns the
  measured difference and `GBIASV` the measured mean. Each amplifier is
  clamped to ±250 V.

Calibrate with `CALCV`/`CALBIAS` in SE mode; the fits are per amplifier and
apply in both modes.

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
| `SPSV,p,V` / `GPSV,p` | PS manual setpoint (not on a driver) / voltage being driven |
| `GPSVM,p` / `GPSIM,p` | PS voltage / current (mA) monitor |
| `SPSDRV,p,fet` / `GPSDRV,p` | Assign a PS to a FET driver (-1 = none) |
| `SPSTRIM,p,V` / `GPSTRIM,p` / `GPSSHARE,p` | PS trim from driver Vpp / share of driver current (%) |
| `SPSLIM,p,V,mA,W` / `GPSLIM,p` | PS ratings |
| `SPSIMS,p,mA/V` / `GPSIMS,p` | PS Iout monitor scale |
| `CALPSV,p,1\|2,V` / `CALPSI,p,1\|2,Vmon` | PS voltage / current calibration points |
| `SDRVV,f,Vpp` / `GDRVV,f` | Driver peak-to-peak voltage |
| `SDRVPWR,f,W` / `SDRVLC,f,pF` / `SDRVINV,f,TRUE\|FALSE` | Driver power limit / load capacitance / inverted (with G versions) |
| `GDRV,f` | Driver status: Vpp, +peak, -peak, W, mA, supplies |
| `SCVMODE,SE\|DIFF` / `GCVMODE` | CV/Bias single-ended or differential |
| `SFETTL,p,C` / `SFETHT,p,C` / `GFETT,p` | FET software trip / hardware trip / heatsink temperature (°C) |
| `SFETFM,p,OFF\|CLOSED\|OPEN\|ANALOG` / `GFETFS,p` | FET coolant flow check mode / status |
| `SFETFL,p,v` / `GFETF,p` | FET minimum flow (ANALOG) / flow value |
| `SPCAL,p,D\|A,i,m,b` / `GPCAL,p,D\|A,i` | Per-port DAC/ADC calibration |
| `CALCV,1\|2,V` / `CALBIAS,1\|2,V` | Two-point CV / Bias calibration (setpoint and monitor) from a meter reading |
| `SCBCAL,CV\|BIAS,D\|A,m,b` / `GCBCAL,CV\|BIAS,D\|A` | CV / Bias DAC or ADC calibration, set / read directly |
| `GFAULT` / `CLRFAULT` | Latched fault reason / clear |
| `?MAXPWR` | Total power limit |

## Open items (search the sources for `VERIFY` and `TODO(`)

1. **Module bus hardware.** Build the translator boards
   (docs/Translator_Design.md). Confirm the strap resistors on the built
   boards (R3/R4 on the modules, R40/R41 on the controller).
2. **PS monitors.** Run `CALPSV`/`CALPSI` on each supply; the monitor
   scalings are placeholders until then. Confirm that PS I/O2 is the voltage
   monitor and I/O3 the current monitor, not the reverse.
3. **FET sensors.** Assumes a PT1000 on J5, which suits the 1k pull-up. The
   TL331 trip has no hysteresis, so near the threshold the gate drive may
   chatter. A hysteresis resistor and routing TEMPOK to a spare AD5593R I/O
   (I/O5-7) would be good respin items.
4. **Peak polarity.** `GDRV` assumes the high level lasts for Duty % of the
   period (+peak = Vpp × (1 − D)). Confirm on a scope, including on an
   inverted driver.
5. **Waveform polarity** through the M-LVDS path (`WAVEFORM_INVERT`).
6. **RJ45 status LED polarity**, assumed active low.
7. **Enable sequencing** (waveform, then FET, then PS, then CV/Bias) and when
   to switch the aux 24 V outputs (pins 7/8).
8. **External Pulse In mode** (pin 4) and the D2 digital line purpose.
9. **I2C at 400 kHz** through ISO1540, PCA9615 and the hub.
10. **Script slot persistence** (reuse USBrepeater's LittleFS_Program code).
