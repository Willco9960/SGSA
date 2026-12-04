/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Main program body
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
#include "main.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include <stdio.h>   // Formats messages before sending them over UART.
#include <string.h>  // Provides string functions such as strlen().
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */

/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/

/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/

UART_HandleTypeDef huart1;

/* USER CODE BEGIN PV */

// Latest values read from the DHT11 sensor.
// These stay at zero until the sensor provides a valid reading.
uint8_t temperature = 0;
uint8_t humidity = 0;

// Holds a formatted message before it is sent to the Jetson.
char tx_buf[128];

// The current exchange number. Each message gets its own number
// so the Jetson can check for missing or out-of-order messages.
uint32_t sequence_number = 1;

// Count only acknowledgments that match the expected message.
uint32_t successful_exchanges = 0;

// Track problems separately so we can report what happened.
uint32_t acknowledgment_timeouts = 0;
uint32_t invalid_acknowledgments = 0;
uint32_t transmit_errors = 0;

// Store the acknowledgment received from the Jetson.
char rx_buf[64];

// Track whether the latest DHT11 read was successful.
// A value of 0 means we should not treat temperature and humidity
// as a valid current reading.
uint8_t sensor_valid = 0;

/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
static void MX_GPIO_Init(void);
static void MX_USART1_UART_Init(void);
/* USER CODE BEGIN PFP */

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */
	void DWT_Init(void)
		{
			CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
			DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
			DWT->CYCCNT = 0;
		}

	void delay_us(uint32_t us)
		{
			uint32_t start = DWT->CYCCNT;
			uint32_t ticks = (HAL_RCC_GetHCLKFreq() / 1000000U) * us;

			while ((DWT->CYCCNT - start) < ticks);
		}

	void DHT11_SetOutput(void)
		{
			GPIO_InitTypeDef GPIO_InitStruct = {0};

			GPIO_InitStruct.Pin = GPIO_PIN_1;
			GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_OD;
			GPIO_InitStruct.Pull = GPIO_NOPULL;
			GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_HIGH;

			HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);
		}

	void DHT11_SetInput(void)
		{
			GPIO_InitTypeDef GPIO_InitStruct = {0};

			GPIO_InitStruct.Pin = GPIO_PIN_1;
			GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
			GPIO_InitStruct.Pull = GPIO_NOPULL;

			HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);
		}

	uint8_t DHT11_WaitForLevel(GPIO_PinState level, uint32_t timeout_us)
		{
			uint32_t start = DWT->CYCCNT;
			uint32_t timeout_ticks =
				(HAL_RCC_GetHCLKFreq() / 1000000U) * timeout_us;

			while (HAL_GPIO_ReadPin(GPIOA, GPIO_PIN_1) != level)
			{
				if ((DWT->CYCCNT - start) > timeout_ticks)
					return 0;
			}

			return 1;
		}

	uint8_t DHT11_Read(uint8_t *temp, uint8_t *hum)
		{
			uint8_t data[5] = {0};

			DHT11_SetOutput();

			HAL_GPIO_WritePin(GPIOA, GPIO_PIN_1, GPIO_PIN_RESET);
			HAL_Delay(18);

			HAL_GPIO_WritePin(GPIOA, GPIO_PIN_1, GPIO_PIN_SET);
			delay_us(30);

			DHT11_SetInput();

			if (!DHT11_WaitForLevel(GPIO_PIN_RESET, 100)) return 0;
			if (!DHT11_WaitForLevel(GPIO_PIN_SET, 100)) return 0;
			if (!DHT11_WaitForLevel(GPIO_PIN_RESET, 100)) return 0;

			for (int i = 0; i < 40; i++)
			{
				if (!DHT11_WaitForLevel(GPIO_PIN_SET, 100)) return 0;

				uint32_t start = DWT->CYCCNT;

				if (!DHT11_WaitForLevel(GPIO_PIN_RESET, 100)) return 0;

				uint32_t duration = DWT->CYCCNT - start;

				data[i / 8] <<= 1;

				if (duration >
					((HAL_RCC_GetHCLKFreq() / 1000000U) * 40U))
				{
					data[i / 8] |= 1;
				}
			}

			if (data[4] != (uint8_t)(data[0] + data[1] +
									 data[2] + data[3]))
				return 0;

			*hum = data[0];
			*temp = data[2];

			return 1;
		}
	/*
	 * Calculate a CRC-16 checksum for a message.
	 * Kinda assuming you know CRC if not ask chat or go here
	 * https://www.autosar.org/fileadmin/standards/R22-11/CP/AUTOSAR_SWS_CRCLibrary.pdf
	 * I implemeted CRC-16/CCITT-FALSE might also be called CRC-16/AUTOSAR codex recommended it as a good checksum method
	 *
	 * The transmitter and receiver both calculate the checksum over the
	 * same message bytes. If the calculated values don't match, the receiver
	 * knows the message was corrupted or is incomplete.
	 *
	 * This uses CRC-16/CCITT-FALSE:
	 * polynomial 0x1021, starting value 0xFFFF.
	 */
	uint16_t calculate_crc16(const char *message)
	{
	    uint16_t crc = 0xFFFF;

	    // Continue until we reach the end of the text.
	    while (*message != '\0')
	    {
	        // Add the next message byte to the upper part of the CRC.
	        crc ^= (uint16_t)(uint8_t)*message << 8;
	        message++;

	        // Process each of the byte's eight bits.
	        for (uint8_t bit = 0; bit < 8; bit++)
	        {
	            if (crc & 0x8000)
	            {
	                crc = (uint16_t)((crc << 1) ^ 0x1021);
	            }
	            else
	            {
	                crc = (uint16_t)(crc << 1);
	            }
	        }
	    }

	    return crc;
	}

	/*
	 * Receive one newline-terminated UART message.
	 *
	 * Returns:
	 *   1 = complete message received
	 *   0 = timed out before a complete message arrived
	 *   2 = UART error or message was too long for the buffer
	 *
	 * The timeout applies to the entire message, not to each byte.
	 */
	uint8_t receive_uart_line(char *buffer, uint16_t buffer_size,
	                          uint32_t timeout_ms)
	{
	    uint16_t index = 0;
	    uint8_t received_byte;
	    uint32_t start_time = HAL_GetTick();

	    // Leave room for the string's terminating null character.
	    if (buffer_size < 2)
	    {
	        return 2;
	    }

	    while ((HAL_GetTick() - start_time) < timeout_ms)
	    {
	    	uint32_t elapsed = HAL_GetTick() - start_time;

	    	// The tick can advance after the while condition was checked.
	    	if (elapsed >= timeout_ms)
	    	{
	    	    return 0;
	    	}

	    	uint32_t remaining = timeout_ms - elapsed;

	        // Read one byte. HAL_TIMEOUT means no byte arrived in time.
	        HAL_StatusTypeDef status = HAL_UART_Receive(
	            &huart1, &received_byte, 1, remaining
	        );

	        if (status == HAL_TIMEOUT)
	        {
	            return 0;
	        }

	        if (status != HAL_OK)
	        {
	            return 2;
	        }

	        // A newline marks the end of an acknowledgment.
	        if (received_byte == '\n')
	        {
	            buffer[index] = '\0';
	            return 1;
	        }

	        // Refuse to write beyond the end of the buffer.
	        if (index >= buffer_size - 1)
	        {
	            buffer[index] = '\0';
	            return 2;
	        }

	        buffer[index++] = (char)received_byte;
	    }

	    return 0;
	}

/* USER CODE END 0 */

/**
  * @brief  The application entry point.
  * @retval int
  */
int main(void)
{

  /* USER CODE BEGIN 1 */

  /* USER CODE END 1 */

  /* MCU Configuration--------------------------------------------------------*/

  /* Reset of all peripherals, Initializes the Flash interface and the Systick. */
  HAL_Init();

  /* USER CODE BEGIN Init */

  /* USER CODE END Init */

  /* Configure the system clock */
  SystemClock_Config();

  /* USER CODE BEGIN SysInit */

  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  MX_USART1_UART_Init();
  /* USER CODE BEGIN 2 */
	__HAL_RCC_GPIOA_CLK_ENABLE();

	DWT_Init();

	/*
	 * Give the UART line time to settle after startup.
	 * The newline separates any reset-time bytes from message 001.
	 * It is not one of the 100 test messages.
	 */
	HAL_Delay(250);

	uint8_t startup_newline = '\n';
	HAL_UART_Transmit(&huart1, &startup_newline, 1, 100);

	//lol ima keep it here
	// char *msg = "Save Da World. MY final Message. Goodbye\r\n";
	// HAL_UART_Transmit(&huart1, (uint8_t*)msg, strlen(msg), 100);

  /* USER CODE END 2 */

  /* Initialize leds */
  BSP_LED_Init(LED_GREEN);

  /* Initialize USER push-button, will be used to trigger an interrupt each time it's pressed.*/
  BSP_PB_Init(BUTTON_USER, BUTTON_MODE_EXTI);

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
      /* USER CODE END WHILE */

      /* USER CODE BEGIN 3 */

      // Remember when we last attempted a DHT11 reading
      static uint32_t last_read = 0;

      // The first reading is attempted after two seconds
      // Later exchanges can reuse the latest valid reading
      if (HAL_GetTick() - last_read >= 2000)
      {
          last_read = HAL_GetTick();

          // A failed read is marked invalid instead of sending
          // an old value as though it were a fresh reading
          sensor_valid = DHT11_Read(&temperature, &humidity);
      }

      /*
       * Run exactly 100 numbered attempts.
       *
       * Each DATA message contains:
       *   sequence number, sensor-valid flag, temperature, humidity
       *
       * A CRC is added after '*'. The Jetson will check the DATA message
       * and return an ACK containing the same sequence number and its CRC.
       */
      if (sequence_number <= 100)
      {
          char payload[80];
          char expected_ack_payload[24];
          char expected_ack[40];

          uint16_t data_crc;
          uint16_t ack_crc;
          uint8_t receive_status;

          /*
           * Build the data portion first. The CRC covers only these bytes:
           * it does not include '*', the CRC text, or the newline.
           *
           * sensor_valid tells the Jetson whether to trust the latest
           * temperature and humidity values.
           */
          snprintf(payload, sizeof(payload),
                   "DATA,%03lu,%u,%u,%u",
                   (unsigned long)sequence_number,
                   (unsigned int)sensor_valid,
                   (unsigned int)temperature,
                   (unsigned int)humidity);

          data_crc = calculate_crc16(payload);

          // Add the four-digit hexadecimal CRC and a newline.
          snprintf(tx_buf, sizeof(tx_buf),
                   "%s*%04X\n",
                   payload,
                   (unsigned int)data_crc);

          /*
           * Construct the exact acknowledgment expected from the Jetson.
           * Matching the complete line also checks its sequence and CRC.
           */
          snprintf(expected_ack_payload, sizeof(expected_ack_payload),
                   "ACK,%03lu",
                   (unsigned long)sequence_number);

          ack_crc = calculate_crc16(expected_ack_payload);

          snprintf(expected_ack, sizeof(expected_ack),
                   "%s*%04X",
                   expected_ack_payload,
                   (unsigned int)ack_crc);

          // Send the DATA message to the Jetson.
          if (HAL_UART_Transmit(&huart1,
                                (uint8_t *)tx_buf,
                                (uint16_t)strlen(tx_buf),
                                100) != HAL_OK)
          {
              transmit_errors++;
          }
          else
          {
              // Give the Jetson up to 500 ms to return the complete ACK.
              receive_status = receive_uart_line(rx_buf, sizeof(rx_buf), 500);

              if (receive_status == 0)
              {
                  acknowledgment_timeouts++;
              }
              else if (receive_status == 1 &&
                       strcmp(rx_buf, expected_ack) == 0)
              {
                  successful_exchanges++;
              }
              else
              {
                  // Includes a wrong sequence, bad CRC, oversized line,
                  // or a UART receive error.
                  invalid_acknowledgments++;
              }
          }

          // Move on even after an error so failures remain visible.
          // This test does not retry an exchange.
          sequence_number++;

          // Make the run easier to observe and allow sensor updates.
          HAL_Delay(100);
      }

      /*
       * After the 100th attempt, send one summary line.
       * just cus the jetson doesnt really need a transmission constantly i mean its a fucking plant
       * they dont do much so we gather a bunch and blast them all at once
       *
       * sequence_number becomes 101 after the last attempt. We then move it
       * to 102 so the summary is sent only once instead of continuously.
       */
      if (sequence_number == 101)
      {
          snprintf(tx_buf, sizeof(tx_buf),
                   "RESULT,attempts=100,success=%lu,timeouts=%lu,"
                   "invalid_ack=%lu,tx_errors=%lu\n",
                   (unsigned long)successful_exchanges,
                   (unsigned long)acknowledgment_timeouts,
                   (unsigned long)invalid_acknowledgments,
                   (unsigned long)transmit_errors);

          HAL_UART_Transmit(&huart1,
                            (uint8_t *)tx_buf,
                            (uint16_t)strlen(tx_buf),
                            100);

          // Prevent the summary from being sent again on the next loop.
          sequence_number++;
      }

  }
  /* USER CODE END 3 */
}

/**
  * @brief System Clock Configuration
  * @retval None
  */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

  /** Configure the main internal regulator output voltage
  */
  if (HAL_PWREx_ControlVoltageScaling(PWR_REGULATOR_VOLTAGE_SCALE1) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSI;
  RCC_OscInitStruct.HSIState = RCC_HSI_ON;
  RCC_OscInitStruct.HSICalibrationValue = RCC_HSICALIBRATION_DEFAULT;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSI;
  RCC_OscInitStruct.PLL.PLLM = 1;
  RCC_OscInitStruct.PLL.PLLN = 10;
  RCC_OscInitStruct.PLL.PLLP = RCC_PLLP_DIV7;
  RCC_OscInitStruct.PLL.PLLQ = RCC_PLLQ_DIV2;
  RCC_OscInitStruct.PLL.PLLR = RCC_PLLR_DIV2;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV1;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_4) != HAL_OK)
  {
    Error_Handler();
  }
}

/**
  * @brief USART1 Initialization Function
  * @param None
  * @retval None
  */
static void MX_USART1_UART_Init(void)
{

  /* USER CODE BEGIN USART1_Init 0 */

  /* USER CODE END USART1_Init 0 */

  /* USER CODE BEGIN USART1_Init 1 */

  /* USER CODE END USART1_Init 1 */
  huart1.Instance = USART1;
  huart1.Init.BaudRate = 115200;
  huart1.Init.WordLength = UART_WORDLENGTH_8B;
  huart1.Init.StopBits = UART_STOPBITS_1;
  huart1.Init.Parity = UART_PARITY_NONE;
  huart1.Init.Mode = UART_MODE_TX_RX;
  huart1.Init.HwFlowCtl = UART_HWCONTROL_NONE;
  huart1.Init.OverSampling = UART_OVERSAMPLING_16;
  huart1.Init.OneBitSampling = UART_ONE_BIT_SAMPLE_DISABLE;
  huart1.AdvancedInit.AdvFeatureInit = UART_ADVFEATURE_NO_INIT;
  if (HAL_UART_Init(&huart1) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN USART1_Init 2 */

  /* USER CODE END USART1_Init 2 */

}

/**
  * @brief GPIO Initialization Function
  * @param None
  * @retval None
  */
static void MX_GPIO_Init(void)
{
  GPIO_InitTypeDef GPIO_InitStruct = {0};
  /* USER CODE BEGIN MX_GPIO_Init_1 */

  /* USER CODE END MX_GPIO_Init_1 */

  /* GPIO Ports Clock Enable */
  __HAL_RCC_GPIOC_CLK_ENABLE();
  __HAL_RCC_GPIOH_CLK_ENABLE();
  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();

  /*Configure GPIO pins : USART_TX_Pin USART_RX_Pin */
  GPIO_InitStruct.Pin = USART_TX_Pin|USART_RX_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
  GPIO_InitStruct.Alternate = GPIO_AF7_USART2;
  HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);

  /* USER CODE BEGIN MX_GPIO_Init_2 */

  /* USER CODE END MX_GPIO_Init_2 */
}

/* USER CODE BEGIN 4 */

/* USER CODE END 4 */

/**
  * @brief  This function is executed in case of error occurrence.
  * @retval None
  */
void Error_Handler(void)
{
  /* USER CODE BEGIN Error_Handler_Debug */
  /* User can add his own implementation to report the HAL error return state */
  __disable_irq();
  while (1)
  {
  }
  /* USER CODE END Error_Handler_Debug */
}
#ifdef USE_FULL_ASSERT
/**
  * @brief  Reports the name of the source file and the source line number
  *         where the assert_param error has occurred.
  * @param  file: pointer to the source file name
  * @param  line: assert_param error line source number
  * @retval None
  */
void assert_failed(uint8_t *file, uint32_t line)
{
  /* USER CODE BEGIN 6 */
  /* User can add his own implementation to report the file name and line number,
     ex: printf("Wrong parameters value: file %s on line %d\r\n", file, line) */
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */
