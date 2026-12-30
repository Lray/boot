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
#include "hash.h"
#include "iwdg.h"
#include "pka.h"
#include "rng.h"
#include "usart.h"
#include "gpio.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include <stdbool.h>
#include <string.h>
#include "bootutil/src/bootutil_loader.h"
#include "bootutil/src/boot_jump.h"
#include "eeprom_emul.h"
#include "bootutil/boot_public.h"
#include "bootutil/bootutil.h"
#include "bootutil/bootutil_log.h"
#include "sysflash.h"
#include "ymodem.h"
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */
#define BOOT_TRIGGER_PIN GPIO_PIN_13
#define BOOT_TRIGGER_PORT GPIOC
#define BOOT_TRIGGER_ACTIVE GPIO_PIN_SET
/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/

/* USER CODE BEGIN PV */
uint8_t FileName[FILE_NAME_LENGTH];
/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
/* USER CODE BEGIN PFP */
extern void do_boot(struct boot_rsp *rsp);
/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */
typedef enum
{
  BOOT_MODE_NORMAL = 0,
  BOOT_MODE_DOWNLOAD = 1,
} boot_mode_t;

static boot_mode_t check_boot_mode(void)
{
  if (HAL_GPIO_ReadPin(BOOT_TRIGGER_PORT, BOOT_TRIGGER_PIN) == BOOT_TRIGGER_ACTIVE)
  {
    return BOOT_MODE_DOWNLOAD;
  }
  return BOOT_MODE_NORMAL;
}

static void enter_bootloader_download(void)
{
  static uint8_t ymodem_buf[PACKET_1K_SIZE + PACKET_OVERHEAD];
  struct boot_loader_state s;
  int keep = -1;

  boot_state_init(&s);
  if (boot_open_all_flash_areas(&s) != 0) return;
  if (boot_read_image_headers(&s, true, NULL) != 0) goto out;
  for (int i = 0; i < BOOT_NUM_SLOTS; ++i) {
    const struct flash_area *fa = BOOT_IMG_AREA(&s, i);
    const struct image_header *h = boot_img_hdr(&s, i);
    struct boot_swap_state sw;
    uint32_t v[2];
    IWDG_Feed();
    if (boot_read_swap_state(fa, &sw) != 0) {
      keep = -1;
      goto out;
    }
    if (sw.magic != BOOT_MAGIC_GOOD || sw.image_ok != BOOT_FLAG_SET ||
        h->ih_hdr_size != CY_IMG_HDR_SIZE || !boot_check_header_valid(&s, i) ||
        (h->ih_flags & IMAGE_F_NON_BOOTABLE) ||
        boot_check_image(&s, NULL, i) != FIH_SUCCESS) continue;
    if (flash_area_read(fa, h->ih_hdr_size, v, sizeof v) != 0) {
      keep = -1;
      goto out;
    }
    if (!boot_jump_vectors_valid(fa->fa_off + h->ih_hdr_size,
                                 h->ih_img_size, v[0], v[1])) continue;
    if (keep < 0 || boot_compare_version(&h->ih_ver, &boot_img_hdr(&s, keep)->ih_ver) > 0)
      keep = i;
  }
out:
  boot_close_all_flash_areas(&s);
  boot_state_clear(&s);
  if (keep < 0) return;

  uint8_t target = keep == BOOT_SLOT_PRIMARY ? BOOT_SLOT_SECONDARY : BOOT_SLOT_PRIMARY;
  int32_t rc = Ymodem_Receive(ymodem_buf, target);
  BOOT_LOG_INF("YMODEM result %ld", (long)rc);
  IWDG_Feed();
  HAL_Delay(50U);
  NVIC_SystemReset();
}
/* USER CODE END 0 */

/**
  * @brief  The application entry point.
  * @retval int
  */
int main(void)
{

  /* USER CODE BEGIN 1 */
  enum { FW_UPDATE_VADDR = 1U, FW_FORMAT = 1U };
  enum { FW_IDLE = 0, FW_DOWNLOADING = 1, FW_DOWNLOADED = 2, FW_UPDATING = 3 };
  enum { FW_INITIAL = 0, FW_SUCCESS = 1, FW_NO_FLASH = 2, FW_LOST = 4,
         FW_INTEGRITY = 5, FW_UNSUPPORTED = 6, FW_FAILED = 8 };
  /* Only bytes 0..3 of the 96-bit EEPROM record carry update information. */
  enum { FW_OFF_FORMAT, FW_OFF_STATE, FW_OFF_RESULT, FW_OFF_SLOT, FW_OFF_RESERVED };
  uint64_t data[2] = {0};
  uint8_t *const record = (uint8_t *)data;
  struct boot_loader_state state;
  struct boot_rsp rsp;
  int boot_rc;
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
  MX_USART2_UART_Init();
  MX_IWDG_Init();
  MX_HASH_Init();
  MX_RNG_Init();
  MX_PKA_Init();
  /* USER CODE BEGIN 2 */
  if (*(volatile const uint16_t *)FLASHSIZE_BASE != CY_FLASH_SIZE / 1024U ||
      (FLASH->OPTR & FLASH_OPTR_SWAP_BANK) != 0U) {
    BOOT_LOG_ERR("Unexpected Flash mapping");
    goto hold;
  }
  IWDG_Feed();
  {
    EE_Status rc = EE_WRITE_ERROR;
    if (HAL_FLASH_Unlock() == HAL_OK) {
      rc = EE_Init(EE_FORCED_ERASE);
      if (HAL_FLASH_Lock() != HAL_OK) rc = EE_WRITE_ERROR;
    }
    if (rc == EE_OK)
      rc = EE_ReadVariable96bits(FW_UPDATE_VADDR, data);
    memset(&record[FW_OFF_RESERVED], 0, 8U);

    const uint8_t s = record[FW_OFF_STATE], r = record[FW_OFF_RESULT];
    const bool initial = s == FW_IDLE && r == FW_INITIAL &&
                         record[FW_OFF_SLOT] == UINT8_MAX;
    const bool active = s >= FW_DOWNLOADING && s <= FW_UPDATING && r == FW_INITIAL;
    const bool done = s == FW_IDLE &&
        (r == FW_SUCCESS || r == FW_NO_FLASH || r == FW_LOST ||
         r == FW_INTEGRITY || r == FW_UNSUPPORTED || r == FW_FAILED);
    if (rc != EE_OK || record[FW_OFF_FORMAT] != FW_FORMAT ||
        !(initial || (record[FW_OFF_SLOT] < 2U && (active || done))))
      record[FW_OFF_FORMAT] = 0U;
  }
  if (record[FW_OFF_FORMAT] != FW_FORMAT) BOOT_LOG_WRN("Firmware Update unavailable");
  IWDG_Feed();
  if (check_boot_mode() == BOOT_MODE_DOWNLOAD) {
    if (record[FW_OFF_FORMAT] == FW_FORMAT && record[FW_OFF_STATE] == FW_IDLE)
      enter_bootloader_download();
    BOOT_LOG_ERR("No safe YMODEM destination");
    goto hold;
  }
  boot_state_init(&state);
  boot_rc = context_boot_go(&state, &rsp);
  if (boot_rc != 0) {
    BOOT_LOG_ERR("No valid image, rc=%d", boot_rc);
    goto done;
  }

  if (record[FW_OFF_FORMAT] == FW_FORMAT && record[FW_OFF_STATE] != FW_IDLE) {
    const struct slot_usage_t *usage = &state.slot_usage[BOOT_CURR_IMG(&state)];
    const uint8_t previous_state = record[FW_OFF_STATE];
    if (record[FW_OFF_SLOT] != usage->active_slot) {
      record[FW_OFF_RESULT] = FW_FAILED;
    } else if (previous_state != FW_DOWNLOADING) {
      /* MCUboot saved the trailer before marking the selected slot copy_done. */
      const struct boot_swap_state *sw = &usage->swap_state;
      const uint32_t addr = rsp.br_image_off + CY_IMG_HDR_SIZE;
      const volatile uint32_t *vectors = (const volatile uint32_t *)addr;
      if (rsp.br_hdr->ih_hdr_size != CY_IMG_HDR_SIZE ||
          !boot_jump_vectors_valid(addr, rsp.br_hdr->ih_img_size, vectors[0], vectors[1]))
        record[FW_OFF_RESULT] = FW_UNSUPPORTED;
      else if (previous_state == FW_DOWNLOADED && sw->copy_done == BOOT_FLAG_UNSET &&
               sw->image_ok == BOOT_FLAG_UNSET)
        record[FW_OFF_STATE] = FW_UPDATING;
      else if (previous_state == FW_UPDATING && sw->copy_done == BOOT_FLAG_SET &&
               sw->image_ok == BOOT_FLAG_SET)
        record[FW_OFF_RESULT] = FW_SUCCESS;
    }

    if (record[FW_OFF_RESULT] != FW_INITIAL) record[FW_OFF_STATE] = FW_IDLE;
    if (record[FW_OFF_STATE] != previous_state) {
      EE_Status written = EE_WRITE_ERROR;
      if (HAL_FLASH_Unlock() == HAL_OK) {
        written = EE_WriteVariable96bits(FW_UPDATE_VADDR, data);
        if (written == EE_CLEANUP_REQUIRED) written = EE_CleanUp();
        if (HAL_FLASH_Lock() != HAL_OK) written = EE_WRITE_ERROR;
      }
      if (written != EE_OK)
        record[FW_OFF_FORMAT] = 0U;
    }
  }

  if (rsp.br_hdr->ih_hdr_size == CY_IMG_HDR_SIZE) do_boot(&rsp);
  else BOOT_LOG_ERR("Unexpected APP header size: 0x%x", rsp.br_hdr->ih_hdr_size);
done:
  boot_state_clear(&state);
hold:
  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
    IWDG_Feed();
    HAL_Delay(200U);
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

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSI48|RCC_OSCILLATORTYPE_LSI
                              |RCC_OSCILLATORTYPE_MSI;
  RCC_OscInitStruct.HSI48State = RCC_HSI48_ON;
  RCC_OscInitStruct.LSIState = RCC_LSI_ON;
  RCC_OscInitStruct.MSIState = RCC_MSI_ON;
  RCC_OscInitStruct.MSICalibrationValue = RCC_MSICALIBRATION_DEFAULT;
  RCC_OscInitStruct.MSIClockRange = RCC_MSIRANGE_0;
  RCC_OscInitStruct.LSIDiv = RCC_LSI_DIV1;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_MSI;
  RCC_OscInitStruct.PLL.PLLMBOOST = RCC_PLLMBOOST_DIV4;
  RCC_OscInitStruct.PLL.PLLM = 3;
  RCC_OscInitStruct.PLL.PLLN = 10;
  RCC_OscInitStruct.PLL.PLLP = 2;
  RCC_OscInitStruct.PLL.PLLQ = 2;
  RCC_OscInitStruct.PLL.PLLR = 1;
  RCC_OscInitStruct.PLL.PLLRGE = RCC_PLLVCIRANGE_1;
  RCC_OscInitStruct.PLL.PLLFRACN = 0;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2
                              |RCC_CLOCKTYPE_PCLK3;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV1;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;
  RCC_ClkInitStruct.APB3CLKDivider = RCC_HCLK_DIV1;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_4) != HAL_OK)
  {
    Error_Handler();
  }
}

/* USER CODE BEGIN 4 */
void __aeabi_assert(const char *expr, const char *file, int line)
{
  (void)expr;
  (void)file;
  (void)line;
  Error_Handler();
  while (1)
  {
  }
}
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
  /* User can add an implementation here to report the file name and line number. */
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */
