// =============================================================================
//  I2Cbus.cpp — module bus bring-up and maintenance (see I2Cbus.h)
// =============================================================================
#include "FAIMSrecCtrl.h"
#include "Hub.h"
#include "I2Cbus.h"
#include <Wire.h>
#include <Errors.h>

extern commandProcessor cp;

// ── Bus setup ───────────────────────────────────────────────────────────────
static uint32_t busHz(void)
{
  return (data.I2CkHz == 400) ? 400000 : 100000;
}

void i2cApplyClock(void) { Wire.setClock(busHz()); }

void i2cInit(void)
{
  Wire.begin();
  i2cApplyClock();
}

// The Teensy 4 I2C pin mux sets SION, so the pad level can be read through the
// GPIO input register while LPI2C owns the pin.
bool i2cSDA(void) { return *portInputRegister(SDA0) & digitalPinToBitMask(SDA0); }
bool i2cSCL(void) { return *portInputRegister(SCL0) & digitalPinToBitMask(SCL0); }

static bool probe(uint8_t a)
{
  Wire.beginTransmission(a);
  return Wire.endTransmission() == 0;
}

// ── I2CSCAN ─────────────────────────────────────────────────────────────────
static void printRole(uint8_t a)
{
  bool named = false;
  if (a == data.CtrlAddr) { cp.print(" controller IC11"); named = true; }
  if (a == HUB_ADDR)      { cp.print(" TCA9548A hub");    named = true; }
  for (int i = 0; i < HUB_CHANNELS; i++)
    if ((data.Port[i].Type != MOD_NONE) && (data.Port[i].Addr == a))
    {
      cp.print(" port "); cp.print(i); cp.print(" "); cp.print(data.Port[i].Name);
      named = true;
    }
  if (named) return;
  switch (a)
  {
    case ADDR_FET1: cp.print(" FET1 address (J14 translator, module on R3), no port assigned"); break;
    case ADDR_FET2: cp.print(" FET2 address (J14 translator, module on R4), no port assigned"); break;
    case ADDR_PS1:  cp.print(" PS1 address (J15 translator, module on R3), no port assigned");  break;
    case ADDR_PS2:  cp.print(" PS2 address (J15 translator, module on R4), no port assigned");  break;
    case 0x10:
    case 0x11:      cp.print(" untranslated AD5593R (module cabled without a translator?)");     break;
    default:        cp.print(" unknown"); break;
  }
}

static int scanBus(void)
{
  int n = 0;
  for (uint8_t a = 0x08; a <= 0x77; a++)
  {
    if (!probe(a)) continue;
    cp.print("0x"); cp.print((int)a, HEX);
    printRole(a);
    cp.println("");
    n++;
  }
  return n;
}

static void i2cScan(void)
{
  cp.sendACK(false);
  cp.print("Bus "); cp.print((int)(busHz() / 1000)); cp.print(" kHz, SDA ");
  cp.print(i2cSDA() ? "high" : "LOW"); cp.print(", SCL "); cp.println(i2cSCL() ? "high" : "LOW");
  if (!i2cSDA() || !i2cSCL()) cp.println("Bus line held low: check pull-ups, cables, module power");
  hubSelect(-1);
  int n = scanBus();
  if (hubPresent())
  {
    for (int8_t ch = 0; ch < HUB_CHANNELS; ch++)
    {
      if (!hubSelect(ch)) continue;
      cp.print("Hub channel "); cp.print(ch); cp.println(":");
      n += scanBus();          // upstream devices show again on every channel
    }
    hubSelect(-1);
  }
  if (n == 0) cp.println("No devices answered");
}

// ── Raw register access ─────────────────────────────────────────────────────
// Goes to whatever is on the upstream bus. In hub mode the channel selected
// by the last module access is still selected; I2CSCAN leaves all deselected.
static void i2cRead(void)
{
  int a, ptr;
  if (!cp.getValue(&a, 0x08, 0x77, HEX) || !cp.getValue(&ptr, 0, 0xFF, HEX)) { cp.sendNAK(ERR_BADARG); return; }
  Wire.beginTransmission((uint8_t)a);
  Wire.write((uint8_t)ptr);
  if (Wire.endTransmission() != 0) { cp.sendNAK(ERR_BADARG); return; }
  if (Wire.requestFrom((uint8_t)a, (uint8_t)2) != 2) { cp.sendNAK(ERR_BADARG); return; }
  int w = (Wire.read() << 8) | Wire.read();
  cp.sendACK(false);
  cp.println(w, HEX);
}

static void i2cWrite(void)
{
  int a, ptr, val;
  if (!cp.getValue(&a, 0x08, 0x77, HEX) || !cp.getValue(&ptr, 0, 0xFF, HEX) ||
      !cp.getValue(&val, 0, 0xFFFF, HEX)) { cp.sendNAK(ERR_BADARG); return; }
  // Outputs written here are not tracked by the firmware, so nothing that can
  // switch a supply on: system off, and no GPIO output register writes.
  if (data.Enable || (ptr == 0x09)) { cp.sendNAK(ERR_BADARG); return; }
  Wire.beginTransmission((uint8_t)a);
  Wire.write((uint8_t)ptr);
  Wire.write((uint8_t)(val >> 8));
  Wire.write((uint8_t)(val & 0xFF));
  if (Wire.endTransmission() != 0) { cp.sendNAK(ERR_BADARG); return; }
  cp.sendACK();
}

// ── Bus clock ───────────────────────────────────────────────────────────────
static void setClk(void)
{
  int k;
  if (!cp.getValue(&k, 100, 400) || ((k != 100) && (k != 400))) { cp.sendNAK(ERR_BADARG); return; }
  data.I2CkHz = k;
  i2cApplyClock();
  cp.sendACK();
}

static void getClk(void)
{
  cp.sendACK(false);
  cp.println((int)(busHz() / 1000));
}

static Command i2cCmds[] =
{
  {"I2CSCAN", CMDfunction, 0, (void *)i2cScan,  NULL, "List I2C addresses that answer, with their role"},
  {"I2CRD",   CMDfunction, 2, (void *)i2cRead,  NULL, "Read 16-bit word (hex): addr,ptr  e.g. 19,73 = FET1 ADC config"},
  {"I2CWR",   CMDfunction, 3, (void *)i2cWrite, NULL, "Write 16-bit word (hex): addr,ptr,val  (system off; ptr 09 refused)"},
  {"SI2CCLK", CMDfunction, 1, (void *)setClk,   NULL, "Set I2C bus clock, kHz: 100 or 400 (SAVE to keep)"},
  {"GI2CCLK", CMDfunction, 0, (void *)getClk,   NULL, "Get I2C bus clock, kHz"},
  {NULL}
};
static CommandList i2cList = {i2cCmds, NULL};

CommandList *i2cCmdList(void) { return &i2cList; }
