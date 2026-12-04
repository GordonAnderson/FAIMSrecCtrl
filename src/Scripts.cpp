// =============================================================================
//  Scripts.cpp — GAACE_Script integration
// =============================================================================
//
//  Scripts reach every FAIMSrecCtrl command through the built-in cmd() bridge
//  (e.g. cmd("SCV", -12.5), cmd("SFMENA", "TRUE")), so setters need no
//  syscalls. The syscalls below are fast read-only monitors so a script can
//  make decisions without a command round trip. All take int arguments
//  (port numbers) and return float32 bit patterns.
//
//  Slots, SCRIPTLOAD/GSCRIPTST etc. come from GAACE_Script's ScriptRuntime.
//  Slot persistence (SCRIPTSAVE/RESTORE) is not wired yet — TODO: reuse the
//  LittleFS_Program approach from USBrepeater once scripts are in use.
// =============================================================================
#include "FAIMSrecCtrl.h"
#include <GAACEScriptRuntime.h>
#include <string.h>

extern commandProcessor cp;
extern ThreadController control;

GAACEScript::ScriptRuntime scripts(&cp, &control);

static int32_t retFloat(float f) { int32_t i; memcpy(&i, &f, 4); return i; }

static bool portOK(int32_t p, ModuleType t)
{
  return (p >= 0) && (p < HUB_CHANNELS) && (data.Port[p].Type == t) && portState[p].initialized;
}

static int32_t sys_cv_mon(int32_t *a, uint8_t n)   { (void)a; (void)n; return retFloat(CVmonV); }
static int32_t sys_bias_mon(int32_t *a, uint8_t n) { (void)a; (void)n; return retFloat(BIASmonV); }
static int32_t sys_power(int32_t *a, uint8_t n)    { (void)a; (void)n; return retFloat(power); }
static int32_t sys_ps_vmon(int32_t *a, uint8_t n)  { (void)n; return retFloat(portOK(a[0], MOD_PS)  ? portState[a[0]].mon[0] : NAN); }
static int32_t sys_ps_imon(int32_t *a, uint8_t n)  { (void)n; return retFloat(portOK(a[0], MOD_PS)  ? portState[a[0]].mon[1] : NAN); }
static int32_t sys_fet_temp(int32_t *a, uint8_t n) { (void)n; return retFloat(portOK(a[0], MOD_FET) ? portState[a[0]].mon[0] : NAN); }
static int32_t sys_fet_flow(int32_t *a, uint8_t n) { (void)n; return retFloat(portOK(a[0], MOD_FET) ? portState[a[0]].mon[1] : NAN); }
static int32_t sys_trig_in(int32_t *a, uint8_t n)  { (void)a; (void)n; return digitalRead(TRIGIN); }
static int32_t sys_fault(int32_t *a, uint8_t n)    { (void)a; (void)n; return faultLatched ? 1 : 0; }

// Order is the script ABI: append only, never reorder (the table hash is
// checked against compiled scripts).
static const GAACEScript::SyscallDesc syscalls[] =
{
  {"cv_mon",   sys_cv_mon,   0, true },
  {"bias_mon", sys_bias_mon, 0, true },
  {"power",    sys_power,    0, true },
  {"ps_vmon",  sys_ps_vmon,  1, true },
  {"ps_imon",  sys_ps_imon,  1, true },
  {"fet_temp", sys_fet_temp, 1, true },
  {"fet_flow", sys_fet_flow, 1, true },
  {"trig_in",  sys_trig_in,  0, false},
  {"fault",    sys_fault,    0, false},
};

void scriptsInit(void)
{
  scripts.registerSyscalls(syscalls, sizeof(syscalls) / sizeof(syscalls[0]));
  cp.registerCommands(scripts.scriptCmdList());
}

void scriptsPoll(void) { scripts.poll(); }
