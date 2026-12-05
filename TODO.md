# FAIMSrecCtrl — TODO

The one list of open work. The sources mark unconfirmed items with `VERIFY`;
each one is listed here too. Bench steps that settle them are in
[docs/Bringup.md](docs/Bringup.md).

## Now

- [ ] Push FAIMSrecCtrl (`main` is ahead of origin) and GAACE_Core (include
      case fix). After pushing GAACE_Core, `pio pkg update` in FAIMSrecCtrl so
      PlatformIO pulls the fix.
- [ ] Build in PlatformIO and run `tools/bare_teensy_test.py` on a bare
      Teensy 4.0 (Bringup.md stage 0).
- [ ] KiCad ERC / DRC on I2CxlateR1.0 before ordering boards.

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
