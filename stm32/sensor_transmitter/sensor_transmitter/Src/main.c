/* USER CODE BEGIN Includes */
#include "main.h"
#include <stdio.h>
#include <string.h>
#include <stdint.h>
/* USER CODE END Includes */
UART_HandleTypeDef huart1;
/* USER CODE BEGIN PV */
uint8_t rx_byte;
char tx_buf[64];

uint32_t counter = 0;

uint8_t temperature = 0;
uint8_t humidity = 0;
/* USER CODE END PV */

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

void HAL_UART_RxCpltCallback(UART_HandleTypeDef *huart)
{
  if (huart->Instance == USART1)
  {
    HAL_UART_Transmit(&huart1, &rx_byte, 1, 10);

    HAL_UART_Receive_IT(&huart1, &rx_byte, 1);
  }
}
/* USER CODE END 0 */

int main(void)
{
  // ... HAL_Init(), SystemClock_Config(), MX_GPIO_Init(), MX_USART1_UART_Init() ...

	/* USER CODE BEGIN 2 */

	__HAL_RCC_GPIOA_CLK_ENABLE();

	DWT_Init();

	HAL_UART_Receive_IT(&huart1, &rx_byte, 1);

	char *msg = "Save Da World. MY final Message. Goodbye\r\n";
	HAL_UART_Transmit(&huart1, (uint8_t*)msg, strlen(msg), 100);

	/* USER CODE END 2 */
	while (1)
	{
	    /* USER CODE BEGIN 3 */

	    sprintf(tx_buf, "STM32 counter: %lu\r\n", counter++);

	    HAL_UART_Transmit(&huart1,
	                      (uint8_t*)tx_buf,
	                      strlen(tx_buf),
	                      100);

	    static uint32_t last_read = 0;

	    if (HAL_GetTick() - last_read >= 2000)
	    {
	        last_read = HAL_GetTick();

	        if (DHT11_Read(&temperature, &humidity))
	        {
	            sprintf(tx_buf,
	                    "Temperature: %u C  Humidity: %u %%\r\n",
	                    temperature,
	                    humidity);

	            HAL_UART_Transmit(&huart1,
	                              (uint8_t*)tx_buf,
	                              strlen(tx_buf),
	                              100);
	        }
	        else
	        {
	            char *error = "DHT11 Read Failed\r\n";

	            HAL_UART_Transmit(&huart1,
	                              (uint8_t*)error,
	                              strlen(error),
	                              100);
	        }
	    }

	    HAL_Delay(1000);

	    /* USER CODE END 3 */
	}
}
