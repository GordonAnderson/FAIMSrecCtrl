// =============================================================================
//  I2Cbus.h — module bus bring-up and maintenance
// =============================================================================
//
//  Bus speed (saved), raw scan / register access for bring-up, and recovery
//  of a bus held low by a module that lost power or reset mid-transfer.
//
//  Commands (all addresses and values in hex):
//    I2CSCAN               list every address that answers, with its role
//    I2CRD,addr,ptr        read one 16-bit word: AD5593R pointer byte, e.g.
//                          70+n = config register n readback, 40 = ADC result,
//                          50+n = DAC n readback, 60 = GPIO input readback
//    I2CWR,addr,ptr,val    write one 16-bit word (system must be off; GPIO
//                          output register 09 is refused, use the enable cmds)
//    SI2CCLK,kHz / GI2CCLK bus clock, 100 or 400 (saved with SAVE)
// =============================================================================
#pragma once
#include <Arduino.h>
#include <commandProcessor.h>

#define I2C_KHZ_DEFAULT  100      // bring-up default; 400 once verified on the cables

void i2cInit(void);               // Wire.begin + saved clock
void i2cApplyClock(void);
bool i2cSDA(void);                // line levels (readable while Wire owns the pins)
bool i2cSCL(void);
CommandList *i2cCmdList(void);
