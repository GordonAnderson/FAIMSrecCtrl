// =============================================================================
//  FAIMSrecCtrl — Rectangular waveform FAIMS system controller
//  FAIMSrecCtrlR1.0 board, Teensy 4.0, GAACE_Core + GAACE_Script
// =============================================================================
//
//  Built from the GAACE Application Template (section layout and TODO style),
//  adapted for Teensy:
//    - Settings persist in Teensy EEPROM emulation (survives firmware uploads),
//      not SAMD FlashStorage / SPI flash.
//    - BLOAD reboots into the Teensy loader.
//    - UseWireClient is off: the controller is the I2C master of the module bus.
//
//  File map
//    FAIMSrecCtrl.cpp  this file: commands, settings, enable sequencing, Update()
//    Hub.cpp           TCA9548A hub + module AD5593R access (only file that
//                      knows where the hub is)
//    Modules.cpp       PS / FET module drivers, per-port commands
//    Waveform.cpp      frequency / duty on D1OUT (pin 23)
//    CVbias.cpp        CV / Bias on the controller AD5593R
//    Scan.cpp          CV toggle / ramp, trigger in/out
//    Protection.cpp    power limits, module faults
//    Scripts.cpp       GAACE_Script runtime + syscalls
//    I2Cbus.cpp        bus clock, stuck-bus recovery, I2CSCAN / I2CRD / I2CWR
//
//  Open hardware/scaling items are listed in TODO.md; search for VERIFY in
//  the sources.
// =============================================================================

#define AppName     "FAIMSrecCtrl"
#define UseThreads  true

#include "FAIMSrecCtrl.h"
#include "Hub.h"
#include "Modules.h"
#include "I2Cbus.h"

#include <Arduino.h>
#include <Wire.h>
#include <EEPROM.h>
#include <RingBuffer.h>
#include <commandProcessor.h>
#include <charAllocate.h>
#include <debug.h>
#include <Errors.h>
#include <Devices.h>
#include <Thread.h>
#include <ThreadController.h>
#include <threadCommands.h>
#include <string.h>
#include <strings.h>

// =============================================================================
//  SECTION 1 — GLOBAL STATE
// =============================================================================
#define EEPROM_ADDR  0
static_assert(sizeof(Data) <= E2END + 1 - EEPROM_ADDR,
              "Data no longer fits Teensy EEPROM emulation; move to LittleFS_Program");

Data      data;
PortState portState[HUB_CHANNELS];

ThreadController control = ThreadController();
Thread SystemThread = Thread();

extern uint32_t enableTime;
void getFault(void);
void clearFaultCmd(void);
void scriptsPoll(void);

// Factory defaults. CV/Bias calibrations are the 4.x values (same HVAMP-250
// circuit) — re-check on the new board.
Data Rev_1_data =
{
  sizeof(Data),
  AppName,
  1,
  false,                  // Enable
  10000,                  // Freq, Hz
  33,                     // Duty, %
  200,                    // Voltage, Vpp
  MAXPWR,                 // MaxPower, W
  0,                      // LoadC, pF
  0, 0,                   // CV, Bias
  false,                  // RevCVbias
  CV_SE,                  // CVmode
  0, false,               // CValt, EnableAlt
  0, 100,                 // CVstart, CVstop
  1000, false,            // Duration mS, ScanExtTrig
  {CVSET,   121.35, 32671.58},
  {CVMON,   119.52, 32626.55},
  {BIASSET, 120.90, 32644.00},
  {BIASMON, 119.19, 32644.00},
  DEF_CTRL_ADDR,          // CtrlAddr (0x11 as built)
  I2C_KHZ_DEFAULT,        // I2CkHz
  {},                     // Port[] — filled by defaultPortConfig()
  SIGNATURE
};

const char *Version = AppName ", version 0.1 Dec 3, 2026";

commandProcessor cp;
debug            dbg(&cp);
threadCommands   tcmds(&cp, &control);

// =============================================================================
//  SECTION 2 — ENABLE SEQUENCING
// =============================================================================
//  Enable flashes RF ON 3 times (non-blocking, run from Update()), then:
//    waveform -> FET modules -> PS modules -> CV/Bias supplies
//  Disable is immediate, in reverse order.
#define FLASH_TICKS  6          // Update() ticks per flash half period (6 x 25 mS = 150 mS)
#define FLASH_HALVES 6          // 3 flashes: on/off x 3, ~0.9 s before outputs come on
static int enableSeq = 0;    // >0: Update() ticks left in the enable flash sequence

static void outputsOn(void)
{
  waveformApply(true);
  modulesApplySetpoints(true);
  modulesEnable(true);         // FET then PS (see Modules.cpp)
  cvBiasUpdate(true);
  cvBiasEnable(true);
  digitalWrite(RFONLED, LOW);
  digitalWrite(RFONLT, HIGH);
  digitalWrite(D1STAT, LOW);
  enableTime = millis();
}

void systemEnable(bool ena)
{
  if (ena)
  {
    if (faultLatched || data.Enable || enableSeq) return;
    enableSeq = FLASH_HALVES * FLASH_TICKS;   // 3 flashes, handled in Update()
    return;
  }
  enableSeq = 0;
  data.Enable = false;
  if (scanActive()) { /* scan keeps running on CV only; CV supply is off */ }
  cvBiasEnable(false);
  modulesEnable(false);        // PS then FET
  waveformOff();
  digitalWrite(RFONLED, HIGH);
  digitalWrite(RFONLT, LOW);
  digitalWrite(D1STAT, HIGH);
}

static void enableSeqTick(void)
{
  if (!enableSeq) return;
  int half = (enableSeq - 1) / FLASH_TICKS;  // FLASH_HALVES-1 .. 0; odd = LED on
  digitalWrite(RFONLED, (half & 1) ? LOW : HIGH);
  if (--enableSeq == 0)
  {
    data.Enable = true;
    outputsOn();
  }
}

// =============================================================================
//  SECTION 3 — COMMAND HANDLERS
// =============================================================================
static void setEnable(void)
{
  char *v;
  if (!cp.getValue(&v, "TRUE,FALSE")) { cp.sendNAK(ERR_BADARG); return; }
  bool ena = strcmp(v, "TRUE") == 0;
  if (ena && faultLatched) { cp.sendNAK(ERR_BADARG); return; }
  cp.sendACK();
  systemEnable(ena);
}

static void getEnable(void)
{
  cp.sendACK(false);
  cp.println(data.Enable);
}

static void getVersionCmd(void) { cp.sendACK(false); cp.println(Version); }

// SV,Vpp / SLOADC,pF — 4.x-compatible: apply to every FET driver at once
static void setAllVpp(void)
{
  float v;
  if (!cp.getValue(&v, 0, MAXV)) { cp.sendNAK(ERR_VALUERANGE); return; }
  data.Voltage = v;
  for (int8_t i = 0; i < HUB_CHANNELS; i++) if (isDriver(i)) data.Port[i].Vpp = v;
  cp.sendACK();
}
static void setAllLoadC(void)
{
  float c;
  if (!cp.getValue(&c, 0, 1000)) { cp.sendNAK(ERR_VALUERANGE); return; }
  data.LoadC = c;
  for (int8_t i = 0; i < HUB_CHANNELS; i++) if (isDriver(i)) data.Port[i].LoadC = c;
  cp.sendACK();
}

static int   freqLimits[]  = {1000, 100000};
static float dutyLimits[]  = {1, 99};
static float cvLimits[]    = {-250, 250};
static float pwrLimits[]   = {0, 1000};
static int   durLimits[]   = {10, 10000000};

// =============================================================================
//  SECTION 4 — COMMAND TABLE
// =============================================================================
//  Names follow FAIMSrect 4.x so FAIMSrec.cfg keeps working where it can.
//  Module (per hub port) commands live in Modules.cpp.
Command cmds[] =
{
  // Identification & persistence
  {"GVER",     CMDfunction,  0, (void *)getVersionCmd,   NULL, "Firmware version"},
  {"?NAME",    CMDstr,      -1, (void *)&data.Name,      NULL, "System name"},
  {"SAVE",     CMDfunction,  0, (void *)SaveSettings,    NULL, "Save settings and calibration to EEPROM"},
  {"RESTORE",  CMDfunction,  0, (void *)RestoreSettings, NULL, "Restore settings from EEPROM"},
  {"BLOAD",    CMDfunction,  0, (void *)bootloader,      NULL, "Reboot into the Teensy loader"},
  // Waveform
  {"SFMENA",   CMDfunction,  1, (void *)setEnable,       NULL, "FAIMS enable, TRUE or FALSE"},
  {"GFMENA",   CMDfunction,  0, (void *)getEnable,       NULL, "FAIMS enable state"},
  {"?FREQ",    CMDint,      -1, (void *)&data.Freq,      freqLimits, "FAIMS frequency, Hz"},
  {"?DUTY",    CMDfloat,    -1, (void *)&data.Duty,      dutyLimits, "FAIMS duty cycle, %"},
  {"SV",       CMDfunction,  1, (void *)setAllVpp,       NULL, "Peak to peak voltage for all drivers (per driver: SDRVV)"},
  {"GV",       CMDfloat,     0, (void *)&data.Voltage,   NULL, "Last SV value"},
  {"SLOADC",   CMDfunction,  1, (void *)setAllLoadC,     NULL, "Load capacitance for all drivers, pF (per driver: SDRVLC)"},
  {"GLOADC",   CMDfloat,     0, (void *)&data.LoadC,     NULL, "Last SLOADC value"},
  {"?MAXPWR",  CMDfloat,    -1, (void *)&data.MaxPower,  pwrLimits,  "Maximum total system power, W"},
  // CV and Bias
  {"?REVCVB",  CMDbool,     -1, (void *)&data.RevCVbias, NULL, "Swap Bias and CV outputs"},
  {"SCVMODE",  CMDfunction,  1, (void *)setCVmode,       NULL, "CV/Bias outputs: SE (CV, Bias) or DIFF (Bias +/- CV/2)"},
  {"GCVMODE",  CMDfunction,  0, (void *)getCVmode,       NULL, "CV/Bias output mode"},
  {"?CV",      CMDfloat,    -1, (void *)&data.CV,        cvLimits, "CV, V"},
  {"GCVV",     CMDfloat,     0, (void *)&CVmonV,         NULL, "CV monitor, V"},
  {"?BIAS",    CMDfloat,    -1, (void *)&data.Bias,      cvLimits, "Bias, V"},
  {"GBIASV",   CMDfloat,     0, (void *)&BIASmonV,       NULL, "Bias monitor, V"},
  {"CALCV",    CMDfunction,  2, (void *)calCV,           NULL, "CV cal point: 1|2,meter V (enabled, CV set)"},
  {"CALBIAS",  CMDfunction,  2, (void *)calBias,         NULL, "Bias cal point: 1|2,meter V (enabled, Bias set)"},
  {"SCBCAL",   CMDfunction,  4, (void *)setCVbiasCal,    NULL, "Set CV/Bias cal: CV|BIAS,D|A,m,b"},
  {"GCBCAL",   CMDfunction,  2, (void *)getCVbiasCal,    NULL, "Get CV/Bias cal: CV|BIAS,D|A"},
  {"?CVALT",   CMDfloat,    -1, (void *)&data.CValt,     cvLimits, "Alternate CV, V"},
  {"?ALTENA",  CMDbool,     -1, (void *)&data.EnableAlt, NULL, "Trig In selects alternate CV"},
  {"?CVSTRT",  CMDfloat,    -1, (void *)&data.CVstart,   cvLimits, "CV scan start, V"},
  {"?CVSTP",   CMDfloat,    -1, (void *)&data.CVstop,    cvLimits, "CV scan stop, V"},
  {"?DUR",     CMDint,      -1, (void *)&data.Duration,  durLimits, "Scan / toggle duration, mS"},
  {"?SCNTRG",  CMDbool,     -1, (void *)&data.ScanExtTrig, NULL, "Trig In starts CV scan"},
  {"TOGGLE",   CMDfunction,  0, (void *)startToggle,     NULL, "Start CV toggle"},
  {"SCAN",     CMDfunction,  0, (void *)startScan,       NULL, "Start CV scan"},
  {"STOP",     CMDfunction,  0, (void *)stopScan,        NULL, "Stop CV scan / toggle"},
  {"ISSCN",    CMDfunction,  0, (void *)isScanning,      NULL, "TRUE if scanning"},
  // Monitors / faults
  {"GPWR",     CMDfloat,     0, (void *)&power,          NULL, "Total PS power, W"},
  {"GFAULT",   CMDfunction,  0, (void *)getFault,        NULL, "Latched fault reason or NONE"},
  {"CLRFAULT", CMDfunction,  0, (void *)clearFaultCmd,   NULL, "Clear latched fault"},
  {NULL}
};
static CommandList cmdList = {cmds, NULL};

// =============================================================================
//  SECTION 5 — DEBUG CALLBACK
// =============================================================================
void Debug(void)
{
  // Bring-up helper: report hub + module probe results
  cp.print("Hub: "); cp.println(hubPresent());
  for (int i = 0; i < HUB_CHANNELS; i++)
  {
    cp.print("Port "); cp.print(i); cp.print(" AD5593R: ");
    cp.println(modProbe(i));
  }
  hubSelect(-1);
}

// =============================================================================
//  SECTION 6 — PERIODIC UPDATE (25 mS)
// =============================================================================
static void modeButton(void)
{
  static bool last = HIGH;
  static uint32_t tChange = 0;
  bool now = digitalRead(CONTROLPB);
  if (now != last && (millis() - tChange) > 50)
  {
    tChange = millis();
    last = now;
    if (now == HIGH)                         // on release
    {
      if (faultLatched) clearFault();
      else systemEnable(!(data.Enable || enableSeq));
    }
  }
}

void Update(void)
{
  i2cService();                    // stuck-bus recovery, before any transfer this tick
  enableSeqTick();
  modeButton();
  modulesUpdate();
  cvBiasUpdate(false);
  waveformApply(false);
  protectionUpdate();
}

// =============================================================================
//  SECTION 7 — SETUP / LOOP
// =============================================================================
void setup()
{
  // Outputs to a safe state first
  pinMode(RFONLED, OUTPUT);   digitalWrite(RFONLED, HIGH);
  pinMode(STATUSLED, OUTPUT); digitalWrite(STATUSLED, HIGH);
  pinMode(BUZZER, OUTPUT);    digitalWrite(BUZZER, LOW);
  pinMode(RFONLT, OUTPUT);    digitalWrite(RFONLT, LOW);
  pinMode(D1STAT, OUTPUT);    digitalWrite(D1STAT, HIGH);
  pinMode(D2STAT, OUTPUT);    digitalWrite(D2STAT, HIGH);
  pinMode(AUX24VENA1, OUTPUT); digitalWrite(AUX24VENA1, LOW);   // VERIFY: when to power aux outputs
  pinMode(AUX24VENA2, OUTPUT); digitalWrite(AUX24VENA2, LOW);
  pinMode(CONTROLPB, INPUT_PULLUP);
  pinMode(PULSEIN, INPUT);
  waveformInit();

  // Settings
  EEPROM.get(EEPROM_ADDR, data);
  if ((data.Signature != SIGNATURE) || (data.Size != sizeof(Data)))
  {
    data = Rev_1_data;
    for (int8_t i = 0; i < HUB_CHANNELS; i++) { data.Port[i].Addr = DEF_MODULE_ADDR; defaultPortConfig(i, MOD_NONE); }
  }
  data.Enable = false;                       // always power up disabled

  // Commands
  Serial.begin(0);
  cp.registerStream(&Serial);
  cp.registerCommands(&cmdList);
  cp.registerCommands(moduleCmdList());
  cp.registerCommands(i2cCmdList());
  cp.registerCommands(tcmds.threadCmdList());
  cp.registerCommands(dbg.debugCommands());
  dbg.registerDebugFunction(Debug);

  // I2C: controller AD5593R + hub + modules
  i2cInit();                                 // saved clock: 100 kHz default, 400 once verified
  if (!i2cSDA() || !i2cSCL()) i2cRecover();  // a module left the bus stuck across a controller reset
  hubInit();
  ctrlAddrCheck();                           // must pass before any module or IC11 access
  cvBiasInit();
  cvBiasEnable(false);
  modulesInit();

  // Threads
  SystemThread.setName((char *)"Update");
  SystemThread.onRun(Update);
  SystemThread.setInterval(25);
  control.add(&SystemThread);
  scanInit();
  scriptsInit();

  // Power-up indication: RF ON flashes 3 times (per manual)
  for (int i = 0; i < 3; i++)
  {
    digitalWrite(RFONLED, LOW);  delay(150);
    digitalWrite(RFONLED, HIGH); delay(150);
  }
}

void loop()
{
  cp.processStreams();
  cp.processCommands();
  control.run();
  scriptsPoll();
}

// =============================================================================
//  SECTION 8 — SETTINGS / BOOTLOADER
// =============================================================================
void SaveSettings(void)
{
  bool ena = data.Enable;
  data.Enable = false;                       // never restore into an enabled state
  data.Size = sizeof(Data);
  data.Signature = SIGNATURE;
  EEPROM.put(EEPROM_ADDR, data);
  data.Enable = ena;
  cp.sendACK();
}

void RestoreSettings(void)
{
  static Data td;
  EEPROM.get(EEPROM_ADDR, td);
  if ((td.Signature != SIGNATURE) || (td.Size != sizeof(Data))) { cp.sendNAK(ERR_NOSDCARD); return; }
  systemEnable(false);
  data = td;
  i2cApplyClock();
  modulesInit();
  cp.sendACK();
}

void bootloader(void)
{
  cp.sendACK();
  systemEnable(false);
  delay(100);
  _reboot_Teensyduino_();
}
