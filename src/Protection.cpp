// =============================================================================
//  Protection.cpp — power limits and module faults
// =============================================================================
//
//  Checked every Update() tick while enabled:
//    1. Total PS power (sum of V*I from the PS module monitors) > MaxPower
//    2. Total power > expected power for the load (C * Vpp^2 * f) + margin
//    3. Module faults: missing module, FET over temperature, FET low flow
//  Any fault disables the system, latches the Status LED and beeps 500 mS,
//  as the 4.x firmware did.
//
//  VERIFY: the expected-power model and margins (FIXEDPWR / ERRPWR come from
//  4.x and were tuned for a single 10 W supply). Also note the FET modules have
//  a hardware over-temperature trip independent of this code.
// =============================================================================
#include "FAIMSrecCtrl.h"
#include "Modules.h"
#include <commandProcessor.h>
#include <string.h>

extern commandProcessor cp;
void systemEnable(bool ena);

#define FIXEDPWR      4.0f    // W, fixed losses
#define ERRPWR        4.0f    // W, allowed error over expected
#define ENABLE_GRACE  2000    // mS after enable before power checks start

float power = 0;
bool  faultLatched = false;
static char faultMsg[48] = "";
static uint32_t buzzerOff = 0;
uint32_t enableTime = 0;

void reportFault(const char *why)
{
  snprintf(faultMsg, sizeof(faultMsg), "%s", why);
  faultLatched = true;
  systemEnable(false);
  digitalWrite(STATUSLED, LOW);      // active low
  digitalWrite(BUZZER, HIGH);
  buzzerOff = millis() + 500;
}

void clearFault(void)
{
  faultLatched = false;
  faultMsg[0] = 0;
  digitalWrite(STATUSLED, HIGH);
}

void protectionUpdate(void)
{
  if (buzzerOff && ((int32_t)(millis() - buzzerOff) >= 0)) { digitalWrite(BUZZER, LOW); buzzerOff = 0; }
  power = modulesTotalPower();
  if (!data.Enable) return;

  char why[48];
  if (modulesFault(why, sizeof(why))) { reportFault(why); return; }
  if (millis() - enableTime < ENABLE_GRACE) return;
  if (power > data.MaxPower) { reportFault("Power limit exceeded"); return; }
  float expected = data.LoadC * 1e-12f * data.Voltage * data.Voltage * data.Freq + FIXEDPWR;
  if ((data.LoadC > 0) && (power > expected + ERRPWR)) { reportFault("Power above expected for load"); return; }
}

// GFAULT — returns the latched fault reason, or NONE
void getFault(void)
{
  cp.sendACK(false);
  cp.println(faultLatched ? faultMsg : "NONE");
}

void clearFaultCmd(void)
{
  clearFault();
  cp.sendACK();
}
