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

// Line levels. The GPIO input register reads 0 while the pin is muxed to LPI2C,
// even with SION set (measured on a bare Teensy 4.0), so switch the pin to GPIO
// input for the read and put Wire's mux back. The pad settings (Wire's 22k
// pull-ups, open drain) are untouched, so the line is never driven. Call only
// between transfers; LPI2C is not disturbed (bench: MSR unchanged, no busy-bus
// wait on the next transfer).
static bool lineLevel(uint8_t pin)
{
  volatile uint32_t *mux = portConfigRegister(pin);
  uint32_t saved = *mux;
  *portModeRegister(pin) &= ~digitalPinToBitMask(pin);   // GPIO direction: input
  *mux = 5 | 0x10;                                        // ALT5 = GPIO, SION
  asm volatile("dsb");
  delayNanoseconds(100);
  bool v = *portInputRegister(pin) & digitalPinToBitMask(pin);
  *mux = saved;
  return v;
}

bool i2cSDA(void) { return lineLevel(SDA0); }
bool i2cSCL(void) { return lineLevel(SCL0); }

// ── Stuck-bus recovery ──────────────────────────────────────────────────────
//  A module that browns out or is unplugged mid-transfer can be left driving
//  SDA low. The Teensy Wire library clocks SCL when it finds the bus busy, but
//  only after a 16 mS wait on every transfer and without a STOP. Here: take
//  the pins as GPIO (keeping the 22k pull-ups Wire uses), clock SCL until the
//  slave releases SDA (at most 9), send a STOP, then reset LPI2C and the hub
//  selection. Run on demand (I2CRESET), when a configured module drops out,
//  and when either line is found low while the bus should be idle; at most
//  once a second.
static uint16_t nDrops = 0, nRecover = 0;
static bool     lastRecoverOK = true;
static bool     dropPending = false;

static void pinGPIO(uint8_t pin)
{
  digitalWrite(pin, HIGH);                 // released before the pin is switched
  pinMode(pin, OUTPUT_OPENDRAIN);
  *portControlRegister(pin) |= IOMUXC_PAD_PKE | IOMUXC_PAD_PUE | IOMUXC_PAD_PUS(3);
}

bool i2cRecover(void)
{
  pinGPIO(SCL0);
  pinGPIO(SDA0);
  delayMicroseconds(10);
  for (int i = 0; (i < 9) && !digitalRead(SDA0); i++)
  {
    digitalWrite(SCL0, LOW);  delayMicroseconds(5);
    digitalWrite(SCL0, HIGH); delayMicroseconds(5);
  }
  // STOP: SDA rises while SCL is high
  digitalWrite(SCL0, LOW);  delayMicroseconds(5);
  digitalWrite(SDA0, LOW);  delayMicroseconds(5);
  digitalWrite(SCL0, HIGH); delayMicroseconds(5);
  digitalWrite(SDA0, HIGH); delayMicroseconds(5);
  lastRecoverOK = digitalRead(SDA0) && digitalRead(SCL0);
  Wire.begin();                            // resets LPI2C and re-muxes the pins
  i2cApplyClock();
  hubInit();                               // hub may have reset: forget the selected channel
  if (nRecover < 0xFFFF) nRecover++;
  return lastRecoverOK;
}

void i2cNoteDrop(void)
{
  if (nDrops < 0xFFFF) nDrops++;
  dropPending = true;
}

// Called from Update() between transfers, when the bus should be idle.
void i2cService(void)
{
  static uint32_t tLast = 0;
  bool stuck = !i2cSDA() || !i2cSCL();
  if (!(stuck || dropPending) || (millis() - tLast < 1000)) return;
  tLast = millis();
  dropPending = false;
  i2cRecover();
}

static void resetCmd(void)
{
  bool ok = i2cRecover();
  cp.sendACK(false);
  cp.println(ok ? "OK" : "FAILED, a line is still held low");
}

// GI2CSTAT — kHz,SDA,SCL,module drops,recoveries,last recovery OK
static void statCmd(void)
{
  cp.sendACK(false);
  cp.print((int)(busHz() / 1000)); cp.print(",");
  cp.print((int)i2cSDA());         cp.print(",");
  cp.print((int)i2cSCL());         cp.print(",");
  cp.print((int)nDrops);           cp.print(",");
  cp.print((int)nRecover);         cp.print(",");
  cp.println(lastRecoverOK ? "OK" : "FAILED");
}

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
  {"I2CRD",   CMDfunction, 2, (void *)i2cRead,  NULL, "Read 16-bit word (hex): addr,ptr  e.g. 19,74 = FET1 ADC config"},
  {"I2CWR",   CMDfunction, 3, (void *)i2cWrite, NULL, "Write 16-bit word (hex): addr,ptr,val  (system off; ptr 09 refused)"},
  {"SI2CCLK", CMDfunction, 1, (void *)setClk,   NULL, "Set I2C bus clock, kHz: 100 or 400 (SAVE to keep)"},
  {"GI2CCLK", CMDfunction, 0, (void *)getClk,   NULL, "Get I2C bus clock, kHz"},
  {"I2CRESET",CMDfunction, 0, (void *)resetCmd, NULL, "Recover a stuck I2C bus: 9 clocks, STOP, reset controller"},
  {"GI2CSTAT",CMDfunction, 0, (void *)statCmd,  NULL, "I2C status: kHz,SDA,SCL,module drops,recoveries,last recovery"},
  {NULL}
};
static CommandList i2cList = {i2cCmds, NULL};

CommandList *i2cCmdList(void) { return &i2cList; }
