/*
 * I2CSPM instance "sensor" - module HTU21D / Si7021 (GY-21) noi ngoai.
 * I2C0: SCL = PB00, SDA = PB01 (chan nut BTN0/BTN1 tren BRD4001A, giong Lab 2).
 */
#ifndef SL_I2CSPM_SENSOR_CONFIG_H
#define SL_I2CSPM_SENSOR_CONFIG_H

// <<< Use Configuration Wizard in Context Menu

// <h>I2CSPM settings

// <o SL_I2CSPM_SENSOR_REFERENCE_CLOCK> Reference clock frequency
// <i> Frequency in Hz of the reference clock.
// <i> Select 0 to use the frequency of the currently selected clock.
// <i> Default: 0
#define SL_I2CSPM_SENSOR_REFERENCE_CLOCK 0

// <o SL_I2CSPM_SENSOR_SPEED_MODE> Speed mode
// <0=> Standard mode (100kbit/s)
// <1=> Fast mode (400kbit/s)
// <2=> Fast mode plus (1Mbit/s)
// <i> Default: 0
#define SL_I2CSPM_SENSOR_SPEED_MODE      0
// </h> end I2CSPM config

// <<< end of configuration section >>>

// <<< sl:start pin_tool >>>
// <i2c signal=SCL,SDA> SL_I2CSPM_SENSOR
// $[I2C_SL_I2CSPM_SENSOR]
#ifndef SL_I2CSPM_SENSOR_PERIPHERAL
#define SL_I2CSPM_SENSOR_PERIPHERAL              I2C0
#endif
#ifndef SL_I2CSPM_SENSOR_PERIPHERAL_NO
#define SL_I2CSPM_SENSOR_PERIPHERAL_NO           0
#endif

// I2C0 SCL on PB00
#ifndef SL_I2CSPM_SENSOR_SCL_PORT
#define SL_I2CSPM_SENSOR_SCL_PORT                gpioPortB
#endif
#ifndef SL_I2CSPM_SENSOR_SCL_PIN
#define SL_I2CSPM_SENSOR_SCL_PIN                 0
#endif

// I2C0 SDA on PB01
#ifndef SL_I2CSPM_SENSOR_SDA_PORT
#define SL_I2CSPM_SENSOR_SDA_PORT                gpioPortB
#endif
#ifndef SL_I2CSPM_SENSOR_SDA_PIN
#define SL_I2CSPM_SENSOR_SDA_PIN                 1
#endif
// [I2C_SL_I2CSPM_SENSOR]$
// <<< sl:end pin_tool >>>

#endif // SL_I2CSPM_SENSOR_CONFIG_H
