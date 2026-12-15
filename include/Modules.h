// =============================================================================
//  Modules.h — PS and FET module drivers (one module per hub port)
// =============================================================================
//
//  Module AD5593R channel maps (from the R1.0 schematics):
//
//  PS module (PSmoduleR1.0)
//    I/O0  DAC  Voltage control  (OP1177 IC4 -> Ultravolt Vprog)
//    I/O1  DAC  Current control  (OP1177 IC5 -> Ultravolt Iprog)
//    I/O2  ADC  Current monitor  (IOUT_MON via R19 10k / R17 100k)
//    I/O3  ADC  Voltage monitor  (EOUT_MON via R20 100k / R18 47k; confirmed
//               2026-12-14 by looping RADJ to EOUT_MON)
//    I/O4  DO   Ultravolt enable (74LVC1G17 buffer), 1 = on
//    I/O5  DO   RJ45 status LED (D1STAT via ISO7241), 0 = on (confirmed 2026-12-14)
//
//  FET module (FETswitchModuleR1.0)
//    I/O0  DAC  Over-temperature threshold (TL331 comparator, hardware trip)
//    I/O1  ADC  Heatsink PT1000 (1k pull-up to 3.3 V, J5)
//    I/O2  ADC  Coolant flow input (1k pull-up to 3.3 V, J6)
//    I/O3  DO   Gate drive ENABLE, 1 = enabled
//    I/O4  DO   RJ45 status LED, 0 = on — VERIFY polarity
// =============================================================================
#pragma once
#include <Arduino.h>
#include <commandProcessor.h>
#include "FAIMSrecCtrl.h"

// PS module I/O
#define PS_VCTRL     0
#define PS_ICTRL     1
#define PS_VMON      3
#define PS_IMON      2
#define PS_ENA       4
#define PS_LED       5
#define PS_DAC_MASK  0x03
#define PS_ADC_MASK  0x0C
#define PS_DO_MASK   0x30

// FET module I/O
#define FET_TTHRES   0
#define FET_TEMP     1
#define FET_FLOW     2
#define FET_ENA      3
#define FET_LED      4
#define FET_DAC_MASK 0x01
#define FET_ADC_MASK 0x06
#define FET_DO_MASK  0x18

void modulesInit(void);                  // Probe all ports, configure present modules
void modulesUpdate(void);                // Called from Update(): refresh monitors
void modulesEnable(bool ena);            // Enable/disable all PS and FET modules
void modulesApplySetpoints(bool update); // Push PS setpoints / FET thresholds
float modulesTotalPower(void);           // Sum of PS V*I, W
bool  modulesFault(char *why, int len);  // Any module over-temp / low flow / missing

void defaultPortConfig(int8_t port, ModuleType type);

// Drivers (FET module + the PS modules assigned to it)
bool  isDriver(int8_t fet);
float psSetpoint(int8_t ps);          // V the PS is driven to (driver Vpp + Trim, or Vset)
float psPower(int8_t ps);             // W
int   psDacCounts(int8_t ps);         // last V-ctrl DAC counts written, -1 if none
float driverCurrent(int8_t fet);      // mA
float driverPower(int8_t fet);        // W
int   driverSupplies(int8_t fet);
void  driverPeaks(int8_t fet, float *pos, float *neg);
bool  fetFlowOK(int8_t fet);

CommandList *moduleCmdList(void);
