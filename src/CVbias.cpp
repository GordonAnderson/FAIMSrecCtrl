// =============================================================================
//  CVbias.cpp — CV and Bias supplies on the controller (IC11 AD5593R)
// =============================================================================
//
//  Ported from FAIMSrect 4.x: coarse + fine DAC pairs (HIGHRES), monitor
//  ADCs, PSENA enables the +-250V converter (Q7), RevCVbias swaps the two
//  outputs. IC11 is on the upstream bus at data.CtrlAddr, reachable whatever
//  hub channel is selected. Nothing here runs unless ctrlAddrCheck() passed.
// =============================================================================
#include "FAIMSrecCtrl.h"
#include "Hub.h"
#include <Devices.h>
#include <math.h>

#define HIGHRES

float CVmonV = -1, BIASmonV = -1;
static float lastCV = NAN, lastBias = NAN;
static float activeCV;        // CV actually applied (scan/toggle can override data.CV)
static bool  cvOverride = false;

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

void cvBiasUpdate(bool update)
{
  if (!ctrlAddrValid()) return;
  float cv = cvOverride ? activeCV : data.CV;
  DACchan *cvDac   = data.RevCVbias ? &data.BIASsetCtrl : &data.CVsetCtrl;
  DACchan *biasDac = data.RevCVbias ? &data.CVsetCtrl   : &data.BIASsetCtrl;
  ADCchan *cvAdc   = data.RevCVbias ? &data.BIASmon     : &data.CVmon;
  ADCchan *biasAdc = data.RevCVbias ? &data.CVmon       : &data.BIASmon;

  if (update || (cv != lastCV))          { writeDAC(cvDac, cv);          lastCV = cv; }
  if (update || (data.Bias != lastBias)) { writeDAC(biasDac, data.Bias); lastBias = data.Bias; }
  readADC(cvAdc, &CVmonV);
  readADC(biasAdc, &BIASmonV);
}
