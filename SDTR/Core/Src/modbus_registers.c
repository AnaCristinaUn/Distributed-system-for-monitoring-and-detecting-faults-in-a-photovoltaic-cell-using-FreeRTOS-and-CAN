#include "modbus_registers.h"
#include "measurement_data.h"
#include <string.h>

static uint16_t holding_registers[MODBUS_REGISTER_COUNT] = {0U};

// Update measurement-related registers
void ModbusRegisters_UpdateMeasurement(
    const MeasurementSnapshot_t *snapshot,
    uint8_t monitoring_running)
{
    if (snapshot == NULL)
    {
        return;
    }

    holding_registers[MODBUS_REG_STATUS] =
        (monitoring_running != 0U) ?
        MODBUS_STATUS_RUNNING : MODBUS_STATUS_STOPPED;

    holding_registers[MODBUS_REG_VOLTAGE] =
        (uint16_t)snapshot->voltage_mV;

    holding_registers[MODBUS_REG_CURRENT] =
    		(uint16_t)snapshot->current_uA;

    holding_registers[MODBUS_REG_POWER] =
    		(uint16_t)snapshot->power_uW;

    holding_registers[MODBUS_REG_FAULT] =
        (uint16_t)snapshot->fault_state;

    holding_registers[MODBUS_REG_VALIDITY] =
        (uint16_t)snapshot->data_valid;

    holding_registers[MODBUS_REG_SEQUENCE_HIGH] =
        (uint16_t)(snapshot->sequence_number >> 16U);

    holding_registers[MODBUS_REG_SEQUENCE_LOW] =
        (uint16_t)(snapshot->sequence_number & 0xFFFFU);

    holding_registers[MODBUS_REG_TIMESTAMP_HIGH] =
        (uint16_t)(snapshot->timestamp_ms >> 16U);

    holding_registers[MODBUS_REG_TIMESTAMP_LOW] =
        (uint16_t)(snapshot->timestamp_ms & 0xFFFFU);
}

// Read a range of holding registers
uint8_t ModbusRegisters_Read(
    uint16_t start_address,
    uint16_t count,
    uint16_t *destination)
{
    if ((destination == NULL) ||
        (count == 0U) ||
        (start_address >= MODBUS_REGISTER_COUNT) ||
        (count > (MODBUS_REGISTER_COUNT - start_address)))
    {
        return 0U;
    }

    memcpy(
        destination,
        &holding_registers[start_address],
        count * sizeof(uint16_t)
    );

    return 1U;
}

// Write the control register
uint8_t ModbusRegisters_WriteControl(uint16_t value)
{
    if ((value != MODBUS_CONTROL_STOP) &&
        (value != MODBUS_CONTROL_START))
    {
        return 0U;
    }

    holding_registers[MODBUS_REG_CONTROL] = value;

    return 1U;
}

// Get current control register value
uint16_t ModbusRegisters_GetControl(void)
{
    return holding_registers[MODBUS_REG_CONTROL];
}
