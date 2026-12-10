// =============================================================================
//  Scan.cpp — CV toggle and linear ramp scans (behaviour per Rev 4.0 manual)
// =============================================================================
//
//  Toggle: CV alternates between CV and CValt every Duration mS, or follows
//          Trig In (high = CValt) when EnableAlt is TRUE.
//  Ramp:   CV moves linearly CVstart -> CVstop over Duration mS. Started by
//          SCAN, or by a Trig In rising edge when ScanExtTrig is TRUE.
//  Remember the 47 mS output RC when choosing short durations.
// =============================================================================
#include "FAIMSrecCtrl.h"
#include <commandProcessor.h>
#include <Thread.h>
#include <ThreadController.h>
#include <math.h>

extern commandProcessor cp;
extern ThreadController control;

#define SCAN_TICK_MS  5

static Thread scanThread = Thread();
static volatile bool trigEdge = false;
static bool     scanning = false, toggling = false, armed = false;
static bool     altState = false;
static uint32_t t0;

static void trigISR(void) { trigEdge = true; }

// Trigger out at J9: true = J9 high. Handles an inverting IC3 (TRIGOUT_INVERT).
static void trigOut(bool high) { digitalWrite(TRIGOUT, high != TRIGOUT_INVERT ? HIGH : LOW); }

static void endScan(void)
{
  scanning = toggling = armed = false;
  setCVvalue(NAN);
  trigOut(false);
}

static void scanTick(void)
{
  bool edge = trigEdge; trigEdge = false;
  uint32_t now = millis();

  // Trigger-driven alt CV (no scan running)
  if (!scanning && !toggling && data.EnableAlt)
  {
    setCVvalue(digitalRead(TRIGIN) ? data.CValt : NAN);
    return;
  }
  if (armed && edge) { armed = false; scanning = true; t0 = now; trigOut(true); }
  if (scanning)
  {
    uint32_t dt = now - t0;
    if (dt >= (uint32_t)data.Duration) { setCVvalue(data.CVstop); endScan(); return; }
    setCVvalue(data.CVstart + (data.CVstop - data.CVstart) * (float)dt / (float)data.Duration);
  }
  else if (toggling)
  {
    if (now - t0 >= (uint32_t)data.Duration)
    {
      t0 = now;
      altState = !altState;
      trigOut(altState);
      setCVvalue(altState ? data.CValt : data.CV);
    }
  }
}

void scanInit(void)
{
  pinMode(TRIGIN, INPUT);
  pinMode(TRIGOUT, OUTPUT);
  trigOut(false);
  attachInterrupt(digitalPinToInterrupt(TRIGIN), trigISR, RISING);
  scanThread.setName((char *)"Scan");
  scanThread.onRun(scanTick);
  scanThread.setInterval(SCAN_TICK_MS);
  control.add(&scanThread);
}

bool scanActive(void) { return scanning || toggling || armed; }

void startToggle(void)
{
  cp.sendACK();
  if (scanActive()) return;
  toggling = true; altState = false; t0 = millis();
  setCVvalue(data.CV);
}

void startScan(void)
{
  cp.sendACK();
  if (scanActive()) return;
  setCVvalue(data.CVstart);
  if (data.ScanExtTrig) { armed = true; trigEdge = false; }
  else { scanning = true; t0 = millis(); trigOut(true); }
}

void stopScan(void)
{
  cp.sendACK();
  endScan();
}

void isScanning(void)
{
  cp.sendACK(false);
  cp.println(scanActive());
}
