# FAIMSrec I2C Address Translator — Design Notes

Status: **selected module-bus solution.** Design capture, not yet schematic.
Rev 0.2, Dec 3, 2026. (The hub in Hub_Design.md is deferred.)

## 1. Purpose and plan

On the R1.0 boards every AD5593R shares one I2C bus, and the AD5593R has only
two address choices (0x10/0x11). The BOMs show all of them built at 0x11.

**Plan: one address translator per module cable.**

- The controller's J14 (FET chain) and J15 (PS chain) each get an inline
  translator board, each with its own XOR value.
- On a chain, up to two modules are told apart by their A0 strap: 0x11 as
  built, or 0x10 with R3 → R4.
- The controller IC11 stays at **0x11**, untranslated, with no rework.

This covers every expected system with at most **two translators** and no
respin:

| System | Translators | Board changes |
|---|---|---|
| 3 modules: controller + PS + FET (most systems) | 2 | None |
| 4 modules: dual FET *or* dual PS | 2 | R3 → R4 on the second module of the pair |
| 5 modules: dual FET + dual PS (largest expected) | 2 | R3 → R4 on FET2 and PS2 |

Long term, the two translators move onto the controller at its respin
(section 9). Then the PS and FET modules never need a respin.

## 2. Address map

The translation is a bit-by-bit XOR of the 7-bit address; the R/W bit is not
changed.

| Cable | Translator XOR | Module strapped 0x11 (as built) | Module strapped 0x10 (R3 → R4) |
|---|---|---|---|
| J14, FET chain | **0x08** | FET1 → **0x19** | FET2 → **0x18** |
| J15, PS chain | **0x0A** | PS1 → **0x1B** | PS2 → **0x1A** |
| none | – | Controller IC11 **0x11** | – |

- None of these clash with each other, with 0x10/0x11, with 0x70 (the hub
  address, if ever used) or with the reserved addresses (0x00–0x07,
  0x78–0x7F).
- **Don't connect a module straight to J14/J15 without its translator.**
  At 0x11 it would clash with IC11. The firmware blocks any port whose
  address equals IC11's, but an untranslated module still sits on the bus
  and answers IC11's traffic. Module DO bit 5 is IC11's PSENA, the
  ±250 V converter enable.
- **VERIFY the straps on the built boards** before relying on the BOMs: R3
  fitted / R4 open on the modules, R40 fitted / R41 open on the controller.

### Alternative for a 3-module system with one translator
Rework the controller to 0x10 (R40 → R41) and leave the PS module
untranslated on J15 at 0x11. Only the FET cable then needs a translator
(0x19). This was option A in rev 0.1. It still works (`SCTRLADD,10`), but it
breaks the "every cable has a translator" rule. Use it only for bench tests.

## 3. Topology

```
                    ┌─ T(0x08) ─ FET1 (0x11→0x19) ─ FET2 (0x10→0x18)      [D1 waveform]
 Controller ── J14 ─┘
 IC11 @ 0x11
            ── J15 ── T(0x0A) ─ PS1  (0x11→0x1B) ─ PS2  (0x10→0x1A)       [D2]
```

- The translator sits between the controller and the first module of the
  chain. Everything behind it is translated.
- The modules' two RJ45s are paralleled, so the second module daisy-chains
  off the first.
- **Termination:**
  - controller ↔ translator is one link, terminated at both ends;
  - translator ↔ chain is another, terminated at the translator and at the
    **last** module only;
  - the middle module of a two-module chain is left unterminated (jumpers
    open). Same rule for the digital line (module JP1).

## 4. Board block diagram

```
 RJ45 IN (from controller) ─┬─ pins 1-4 ─ PCA9615 ─ SDA/SCL ─ LTC4316 IN
                            │                                    │ XOR (jumper: 0x08 / 0x0A)
                            │                                   OUT
                            │            PCA9615 ─ SDA/SCL ──────┘
 RJ45 OUT (to module chain)─┴─ pins 1-4 ─┘
                            └─ pins 5, 6 (digital line), 7 (+3V3 iso), 8 (GNDA): straight through
```

All circuitry is on the isolated domain (GNDA, pin 8), powered from pin 7.
There is **one board design for both cables**. A jumper selects the XOR
value, and the silkscreen marks "FET / J14 = 0x08" and "PS / J15 = 0x0A".

## 5. Circuit

### 5.1 Cable side (×2: IN and OUT)
- RJ45 (RJHSE3381) and a PCA9615. **Reuse the "Module communications"
  sheet** of the R1.0 modules for each side, without the ISO1540. That gives
  the PCA9615, its termination network and jumpers, and its decoupling,
  already proven on the modules.
- Both PCA9615s are fitted with termination (see section 3). PCA9615 EN is
  tied high.

### 5.2 LTC4316 (MSOP-10)

| Pin | Name | Connection |
|---|---|---|
| 1 | GND | GNDA |
| 2 | XORH | **GND** (a6–a4 = 000), with an optional jumper to VCC for pass-through, a debug aid |
| 3 | XORL | Divider, 1%: RLB = **1.00 MΩ** to GND; RLT selected by jumper: **887 kΩ** → 1000 = **0x08** (FET), or **523 kΩ** → 1010 = **0x0A** (PS) |
| 4 | VCC | +3V3 iso, 0.1 µF to GND |
| 5 | ENABLE | VCC through 10 kΩ. A low-to-high edge re-reads XORL/XORH. Add a test point |
| 6 | READY | Open drain. 10 kΩ pull-up and a "translating" LED, e.g. on the RJ45 LED pins |
| 7 | SDAIN | IN-side PCA9615 SDA (controller side) |
| 8 | SDAOUT | OUT-side PCA9615 SDA (module side) |
| 9 | SCLOUT | OUT-side PCA9615 SCL |
| 10 | SCLIN | IN-side PCA9615 SCL |

- Pull-ups are needed on all four single-ended lines (SDAIN, SCLIN, SDAOUT,
  SCLOUT), e.g. 4.7 kΩ to +3V3.
- The XOR values are read at power-up and on an ENABLE rising edge. **Change
  the jumper only with the power off**, or pulse ENABLE afterwards.

XORL table, from the LTC4316 datasheet (1% resistors). Useful if a third
value is ever needed:

| a3a2a1a0 | RLT | RLB | | a3a2a1a0 | RLT | RLB |
|---|---|---|---|---|---|---|
| 0000 | open | short | | 1000 | 887k | 1.00M |
| 0001 | 976k | 102k | | 1001 | 681k | 1.00M |
| 0010 | 976k | 182k | | 1010 | 523k | 1.00M |
| 0011 | 1.00M | 280k | | 1011 | 392k | 1.00M |
| 0100 | 1.00M | 392k | | 1100 | 280k | 1.00M |
| 0101 | 1.00M | 523k | | 1101 | 182k | 976k |
| 0110 | 1.00M | 681k | | 1110 | 102k | 976k |
| 0111 | 1.00M | 887k | | 1111 | short | open |

XORH uses the same values for 000–111, on bits a6–a4.

### 5.3 Pass-through pins
- **Pins 5/6 (digital line; the D1 waveform on J14):** route as a 100 Ω
  differential pair, short and stub-free. Not terminated on the translator.
- **Pins 7/8:** pass through, and also feed the translator logic.
- **Pins 9–12 (RJ45 LEDs):** local. Use them for power and READY.

## 6. Timing / limits (LTC4316 datasheet)

- VCC is 2.25–5.5 V, so the 3.3 V isolated rail is fine.
- The maximum I2C clock is **400 kHz**, which is what the firmware uses.
- SDAOUT fall delay is 170 ns typical, 300 ns max. This adds to the delays of
  the ISO1540, the two extra PCA9615s and, on a two-module chain, the extra
  cable. If acknowledges are marginal, drop `Wire.setClock` to 100 kHz in
  `setup()`.
- A stuck-bus timeout (~30 ms) aborts translation and reconnects, so the chip
  recovers by itself. It waits ~120 µs of bus idle after power-up or enable.

## 7. Firmware setup

With no hub at 0x70 the firmware runs in **address mode**. Each port has a
saved module address (`SMADDR`), and IC11's address is saved too
(`SCTRLADD`). A port is unusable if its address equals IC11's or another
port's. If IC11 doesn't answer at its saved address, all module and CV/Bias
access is blocked. The defaults are IC11 = 0x11 and every port = 0x11, so no
port works until its translated address is set.

**3-module system (PS + FET):**
```
SCTRLADD,11
SMTYPE,0,PS
SMADDR,0,1B
SMTYPE,1,FET
SMADDR,1,19
RESCAN
GMODS
SAVE
```

**5-module system** (dual PS + dual FET; PS2 and FET2 re-strapped to 0x10):
```
SCTRLADD,11
SMTYPE,0,PS
SMADDR,0,1B
SMNAME,0,PS1
SMTYPE,1,PS
SMADDR,1,1A
SMNAME,1,PS2
SMTYPE,2,FET
SMADDR,2,19
SMNAME,2,FET1
SMTYPE,3,FET
SMADDR,3,18
SMNAME,3,FET2
RESCAN
GMODS
SAVE
```
For a 4-module system, use the matching subset.

`GMODS` lists the mode, the controller address and whether IC11 was found,
then one line per port: `port,type,addr,name,present,ready`.

## 8. Bring-up

1. Controller alone. Check `GMODS` shows IC11 found at 0x11.
2. Translator alone on J14, with no module behind it. Check READY goes high,
   and that +3V3 and GNDA pass through.
3. Pass-through jumper fitted (XORH to VCC) and one module behind it: it
   should answer at 0x11, so expect the IC11 clash and don't enable. Remove
   the jumper: the module should answer at **0x19 (FET jumper)** or
   **0x1B (PS jumper)** and not at 0x11.
4. Scope the I2C at the far module at 400 kHz, with one and then two modules
   on the chain. Check the ACK timing margin.
5. FET chain: scope D1 at each FET module at 1 kHz and 100 kHz, and compare
   with no translator in line. Check edge rate and reflections; the middle
   module is unterminated.
6. Full system, then `SFMENA,TRUE` at low PS voltage.

## 9. Long term: translators on the controller (respin)

At the controller respin:

- Split the shared PCA9615 into **two separate paths**, one for J14 and one
  for J15.
- Put an LTC4316 in each path, on the plain two-wire side, after the
  ISO1540, with fixed XOR **0x08 (J14)** and **0x0A (J15)**.
- Keep IC11 on the controller's own local bus at 0x11, or move it to its own
  I2C bus (Wire2, pins 24/25 on the Teensy 4.0).

Result:
- no external translator boards;
- the R1.0 PS and FET modules are used as they are, with the only
  per-module setting being the A0 strap on the second module of a pair;
- the firmware address map in section 2 is unchanged, so no firmware change.

If the modules are respun for other reasons, make A0 a jumper so the second
module of a pair needs no resistor rework.

## 10. Open items

- Confirm the strap resistors on the built boards (section 2).
- Pin 7 power budget: each translator adds two PCA9615s and an LTC4316. That's
  small, but it adds to the paralleled isolated 3.3 V converters (Hub_Design.md
  §5).
- Check I2C and D1 integrity on two-module chains (section 8, steps 4–5).
