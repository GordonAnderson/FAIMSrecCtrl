# CLAUDE.md — FAIMSrecCtrl

Teensy 4.0 controller firmware for the modular FAIMS rectangular waveform
generator. Read [HANDOFF.md](HANDOFF.md) for context and
[TODO.md](TODO.md) for open work before changing anything.

## Build, upload, test

- Build: `pio run` · Upload: `pio run -t upload` (teensy-cli)
- Bare-Teensy checks: `python3 tools/bare_teensy_test.py` (needs pyserial).
  Procedure and where to record results: TODO.md, "Bare Teensy 4.0 test".
- Close any serial monitor before running the test script.
- Libraries (GAACE_Core, ArduinoThread, GAACE_Script) come from GitHub via
  `lib_deps`. Editing the sibling `../GAACE_Core` folder does nothing for this
  build until it's pushed and `pio pkg update` is run.

## Rules

- Small commits, each one builds. Gordon reviews with `git diff`.
- Do not push; Gordon pushes.
- Changing `Data` or `PortConfig` changes the saved-settings layout: bump
  `SIGNATURE` in include/FAIMSrecCtrl.h and say so in the commit message.
  Only ~16 bytes of EEPROM space are left (`static_assert` guards it).
- Mark anything not confirmed on hardware with `VERIFY` in the source and
  list it in TODO.md.
- Keep command names compatible with FAIMSrect 4.x where one exists.
- Record test results and findings in TODO.md; keep TODO.md the single list
  of open work.
- This drives 2 kV supplies. Never add a path that switches a supply or the
  ±250 V enable outside the enable/fault logic in FAIMSrecCtrl.cpp,
  Modules.cpp and Protection.cpp.
