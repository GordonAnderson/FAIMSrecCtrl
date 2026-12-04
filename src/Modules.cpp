// =============================================================================
//  Modules.cpp — PS and FET module drivers (one module per hub port)
// =============================================================================
#include "FAIMSrecCtrl.h"
#include "Hub.h"
#include "Modules.h"
#include <Devices.h>
#include <Errors.h>
#include <string.h>
#include <stddef.h>

extern commandProcessor cp;

static bool modulesEnabled = false;

// ── Defaults ─────────────────────────────────────────────────────────────────
//  TODO(scaling): placeholder calibrations. Replace once the Ultravolt part,
//  RTD and flow sensor are known (see README "Open items").
//  DAC/ADC counts are the 16-bit values GAACE_Core's AD5593R driver uses
//  (0..65535 = 0..2.5V with the internal reference).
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
      p.Iset = 0;
      p.dac[0] = {PS_VCTRL, 65535.0f / 1000.0f, 0};   // V ctrl: placeholder 1000V full scale
      p.dac[1] = {PS_ICTRL, 65535.0f / 10.0f,   0};   // I ctrl: placeholder 10mA full scale
      p.adc[0] = {PS_VMON,  65535.0f / 1000.0f, 0};   // V mon
      p.adc[1] = {PS_IMON,  65535.0f / 10.0f,   0};   // I mon, mA
      break;
    case MOD_FET:
      snprintf(p.Name, sizeof(p.Name), "FET%d", port);
      p.TempLimit = 70;
      p.FlowMin   = 0;
      p.dac[0] = {FET_TTHRES, 65535.0f / 100.0f, 0};  // Temp threshold, placeholder 100C FS
      p.adc[0] = {FET_TEMP,   65535.0f / 100.0f, 0};  // Heatsink temp, C
      p.adc[1] = {FET_FLOW,   65535.0f / 100.0f, 0};  // Flow, placeholder units
      break;
    default:
      snprintf(p.Name, sizeof(p.Name), "-");
      break;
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
  modWriteDO(port, 0);   // ad5593config already cleared the outputs; keep shadow in sync
  s.mon[0] = s.mon[1] = -1;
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

// ── Setpoints, enable ───────────────────────────────────────────────────────
void modulesApplySetpoints(bool update)
{
  static float lastA[HUB_CHANNELS], lastB[HUB_CHANNELS];
  for (int8_t i = 0; i < HUB_CHANNELS; i++)
  {
    PortConfig &p = data.Port[i];
    if (!portState[i].initialized) continue;
    if (p.Type == MOD_PS)
    {
      if (update || (p.Vset != lastA[i])) modWriteDAC(i, p.dac[0].Chan, Value2Counts(p.Vset, &p.dac[0]));
      if (update || (p.Iset != lastB[i])) modWriteDAC(i, p.dac[1].Chan, Value2Counts(p.Iset, &p.dac[1]));
      lastA[i] = p.Vset; lastB[i] = p.Iset;
    }
    else if (p.Type == MOD_FET)
    {
      if (update || (p.TempLimit != lastA[i])) modWriteDAC(i, p.dac[0].Chan, Value2Counts(p.TempLimit, &p.dac[0]));
      lastA[i] = p.TempLimit;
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
    for (int j = 0; j < 2; j++)
    {
      int cnts = modReadADC(i, p.adc[j].Chan, 1);   // single read; IIR below does the smoothing
      if (cnts < 0) { s.initialized = false; break; }       // lost the module
      float v = Counts2Value(cnts, &p.adc[j]);
      s.mon[j] = (s.mon[j] == -1) ? v : FILTER * v + (1 - FILTER) * s.mon[j];
    }
  }
  modulesApplySetpoints(false);
  hubSelect(-1);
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
      if (s.mon[0] > p.TempLimit) { snprintf(why, len, "Port %d over temperature", i); return true; }
      if ((p.FlowMin > 0) && (s.mon[1] < p.FlowMin)) { snprintf(why, len, "Port %d low flow", i); return true; }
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

// TODO(limits): replace placeholder ranges once the Ultravolt model is known
static void sPSV(void)   { setPortFloat(MOD_PS, offsetof(PortConfig, Vset), 0, 1000); }
static void gPSV(void)   { getPortFloat(MOD_PS, offsetof(PortConfig, Vset)); }
static void sPSI(void)   { setPortFloat(MOD_PS, offsetof(PortConfig, Iset), 0, 10); }
static void gPSI(void)   { getPortFloat(MOD_PS, offsetof(PortConfig, Iset)); }
static void gPSVM(void)  { getPortMon(MOD_PS, 0); }
static void gPSIM(void)  { getPortMon(MOD_PS, 1); }
static void sFETTL(void) { setPortFloat(MOD_FET, offsetof(PortConfig, TempLimit), 0, 100); }
static void gFETTL(void) { getPortFloat(MOD_FET, offsetof(PortConfig, TempLimit)); }
static void sFETFL(void) { setPortFloat(MOD_FET, offsetof(PortConfig, FlowMin), 0, 1000); }
static void gFETFL(void) { getPortFloat(MOD_FET, offsetof(PortConfig, FlowMin)); }
static void gFETT(void)  { getPortMon(MOD_FET, 0); }
static void gFETF(void)  { getPortMon(MOD_FET, 1); }

// SPCAL,port,D|A,index(0-1),m,b — set a port DAC/ADC calibration
static void setPortCal(void)
{
  int port, idx; char *k; float m, b;
  if (!getPort(&port)) return;
  if (!cp.getValue(&k, "D,A") || !cp.getValue(&idx, 0, 1) || !cp.getValue(&m) || !cp.getValue(&b))
  { cp.sendNAK(ERR_BADARG); return; }
  if (k[0] == 'D') { data.Port[port].dac[idx].m = m; data.Port[port].dac[idx].b = b; }
  else             { data.Port[port].adc[idx].m = m; data.Port[port].adc[idx].b = b; }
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
  hubInit();
  ctrlAddrCheck();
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
  {"SPSV",   CMDfunction,  2, (void *)sPSV,        NULL, "PS output voltage setpoint: port,V"},
  {"GPSV",   CMDfunction,  1, (void *)gPSV,        NULL, "PS output voltage setpoint: port"},
  {"SPSI",   CMDfunction,  2, (void *)sPSI,        NULL, "PS current limit setpoint: port,mA"},
  {"GPSI",   CMDfunction,  1, (void *)gPSI,        NULL, "PS current limit setpoint: port"},
  {"GPSVM",  CMDfunction,  1, (void *)gPSVM,       NULL, "PS voltage monitor: port"},
  {"GPSIM",  CMDfunction,  1, (void *)gPSIM,       NULL, "PS current monitor, mA: port"},
  {"SFETTL", CMDfunction,  2, (void *)sFETTL,      NULL, "FET heatsink temperature limit: port,C"},
  {"GFETTL", CMDfunction,  1, (void *)gFETTL,      NULL, "FET heatsink temperature limit: port"},
  {"SFETFL", CMDfunction,  2, (void *)sFETFL,      NULL, "FET minimum flow (0 = not checked): port,value"},
  {"GFETFL", CMDfunction,  1, (void *)gFETFL,      NULL, "FET minimum flow: port"},
  {"GFETT",  CMDfunction,  1, (void *)gFETT,       NULL, "FET heatsink temperature: port"},
  {"GFETF",  CMDfunction,  1, (void *)gFETF,       NULL, "FET flow: port"},
  {"SPCAL",  CMDfunction,  5, (void *)setPortCal,  NULL, "Set port cal: port,D|A,index,m,b"},
  {"GPCAL",  CMDfunction,  3, (void *)getPortCal,  NULL, "Get port cal: port,D|A,index"},
  {NULL}
};
static CommandList modList = {modCmds, NULL};

CommandList *moduleCmdList(void) { return &modList; }
