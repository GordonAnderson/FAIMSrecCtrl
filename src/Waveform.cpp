// =============================================================================
//  Waveform.cpp — FAIMS rectangular waveform generation
// =============================================================================
//
//  The waveform is a logic-level PWM on Teensy pin 23 (D1OUT, FlexPWM4.1).
//  It goes through ISO7241 -> SN65MLVD204 -> RJ45 J14 -> hub -> every FET
//  module, where a DS1100 delay line and gates build the two non-overlapping
//  gate drives. Peak-to-peak amplitude is set by the PS module voltages, not
//  here.
//
//  VERIFY: WAVEFORM_INVERT. The 4.x firmware wrote (100 - Duty) because its
//  driver path inverted; the polarity of the new M-LVDS path is not yet known.
// =============================================================================
#include "FAIMSrecCtrl.h"

#define WAVEFORM_INVERT  false
#define PWM_BITS         12

static int   lastFreq = -1;
static float lastDuty = -1;
static bool  running  = false;

void waveformInit(void)
{
  // FET port digital line: controller always transmits
  pinMode(D1DIR, OUTPUT);
  digitalWrite(D1DIR, HIGH);
  // PS port digital line: drives only the BLINK LED on each PS module (LED on
  // while D2 is low). Transmit, held high (LED off); Modules.cpp flashes it.
  pinMode(D2OUT, OUTPUT);
  digitalWrite(D2OUT, HIGH);
  pinMode(D2DIR, OUTPUT);
  digitalWrite(D2DIR, HIGH);
  pinMode(D1IN, INPUT);

  analogWriteResolution(PWM_BITS);
  waveformOff();
}

void waveformOff(void)
{
  running = false;
  analogWrite(WAVEFORM_PIN, WAVEFORM_INVERT ? (1 << PWM_BITS) - 1 : 0);
}

// Apply frequency / duty. Only rewrites the PWM when something changed.
void waveformApply(bool update)
{
  if (!data.Enable) { if (running || update) waveformOff(); return; }
  if (update || !running || (data.Freq != lastFreq))
  {
    analogWriteFrequency(WAVEFORM_PIN, data.Freq);
    lastFreq = data.Freq;
    update = true;
  }
  if (update || (data.Duty != lastDuty))
  {
    float d = WAVEFORM_INVERT ? 100.0f - data.Duty : data.Duty;
    analogWrite(WAVEFORM_PIN, (int)(d * ((1 << PWM_BITS) - 1) / 100.0f));
    lastDuty = data.Duty;
  }
  running = true;
}
