// =============================================================================
//  CVbias.cpp — CV and Bias supplies on the controller (IC11 AD5593R)
// =============================================================================
//
//  Ported from FAIMSrect 4.x: coarse + fine DAC pairs (HIGHRES), monitor
//  ADCs, PSENA enables the +-250V converter (Q7), RevCVbias swaps the two
//  outputs.
//
//  Output modes (SCVMODE):
//    SE   — CV amp (IC12) = CV, Bias amp (IC13) = Bias  (4.x behaviour)
//    DIFF — for a differential FAIMS pair (one FET driver inverted):
//           CV amp = Bias + CV/2, Bias amp = Bias - CV/2, so the two outputs
//           share Bias as common mode and carry CV between them.
//           GCVV returns the measured difference, GBIASV the measured mean.
//           Each amp is clamped to +/-250 V.
//  Calibrate (CALCV / CALBIAS) in SE mode; the fits are per amplifier and
//  hold in both modes. IC11 is on the upstream bus at data.CtrlAddr, reachable whatever
//  hub channel is selected. Nothing here runs unless ctrlAddrCheck() passed.
// =============================================================================
#include "FAIMSrecCtrl.h"
#include "Hub.h"
#include <Devices.h>
#include <Errors.h>
#include <commandProcessor.h>
#include <math.h>
#include <string.h>

extern commandProcessor cp;

#define HIGHRES

float CVmonV = -1, BIASmonV = -1;
static float lastA = NAN, lastB = NAN;      // last values written to the CV / Bias paths
static float activeCV;        // CV actually applied (scan/toggle can override data.CV)
static bool  cvOverride = false;
static int   dacCounts[2] = {-1, -1};   // Last coarse counts written: [0] CVSET, [1] BIASSET

void cvBiasInit(void)
{
  if (!ctrlAddrValid()) return;
  ad5593config(data.CtrlAddr, 0xC5, 0x0A, 0x20);   // DAC 0,2,6,7  ADC 1,3  DO 5
  AD5593writeDAC(data.CtrlAddr, CVSET, 32768);
  AD5593writeDAC(data.CtrlAddr, BIASSET, 32768);
  AD5593writeDAC(data.CtrlAddr, CVSETfine, 32768);
  AD5593writeDAC(data.CtrlAddr, BIASSETfine, 32768);
}

void cvBiasEnable(bool ena)
{
  if (!ctrlAddrValid()) return;
  AD5593write(data.CtrlAddr, 9, ena ? (1 << PSENA) : 0);
}

// Scan/toggle code sets the applied CV through this; NAN returns to data.CV
void setCVvalue(float v)
{
  if (isnan(v)) cvOverride = false;
  else { cvOverride = true; activeCV = v; }
}

static void writeDAC(DACchan *dchan, float value)
{
  int cnts = Value2Counts(value, dchan);
  dacCounts[dchan->Chan == CVSET ? 0 : 1] = cnts;
  #ifdef HIGHRES
  int cnts_fine = cnts;
  if ((cnts & 0x0F) != 0)
  {
    cnts += 0x10;
    cnts_fine -= (0x0F - (cnts & 0x0F)) << 4;
  }
  AD5593writeDAC(data.CtrlAddr, dchan->Chan, cnts);
  AD5593writeDAC(data.CtrlAddr, dchan->Chan == CVSET ? CVSETfine : BIASSETfine, cnts_fine);
  #else
  AD5593writeDAC(data.CtrlAddr, dchan->Chan, cnts);
  #endif
}

static void readADC(ADCchan *achan, float *value)
{
  int val = AD5593readADC(data.CtrlAddr, achan->Chan, 10);
  if (val == -1) return;
  float f = Counts2Value(val, achan);
  *value = (*value == -1) ? f : FILTER * f + (1 - FILTER) * *value;
}

static float clampAmp(float v)
{
  if (v >  CVAMP_MAX) return  CVAMP_MAX;
  if (v < -CVAMP_MAX) return -CVAMP_MAX;
  return v;
}

void cvBiasUpdate(bool update)
{
  if (!ctrlAddrValid()) return;
  // REVCVB is a plain setting: when it changes, rewrite both amps so the
  // swap takes effect now, not at the next CV / Bias change
  static bool lastRev = false;
  if (data.RevCVbias != lastRev) { lastRev = data.RevCVbias; update = true; }
  float cv = cvOverride ? activeCV : data.CV;
  // "A" is the output that carries CV in SE mode; RevCVbias swaps the amps
  DACchan *aDac = data.RevCVbias ? &data.BIASsetCtrl : &data.CVsetCtrl;
  DACchan *bDac = data.RevCVbias ? &data.CVsetCtrl   : &data.BIASsetCtrl;
  ADCchan *aAdc = data.RevCVbias ? &data.BIASmon     : &data.CVmon;
  ADCchan *bAdc = data.RevCVbias ? &data.CVmon       : &data.BIASmon;

  float a, b;
  if (data.CVmode == CV_DIFF) { a = clampAmp(data.Bias + cv / 2); b = clampAmp(data.Bias - cv / 2); }
  else                        { a = cv; b = data.Bias; }

  if (update || (a != lastA)) { writeDAC(aDac, a); lastA = a; }
  if (update || (b != lastB)) { writeDAC(bDac, b); lastB = b; }

  static float monA = -1, monB = -1;
  if (update) monA = monB = -1;
  readADC(aAdc, &monA);
  readADC(bAdc, &monB);
  if (data.CVmode == CV_DIFF) { CVmonV = monA - monB; BIASmonV = (monA + monB) / 2; }
  else                        { CVmonV = monA;        BIASmonV = monB; }
}

// SCVMODE,SE|DIFF / GCVMODE
void setCVmode(void)
{
  char *m;
  if (!cp.getValue(&m, "SE,DIFF")) { cp.sendNAK(ERR_BADARG); return; }
  data.CVmode = strcmp(m, "DIFF") == 0 ? CV_DIFF : CV_SE;
  cvBiasUpdate(true);
  cp.sendACK();
}

void getCVmode(void)
{
  cp.sendACK(false);
  cp.println(data.CVmode == CV_DIFF ? "DIFF" : "SE");
}

// =============================================================================
//  Calibration
// =============================================================================
//  Two-point calibration, run with the system enabled and a meter on the output:
//    1. ?CV to a value near one end (e.g. SCV,-200), read the meter,
//       send CALCV,1,<meter V>
//    2. ?CV to a value near the other end (e.g. SCV,200), read the meter,
//       send CALCV,2,<meter V>
//  Point 2 computes the DAC (setpoint) and ADC (monitor) m,b and applies them.
//  SAVE to keep them. CALBIAS works the same with ?BIAS.
//  The DAC counts used are the ones actually written for the present setpoint;
//  the ADC counts are a fresh averaged reading taken when the point is sent.
//  CALCV / CALBIAS follow ?REVCVB: they calibrate the hardware channel that
//  the CV (or Bias) value is driving now. SCBCAL / GCBCAL address the stored
//  channels by hardware path (CV = IC12 / CVMON, BIAS = IC13 / BIASMON).
//  Point 2 is refused if ?REVCVB changed since point 1. Points are not saved.

struct CalPoint { bool valid; bool cvPath; float v; int dac; int adc; };
static CalPoint calPt[2];             // [0] CV, [1] Bias (logical output)

static void calPoint(int which)       // which: 0 = CV, 1 = Bias
{
  int pt; float meas;
  if (!cp.getValue(&pt, 1, 2) || !cp.getValue(&meas, -300, 300)) { cp.sendNAK(ERR_BADARG); return; }
  // Output must be on and holding a fixed value
  if (!ctrlAddrValid() || !data.Enable || scanActive() || (which == 0 && data.EnableAlt) || data.CVmode != CV_SE)
  { cp.sendNAK(ERR_BADARG); return; }

  bool cvPath = (which == 0) != data.RevCVbias;     // true: hardware CV path drives this output
  DACchan *dac = cvPath ? &data.CVsetCtrl : &data.BIASsetCtrl;
  ADCchan *adc = cvPath ? &data.CVmon     : &data.BIASmon;
  int dcnt = dacCounts[cvPath ? 0 : 1];
  int acnt = AD5593readADC(data.CtrlAddr, adc->Chan, 64);
  if (dcnt < 0 || acnt < 0) { cp.sendNAK(ERR_BADARG); return; }

  CalPoint &cp1 = calPt[which];
  if (pt == 1)
  {
    cp1 = {true, cvPath, meas, dcnt, acnt};
    cp.sendACK();
    return;
  }
  // Point 2: need point 1 and a usable span
  if (!cp1.valid || cp1.cvPath != cvPath || fabsf(meas - cp1.v) < 10.0f || dcnt == cp1.dac || acnt == cp1.adc)
  { cp.sendNAK(ERR_BADARG); return; }
  float dm = (float)(dcnt - cp1.dac) / (meas - cp1.v);
  float am = (float)(acnt - cp1.adc) / (meas - cp1.v);
  dac->m = dm; dac->b = (float)cp1.dac - dm * cp1.v;
  adc->m = am; adc->b = (float)cp1.adc - am * cp1.v;
  cp1.valid = false;
  cvBiasUpdate(true);                                // re-apply setpoints, restart monitor filters
  cp.sendACK();
}

void calCV(void)   { calPoint(0); }
void calBias(void) { calPoint(1); }

static bool getCalTarget(DACchan **dac, ADCchan **adc, bool *isDac)
{
  char *ch, *k;
  if (!cp.getValue(&ch, "CV,BIAS") || !cp.getValue(&k, "D,A")) { cp.sendNAK(ERR_BADARG); return false; }
  bool cv = strcmp(ch, "CV") == 0;
  *dac = cv ? &data.CVsetCtrl : &data.BIASsetCtrl;
  *adc = cv ? &data.CVmon     : &data.BIASmon;
  *isDac = k[0] == 'D';
  return true;
}

// SCBCAL,CV|BIAS,D|A,m,b — set a CV/Bias DAC or ADC calibration directly
void setCVbiasCal(void)
{
  DACchan *dac; ADCchan *adc; bool isDac; float m, b;
  if (!getCalTarget(&dac, &adc, &isDac)) return;
  if (!cp.getValue(&m) || !cp.getValue(&b) || m == 0) { cp.sendNAK(ERR_BADARG); return; }
  if (isDac) { dac->m = m; dac->b = b; }
  else       { adc->m = m; adc->b = b; }
  cvBiasUpdate(true);
  cp.sendACK();
}

// GCBCAL,CV|BIAS,D|A — returns chan,m,b
void getCVbiasCal(void)
{
  DACchan *dac; ADCchan *adc; bool isDac;
  if (!getCalTarget(&dac, &adc, &isDac)) return;
  cp.sendACK(false);
  if (isDac) { cp.print((int)dac->Chan); cp.print(","); cp.print(dac->m, 4); cp.print(","); cp.println(dac->b, 4); }
  else       { cp.print((int)adc->Chan); cp.print(","); cp.print(adc->m, 4); cp.print(","); cp.println(adc->b, 4); }
}
