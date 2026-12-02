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
#include "usb_device.h"
#include "app_handoff.h" 
#include <stdbool.h>

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include "usb_update.h"
#include "flash_programming.h"

/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */

/* Feature 4 - B1 button configuration */
#define B1_PRESSED_STATE    GPIO_PIN_SET
#define B1_DEBOUNCE_MS      30U

/* Feature 1 - temporary USB protocol self-test */
#define USB_UPDATE_SELFTEST 0   /* 0 = real flash programming (Feature 2) */
#define SELFTEST_REAL_BIN   1   /* 1 = real app .bin (firmware_sender.py)
                                   0 = test pattern  (test_usb_update.py) */
/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
UART_HandleTypeDef hlpuart1;

/* USER CODE BEGIN PV */

/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
static void MX_GPIO_Init(void);
static void MX_LPUART1_UART_Init(void);

/* USER CODE BEGIN PFP */
#if USB_UPDATE_SELFTEST
static void selftest_step(void);
#else
static void flash_update_step(void);
#endif

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */
/*
 * Checks B1 using polling and software debounce.
 *
 * A stable press is recognized once. The button must be
 * released before another press can be recognized.
 *
 * This function must execute from the main loop (Thread mode),
 * never from an interrupt callback.
 */
static void CheckB1ForApplicationLaunch(void)
{
    static GPIO_PinState previous_sample = GPIO_PIN_RESET;
    static GPIO_PinState stable_state = GPIO_PIN_RESET;
    static uint32_t last_change_time = 0U;
    static bool initialized = false;
    static bool button_armed = false;

    GPIO_PinState current_sample;
    uint32_t current_time;
    upd_state_t update_state;

    /*
     * Do not launch the application while a firmware update
     * is being prepared or received.
     */
    update_state = usb_update_state();

    if ((update_state == UPD_ERASE_REQUESTED) ||
    (update_state == UPD_RECEIVING) ||
    usb_update_reply_pending())
{
    return;
}

    current_sample = HAL_GPIO_ReadPin(B1_GPIO_Port, B1_Pin);
    current_time = HAL_GetTick();

    /* Initialize the debounce state on the first call. */
    if (!initialized)
    {
        previous_sample = current_sample;
        stable_state = current_sample;
        last_change_time = current_time;

        /* Require a release before accepting the first press. */
        button_armed = (current_sample != B1_PRESSED_STATE);

        initialized = true;
        return;
    }

    /* Record a possible button-state change. */
    if (current_sample != previous_sample)
    {
        previous_sample = current_sample;
        last_change_time = current_time;
    }

    /* Ignore transitions that have not remained stable long enough. */
    if ((current_time - last_change_time) < B1_DEBOUNCE_MS)
    {
        return;
    }

    /* Process only a newly stabilized state. */
    if (stable_state != previous_sample)
    {
        stable_state = previous_sample;

        if (stable_state != B1_PRESSED_STATE)
        {
            /* Button released: re-arm for the next press. */
            button_armed = true;
        }
        else if (button_armed)
        {
            /* Button pressed: accept this press only once. */
            button_armed = false;

            if (IsApplicationValid())
            {
                if (Bootloader_USB_DeInit() == USBD_OK)
                {
                    (void)JumpToApplication();
                }
            }
        }
    }
}

/* USER CODE END 0 */

/**
  * @brief  The application entry point.
  * @retval int
  */
int main(void)
{
    HAL_Init();
    SystemClock_Config();
    MX_GPIO_Init();
    MX_USB_DEVICE_Init();

    while (1)
    {
        /* Heartbeat: indicate that the bootloader is running. */
        static uint32_t last = 0U;

        if (HAL_GetTick() - last >= 250U)
        {
            last = HAL_GetTick();
            HAL_GPIO_TogglePin(LD2_GPIO_Port, LD2_Pin);
        }

        /* Process incoming USB firmware-update data. */
        usb_update_poll();

#if USB_UPDATE_SELFTEST
        /* Temporary protocol test; does not program actual flash. */
        selftest_step();
#else
        /* Feature 2: erase and program the application flash. */
        flash_update_step();
#endif

        /* Check whether B1 requests application launch. */
        CheckB1ForApplicationLaunch();
    }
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

  /** Configure LSE Drive Capability
  */
  HAL_PWR_EnableBkUpAccess();
  __HAL_RCC_LSEDRIVE_CONFIG(RCC_LSEDRIVE_LOW);

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_LSE|RCC_OSCILLATORTYPE_MSI;
  RCC_OscInitStruct.LSEState = RCC_LSE_ON;
  RCC_OscInitStruct.MSIState = RCC_MSI_ON;
  RCC_OscInitStruct.MSICalibrationValue = 0;
  RCC_OscInitStruct.MSIClockRange = RCC_MSIRANGE_9;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_MSI;
  RCC_OscInitStruct.PLL.PLLM = 5;
  RCC_OscInitStruct.PLL.PLLN = 71;
  RCC_OscInitStruct.PLL.PLLP = RCC_PLLP_DIV2;
  RCC_OscInitStruct.PLL.PLLQ = RCC_PLLQ_DIV2;
  RCC_OscInitStruct.PLL.PLLR = RCC_PLLR_DIV6;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV4;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV2;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_0) != HAL_OK)
  {
    Error_Handler();
  }

  /** Enable MSI Auto calibration
  */
  HAL_RCCEx_EnableMSIPLLMode();
}

/**
  * @brief LPUART1 Initialization Function
  * @param None
  * @retval None
  */
static void MX_LPUART1_UART_Init(void)
{

  /* USER CODE BEGIN LPUART1_Init 0 */

  /* USER CODE END LPUART1_Init 0 */

  /* USER CODE BEGIN LPUART1_Init 1 */

  /* USER CODE END LPUART1_Init 1 */
  hlpuart1.Instance = LPUART1;
  hlpuart1.Init.BaudRate = 209700;
  hlpuart1.Init.WordLength = UART_WORDLENGTH_7B;
  hlpuart1.Init.StopBits = UART_STOPBITS_1;
  hlpuart1.Init.Parity = UART_PARITY_NONE;
  hlpuart1.Init.Mode = UART_MODE_TX_RX;
  hlpuart1.Init.HwFlowCtl = UART_HWCONTROL_NONE;
  hlpuart1.Init.OneBitSampling = UART_ONE_BIT_SAMPLE_DISABLE;
  hlpuart1.AdvancedInit.AdvFeatureInit = UART_ADVFEATURE_NO_INIT;
  if (HAL_UART_Init(&hlpuart1) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN LPUART1_Init 2 */

  /* USER CODE END LPUART1_Init 2 */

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
  __HAL_RCC_GPIOB_CLK_ENABLE();
  __HAL_RCC_GPIOG_CLK_ENABLE();
  HAL_PWREx_EnableVddIO2();
  __HAL_RCC_GPIOA_CLK_ENABLE();

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOB, LD3_Pin|LD2_Pin, GPIO_PIN_RESET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOG, USB_PowerSwitchOn_Pin|SMPS_V1_Pin|SMPS_EN_Pin|SMPS_SW_Pin, GPIO_PIN_RESET);


/* Configure B1 as an input for software polling */
GPIO_InitStruct.Pin = B1_Pin;
GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
GPIO_InitStruct.Pull = GPIO_NOPULL;
HAL_GPIO_Init(B1_GPIO_Port, &GPIO_InitStruct);

  /*Configure GPIO pins : LD3_Pin LD2_Pin */
  GPIO_InitStruct.Pin = LD3_Pin|LD2_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);

  /*Configure GPIO pins : USB_OverCurrent_Pin SMPS_PG_Pin */
  GPIO_InitStruct.Pin = USB_OverCurrent_Pin|SMPS_PG_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  HAL_GPIO_Init(GPIOG, &GPIO_InitStruct);

  /*Configure GPIO pins : USB_PowerSwitchOn_Pin SMPS_V1_Pin SMPS_EN_Pin SMPS_SW_Pin */
  GPIO_InitStruct.Pin = USB_PowerSwitchOn_Pin|SMPS_V1_Pin|SMPS_EN_Pin|SMPS_SW_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOG, &GPIO_InitStruct);

  /* USER CODE BEGIN MX_GPIO_Init_2 */

  /* USER CODE END MX_GPIO_Init_2 */
}

/* USER CODE BEGIN 4 */
#if USB_UPDATE_SELFTEST
static void selftest_step(void)
{
    static uint32_t pos;
    static bool bad;
    static uint8_t first8[8];

    uint8_t tmp[64];

    switch (usb_update_state())
    {
        case UPD_ERASE_REQUESTED:
            pos = 0U;
            bad = false;

            HAL_Delay(2000); /* Pretend to erase flash. */
            usb_update_erase_done(true);
            break;

        case UPD_RECEIVING:
        {
            uint32_t n = usb_update_read(tmp, sizeof(tmp));

            for (uint32_t i = 0U; i < n; i++, pos++)
            {
#if SELFTEST_REAL_BIN
                if (pos < 8U)
                {
                    first8[pos] = tmp[i];
                }
#else
                if (tmp[i] != (uint8_t)(pos * 31U + (pos >> 8)))
                {
                    bad = true;
                }
#endif
            }

            if (n > 0U)
            {
                HAL_Delay(1); /* Pretend to program flash. */
            }

            if (usb_update_transfer_complete())
            {
#if SELFTEST_REAL_BIN
                /* Validate the first two vector-table words. */
                uint32_t sp = first8[0]
                            | ((uint32_t)first8[1] << 8)
                            | ((uint32_t)first8[2] << 16)
                            | ((uint32_t)first8[3] << 24);

                uint32_t rst = first8[4]
                             | ((uint32_t)first8[5] << 8)
                             | ((uint32_t)first8[6] << 16)
                             | ((uint32_t)first8[7] << 24);

                bad = !(pos >= 8U
                        && sp > 0x20000000U
                        && sp <= 0x20050000U
                        && rst >= 0x08010000U
                        && rst < 0x08100000U
                        && (rst & 1U));
#endif

                usb_update_write_done(!bad);
            }

            break;
        }

        default:
            break;
    }
}
#endif

#if !USB_UPDATE_SELFTEST
/*
 * Feature 2: connects the USB receive module (Feature 1) to flash programming.
 * Called every main-loop pass; follows the usage example in usb_update.h.
 */
static void flash_update_step(void)
{
    uint8_t buf[64];

    switch (usb_update_state())
    {
        case UPD_ERASE_REQUESTED:
            /* Size header received: erase the whole app region, then reply 'R' (or 'E') */
            Flash_WriteBegin();
            usb_update_erase_done(Flash_EraseApplication() == FLASH_PROG_OK);
            break;

        case UPD_RECEIVING:
        {
            /* Program whatever bytes have arrived since the last pass */
            uint32_t n = usb_update_read(buf, sizeof(buf));
            if ((n > 0U) && (Flash_WriteBytes(buf, n) != FLASH_PROG_OK))
            {
                usb_update_write_done(false);                   /* reply 'E' */
                break;
            }

            /* Every byte read: program the leftover partial double word, then reply 'D' (or 'E') */
            if (usb_update_transfer_complete())
            {
                usb_update_write_done(Flash_WriteFinish() == FLASH_PROG_OK);
            }
            break;
        }

        default:
            break;
    }
}
#endif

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
