// =============================================================================
//  Hub.cpp — module access layer (TCA9548A I2C hub + module AD5593R)
// =============================================================================
#include "FAIMSrecCtrl.h"
#include "Hub.h"
#include <Wire.h>
#include <Devices.h>

// AD5593R register pointers (control register mode)
#define AD5593_ADC_CFG     4
#define AD5593_DAC_CFG     5
#define AD5593_PULLDOWN    6
#define AD5593_LDAC        7
#define AD5593_GPIO_CFG    8
#define AD5593_GPIO_OUT    9
#define AD5593_GP_CTRL     3
#define AD5593_PD_REF     11

static bool    hubFound   = false;
static bool    ctrlAddrOK = false;
static int8_t  selPort    = -2;            // -2 = unknown, forces first write
static uint8_t doShadow[HUB_CHANNELS];

// Address mode: no TCA9548A answered at HUB_ADDR. Modules are cabled to J14
// / J15 directly or through the address translator, and are told apart only
// by Port[].Addr. A port is usable when its address differs from IC11's and
// from every other configured port's (see Translator_Design.md).
bool hubInit(void)
{
  Wire.beginTransmission(HUB_ADDR);
  hubFound = (Wire.endTransmission() == 0);
  selPort = -2;
  hubSelect(-1);
  return hubFound;
}

bool hubPresent(void) { return hubFound; }

// IC11 must answer at data.CtrlAddr. If it doesn't, the strap/rework does
// not match the setting and IC11 may share an address with a module: a
// module write would then also land on IC11 (module DO bit 5 = IC11 PSENA,
// the +-250V enable), so module access is blocked.
bool ctrlAddrCheck(void)
{
  hubSelect(-1);
  Wire.beginTransmission(data.CtrlAddr);
  ctrlAddrOK = (Wire.endTransmission() == 0);
  return ctrlAddrOK;
}

bool ctrlAddrValid(void) { return ctrlAddrOK; }

bool hubDirectMode(void) { return !hubFound; }

// Address clash rules: a module may never share IC11's address (IC11 is on
// the upstream bus in every mode). Without a hub, configured ports must also
// have unique addresses.
bool portUsable(int8_t port)
{
  if ((port < 0) || (port >= HUB_CHANNELS)) return false;
  uint8_t a = data.Port[port].Addr;
  if (a == data.CtrlAddr) return false;
  if (hubFound) return true;
  for (int8_t i = 0; i < HUB_CHANNELS; i++)
    if ((i != port) && (data.Port[i].Type != MOD_NONE) && (data.Port[i].Addr == a)) return false;
  return true;
}

int8_t hubSelected(void) { return selPort; }

// Select one hub channel. The write is skipped if the channel is already
// selected, so back-to-back accesses to the same module cost nothing extra.
bool hubSelect(int8_t port)
{
  if (port >= HUB_CHANNELS) return false;
  if (!hubFound)                                  // address mode: nothing to switch
  {
    selPort = port;
    return true;
  }
  if (port == selPort) return true;
  Wire.beginTransmission(HUB_ADDR);
  Wire.write(port < 0 ? 0x00 : (uint8_t)(1 << port));
  if (Wire.endTransmission() != 0) { selPort = -2; return false; }
  selPort = port < 0 ? -1 : port;
  return true;
}

bool modProbe(int8_t port)
{
  if (!ctrlAddrOK || !portUsable(port)) return false;
  if (!hubSelect(port)) return false;
  Wire.beginTransmission(data.Port[port].Addr);
  return Wire.endTransmission() == 0;
}

int modWrite(int8_t port, uint8_t reg, uint16_t val)
{
  if (!ctrlAddrOK || !portUsable(port)) return -1;
  if (!hubSelect(port)) return -1;
  return AD5593write(data.Port[port].Addr, reg, val);
}

int modReadADC(int8_t port, int8_t chan, int8_t num)
{
  if (!ctrlAddrOK || !portUsable(port)) return -1;
  if (!hubSelect(port)) return -1;
  return AD5593readADC(data.Port[port].Addr, chan, num);
}

int modWriteDAC(int8_t port, int8_t chan, int counts)
{
  if (!ctrlAddrOK || !portUsable(port)) return -1;
  if (!hubSelect(port)) return -1;
  return AD5593writeDAC(data.Port[port].Addr, chan, counts);
}

int modWriteDO(int8_t port, uint8_t mask)
{
  if ((port < 0) || (port >= HUB_CHANNELS)) return -1;
  doShadow[port] = mask;
  return modWrite(port, AD5593_GPIO_OUT, mask);
}

uint8_t modGetDO(int8_t port)
{
  if ((port < 0) || (port >= HUB_CHANNELS)) return 0;
  return doShadow[port];
}

// Same register sequence the FAIMSrect 4.x firmware used for IC11.
int ad5593config(uint8_t addr, uint8_t dacMask, uint8_t adcMask, uint8_t doMask)
{
  int err = 0;
  err |= AD5593write(addr, AD5593_GP_CTRL,  0x0100);   // ADC buffer / 0-Vref ranges (as 4.x)
  err |= AD5593write(addr, AD5593_PD_REF,   0x0200);   // Internal 2.5V reference on
  err |= AD5593write(addr, AD5593_LDAC,     0x0000);   // DAC writes take effect immediately
  err |= AD5593write(addr, AD5593_DAC_CFG,  dacMask);
  err |= AD5593write(addr, AD5593_ADC_CFG,  adcMask);
  err |= AD5593write(addr, AD5593_GPIO_CFG, doMask);
  err |= AD5593write(addr, AD5593_PULLDOWN, 0x0000);
  err |= AD5593write(addr, AD5593_GPIO_OUT, 0x0000);   // All outputs off (supplies disabled)
  return err;
}
