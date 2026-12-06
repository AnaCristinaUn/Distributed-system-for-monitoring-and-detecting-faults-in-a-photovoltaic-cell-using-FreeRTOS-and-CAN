/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * File Name          : app_freertos.c
  * Description        : FreeRTOS applicative file
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */

/* Includes ------------------------------------------------------------------*/
#include "app_freertos.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include <stdio.h>
#include "usart.h"
#include "measurement_data.h" // To be able to use the shared struct
#include <string.h>
#include "modbus_registers.h"
#include "adc.h"
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */
#define UART_RX_QUEUE_LENGTH 256U
#define TELEMETRY_PERIOD_MS 1000U

#define CMD_START  "START"
#define CMD_STOP   "STOP"
#define CMD_STATUS "STATUS"
#define COMMAND_BUFFER_SIZE 32U

#define MONITORING_START_FLAG  (1U << 0)
#define MONITORING_STOP_FLAG   (1U << 1)

//#define VREFINT_CAL_ADDR       ((uint16_t *)0x1FFF756AUL) //From specs
#define VREFINT_CAL_VREF_MV    3000U

#define PV_LOAD_RESISTANCE_OHMS     1000U //New load resistor
#define PV_DIVIDER_RESISTANCE_OHMS  14700U //10k plus 4.7k
//#define PV_MEDIAN_WINDOW_SIZE 10U

#define PV_MAX_VALID_VOLTAGE_MV 8000U

/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
/* USER CODE BEGIN Variables */

static MeasurementSnapshot_t measurementSnapshot; // Shared item between the two tasks for measurements
static osMutexId_t measurementMutexHandle;        // Mutex declaration

static uint8_t uart_rx_byte; //recieve buffer

static osMessageQueueId_t uartRxQueueHandle; //Identifies RTOS message queue

static volatile uint32_t uart_rx_queue_overflows = 0U; //Counts bytes lost because the queue was full
static volatile uint32_t uart_rx_start_errors = 0U; //Counts failures when initially starting reception
static volatile uint32_t uart_rx_rearm_errors = 0U; //Counts failures when restarting reception in the callback
static volatile uint32_t uart_tx_errors = 0U; //Counts transmission failures
static volatile uint32_t uart_rx_error_count = 0U;
static volatile uint32_t uart_rx_last_error = 0U;
static volatile uint32_t uart_rx_error_flags = 0U;

static char command_buffer[COMMAND_BUFFER_SIZE];
static uint32_t command_index = 0U;

static uint8_t monitoring_running = 0U;

/* USER CODE END Variables */
/* Definitions for RealTimeTask */
osThreadId_t RealTimeTaskHandle;
const osThreadAttr_t RealTimeTask_attributes = {
  .name = "RealTimeTask",
  .priority = (osPriority_t) osPriorityAboveNormal,
  .stack_size = 256 * 4 // FIX: was 128 * 4, too small
};
/* Definitions for ModbusCommTask */
osThreadId_t ModbusCommTaskHandle;
const osThreadAttr_t ModbusCommTask_attributes = {
  .name = "ModbusCommTask",
  .priority = (osPriority_t) osPriorityBelowNormal,
  .stack_size = 512 * 4 // FIX: was 128 * 4, snprintf + 128 byte buffer overflowed it
};

/* Private function prototypes -----------------------------------------------*/
/* USER CODE BEGIN FunctionPrototypes */

void StartRealTimeTask(void *argument);
void StartModbusCommTask(void *argument);
static void PublishMeasurementSnapshot(
    const MeasurementSnapshot_t *newSnapshot
);
static uint8_t ReadMeasurementSnapshot(
    MeasurementSnapshot_t *snapshotCopy
);

/* USER CODE END FunctionPrototypes */

/**
  * @brief  FreeRTOS initialization
  * @param  None
  * @retval None
  */
void MX_FREERTOS_Init(void) {
  /* USER CODE BEGIN Init */

  /* USER CODE END Init */

  /* USER CODE BEGIN RTOS_MUTEX */
	measurementMutexHandle = osMutexNew(NULL);

	if (measurementMutexHandle == NULL)
	{
	    Error_Handler();
	}
  /* USER CODE END RTOS_MUTEX */

  /* USER CODE BEGIN RTOS_SEMAPHORES */
  /* add semaphores, ... */
  /* USER CODE END RTOS_SEMAPHORES */

  /* USER CODE BEGIN RTOS_TIMERS */
  /* start timers, add new ones, ... */
  /* USER CODE END RTOS_TIMERS */

  /* USER CODE BEGIN RTOS_QUEUES */
	uartRxQueueHandle = osMessageQueueNew(//Creates queue of 256 elements, each one byte in size
	    UART_RX_QUEUE_LENGTH, //256
	    sizeof(uint8_t), //
	    NULL
	);

	if (uartRxQueueHandle == NULL) //Prevents application from starting without a valid queue handle
	{
	    Error_Handler();
	}
  /* USER CODE END RTOS_QUEUES */
  /* creation of RealTimeTask */
  RealTimeTaskHandle = osThreadNew(StartRealTimeTask, NULL, &RealTimeTask_attributes);

  /* creation of ModbusCommTask */
  ModbusCommTaskHandle = osThreadNew(StartModbusCommTask, NULL, &ModbusCommTask_attributes);

  /* USER CODE BEGIN RTOS_THREADS */
  /* add threads, ... */

  // FIX: osThreadNew returns NULL if the heap is too small, catch it here
  if ((RealTimeTaskHandle == NULL) || (ModbusCommTaskHandle == NULL))
  {
      Error_Handler();
  }
  /* USER CODE END RTOS_THREADS */

  /* USER CODE BEGIN RTOS_EVENTS */
  /* add events, ... */
  /* USER CODE END RTOS_EVENTS */

}
/* USER CODE BEGIN Header_StartRealTimeTask */
/**
* @brief Function implementing the RealTimeTask thread.
* @param argument: Not used
* @retval None
*/

static HAL_StatusTypeDef ReadAdcChannel(uint32_t channel, uint32_t *raw)
{
    ADC_ChannelConfTypeDef sConfig = {0};

    /* Fixed sequencer: deselect both channels, then select only the requested one */
    sConfig.Rank = ADC_RANK_NONE;
    sConfig.SamplingTime = ADC_SAMPLINGTIME_COMMON_1;

    sConfig.Channel = ADC_CHANNEL_0;
    if (HAL_ADC_ConfigChannel(&hadc1, &sConfig) != HAL_OK) { return HAL_ERROR; }

    sConfig.Channel = ADC_CHANNEL_VREFINT;
    if (HAL_ADC_ConfigChannel(&hadc1, &sConfig) != HAL_OK) { return HAL_ERROR; }

    sConfig.Channel = channel;
    sConfig.Rank = ADC_RANK_CHANNEL_NUMBER;
    if (HAL_ADC_ConfigChannel(&hadc1, &sConfig) != HAL_OK) { return HAL_ERROR; }

    if (HAL_ADC_Start(&hadc1) != HAL_OK) { return HAL_ERROR; }

    if (HAL_ADC_PollForConversion(&hadc1, 10U) == HAL_OK)
    {
        *raw = HAL_ADC_GetValue(&hadc1);
        HAL_ADC_Stop(&hadc1);
        return HAL_OK;
    }

    HAL_ADC_Stop(&hadc1);
    return HAL_ERROR;
}


//static uint32_t CalculateMedianTwice(const uint32_t *samples)
//{
//    uint32_t sorted[PV_MEDIAN_WINDOW_SIZE];
//
//    for (uint32_t i = 0U; i < PV_MEDIAN_WINDOW_SIZE; i++)
//    {
//        sorted[i] = samples[i];
//    }
//
//    /* Sort the samples using insertion sort */
//    for (uint32_t i = 1U; i < PV_MEDIAN_WINDOW_SIZE; i++)
//    {
//        uint32_t key = sorted[i];
//        int32_t j = (int32_t)i - 1;
//
//        while ((j >= 0) && (sorted[j] > key))
//        {
//            sorted[j + 1] = sorted[j];
//            j--;
//        }
//
//        sorted[j + 1] = key;
//    }
//
//    /* Return twice the median to avoid floating-point arithmetic */
//    return sorted[4] + sorted[5];
//}


static PV_State_t ClassifyPVMeasurement(uint32_t voltage_mV)
{
    if (voltage_mV <= 32U)
    {
        if (voltage_mV <= 10U)
        {
            return PV_STATE_SEVERE_SHADING;
        }
        else
        {
            return PV_STATE_PARTIAL_SHADING;
        }
    }
    else
    {
        if (voltage_mV <= 917U)
        {
            return PV_STATE_NORMAL;
        }
        else
        {
            return PV_STATE_SENSOR_ERROR;
        }
    }
}

/* USER CODE END Header_StartRealTimeTask */
void StartRealTimeTask(void *argument)
{
  /* USER CODE BEGIN RealTimeTask */
  /* Infinite loop */
//  for(;;)
//  {
//    osDelay(1);
//  }
	   (void)argument;

	    uint32_t sequence = 0U;
	    uint32_t adc_raw = 0U;
	    uint32_t vref_raw = 0U;
	    uint32_t vdda_mV = 3300U;   /* fallback if the VREFINT read fails */
	    uint32_t adc_mV = 0U;
	    uint32_t panel_mV = 0U;
	 //   uint32_t voltage_window[PV_MEDIAN_WINDOW_SIZE] = {0};
	//    uint32_t window_count = 0U;
	 //   uint32_t window_index = 0U;

	    HAL_ADCEx_Calibration_Start(&hadc1);

	    for (;;)
	    {
	        /* Wait until monitoring is requested */
	        osThreadFlagsWait(
	            MONITORING_START_FLAG,
	            osFlagsWaitAny,
	            osWaitForever
	        );
	        /* Start with a fresh temporal window */
	       // window_count = 0U;
	       // window_index = 0U;

	        /* Monitoring is active */
	        for (;;)
	        {
	            /* Wait for STOP or for the measurement period to expire */
	            uint32_t flags = osThreadFlagsWait(
	                MONITORING_STOP_FLAG | MONITORING_START_FLAG,
	                osFlagsWaitAny,
					osKernelGetTickFreq()
	            );

	            /* Timeout: perform monitoring cycle */
	            /* FIX: the timeout must be checked FIRST. osFlagsErrorTimeout is 0xFFFFFFFE,
	               so bit 1 (STOP flag) is set in it and it was being mistaken for STOP */
	            if (flags == osFlagsErrorTimeout)
	            {
	                MeasurementSnapshot_t newSnapshot = {0};

	                sequence++;

	                newSnapshot.sequence_number = sequence;
	                newSnapshot.timestamp_ms = osKernelGetTickCount();

	                if ((ReadAdcChannel(ADC_CHANNEL_VREFINT, &vref_raw) == HAL_OK) &&
	                    (vref_raw != 0U) &&
	                    (ReadAdcChannel(ADC_CHANNEL_0, &adc_raw) == HAL_OK))
	                {
	                    uint32_t vrefint_cal = (uint32_t)(*VREFINT_CAL_ADDR);

	                    if (vrefint_cal != 0U)
	                    {
	                        vdda_mV = (VREFINT_CAL_VREF_MV * vrefint_cal) / vref_raw;

	                        adc_mV = (adc_raw * vdda_mV) / 4095U;

	                        panel_mV = (adc_mV * 147U) / 47U;

	                        newSnapshot.voltage_mV = panel_mV;
	                        if (panel_mV > PV_MAX_VALID_VOLTAGE_MV)
	                        {
	                            newSnapshot.current_uA = 0U;
	                            newSnapshot.power_nW = 0U;
	                            newSnapshot.fault_state = PV_STATE_SENSOR_ERROR;
	                            newSnapshot.data_valid = 0U;

	                          //  window_count = 0U;
	                         //   window_index = 0U;
	                        }
	                        else
	                        {
//	                        newSnapshot.voltage_mV = panel_mV;

	                        newSnapshot.current_uA =
	                            (panel_mV * 1000U) / PV_LOAD_RESISTANCE_OHMS
	                            + (panel_mV * 1000U) / PV_DIVIDER_RESISTANCE_OHMS;

	                        newSnapshot.power_nW =
	                            panel_mV * newSnapshot.current_uA;

	                        newSnapshot.data_valid = 1U;

	                        /* Add the latest valid voltage to the circular buffer */
//	                        voltage_window[window_index] = panel_mV;
//
//	                        window_index = (window_index + 1U) % PV_MEDIAN_WINDOW_SIZE;
//
//	                        if (window_count < PV_MEDIAN_WINDOW_SIZE)
//	                        {
//	                            window_count++;
//	                        }

	                        /* Wait until a complete ten-sample window is available */
//	                        if (window_count == PV_MEDIAN_WINDOW_SIZE)
//	                        {
//	                            uint32_t median_twice = CalculateMedianTwice(voltage_window);
//
//	                            newSnapshot.fault_state = ClassifyPVMeasurement(median_twice);
//	                        }
//	                        else
//	                        {
//	                            newSnapshot.fault_state = PV_STATE_STARTUP;
//	                        }
	                        newSnapshot.fault_state = ClassifyPVMeasurement(panel_mV);
	                    }
	                    }
	                    else
	                    {
	                        newSnapshot.data_valid = 0U;
	                        newSnapshot.fault_state = PV_STATE_SENSOR_ERROR;
	                    //    window_count = 0U;
	                       // window_index = 0U;
	                    }

	                }
	                else
	                {
	                    newSnapshot.data_valid = 0U;
	                    newSnapshot.fault_state = PV_STATE_SENSOR_ERROR;
	                 //   window_count = 0U;
	                 //   window_index = 0U;
	                }

	                PublishMeasurementSnapshot(&newSnapshot);
	                // FIX: commented out, two tasks transmitting on huart2 at the same time makes one of them return HAL_BUSY and drop its message
	                // (length was also 22 instead of 23, so the \n was cut off)
	                //HAL_UART_Transmit(&huart2, (uint8_t *)"MEASUREMENT PUBLISHED\r\n", 22U, 100U);

	                BSP_LED_Toggle(LED_GREEN);
	            }
	            /* Any other error code (bit 31 set): avoid a busy loop */
	            else if ((flags & 0x80000000U) != 0U)
	            {
	                osDelay(1U);
	            }
	            /* STOP received: leave monitoring loop */
	            else if ((flags & MONITORING_STOP_FLAG) != 0U)
	            {
	                break;
	            }

	            /* START received while already monitoring: ignore it */
	        }
	    }
	}
  /* USER CODE END RealTimeTask */


/* USER CODE BEGIN Header_StartModbusCommTask */
/**
* @brief Function implementing the ModbusCommTask thread.
* @param argument: Not used
* @retval None
*/
/* USER CODE END Header_StartModbusCommTask */

void StartModbusCommTask(void *argument)
{
    (void)argument;

    uint8_t received_byte; //Data from pc
    HAL_StatusTypeDef status; //For debug
    uint32_t last_telemetry_tick = osKernelGetTickCount(); //Get time

    // Start interrupt-based UART reception
    do
    {
        status = HAL_UART_Receive_IT(//Using interrupt
            &huart2,
            &uart_rx_byte,
            1U
        );

        if (status != HAL_OK)
        {
            uart_rx_start_errors++;
            osDelay(10U); //Keep trying
        }

    } while (status != HAL_OK);

    for (;;)
    {
        // Check for received UART bytes without blocking
        while (osMessageQueueGet(
                   uartRxQueueHandle,
                   &received_byte,
                   NULL,
                   0U
               ) == osOK)
        {
            // Process received commands
            if (received_byte == '\r' || received_byte == '\n')
            {
                if (command_index > 0U)
                {
                    command_buffer[command_index] = '\0';
                    command_index = 0U;

                    if (strcmp(command_buffer, CMD_START) == 0)
                    {
                        if (monitoring_running == 0U)
                        {
                            monitoring_running = 1U;
                            osThreadFlagsSet(RealTimeTaskHandle, MONITORING_START_FLAG);

                            HAL_UART_Transmit(
                                &huart2,
                                (uint8_t *)"Monitoring started.\r\n",
                                21U,
                                100U
                            );
                        }
                        else
                        {
                            HAL_UART_Transmit(
                                &huart2,
                                (uint8_t *)"Monitoring already running.\r\n",
                                29U,
                                100U
                            );
                        }
                    }
                    else if (strcmp(command_buffer, CMD_STOP) == 0)
                    {
                        if (monitoring_running != 0U)
                        {
                            monitoring_running = 0U;
                            osThreadFlagsSet(RealTimeTaskHandle, MONITORING_STOP_FLAG);

                            HAL_UART_Transmit(
                                &huart2,
                                (uint8_t *)"Monitoring stopped.\r\n",
                                21U,
                                100U
                            );
                        }
                        else
                        {
                            HAL_UART_Transmit(
                                &huart2,
                                (uint8_t *)"Monitoring already stopped.\r\n",
                                29U,
                                100U
                            );
                        }
                    }
                    else if (strcmp(command_buffer, CMD_STATUS) == 0)
                    {
                        if (monitoring_running != 0U)
                        {
                            HAL_UART_Transmit(
                                &huart2,
                                (uint8_t *)"STATUS: RUNNING\r\n",
                                17U,
                                100U
                            );
                        }
                        else
                        {
                            HAL_UART_Transmit(
                                &huart2,
                                (uint8_t *)"STATUS: STOPPED\r\n",
                                17U,
                                100U
                            );
                        }
                    }
                    else
                    {
                        HAL_UART_Transmit(
                            &huart2,
                            (uint8_t *)"Unknown command.\r\n",
                            18U,
                            100U
                        );
                    }
                }
            }
            else if (command_index < (COMMAND_BUFFER_SIZE - 1U))
            {
                if (received_byte >= 'a' && received_byte <= 'z')
                {
                    received_byte = received_byte - ('a' - 'A');
                }

                command_buffer[command_index] = (char)received_byte;
                command_index++;
            }
            else
            {
                command_index = 0U;
            }
        }

        // Check if the telemetry period has elapsed
        uint32_t current_tick = osKernelGetTickCount();

        uint32_t telemetry_ticks =
            (TELEMETRY_PERIOD_MS * osKernelGetTickFreq()) / 1000U;

        // FIX: only send telemetry while monitoring is running
        if ((monitoring_running != 0U) &&
            (current_tick - last_telemetry_tick) >= telemetry_ticks)
        {
            last_telemetry_tick = current_tick;

            MeasurementSnapshot_t localSnapshot;
            char tx_buffer[128];
            int tx_length;

            if (ReadMeasurementSnapshot(&localSnapshot) != 0U)
            {
                tx_length = snprintf(
                    tx_buffer,
                    sizeof(tx_buffer),
					"SEQ=%lu TIME=%lu V=%lu mV I=%lu uA P=%lu nW STATE=%u VALID=%u\r\n",
                    (unsigned long)localSnapshot.sequence_number,
                    (unsigned long)localSnapshot.timestamp_ms,
                    (unsigned long)localSnapshot.voltage_mV,
					(unsigned long)localSnapshot.current_uA,
					(unsigned long)localSnapshot.power_nW,
                    (unsigned int)localSnapshot.fault_state,
                    (unsigned int)localSnapshot.data_valid
                );

                if (tx_length > 0 &&
                    tx_length < (int)sizeof(tx_buffer))
                {
                    status = HAL_UART_Transmit(
                        &huart2,
                        (uint8_t *)tx_buffer,
                        (uint16_t)tx_length,
                        100U
                    );

                    if (status != HAL_OK)
                    {
                        uart_tx_errors++;
                    }
                }
            }
        }

        osDelay(1U);
    }
}


/* Private application code --------------------------------------------------*/
/* USER CODE BEGIN Application */

static void PublishMeasurementSnapshot( // Used by the measuring task to publish message
    const MeasurementSnapshot_t *newSnapshot // New snapshot
)
{
    if (newSnapshot == NULL)
    {
        return;
    }

    if (osMutexAcquire(measurementMutexHandle, osWaitForever) == osOK)//Get control of the Mutex
    {
        measurementSnapshot = *newSnapshot; //Set the measurementSnapshot as the newly constructed values.

        osMutexRelease(measurementMutexHandle);//Release the mutex
    }
}

static uint8_t ReadMeasurementSnapshot(
    MeasurementSnapshot_t *snapshotCopy
)
{
    if (snapshotCopy == NULL)
    {
        return 0U;
    }

    if (osMutexAcquire(measurementMutexHandle, osWaitForever) == osOK) //Get control of the Mutex
    {
        *snapshotCopy = measurementSnapshot; //Copy the values in the local snapshotCopy

        osMutexRelease(measurementMutexHandle); //Release the Mutex

        return 1U;
    }

    return 0U;
}

  void HAL_UART_RxCpltCallback(UART_HandleTypeDef *huart)
  {
      if (huart->Instance == USART2)
      {
          uint8_t received_byte = uart_rx_byte;


          // Put received byte into the RTOS queue
          if (osMessageQueuePut(
                  uartRxQueueHandle,
                  &received_byte,
                  0U,
                  0U //An interrupt msut never wait for queue space
              ) != osOK)
          {
              uart_rx_queue_overflows++;
          }

          // Immediately prepare reception of the next byte
          if (HAL_UART_Receive_IT(
                  &huart2,
                  &uart_rx_byte,
                  1U
              ) != HAL_OK)
          {
              uart_rx_rearm_errors++;
          }
      }
  }

  void HAL_UART_ErrorCallback(UART_HandleTypeDef *huart)
  {
      if (huart->Instance == USART2)
      {
          uint32_t error = huart->ErrorCode;

          uart_rx_error_count++;
          uart_rx_last_error = error;
          uart_rx_error_flags |= error;

          // FIX: in interrupt mode an overrun/framing error stops reception, so re-arm it
          if (HAL_UART_Receive_IT(
                  &huart2,
                  &uart_rx_byte,
                  1U
              ) != HAL_OK)
          {
              uart_rx_rearm_errors++;
          }
      }
  }
/* USER CODE END Application */
