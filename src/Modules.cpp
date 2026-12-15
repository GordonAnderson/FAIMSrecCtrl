// =============================================================================
//  Modules.cpp — PS and FET module drivers (one module per hub port)
// =============================================================================
#include "FAIMSrecCtrl.h"
#include "Hub.h"
#include "Modules.h"
#include "I2Cbus.h"
#include <Devices.h>
#include <Errors.h>
#include <string.h>
#include <stddef.h>
#include <math.h>

extern commandProcessor cp;

static bool modulesEnabled = false;
static void psLinkLed(void);

// ── Defaults ─────────────────────────────────────────────────────────────────
//  DAC/ADC counts are the 16-bit values GAACE_Core's AD5593R driver uses
//  (0..65535 = 0..2.5V with the internal reference).
//  PS (UltraVolt 2C24-P125): V ctrl is exact by design (0-2.5 V DAC x2 op-amp
//  gain = 0-5 V Vprog = 0-2000 V). The monitor scalings are placeholders
//  (2000 V and 62 mA = ADC full scale) until CALPSV / CALPSI are run: the
//  R19/R17 and R20/R18 dividers depend on the UltraVolt monitor levels.
//  FET: heatsink PT1000 converted directly (no calibration); the hardware trip
//  threshold DAC is computed from HwTrip the same way. Flow in FLOW_ANALOG
//  mode uses adc[1] (default: volts at the input; set units with SPCAL).
void defaultPortConfig(int8_t port, ModuleType type)
{
  PortConfig &p = data.Port[port];
  uint8_t addr = p.Addr ? p.Addr : DEF_MODULE_ADDR;   // keep the port's address across type changes
  memset(&p, 0, sizeof(PortConfig));
  p.Type = type;
  p.Addr = addr;
  switch (type)
  {
    case MOD_PS:
      snprintf(p.Name, sizeof(p.Name), "PS%d", port);
      p.Vset = 0;
      p.Driver = -1;
      p.Trim = 0;
      p.Vmax = PS_VMAX; p.Imax = PS_IMAX; p.Pmax = PS_PMAX; p.ImonScale = PS_IMON_MAV;
      p.dac[0] = {PS_VCTRL, 65535.0f / PS_VMAX, 0};   // V ctrl, counts per V (exact by design)
      p.dac[1] = {PS_ICTRL, 1.0f, 0};                 // I ctrl: held at full scale (no Iprog on 2C24-P125)
      p.adc[0] = {PS_VMON,  65535.0f / PS_VMAX, 0};   // V mon, placeholder until CALPSV
      p.adc[1] = {PS_IMON,  65535.0f / PS_IMAX, 0};   // I mon, mA, placeholder until CALPSI
      break;
    case MOD_FET:
      snprintf(p.Name, sizeof(p.Name), "FET%d", port);
      p.TempLimit = 70;
      p.HwTrip    = 80;
      p.FlowMode  = FLOW_OFF;
      p.FlowMin   = 0;
      p.Driver    = -1;
      p.Vpp       = 0;
      p.Pmax      = PS_PMAX;
      p.LoadC     = 0;
      p.Invert    = false;
      p.dac[0] = {FET_TTHRES, 65536.0f / ADC_VREF, 0}; // threshold, counts per volt (set from HwTrip)
      p.adc[0] = {FET_TEMP,   65536.0f / ADC_VREF, 0}; // RTD node, counts per volt (PT1000 math applied after)
      p.adc[1] = {FET_FLOW,   65536.0f / ADC_VREF, 0}; // flow input; FLOW_ANALOG units = volts by default
      break;
    default:
      snprintf(p.Name, sizeof(p.Name), "-");
      break;
  }
}

// ── PT1000 on the FET module ────────────────────────────────────────────────
static float countsToVolts(int c) { return c * ADC_VREF / 65536.0f; }

static float rtdTempFromVolts(float v)
{
  if (v >= RTD_VSUPPLY - 0.01f) v = RTD_VSUPPLY - 0.01f;
  float r = RTD_PULLUP * v / (RTD_VSUPPLY - v);
  return (r / RTD_R0 - 1.0f) / RTD_ALPHA;
}

static int rtdCountsFromTemp(float t)
{
  float r = RTD_R0 * (1.0f + RTD_ALPHA * t);
  float v = RTD_VSUPPLY * r / (RTD_PULLUP + r);
  int c = (int)(v / ADC_VREF * 65536.0f);
  return c > 65535 ? 65535 : (c < 0 ? 0 : c);
}

bool fetFlowOK(int8_t fet)
{
  PortConfig &p = data.Port[fet];
  PortState  &s = portState[fet];
  switch (p.FlowMode)
  {
    case FLOW_CLOSED: return s.flowV < FLOW_SW_LOW;
    case FLOW_OPEN:   return s.flowV > FLOW_SW_HIGH;
    case FLOW_ANALOG: return s.mon[1] >= p.FlowMin;
    default:          return true;
  }
}

// ── Init / configuration ────────────────────────────────────────────────────
static bool configPort(int8_t port)
{
  PortState &s = portState[port];
  s.initialized = false;
  s.present = portUsable(port) && modProbe(port);
  if (!s.present) return false;
  int err = 0;
  switch (data.Port[port].Type)
  {
    case MOD_PS:  err = ad5593config(data.Port[port].Addr, PS_DAC_MASK,  PS_ADC_MASK,  PS_DO_MASK);  break;
    case MOD_FET: err = ad5593config(data.Port[port].Addr, FET_DAC_MASK, FET_ADC_MASK, FET_DO_MASK); break;
    default: return false;
  }
  // Enable off, status LED (active low) off: same state modulesEnable(false) leaves.
  // VERIFY: the PS module jack LED should stay off after RESCAN with the system off.
  modWriteDO(port, (data.Port[port].Type == MOD_PS) ? (1 << PS_LED) : (1 << FET_LED));
  s.mon[0] = s.mon[1] = -1;
  s.rtdErr = 0; s.flowBad = 0; s.flowV = 0;
  s.enabled = false;
  s.initialized = (err == 0);
  return s.initialized;
}

void modulesInit(void)
{
  for (int8_t i = 0; i < HUB_CHANNELS; i++) configPort(i);
  modulesApplySetpoints(true);
  hubSelect(-1);
}

// ── Drivers ─────────────────────────────────────────────────────────────────
bool isDriver(int8_t fet)
{
  return (fet >= 0) && (fet < HUB_CHANNELS) && (data.Port[fet].Type == MOD_FET);
}

// Voltage a PS should output: its driver's Vpp + Trim, or its manual Vset
float psSetpoint(int8_t ps)
{
  PortConfig &p = data.Port[ps];
  float v = isDriver(p.Driver) ? data.Port[p.Driver].Vpp + p.Trim : p.Vset;
  if (v < 0) v = 0;
  if (v > p.Vmax) v = p.Vmax;
  return v;
}

float psPower(int8_t ps)   // W, from the monitors
{
  PortState &s = portState[ps];
  if (!s.initialized || s.mon[0] < 0 || s.mon[1] < 0) return 0;
  return s.mon[0] * s.mon[1] / 1000.0f;
}

float driverCurrent(int8_t fet)   // mA, sum of the driver's supplies
{
  float i = 0;
  for (int8_t k = 0; k < HUB_CHANNELS; k++)
    if (data.Port[k].Type == MOD_PS && data.Port[k].Driver == fet && portState[k].initialized && portState[k].mon[1] > 0)
      i += portState[k].mon[1];
  return i;
}

float driverPower(int8_t fet)     // W, sum of the driver's supplies
{
  float w = 0;
  for (int8_t k = 0; k < HUB_CHANNELS; k++)
    if (data.Port[k].Type == MOD_PS && data.Port[k].Driver == fet) w += psPower(k);
  return w;
}

int driverSupplies(int8_t fet)
{
  int n = 0;
  for (int8_t k = 0; k < HUB_CHANNELS; k++)
    if (data.Port[k].Type == MOD_PS && data.Port[k].Driver == fet) n++;
  return n;
}

// Capacitively coupled output: the high level lasts Duty % of the period.
// Normal:   +Vpp*(1-D), -Vpp*D.   Inverted: +Vpp*D, -Vpp*(1-D).
// VERIFY the polarity convention once the FET output is on a scope.
void driverPeaks(int8_t fet, float *pos, float *neg)
{
  float d = data.Duty / 100.0f;
  if (data.Port[fet].Invert) d = 1.0f - d;
  *pos = data.Port[fet].Vpp * (1.0f - d);
  *neg = -data.Port[fet].Vpp * d;
}

// ── Setpoints, enable ───────────────────────────────────────────────────────
static int psDac[HUB_CHANNELS];          // last V-ctrl DAC counts written (for CALPSV)
int psDacCounts(int8_t ps) { return psDac[ps]; }

void modulesApplySetpoints(bool update)
{
  static float lastA[HUB_CHANNELS];
  for (int8_t i = 0; i < HUB_CHANNELS; i++)
  {
    PortConfig &p = data.Port[i];
    if (!portState[i].initialized) { psDac[i] = -1; continue; }
    if (p.Type == MOD_PS)
    {
      float v = psSetpoint(i);
      if (update || (v != lastA[i]))
      {
        int cnts = Value2Counts(v, &p.dac[0]);
        if (cnts < 0) cnts = 0;
        if (cnts > 65535) cnts = 65535;
        modWriteDAC(i, p.dac[0].Chan, cnts);
        psDac[i] = cnts;
      }
      if (update) modWriteDAC(i, p.dac[1].Chan, 65535);     // I ctrl full scale (no Iprog)
      lastA[i] = v;
    }
    else if (p.Type == MOD_FET)
    {
      if (update || (p.HwTrip != lastA[i])) modWriteDAC(i, p.dac[0].Chan, rtdCountsFromTemp(p.HwTrip));
      lastA[i] = p.HwTrip;
    }
  }
}

// Enable order: FET gate drive first so the switches are actively driven
// before HV appears; disable in reverse. VERIFY sequencing with hardware.
void modulesEnable(bool ena)
{
  modulesEnabled = ena;
  for (int pass = 0; pass < 2; pass++)
  {
    ModuleType t = (pass == 0) == ena ? MOD_FET : MOD_PS;
    for (int8_t i = 0; i < HUB_CHANNELS; i++)
    {
      if (!portState[i].initialized || data.Port[i].Type != t) continue;
      uint8_t enaBit = (t == MOD_PS) ? (1 << PS_ENA) : (1 << FET_ENA);
      uint8_t ledBit = (t == MOD_PS) ? (1 << PS_LED) : (1 << FET_LED);
      // LED active low: set bit when disabled (LED off), clear when enabled (LED on)
      modWriteDO(i, ena ? enaBit : ledBit);
      portState[i].enabled = ena;
    }
  }
  hubSelect(-1);
}

// ── Monitoring ──────────────────────────────────────────────────────────────
void modulesUpdate(void)
{
  for (int8_t i = 0; i < HUB_CHANNELS; i++)
  {
    PortState  &s = portState[i];
    PortConfig &p = data.Port[i];
    if ((p.Type == MOD_NONE) || !portUsable(i)) continue;
    if (!s.initialized) { if (!configPort(i)) continue; }  // hot-plug / retry
    if (p.Type == MOD_FET)
    {
      int tc = modReadADC(i, p.adc[0].Chan, 1);
      int fc = (tc < 0) ? -1 : modReadADC(i, p.adc[1].Chan, 1);
      if (tc < 0 || fc < 0) { s.initialized = false; i2cNoteDrop(); continue; }    // lost the module
      float tv = countsToVolts(tc);
      s.rtdErr = tv > RTD_V_OPEN ? 1 : (tv < RTD_V_SHORT ? 2 : 0);
      float t = rtdTempFromVolts(tv);
      s.mon[0] = (s.mon[0] == -1) ? t : FILTER * t + (1 - FILTER) * s.mon[0];
      s.flowV = countsToVolts(fc);
      float f = Counts2Value(fc, &p.adc[1]);
      s.mon[1] = (s.mon[1] == -1) ? f : FILTER * f + (1 - FILTER) * s.mon[1];
      if (fetFlowOK(i)) s.flowBad = 0;
      else if (s.flowBad < 255) s.flowBad++;
      continue;
    }
    for (int j = 0; j < 2; j++)
    {
      int cnts = modReadADC(i, p.adc[j].Chan, 1);   // single read; IIR below does the smoothing
      if (cnts < 0) { s.initialized = false; i2cNoteDrop(); break; }       // lost the module
      float v = Counts2Value(cnts, &p.adc[j]);
      s.mon[j] = (s.mon[j] == -1) ? v : FILTER * v + (1 - FILTER) * s.mon[j];
    }
  }
  modulesApplySetpoints(false);
  hubSelect(-1);
  psLinkLed();
}

// BLINK LED on the PS modules, driven by the J15 D2 line (LED on while D2 is
// low; every PS module on the line shows the same thing). Flash at 1 Hz while
// every configured PS port is linked (configured and answering); off if none
// is configured or any is lost. VERIFY on hardware: D2OUT toggles (checked
// 2026-12-14), but the R1.0 PS module has the wrong IC6 (ISO7740, see TODO).
static void psLinkLed(void)
{
  bool any = false, all = true;
  for (int8_t i = 0; i < HUB_CHANNELS; i++)
  {
    if (data.Port[i].Type != MOD_PS) continue;
    any = true;
    if (!portState[i].initialized) all = false;
  }
  bool on = any && all && ((millis() % 1000) < 500);
  digitalWrite(D2OUT, on ? LOW : HIGH);
}

float modulesTotalPower(void)
{
  float pwr = 0;
  for (int8_t i = 0; i < HUB_CHANNELS; i++)
    if ((data.Port[i].Type == MOD_PS) && portState[i].initialized)
      pwr += portState[i].mon[0] * portState[i].mon[1] / 1000.0f;   // V * mA -> W
  return pwr;
}

bool modulesFault(char *why, int len)
{
  for (int8_t i = 0; i < HUB_CHANNELS; i++)
  {
    PortConfig &p = data.Port[i];
    PortState  &s = portState[i];
    if ((p.Type == MOD_NONE) || !portUsable(i)) continue;   // clashing / unreachable ports are reported by GMODS, not faulted
    if (!s.initialized) { snprintf(why, len, "Port %d (%s) not responding", i, p.Name); return true; }
    if (p.Type == MOD_FET)
    {
      if (s.rtdErr) { snprintf(why, len, "Port %d RTD %s", i, s.rtdErr == 1 ? "open" : "shorted"); return true; }
      if (s.mon[0] > p.TempLimit) { snprintf(why, len, "Port %d over temperature", i); return true; }
      if (p.FlowMode != FLOW_OFF && s.flowBad >= FLOW_FAULT_TICKS) { snprintf(why, len, "Port %d no coolant flow", i); return true; }
      if (driverPower(i) > p.Pmax) { snprintf(why, len, "Driver %d power limit", i); return true; }
    }
    else if (p.Type == MOD_PS)
    {
      if ((p.Driver >= 0) && !isDriver(p.Driver)) { snprintf(why, len, "PS %d driver %d is not a FET", i, p.Driver); return true; }
      if (s.mon[1] > p.Imax) { snprintf(why, len, "PS %d over current", i); return true; }
      if (psPower(i) > p.Pmax) { snprintf(why, len, "PS %d power limit", i); return true; }
    }
  }
  return false;
}

// ── Commands ────────────────────────────────────────────────────────────────
static bool getPort(int *port)
{
  if (cp.getValue(port, 0, HUB_CHANNELS - 1)) return true;
  cp.sendNAK(ERR_BADARG);
  return false;
}

static bool getPortOfType(int *port, ModuleType t)
{
  if (!getPort(port)) return false;
  if (data.Port[*port].Type == t) return true;
  cp.sendNAK(ERR_BADARG);
  return false;
}

static const char *typeName(ModuleType t)
{
  return t == MOD_PS ? "PS" : t == MOD_FET ? "FET" : "NONE";
}

// GMODS — list every port: port,type,name,present,ready
static void listModules(void)
{
  cp.sendACK(false);
  cp.println(hubPresent() ? "Hub mode" : "Address mode (no hub)");
  cp.print("Controller AD5593R 0x"); cp.print((int)data.CtrlAddr, HEX);
  cp.println(ctrlAddrValid() ? " found" : " NOT FOUND - modules blocked (check strap / SCTRLADD)");
  for (int i = 0; i < HUB_CHANNELS; i++)
  {
    cp.print(i); cp.print(",");
    cp.print(typeName(data.Port[i].Type)); cp.print(",0x");
    cp.print((int)data.Port[i].Addr, HEX); cp.print(",");
    cp.print(data.Port[i].Name); cp.print(",");
    cp.print(portState[i].present); cp.print(",");
    cp.println(portState[i].initialized);
  }
}

// SMTYPE,port,NONE|PS|FET — assign a module type; resets that port's config
static void setType(void)
{
  int port; char *t;
  if (!getPort(&port)) return;
  if (!cp.getValue(&t, "NONE,PS,FET")) { cp.sendNAK(ERR_BADARG); return; }
  ModuleType mt = strcmp(t, "PS") == 0 ? MOD_PS : strcmp(t, "FET") == 0 ? MOD_FET : MOD_NONE;
  if (data.Enable) { cp.sendNAK(ERR_BADARG); return; }   // not while running
  defaultPortConfig(port, mt);
  configPort(port);
  hubSelect(-1);
  cp.sendACK();
}

static void getType(void)
{
  int port;
  if (!getPort(&port)) return;
  cp.sendACK(false);
  cp.println(typeName(data.Port[port].Type));
}

static void setName(void)
{
  int port; char *n;
  if (!getPort(&port)) return;
  if (!cp.getValue(&n)) { cp.sendNAK(ERR_BADARG); return; }
  strncpy(data.Port[port].Name, n, sizeof(data.Port[port].Name) - 1);
  data.Port[port].Name[sizeof(data.Port[port].Name) - 1] = 0;
  cp.sendACK();
}

static void getName(void)
{
  int port;
  if (!getPort(&port)) return;
  cp.sendACK(false);
  cp.println(data.Port[port].Name);
}

// Generic set/get of a float field on a port of a given type
static void setPortFloat(ModuleType t, size_t offset, float ll, float ul)
{
  int port; float v;
  if (!getPortOfType(&port, t)) return;
  if (!cp.getValue(&v, ll, ul)) { cp.sendNAK(ERR_VALUERANGE); return; }
  *(float *)((uint8_t *)&data.Port[port] + offset) = v;
  cp.sendACK();
}

static void getPortFloat(ModuleType t, size_t offset)
{
  int port;
  if (!getPortOfType(&port, t)) return;
  cp.sendACK(false);
  cp.println(*(float *)((uint8_t *)&data.Port[port] + offset));
}

static void getPortMon(ModuleType t, int idx)
{
  int port;
  if (!getPortOfType(&port, t)) return;
  cp.sendACK(false);
  cp.println(portState[port].mon[idx]);
}

// SPSV,port,V — manual setpoint, only for a PS not assigned to a driver
static void sPSV(void)
{
  int port; float v;
  if (!getPortOfType(&port, MOD_PS)) return;
  if (!cp.getValue(&v, 0, data.Port[port].Vmax)) { cp.sendNAK(ERR_VALUERANGE); return; }
  if (isDriver(data.Port[port].Driver)) { cp.sendNAK(ERR_BADARG); return; }   // use SDRVV / SPSTRIM
  data.Port[port].Vset = v;
  cp.sendACK();
}
// GPSV,port — the voltage the PS is being driven to (driver Vpp + trim, or Vset)
static void gPSV(void)
{
  int port;
  if (!getPortOfType(&port, MOD_PS)) return;
  cp.sendACK(false);
  cp.println(psSetpoint(port));
}
static void gPSVM(void)  { getPortMon(MOD_PS, 0); }
static void gPSIM(void)  { getPortMon(MOD_PS, 1); }
// SFETTL,port,C — software trip; must stay HWTRIP_MARGIN below the hardware trip
static void sFETTL(void)
{
  int port; float t;
  if (!getPortOfType(&port, MOD_FET)) return;
  if (!cp.getValue(&t, 0, 150) || t > data.Port[port].HwTrip - HWTRIP_MARGIN) { cp.sendNAK(ERR_VALUERANGE); return; }
  data.Port[port].TempLimit = t;
  cp.sendACK();
}
static void gFETTL(void) { getPortFloat(MOD_FET, offsetof(PortConfig, TempLimit)); }
// SFETHT,port,C — hardware comparator trip; must stay HWTRIP_MARGIN above the software trip
static void sFETHT(void)
{
  int port; float t;
  if (!getPortOfType(&port, MOD_FET)) return;
  if (!cp.getValue(&t, 20, 150) || t < data.Port[port].TempLimit + HWTRIP_MARGIN) { cp.sendNAK(ERR_VALUERANGE); return; }
  data.Port[port].HwTrip = t;
  cp.sendACK();
}
static void gFETHT(void) { getPortFloat(MOD_FET, offsetof(PortConfig, HwTrip)); }
// SFETFM,port,OFF|CLOSED|OPEN|ANALOG — coolant flow check mode
static const char *flowModes[] = {"OFF", "CLOSED", "OPEN", "ANALOG"};
static void sFETFM(void)
{
  int port; char *m;
  if (!getPortOfType(&port, MOD_FET)) return;
  if (!cp.getValue(&m, "OFF,CLOSED,OPEN,ANALOG")) { cp.sendNAK(ERR_BADARG); return; }
  for (uint8_t k = 0; k < 4; k++) if (strcmp(m, flowModes[k]) == 0) data.Port[port].FlowMode = k;
  portState[port].flowBad = 0;
  cp.sendACK();
}
static void gFETFM(void)
{
  int port;
  if (!getPortOfType(&port, MOD_FET)) return;
  cp.sendACK(false);
  cp.println(flowModes[data.Port[port].FlowMode & 3]);
}
// GFETFS,port — OK, NOFLOW or OFF
static void gFETFS(void)
{
  int port;
  if (!getPortOfType(&port, MOD_FET)) return;
  cp.sendACK(false);
  if (data.Port[port].FlowMode == FLOW_OFF) cp.println("OFF");
  else cp.println(fetFlowOK(port) ? "OK" : "NOFLOW");
}
static void sFETFL(void) { setPortFloat(MOD_FET, offsetof(PortConfig, FlowMin), -1000, 1000); }
static void gFETFL(void) { getPortFloat(MOD_FET, offsetof(PortConfig, FlowMin)); }
static void gFETT(void)  { getPortMon(MOD_FET, 0); }
static void gFETF(void)  { getPortMon(MOD_FET, 1); }

// ── Drivers / supplies ──────────────────────────────────────────────────────
static bool getDriver(int *fet)
{
  if (cp.getValue(fet, 0, HUB_CHANNELS - 1) && isDriver(*fet)) return true;
  cp.sendNAK(ERR_BADARG);
  return false;
}

// SPSDRV,port,fet — assign a PS to the FET driver on port fet (-1 = none)
static void sPSDRV(void)
{
  int port, fet;
  if (!getPortOfType(&port, MOD_PS)) return;
  if (!cp.getValue(&fet, -1, HUB_CHANNELS - 1) || (fet >= 0 && !isDriver(fet))) { cp.sendNAK(ERR_BADARG); return; }
  if (data.Enable) { cp.sendNAK(ERR_BADARG); return; }
  data.Port[port].Driver = fet;
  cp.sendACK();
}
static void gPSDRV(void)
{
  int port;
  if (!getPortOfType(&port, MOD_PS)) return;
  cp.sendACK(false);
  cp.println((int)data.Port[port].Driver);
}

// SDRVV,fet,Vpp — driver peak-to-peak voltage (sets every PS on the driver)
static void sDRVV(void)
{
  int fet; float v;
  if (!getDriver(&fet)) return;
  if (!cp.getValue(&v, 0, MAXV)) { cp.sendNAK(ERR_VALUERANGE); return; }
  data.Port[fet].Vpp = v;
  cp.sendACK();
}
static void gDRVV(void)
{
  int fet;
  if (!getDriver(&fet)) return;
  cp.sendACK(false);
  cp.println(data.Port[fet].Vpp);
}
static void sDRVPWR(void) { setPortFloat(MOD_FET, offsetof(PortConfig, Pmax), 0, 500); }
static void gDRVPWR(void) { getPortFloat(MOD_FET, offsetof(PortConfig, Pmax)); }
static void sDRVLC(void)  { setPortFloat(MOD_FET, offsetof(PortConfig, LoadC), 0, 1000); }
static void gDRVLC(void)  { getPortFloat(MOD_FET, offsetof(PortConfig, LoadC)); }

// SDRVINV,fet,TRUE|FALSE — this FET module is built inverting (differential pair)
static void sDRVINV(void)
{
  int fet; char *v;
  if (!getDriver(&fet)) return;
  if (!cp.getValue(&v, "TRUE,FALSE")) { cp.sendNAK(ERR_BADARG); return; }
  data.Port[fet].Invert = strcmp(v, "TRUE") == 0;
  cp.sendACK();
}
static void gDRVINV(void)
{
  int fet;
  if (!getDriver(&fet)) return;
  cp.sendACK(false);
  cp.println(data.Port[fet].Invert);
}

// GDRV,fet — Vpp,+peak,-peak,power W,current mA,supplies
static void gDRV(void)
{
  int fet; float pos, neg;
  if (!getDriver(&fet)) return;
  driverPeaks(fet, &pos, &neg);
  cp.sendACK(false);
  cp.print(data.Port[fet].Vpp); cp.print(","); cp.print(pos); cp.print(","); cp.print(neg); cp.print(",");
  cp.print(driverPower(fet)); cp.print(","); cp.print(driverCurrent(fet)); cp.print(",");
  cp.println(driverSupplies(fet));
}

// SPSTRIM,port,V — per-supply offset from the driver Vpp, for load balancing
static void sPSTRIM(void) { setPortFloat(MOD_PS, offsetof(PortConfig, Trim), -100, 100); }
static void gPSTRIM(void) { getPortFloat(MOD_PS, offsetof(PortConfig, Trim)); }

// GPSSHARE,port — this supply's share of its driver's current, %
static void gPSSHARE(void)
{
  int port;
  if (!getPortOfType(&port, MOD_PS)) return;
  int8_t fet = data.Port[port].Driver;
  float tot = isDriver(fet) ? driverCurrent(fet) : 0;
  cp.sendACK(false);
  cp.println(tot > 0.5f ? 100.0f * portState[port].mon[1] / tot : 0.0f);
}

// SPSLIM,port,Vmax,Imax mA,Pmax W / GPSLIM,port — supply ratings
static void sPSLIM(void)
{
  int port; float v, i, w;
  if (!getPortOfType(&port, MOD_PS)) return;
  if (!cp.getValue(&v, 1, 10000) || !cp.getValue(&i, 0.1f, 2000) || !cp.getValue(&w, 1, 1000)) { cp.sendNAK(ERR_VALUERANGE); return; }
  data.Port[port].Vmax = v; data.Port[port].Imax = i; data.Port[port].Pmax = w;
  cp.sendACK();
}
static void gPSLIM(void)
{
  int port;
  if (!getPortOfType(&port, MOD_PS)) return;
  cp.sendACK(false);
  cp.print(data.Port[port].Vmax); cp.print(","); cp.print(data.Port[port].Imax); cp.print(","); cp.println(data.Port[port].Pmax);
}
static void sPSIMS(void) { setPortFloat(MOD_PS, offsetof(PortConfig, ImonScale), 0.01f, 10000); }
static void gPSIMS(void) { getPortFloat(MOD_PS, offsetof(PortConfig, ImonScale)); }

// ── PS calibration ──────────────────────────────────────────────────────────
//  Voltage, two points, meter on the PS module HV output, system enabled:
//    1. set the supply near one end (SDRVV on its driver, or SPSV if it is
//       not on a driver), read the meter, send CALPSV,port,1,<meter V>
//    2. set it near the other end, send CALPSV,port,2,<meter V>
//    Point 2 fits the V-ctrl DAC and the V-monitor ADC from the same two
//    readings (DAC counts actually written, averaged ADC counts) and applies
//    them. The two points must be at least 50 V apart.
//  Current, two points, meter on the UltraVolt Iout monitor (pin 3):
//    change the load with SFREQ (supply current ~ C*V*f), read the monitor
//    voltage, send CALPSI,port,1|2,<monitor V>. The firmware converts it with
//    the supply's mA/V scale (SPSIMS, 52 mA/V for the 2C24-P125) and fits the
//    I-monitor ADC. Point 1 may be taken with the system off (0 V, 0 mA).
//    The two points must be at least 2 mA apart.
//  SAVE to keep the results. Points are held in RAM only.
struct PsCalPoint { bool valid; float x; int dac; int adc; };
static PsCalPoint psVcal[HUB_CHANNELS], psIcal[HUB_CHANNELS];

static void calPSV(void)
{
  int port, pt; float meas;
  if (!getPortOfType(&port, MOD_PS)) return;
  PortConfig &p = data.Port[port];
  if (!cp.getValue(&pt, 1, 2) || !cp.getValue(&meas, 0, p.Vmax * 1.1f)) { cp.sendNAK(ERR_BADARG); return; }
  if (!portState[port].initialized || !data.Enable) { cp.sendNAK(ERR_BADARG); return; }
  int dcnt = psDacCounts(port);
  int acnt = modReadADC(port, p.adc[0].Chan, 64);
  hubSelect(-1);
  if (dcnt < 0 || acnt < 0) { cp.sendNAK(ERR_BADARG); return; }
  PsCalPoint &c = psVcal[port];
  if (pt == 1) { c = {true, meas, dcnt, acnt}; cp.sendACK(); return; }
  if (!c.valid || fabsf(meas - c.x) < 50.0f || dcnt == c.dac || acnt == c.adc) { cp.sendNAK(ERR_BADARG); return; }
  float dm = (float)(dcnt - c.dac) / (meas - c.x);
  float am = (float)(acnt - c.adc) / (meas - c.x);
  p.dac[0].m = dm; p.dac[0].b = (float)c.dac - dm * c.x;
  p.adc[0].m = am; p.adc[0].b = (float)c.adc - am * c.x;
  c.valid = false;
  portState[port].mon[0] = -1;                 // restart the monitor filter
  modulesApplySetpoints(true);                 // re-apply the setpoint with the new cal
  hubSelect(-1);
  cp.sendACK();
}

static void calPSI(void)
{
  int port, pt; float vmon;
  if (!getPortOfType(&port, MOD_PS)) return;
  PortConfig &p = data.Port[port];
  if (!cp.getValue(&pt, 1, 2) || !cp.getValue(&vmon, 0, 10)) { cp.sendNAK(ERR_BADARG); return; }
  if (!portState[port].initialized) { cp.sendNAK(ERR_BADARG); return; }
  float ma = vmon * p.ImonScale;
  int acnt = modReadADC(port, p.adc[1].Chan, 64);
  hubSelect(-1);
  if (acnt < 0) { cp.sendNAK(ERR_BADARG); return; }
  PsCalPoint &c = psIcal[port];
  if (pt == 1) { c = {true, ma, 0, acnt}; cp.sendACK(); return; }
  if (!c.valid || fabsf(ma - c.x) < 2.0f || acnt == c.adc) { cp.sendNAK(ERR_BADARG); return; }
  float am = (float)(acnt - c.adc) / (ma - c.x);
  p.adc[1].m = am; p.adc[1].b = (float)c.adc - am * c.x;
  c.valid = false;
  portState[port].mon[1] = -1;
  cp.sendACK();
}

// SPCAL,port,D|A,index(0-1),m,b — set a port DAC/ADC calibration
static void setPortCal(void)
{
  int port, idx; char *k; float m, b;
  if (!getPort(&port)) return;
  if (!cp.getValue(&k, "D,A") || !cp.getValue(&idx, 0, 1) || !cp.getValue(&m) || !cp.getValue(&b))
  { cp.sendNAK(ERR_BADARG); return; }
  if (m == 0) { cp.sendNAK(ERR_BADARG); return; }
  if (k[0] == 'D') { data.Port[port].dac[idx].m = m; data.Port[port].dac[idx].b = b; modulesApplySetpoints(true); hubSelect(-1); }
  else             { data.Port[port].adc[idx].m = m; data.Port[port].adc[idx].b = b; portState[port].mon[idx] = -1; }
  cp.sendACK();
}

// GPCAL,port,D|A,index — returns chan,m,b
static void getPortCal(void)
{
  int port, idx; char *k;
  if (!getPort(&port)) return;
  if (!cp.getValue(&k, "D,A") || !cp.getValue(&idx, 0, 1)) { cp.sendNAK(ERR_BADARG); return; }
  int8_t chan; float m, b;
  if (k[0] == 'D') { chan = data.Port[port].dac[idx].Chan; m = data.Port[port].dac[idx].m; b = data.Port[port].dac[idx].b; }
  else             { chan = data.Port[port].adc[idx].Chan; m = data.Port[port].adc[idx].m; b = data.Port[port].adc[idx].b; }
  cp.sendACK(false);
  cp.print((int)chan); cp.print(","); cp.print(m, 4); cp.print(","); cp.println(b, 4);
}

// SMADDR,port,hex — module I2C address as seen by the controller
// (translated: FET1 19, FET2 18, PS1 1B, PS2 1A — see Translator_Design.md)
static void setModAddr(void)
{
  int port, a;
  if (!getPort(&port)) return;
  if (!cp.getValue(&a, 0x08, 0x77, HEX) || (a == HUB_ADDR) || (a == data.CtrlAddr)) { cp.sendNAK(ERR_BADARG); return; }
  if (data.Enable) { cp.sendNAK(ERR_BADARG); return; }
  data.Port[port].Addr = a;
  configPort(port);
  hubSelect(-1);
  cp.sendACK();
}

static void getModAddr(void)
{
  int port;
  if (!getPort(&port)) return;
  cp.sendACK(false);
  cp.println((int)data.Port[port].Addr, HEX);
}

// SCTRLADD,hex — controller IC11 address: 11 as built, 10 after R40->R41
static void setCtrlAddr(void)
{
  int a;
  if (!cp.getValue(&a, 0x10, 0x11, HEX)) { cp.sendNAK(ERR_BADARG); return; }
  if (data.Enable) { cp.sendNAK(ERR_BADARG); return; }
  data.CtrlAddr = a;
  ctrlAddrCheck();
  cvBiasInit();
  modulesInit();
  cp.sendACK();
}

static void getCtrlAddr(void)
{
  cp.sendACK(false);
  cp.println((int)data.CtrlAddr, HEX);
}

static void rescan(void)
{
  bool ctrlWasOK = ctrlAddrValid();
  hubInit();
  ctrlAddrCheck();
  if (ctrlAddrValid() && !ctrlWasOK)        // IC11 missing at boot, found now: set up its pins
  {
    cvBiasInit();
    if (data.Enable) { cvBiasUpdate(true); cvBiasEnable(true); }
  }
  modulesInit();
  if (data.Enable) modulesEnable(true);
  cp.sendACK();
}

static Command modCmds[] =
{
  {"GMODS",  CMDfunction,  0, (void *)listModules, NULL, "List ports: port,type,addr,name,present,ready"},
  {"RESCAN", CMDfunction,  0, (void *)rescan,      NULL, "Re-probe the hub and all module ports"},
  {"SMADDR", CMDfunction,  2, (void *)setModAddr,  NULL, "Set port module I2C address (hex): port,addr (FET1 19,FET2 18,PS1 1B,PS2 1A)"},
  {"GMADDR", CMDfunction,  1, (void *)getModAddr,  NULL, "Get port module I2C address (hex): port"},
  {"SCTRLADD",CMDfunction, 1, (void *)setCtrlAddr, NULL, "Set controller AD5593R address (hex): 10 or 11"},
  {"GCTRLADD",CMDfunction, 0, (void *)getCtrlAddr, NULL, "Get controller AD5593R address (hex)"},
  {"SMTYPE", CMDfunction,  2, (void *)setType,     NULL, "Set port module type: port,NONE|PS|FET"},
  {"GMTYPE", CMDfunction,  1, (void *)getType,     NULL, "Get port module type: port"},
  {"SMNAME", CMDfunction,  2, (void *)setName,     NULL, "Set port module name: port,name"},
  {"GMNAME", CMDfunction,  1, (void *)getName,     NULL, "Get port module name: port"},
  {"SPSV",   CMDfunction,  2, (void *)sPSV,        NULL, "PS manual setpoint (PS not on a driver): port,V"},
  {"GPSV",   CMDfunction,  1, (void *)gPSV,        NULL, "PS voltage being driven (driver Vpp + trim, or manual): port"},
  {"GPSVM",  CMDfunction,  1, (void *)gPSVM,       NULL, "PS voltage monitor: port"},
  {"GPSIM",  CMDfunction,  1, (void *)gPSIM,       NULL, "PS current monitor, mA: port"},
  {"SPSDRV", CMDfunction,  2, (void *)sPSDRV,      NULL, "Assign PS to the FET driver on port fet (-1 none): port,fet"},
  {"GPSDRV", CMDfunction,  1, (void *)gPSDRV,      NULL, "FET driver a PS feeds: port"},
  {"SPSTRIM",CMDfunction,  2, (void *)sPSTRIM,     NULL, "PS offset from driver Vpp (load balance): port,V"},
  {"GPSTRIM",CMDfunction,  1, (void *)gPSTRIM,     NULL, "PS offset from driver Vpp: port"},
  {"GPSSHARE",CMDfunction, 1, (void *)gPSSHARE,    NULL, "PS share of its driver current, %: port"},
  {"SPSLIM", CMDfunction,  4, (void *)sPSLIM,      NULL, "PS ratings: port,Vmax,Imax mA,Pmax W"},
  {"GPSLIM", CMDfunction,  1, (void *)gPSLIM,      NULL, "PS ratings: port -> Vmax,Imax,Pmax"},
  {"SPSIMS", CMDfunction,  2, (void *)sPSIMS,      NULL, "PS Iout monitor scale, mA/V (2C24-P125: 52): port,mA/V"},
  {"GPSIMS", CMDfunction,  1, (void *)gPSIMS,      NULL, "PS Iout monitor scale, mA/V: port"},
  {"SDRVV",  CMDfunction,  2, (void *)sDRVV,       NULL, "Driver peak-to-peak voltage: fet,Vpp"},
  {"GDRVV",  CMDfunction,  1, (void *)gDRVV,       NULL, "Driver peak-to-peak voltage: fet"},
  {"SDRVPWR",CMDfunction,  2, (void *)sDRVPWR,     NULL, "Driver power limit: fet,W"},
  {"GDRVPWR",CMDfunction,  1, (void *)gDRVPWR,     NULL, "Driver power limit: fet"},
  {"SDRVLC", CMDfunction,  2, (void *)sDRVLC,      NULL, "Driver load capacitance: fet,pF"},
  {"GDRVLC", CMDfunction,  1, (void *)gDRVLC,      NULL, "Driver load capacitance: fet"},
  {"SDRVINV",CMDfunction,  2, (void *)sDRVINV,     NULL, "Driver FET module built inverting: fet,TRUE|FALSE"},
  {"GDRVINV",CMDfunction,  1, (void *)gDRVINV,     NULL, "Driver inverting: fet"},
  {"GDRV",   CMDfunction,  1, (void *)gDRV,        NULL, "Driver status: fet -> Vpp,+pk,-pk,W,mA,supplies"},
  {"SFETTL", CMDfunction,  2, (void *)sFETTL,      NULL, "FET heatsink software trip (system off): port,C"},
  {"GFETTL", CMDfunction,  1, (void *)gFETTL,      NULL, "FET heatsink software trip: port"},
  {"SFETHT", CMDfunction,  2, (void *)sFETHT,      NULL, "FET heatsink hardware (comparator) trip, >= software trip + 5: port,C"},
  {"GFETHT", CMDfunction,  1, (void *)gFETHT,      NULL, "FET heatsink hardware trip: port"},
  {"SFETFM", CMDfunction,  2, (void *)sFETFM,      NULL, "FET coolant flow check: port,OFF|CLOSED|OPEN|ANALOG"},
  {"GFETFM", CMDfunction,  1, (void *)gFETFM,      NULL, "FET coolant flow check mode: port"},
  {"GFETFS", CMDfunction,  1, (void *)gFETFS,      NULL, "FET coolant flow status: port -> OK|NOFLOW|OFF"},
  {"SFETFL", CMDfunction,  2, (void *)sFETFL,      NULL, "FET minimum flow, ANALOG mode: port,value"},
  {"GFETFL", CMDfunction,  1, (void *)gFETFL,      NULL, "FET minimum flow, ANALOG mode: port"},
  {"GFETT",  CMDfunction,  1, (void *)gFETT,       NULL, "FET heatsink temperature, C: port"},
  {"GFETF",  CMDfunction,  1, (void *)gFETF,       NULL, "FET flow value (ANALOG units; volts by default): port"},
  {"CALPSV", CMDfunction,  3, (void *)calPSV,      NULL, "PS voltage cal point: port,1|2,meter V (enabled)"},
  {"CALPSI", CMDfunction,  3, (void *)calPSI,      NULL, "PS current cal point: port,1|2,Iout monitor V (load set with SFREQ)"},
  {"SPCAL",  CMDfunction,  5, (void *)setPortCal,  NULL, "Set port cal: port,D|A,index,m,b"},
  {"GPCAL",  CMDfunction,  3, (void *)getPortCal,  NULL, "Get port cal: port,D|A,index"},
  {NULL}
};
static CommandList modList = {modCmds, NULL};

CommandList *moduleCmdList(void) { return &modList; }
