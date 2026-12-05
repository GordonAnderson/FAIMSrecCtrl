# FAIMSrecCtrl — Handoff

Everything needed to pick this project up on another machine, or in a new
Claude session. Read this, then [TODO.md](TODO.md) (open work) and
[README.md](README.md) (how the firmware works).

*Last updated: 2026-12-05.*

## Where things are

| What | Where |
|---|---|
| Firmware (this repo) | github.com/GordonAnderson/FAIMSrecCtrl |
| Libraries | GAACE_Core, ArduinoThread, GAACE_Script — pulled from GitHub by `lib_deps` in platformio.ini, **not** from local folders. Push a library change before PlatformIO will see it (`pio pkg update`). |
| Board designs | `GAACE_Local/Products/MIPS/FAIMS/Rectangular/FAIMSrecModules/` — FAIMSrecCtrlR1.0, PSmoduleR1.0, FETswitchModuleR1.0 (EAGLE), I2CxlateR1.0 (KiCad 10) |
| Reference firmware | `GAACE_Local/Products/MIPS/Arduino/FAIMSrect` (4.x, single-box system) |
| Reference manual | *FAIMS Rectangular 4.0* manual in `GAACE_Local/Products/MIPS/Doc` |
| Design notes | `docs/Translator_Design.md` (selected plan), `docs/Hub_Design.md` (deferred), `docs/Bringup.md` (bench steps) |
| Bench test script | `tools/bare_teensy_test.py` (pyserial) |

## Getting running on a new machine

1. Install VS Code + PlatformIO, and `pip install pyserial` for the test script.
2. `git clone https://github.com/GordonAnderson/FAIMSrecCtrl.git`
3. Open the folder in PlatformIO, `pio run`. First build downloads the
   Teensy platform and the three GAACE libraries.
4. `pio run -t upload` (teensy-cli).
5. A build whose `SIGNATURE` differs from what's in the Teensy's EEPROM resets
   all settings on first boot. Save calibrations (`GPCAL`, `GCBCAL` output)
   before flashing such a build onto a calibrated system.

## State at handoff

- Firmware compiles cleanly for Teensy 4.0. **It has never run on hardware.**
- Boards are built. Translator board is routed; ERC/DRC and ordering pending.
- Next step is TODO.md "Now": push, PlatformIO build, bare-Teensy test, then
  Bringup.md stage 1 when the controller board is ready.

## Key decisions and why

- **I2C address clash** (every AD5593R built at 0x11; only 0x10/0x11
  possible): solved with one LTC4316 translator per module cable — J14 (FET)
  XOR 0x08, J15 (PS) XOR 0x0A. FET1 0x19, FET2 0x18, PS1 0x1B, PS2 0x1A;
  controller IC11 stays 0x11. The second module on a chain is re-strapped
  R3 → R4. Chosen over the TCA9548A hub because it salvages the built boards
  with one small board per cable. Hub code stays in (auto-detected at 0x70)
  but the hub board is deferred. At the controller respin the translators
  move onto the controller.
- **Safety interlock:** if IC11 doesn't answer at its saved address, all
  module and CV/Bias access is blocked, because a module write could also
  land on IC11 (module DO bit 5 = IC11 PSENA, the ±250 V enable).
- **Supplies:** UltraVolt 2C24-P125 (0–2000 V, 62 mA, 125 W, no current
  programming input — current DAC held at full scale). Vpp = PS voltage
  (FETs switch the full rail). Output is capacitively coupled, so duty sets
  the +/− split. Two supplies can be paralleled (diodes/resistors on the FET
  module, `SPSTRIM` balances) or drive separate FET modules (one built
  inverting for a differential output, with `SCVMODE,DIFF`).
- **PS calibration:** voltage against a meter on the supply's sense output
  (`CALPSV`); current from the Iout monitor volts, with the load changed by
  frequency (`CALPSI`). Current limit is not calibrated.
- **FET protection:** PT1000 converted directly, no calibration. Software
  trip (`SFETTL`, latched system fault) and a separate hardware trip
  (`SFETHT`, TL331 cuts that module's gate drive) kept ≥ 5 °C apart.
  Coolant flow modes OFF / CLOSED / OPEN / ANALOG. Chilled-water systems get
  a dry nitrogen purge and conformal coating.
- **I2C bus:** starts at 100 kHz until 400 kHz is proven on the cables;
  stuck-bus recovery runs automatically.

## Conventions

- Commit in small steps; each commit builds. `git diff` against the last
  good commit is the recovery path.
- Changing the `Data` / `PortConfig` layout: bump `SIGNATURE` in
  FAIMSrecCtrl.h and say so in the commit message (settings reset).
  **Only 16 bytes of settings space are left** — see TODO.md.
- Mark anything inferred rather than measured with `VERIFY` in the source,
  and list it in TODO.md.
- Command names keep the 4.x names where they exist, so old FAIMSrec.cfg
  host panels keep working where they can.
- Settings commands refuse changes while the system is enabled.

## Working with Claude on this

In a new session, point Claude at this file and TODO.md first (Claude Code
reads CLAUDE.md, which says the same, automatically). Earlier
sessions edited the repo through the desktop app's connected folders
(`GAACE_Local/Products/MIPS/platformIO`, `.../FAIMSrecModules`,
`.../MIPS/Doc`, `.../MIPS/Arduino`), built outside PlatformIO with
arm-none-eabi-gcc against the Teensy cores to check compiles, and committed
locally — pushing is done by Gordon.
