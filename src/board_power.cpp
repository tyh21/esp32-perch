#include "board_power.h"

#include "board_config.h"

#if defined(BOARD_LCD185C) || defined(BOARD_RLCD42) || defined(BOARD_LCD14H)

// 1.85C / RLCD-4.2 / 14-handheld have no PMIC (AXP2101): the 4.2" board manages
// its 18650 cell with discrete circuitry, not with an I2C PMIC, and the
// 14-handheld is USB powered. Power-off is not available; the UI "sleep" path
// simply blanks the panel and stays paused (the next touch wakes it).
bool boardPowerBegin() { return false; }
void boardPowerShutdown() {}

#else

#include <Wire.h>
#include <XPowersLib.h>

static XPowersPMU s_power;
static bool s_ready = false;

bool boardPowerBegin() {
    s_ready = s_power.begin(Wire, AXP2101_SLAVE_ADDRESS, board::IIC_SDA, board::IIC_SCL);
#if defined(BOARD_LCD35B)
    // Mirror the factory bsp_axp2101_init() rail map exactly. The 3.5B needs
    // more than DC1/ALDO1: ALDO2/ALDO3 feed the touch + audio domains,
    // BLDO1/BLDO2 bias the panel, and DLDO1/DLDO2 power the SD card and the
    // QMI8658/RTC. A missing rail shows up as "backlight on, image dark".
    if (s_ready) {
        s_power.setDC1Voltage(3300);
        s_power.setDC2Voltage(1000);
        s_power.setDC3Voltage(3300);
        s_power.setDC4Voltage(1000);
        s_power.setDC5Voltage(3300);
        s_power.setALDO1Voltage(3300);
        s_power.setALDO2Voltage(3300);
        s_power.setALDO3Voltage(3300);
        s_power.setALDO4Voltage(3300);
        s_power.setBLDO1Voltage(1500);
        s_power.setBLDO2Voltage(2800);
        s_power.setCPUSLDOVoltage(1000);
        s_power.setDLDO1Voltage(3300);
        s_power.setDLDO2Voltage(3300);

        // The factory image deliberately leaves DC1 enabled by default and only
        // explicitly enables the rest; enabling it again is harmless and makes
        // us safe on a cold PMU.
        s_power.enableDC1();
        s_power.enableDC2();
        s_power.enableDC3();
        s_power.enableDC4();
        s_power.enableDC5();
        s_power.enableALDO1();
        s_power.enableALDO2();
        s_power.enableALDO3();
        s_power.enableALDO4();
        s_power.enableBLDO1();
        s_power.enableBLDO2();
        s_power.enableCPUSLDO();
        s_power.enableDLDO1();
        s_power.enableDLDO2();

        // Board has no battery NTC; leaving TS measurement on causes odd
        // charging behaviour (same note as the factory BSP).
        s_power.disableTSPinMeasure();
        s_power.enableBattDetection();
        s_power.enableVbusVoltageMeasure();
        s_power.enableBattVoltageMeasure();
        s_power.enableSystemVoltageMeasure();

        Serial.printf("power: AXP2101 ready (id=0x%02X, ALDO1=%umV)\n",
                      s_power.getChipID(), s_power.getALDO1Voltage());
    }
#endif
    return s_ready;
}

void boardPowerShutdown() {
    if (s_ready) s_power.shutdown();
}

#endif