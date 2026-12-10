// =============================================================================
//  FAIMSrecCtrl — MODULE HEADER
//  Rectangular waveform FAIMS system controller (FAIMSrecCtrlR1.0, Teensy 4.0)
// =============================================================================
//
//  System: one controller + N power-supply (PS) modules + N FET switch modules.
//  Two ways to give every AD5593R a unique view (selected automatically):
//    Address mode — the selected plan: one LTC4316 translator per module
//                   cable (J14 FET chain XOR 0x08, J15 PS chain XOR 0x0A),
//                   modules on a chain told apart by A0 strap
//                   (docs/Translator_Design.md).
//    Hub mode     — TCA9548A at HUB_ADDR found; one module per hub channel,
//                   port = channel (docs/Hub_Design.md, deferred).
//  Each port's module address (Port[].Addr) and the controller IC11 address
//  (CtrlAddr) are saved settings, so both rework options are supported.
//
//  Pin and AD5593R channel assignments below were taken from
//  FAIMSrecCtrlR1.0.sch / PSmoduleR1.0.sch / FETswitchModuleR1.0.sch.
//  Items marked VERIFY are inferred and need bench confirmation.
// =============================================================================
#pragma once
#include <Arduino.h>
#include <Devices.h>

#define SIGNATURE  0xAA55A5AC     // Change when the Data layout changes

#ifndef HUB_CHANNELS
#define HUB_CHANNELS 8
#endif

// ── Teensy 4.0 pin assignments (FAIMSrecCtrlR1.0) ────────────────────────────
#define RFONLED     0     // RF ON LED, active low (LED cathode)
#define STATUSLED   1     // Status/fault LED, active low
#define TRIGOUT     2     // Trigger out (via IC3 buffer to BNC J9)
// IC3 on the R1.0 boards is a 74LVC1G14 (marked C14), which inverts; the
// schematic says 74LVC1G17. true = drive pin 2 low for J9 high. Set false
// (e.g. -DTRIGOUT_INVERT=false in build_flags) for a board with a 1G17.
#ifndef TRIGOUT_INVERT
#define TRIGOUT_INVERT true
#endif
#define TRIGIN      3     // Trigger in (BNC J10)
#define PULSEIN     4     // JP2: external Pulse In (BNC J11) or D2IN — VERIFY use
#define CONTROLPB   5     // Front panel Mode push button
#define AUX24VENA2  7     // Aux 24V supply output 2 enable (Q4)
#define AUX24VENA1  8     // Aux 24V supply output 1 enable (Q3)
#define BUZZER      11    // Buzzer driver (Q5 -> J12)
#define RFONLT      12    // RF ON light driver (Q6 -> J13)
#define D2STAT      15    // PS port (J15) RJ45 status LED, active low
#define D2DIR       16    // PS port digital line direction, HIGH = transmit
#define D2OUT       17    // PS port digital line data out
#define D1IN        20    // FET port digital line data in
#define D1STAT      21    // FET port (J14) RJ45 status LED, active low
#define D1DIR       22    // FET port digital line direction, HIGH = transmit
#define D1OUT       23    // FET port digital line = FAIMS waveform (FlexPWM4.1)
#define SDA0        18    // Wire: controller AD5593R + isolated module bus
#define SCL0        19

#define WAVEFORM_PIN  D1OUT

// ── I2C addresses ────────────────────────────────────────────────────────────
#define HUB_ADDR          0x70    // TCA9548A (A2..A0 = 0)
#define DEF_MODULE_ADDR   0x11    // Module AD5593R as built (R3 fitted, R4 open per BOM).
                                  // Equals DEF_CTRL_ADDR on purpose: a port is unusable
                                  // until its translated address is set with SMADDR.
#define DEF_CTRL_ADDR     0x11    // Controller IC11 as built (R40 fitted), untranslated
// Translated module addresses (docs/Translator_Design.md section 2)
#define ADDR_FET1         0x19    // J14 translator XOR 0x08, module strapped 0x11
#define ADDR_FET2         0x18    // J14 translator XOR 0x08, module strapped 0x10
#define ADDR_PS1          0x1B    // J15 translator XOR 0x0A, module strapped 0x11
#define ADDR_PS2          0x1A    // J15 translator XOR 0x0A, module strapped 0x10

// ── Controller AD5593R (IC11) channel map — matches FAIMSrect 4.x ────────────
#define CVSET        0    // DAC  CV coarse     -> HVAMP-250 IC12
#define CVMON        1    // ADC  CV monitor
#define BIASSET      2    // DAC  Bias coarse   -> HVAMP-250 IC13
#define BIASMON      3    // ADC  Bias monitor
#define PSENA        5    // DO   +-250V converter enable (Q7), 1 = on
#define CVSETfine    6    // DAC  CV fine
#define BIASSETfine  7    // DAC  Bias fine

// ── Limits ───────────────────────────────────────────────────────────────────
#define MAXV         2000     // Peak-to-peak RF voltage limit
#define MAXPWR       250      // Total system power limit, W (2 x 125 W supplies)

// ── Default HV supply: UltraVolt 2C24-P125 ──────────────────────────────────
//  0-2000 V, 62 mA, 125 W; Vprog 0-5 V (PS module op-amp gain 2 from the
//  0-2.5 V DAC); no current-programming input on the standard part, so the
//  PS module current-control DAC is held at full scale.
#define PS_VMAX      2000.0f  // V
#define PS_IMAX      62.0f    // mA
#define PS_PMAX      125.0f   // W
#define PS_IMON_MAV  52.0f    // Iout monitor scale, mA per volt (datasheet)
#define FILTER       0.1f

// ── FET module heatsink RTD and coolant flow input ──────────────────────────
//  RTD (J5): PT1000 from the module 3.3 V through R9 (1k), read on AD5593R
//  I/O1; TL331 compares it with the I/O0 DAC and cuts the gate drive (not
//  latched, not visible to the firmware). Linear PT1000 math, no calibration.
#define RTD_PULLUP   1000.0f  // R9, ohms
#define RTD_VSUPPLY  3.3f     // module 3.3 V (LT1129)
#define RTD_R0       1000.0f  // PT1000 at 0 C
#define RTD_ALPHA    0.00385f // per C
#define ADC_VREF     2.5f     // AD5593R ADC / DAC full scale, V
#define RTD_V_OPEN   2.45f    // ADC near full scale: RTD open (2.45 V = ~490 C)
#define RTD_V_SHORT  0.5f     // well below 0 C: RTD shorted
#define HWTRIP_MARGIN 5.0f    // hardware trip must be at least this far above the software limit, C
//  Flow (J6): 1k pull-up to 3.3 V, 0.1 uF to ground, I/O2. Two-pin input: a
//  flow switch or a passive/2-wire analog sensor (not a powered pulse sensor).
#define FLOW_OFF     0        // not checked (air cooling)
#define FLOW_CLOSED  1        // switch closed = coolant flowing
#define FLOW_OPEN    2        // switch open = coolant flowing
#define FLOW_ANALOG  3        // analog value (adc[1] cal) must be >= FlowMin
#define FLOW_SW_LOW  1.0f     // switch input below this = closed, V
#define FLOW_SW_HIGH 2.0f     // switch input above this = open, V
#define FLOW_FAULT_TICKS 20   // no flow for this many 25 mS ticks (0.5 s) = fault

// ── CV / Bias output modes ──────────────────────────────────────────────────
#define CV_SE     0     // single-ended: CV amp = CV, Bias amp = Bias
#define CV_DIFF   1     // differential: CV amp = Bias + CV/2, Bias amp = Bias - CV/2
#define CVAMP_MAX 250.0f  // HVAMP-250 output limit, V

// ── Module types (one per hub port, set by command and saved) ────────────────
enum ModuleType : uint8_t
{
  MOD_NONE = 0,
  MOD_PS   = 1,
  MOD_FET  = 2
};

// ── Per-port module configuration and calibration (persistent) ───────────────
//  PS module:  dac[0]=voltage ctrl, dac[1]=current ctrl, adc[0]=V mon, adc[1]=I mon
//  FET module: dac[0]=temp threshold, adc[0]=heatsink temp, adc[1]=flow
//
//  Drivers: a FET module and the PS modules assigned to it (PS Driver = the
//  FET module's port number). Every PS on a driver is set to the driver Vpp
//  plus its own Trim; two PS on one driver run in parallel (diode/resistor
//  combined on the FET module), Trim balances their load.
typedef struct
{
  ModuleType  Type;
  uint8_t     Addr;           // Module AD5593R I2C address as seen by the controller
  char        Name[12];       // e.g. "HV+", "HV-", "FET1"
  float       Vset;           // PS: manual setpoint when not assigned to a driver, V
  float       Pmax;           // PS: supply power limit, W.  FET: driver power limit, W
  float       TempLimit;      // FET: heatsink software trip (system shut down), C
  float       FlowMin;        // FET: minimum flow in FLOW_ANALOG mode, sensor units
  DACchan     dac[2];
  ADCchan     adc[2];
  int8_t      Driver;         // PS: FET port this supply feeds, -1 = none (uses Vset)
  bool        Invert;         // FET: output inverted in hardware (differential pair)
  float       Trim;           // PS: added to the driver Vpp for this supply, V
  float       Vmax;           // PS: rated output voltage, V
  float       Imax;           // PS: rated output current, mA
  float       ImonScale;      // PS: Iout monitor scale, mA/V (used by CALPSI)
  float       Vpp;            // FET: driver peak-to-peak voltage, V
  float       LoadC;          // FET: driver load capacitance, pF
  float       HwTrip;         // FET: hardware (comparator) heatsink trip, C
  uint8_t     FlowMode;       // FET: FLOW_OFF / FLOW_CLOSED / FLOW_OPEN / FLOW_ANALOG
} PortConfig;

// ── Persistent data ──────────────────────────────────────────────────────────
typedef struct
{
  int16_t       Size;
  char          Name[20];
  int8_t        Rev;
  // Waveform
  bool          Enable;
  int           Freq;           // Hz
  float         Duty;           // %
  float         Voltage;        // Peak to peak, V
  float         MaxPower;       // W
  float         LoadC;          // pF
  // CV / Bias
  float         CV;
  float         Bias;
  bool          RevCVbias;
  uint8_t       CVmode;         // CV_SE: amps are CV and Bias; CV_DIFF: Bias +/- CV/2
  float         CValt;
  bool          EnableAlt;
  float         CVstart;
  float         CVstop;
  int           Duration;       // mS
  bool          ScanExtTrig;
  DACchan       CVsetCtrl;
  ADCchan       CVmon;
  DACchan       BIASsetCtrl;
  ADCchan       BIASmon;
  // Module bus
  uint8_t       CtrlAddr;       // Controller IC11 address (0x11 as built; 0x10 if R40->R41)
  uint16_t      I2CkHz;         // Module bus clock, 100 or 400 kHz (SI2CCLK)
  PortConfig    Port[HUB_CHANNELS];
  unsigned int  Signature;
} Data;

// ── Runtime (not saved) ──────────────────────────────────────────────────────
typedef struct
{
  bool   present;        // AD5593R answered on this hub channel
  bool   initialized;    // AD5593R configured for the port's module type
  float  mon[2];         // Filtered monitor values: PS V, mA; FET temp C, flow
  float  flowV;          // FET: flow input voltage (unfiltered)
  uint8_t rtdErr;        // FET: 0 ok, 1 open, 2 short
  uint8_t flowBad;       // FET: consecutive ticks without flow
  bool   enabled;
  bool   fault;
} PortState;

extern Data       data;
extern PortState  portState[HUB_CHANNELS];
extern float      CVmonV, BIASmonV, power;
extern bool       faultLatched;

// ── Forward declarations ─────────────────────────────────────────────────────
void SaveSettings(void);
void RestoreSettings(void);
void bootloader(void);
void systemEnable(bool ena);

// Waveform.cpp
void waveformInit(void);
void waveformApply(bool update = false);
void waveformOff(void);

// CVbias.cpp
void cvBiasInit(void);
void cvBiasUpdate(bool update = false);
void cvBiasEnable(bool ena);
void setCVvalue(float v);
void calCV(void);
void calBias(void);
void setCVbiasCal(void);
void getCVbiasCal(void);
void setCVmode(void);
void getCVmode(void);

// Scan.cpp
void startToggle(void);
void startScan(void);
void stopScan(void);
void isScanning(void);
void scanInit(void);
bool scanActive(void);

// Protection.cpp
void protectionUpdate(void);
void clearFault(void);
void reportFault(const char *why);

// Scripts.cpp
void scriptsInit(void);
