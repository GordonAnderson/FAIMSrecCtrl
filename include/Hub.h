// =============================================================================
//  Hub.h — module access layer (TCA9548A I2C hub + module AD5593R)
// =============================================================================
//
//  Every access to a module goes through this layer so that the hub location
//  (separate hub board now, on the controller after the respin) or a change to
//  2 x TCA9548A / 16 ports only touches Hub.cpp and the constants in
//  FAIMSrecCtrl.h.
//
//  Port numbers are 0 .. HUB_CHANNELS-1. In hub mode they equal the hub
//  channel numbers; in address mode (no hub) they are just table entries and
//  the module is found by Port[].Addr.
//  Ports 0-7 are on the TCA9548A at HUB_ADDR; if HUB_CHANNELS > 8 the next
//  eight are on HUB_ADDR+1 (reserved, not implemented yet).
// =============================================================================
#pragma once
#include <Arduino.h>

bool hubInit(void);                 // Probe the hub; deselect all channels
bool hubPresent(void);
bool hubDirectMode(void);           // No hub found: address mode
bool portUsable(int8_t port);       // Port can be reached in the current mode
bool ctrlAddrCheck(void);           // Probe IC11 at data.CtrlAddr; blocks module access if absent
bool ctrlAddrValid(void);
bool hubSelect(int8_t port);        // port < 0 deselects all channels
int8_t hubSelected(void);

// AD5593R access on a hub port (selects the channel first)
bool modProbe(int8_t port);                          // AD5593R answers at Port[port].Addr?
int  modWrite(int8_t port, uint8_t reg, uint16_t val);
int  modReadADC(int8_t port, int8_t chan, int8_t num = 4);
int  modWriteDAC(int8_t port, int8_t chan, int counts);
int  modWriteDO(int8_t port, uint8_t mask);          // Write the GPIO output register
uint8_t modGetDO(int8_t port);                       // Shadow of last DO write

// Configure an AD5593R's pin functions
//   dacMask / adcMask / doMask: bit n = I/O n
int  ad5593config(uint8_t addr, uint8_t dacMask, uint8_t adcMask, uint8_t doMask);
