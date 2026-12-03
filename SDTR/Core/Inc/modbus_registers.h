#ifndef MODBUS_REGISTERS_H
#define MODBUS_REGISTERS_H

#include <stdint.h>
#include "measurement_data.h"

// Modbus holding register offsets
#define MODBUS_REG_CONTROL          0U
#define MODBUS_REG_STATUS           1U
#define MODBUS_REG_VOLTAGE          2U
#define MODBUS_REG_CURRENT          3U
#define MODBUS_REG_POWER            4U
#define MODBUS_REG_FAULT            5U
#define MODBUS_REG_VALIDITY          6U
#define MODBUS_REG_SEQUENCE_HIGH     7U
#define MODBUS_REG_SEQUENCE_LOW      8U
#define MODBUS_REG_TIMESTAMP_HIGH    9U
#define MODBUS_REG_TIMESTAMP_LOW    10U

#define MODBUS_REGISTER_COUNT       11U

// Monitoring control values
#define MODBUS_CONTROL_STOP          0U
#define MODBUS_CONTROL_START         1U

// Monitoring status values
#define MODBUS_STATUS_STOPPED        0U
#define MODBUS_STATUS_RUNNING        1U

// Fault codes
#define MODBUS_FAULT_NORMAL          0U
#define MODBUS_FAULT_UNDERVOLTAGE    1U
#define MODBUS_FAULT_OVERVOLTAGE     2U
#define MODBUS_FAULT_UNDERCURRENT    3U
#define MODBUS_FAULT_OVERCURRENT     4U
#define MODBUS_FAULT_POWER_ANOMALY   5U
#define MODBUS_FAULT_INVALID_DATA    6U

void ModbusRegisters_UpdateMeasurement(
    const MeasurementSnapshot_t *snapshot,
    uint8_t monitoring_running);

uint8_t ModbusRegisters_Read(
    uint16_t start_address,
    uint16_t count,
    uint16_t *destination);

uint8_t ModbusRegisters_WriteControl(uint16_t value);

uint16_t ModbusRegisters_GetControl(void);

#endif
