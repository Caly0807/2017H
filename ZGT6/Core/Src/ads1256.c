#include "ads1256.h"
#include <string.h>

#define ADS1256_READY_TIMEOUT_MS 500U
#define ADS1256_SPI_TIMEOUT_MS 20U
#define ADS1256_DRATE_100SPS 0x82U
#define ADS1256_MUX_AINCOM 0x08U
#define ADS1256_CMD_WAKEUP 0x00U
#define ADS1256_CMD_RDATA 0x01U
#define ADS1256_CMD_SDATAC 0x0FU
#define ADS1256_CMD_RREG 0x10U
#define ADS1256_CMD_WREG 0x50U
#define ADS1256_CMD_SELFCAL 0xF0U
#define ADS1256_CMD_SYNC 0xFCU

static void ADS1256_DelayUs(uint32_t microseconds)
{
  uint32_t start = DWT->CYCCNT;
  uint32_t cycles = (SystemCoreClock / 1000000U) * microseconds;
  while ((uint32_t)(DWT->CYCCNT - start) < cycles)
  {
  }
}

static void ADS1256_Select(void)
{
  HAL_GPIO_WritePin(ADS_CS_GPIO_Port, ADS_CS_Pin, GPIO_PIN_RESET);
  ADS1256_DelayUs(1U);
}

static void ADS1256_Release(void)
{
  ADS1256_DelayUs(2U);
  HAL_GPIO_WritePin(ADS_CS_GPIO_Port, ADS_CS_Pin, GPIO_PIN_SET);
  ADS1256_DelayUs(1U);
}

static HAL_StatusTypeDef ADS1256_Fail(ADS1256_HandleTypeDef *device,
                                      HAL_StatusTypeDef result, const char *error)
{
  device->initialized = 0U;
  device->error = error;
  return result;
}

static HAL_StatusTypeDef ADS1256_WaitDrdy(GPIO_PinState state)
{
  uint32_t start = HAL_GetTick();
  while (HAL_GPIO_ReadPin(ADS_DRDY_GPIO_Port, ADS_DRDY_Pin) != state)
  {
    if ((uint32_t)(HAL_GetTick() - start) >= ADS1256_READY_TIMEOUT_MS)
    {
      return HAL_TIMEOUT;
    }
  }
  return HAL_OK;
}

static HAL_StatusTypeDef ADS1256_Write(ADS1256_HandleTypeDef *device,
                                       uint8_t *bytes, uint16_t length)
{
  return HAL_SPI_Transmit(device->spi, bytes, length, ADS1256_SPI_TIMEOUT_MS);
}

static HAL_StatusTypeDef ADS1256_Command(ADS1256_HandleTypeDef *device, uint8_t command)
{
  ADS1256_Select();
  HAL_StatusTypeDef result = ADS1256_Write(device, &command, 1U);
  ADS1256_Release();
  return result;
}

static uint8_t ADS1256_Mux(uint8_t index)
{
  return (uint8_t)(((ADS1256_FIRST_CHANNEL + index) << 4U) | ADS1256_MUX_AINCOM);
}

static HAL_StatusTypeDef ADS1256_ReadRegisters(ADS1256_HandleTypeDef *device,
                                               uint8_t *registers)
{
  uint8_t command[] = {ADS1256_CMD_RREG, 0x03U};
  uint8_t dummy[] = {0xFFU, 0xFFU, 0xFFU, 0xFFU};
  ADS1256_Select();
  HAL_StatusTypeDef result = ADS1256_Write(device, command, sizeof(command));
  if (result == HAL_OK)
  {
    ADS1256_DelayUs(8U);
    result = HAL_SPI_TransmitReceive(device->spi, dummy, registers, sizeof(dummy),
                                    ADS1256_SPI_TIMEOUT_MS);
  }
  ADS1256_Release();
  return result;
}

HAL_StatusTypeDef ADS1256_Init(ADS1256_HandleTypeDef *device)
{
  device->initialized = 0U;
  device->chip_id = 0xFFU;
  device->active_index = 0U;
  memset(device->samples, 0, sizeof(device->samples));

  CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
  DWT->LAR = 0xC5ACCE55U;
  DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
  uint32_t counter_start = DWT->CYCCNT;
  for (uint32_t index = 0U; index < 32U; ++index)
  {
    __NOP();
  }
  if (DWT->CYCCNT == counter_start)
  {
    return ADS1256_Fail(device, HAL_ERROR, "microsecond timer unavailable");
  }

  HAL_GPIO_WritePin(ADS_CS_GPIO_Port, ADS_CS_Pin, GPIO_PIN_SET);
  HAL_GPIO_WritePin(ADS_SYNC_GPIO_Port, ADS_SYNC_Pin, GPIO_PIN_SET);
  HAL_GPIO_WritePin(ADS_RESET_GPIO_Port, ADS_RESET_Pin, GPIO_PIN_RESET);
  HAL_Delay(2U);
  HAL_GPIO_WritePin(ADS_RESET_GPIO_Port, ADS_RESET_Pin, GPIO_PIN_SET);
  HAL_Delay(5U);
  if (ADS1256_WaitDrdy(GPIO_PIN_RESET) != HAL_OK)
  {
    return ADS1256_Fail(device, HAL_TIMEOUT, "reset DRDY timeout; check power and PB0");
  }
  if (ADS1256_Command(device, ADS1256_CMD_SDATAC) != HAL_OK)
  {
    return ADS1256_Fail(device, HAL_ERROR, "SDATAC failed; check SPI1");
  }
  ADS1256_DelayUs(8U);

  uint8_t config[] = {ADS1256_CMD_WREG, 0x03U, 0x00U, ADS1256_Mux(0U), 0x00U,
                      ADS1256_DRATE_100SPS};
  ADS1256_Select();
  HAL_StatusTypeDef result = ADS1256_Write(device, config, sizeof(config));
  ADS1256_Release();
  if (result != HAL_OK)
  {
    return ADS1256_Fail(device, result, "SPI1 configuration failed");
  }

  uint8_t registers[4];
  if (ADS1256_ReadRegisters(device, registers) != HAL_OK)
  {
    return ADS1256_Fail(device, HAL_ERROR, "SPI1 register read failed");
  }
  device->chip_id = registers[0] >> 4U;
  if (device->chip_id != 3U || (registers[0] & 0x0EU) != 0U ||
      registers[1] != config[3] || registers[2] != config[4] || registers[3] != config[5])
  {
    return ADS1256_Fail(device, HAL_ERROR, "register verification failed; check SPI1 wiring");
  }

  if (ADS1256_Command(device, ADS1256_CMD_SELFCAL) != HAL_OK)
  {
    return ADS1256_Fail(device, HAL_ERROR, "self-calibration command failed");
  }
  HAL_Delay(1U);
  if (ADS1256_WaitDrdy(GPIO_PIN_SET) != HAL_OK || ADS1256_WaitDrdy(GPIO_PIN_RESET) != HAL_OK)
  {
    return ADS1256_Fail(device, HAL_TIMEOUT, "self-calibration DRDY timeout");
  }

  device->previous_edge = device->drdy_edges - 1U;
  device->conversion_start = HAL_GetTick();
  device->initialized = 1U;
  device->error = "none";
  return HAL_OK;
}

static HAL_StatusTypeDef ADS1256_SwitchInput(ADS1256_HandleTypeDef *device, uint8_t next_index)
{
  uint8_t mux[] = {ADS1256_CMD_WREG | 0x01U, 0x00U, ADS1256_Mux(next_index)};
  uint8_t sync = ADS1256_CMD_SYNC;
  uint8_t wakeup = ADS1256_CMD_WAKEUP;

  ADS1256_Select();
  HAL_StatusTypeDef result = ADS1256_Write(device, mux, sizeof(mux));
  if (result == HAL_OK)
  {
    ADS1256_DelayUs(2U);
    result = ADS1256_Write(device, &sync, 1U);
  }
  if (result == HAL_OK)
  {
    ADS1256_DelayUs(5U);
    result = ADS1256_Write(device, &wakeup, 1U);
  }
  ADS1256_Release();
  if (result == HAL_OK)
  {
    device->previous_edge = device->drdy_edges;
    device->active_index = next_index;
    device->conversion_start = HAL_GetTick();
  }
  return result;
}

HAL_StatusTypeDef ADS1256_Poll(ADS1256_HandleTypeDef *device)
{
  if (!device->initialized)
  {
    return HAL_ERROR;
  }
  uint32_t now = HAL_GetTick();
  if (device->drdy_edges == device->previous_edge ||
      HAL_GPIO_ReadPin(ADS_DRDY_GPIO_Port, ADS_DRDY_Pin) != GPIO_PIN_RESET)
  {
    if ((uint32_t)(now - device->conversion_start) >= ADS1256_SAMPLE_TIMEOUT_MS)
    {
      return ADS1256_Fail(device, HAL_TIMEOUT, "conversion DRDY timeout; check PB0 and module power");
    }
    return HAL_BUSY;
  }

  uint8_t command = ADS1256_CMD_RDATA;
  uint8_t dummy[] = {0xFFU, 0xFFU, 0xFFU};
  uint8_t received[3];
  ADS1256_Select();
  HAL_StatusTypeDef result = ADS1256_Write(device, &command, 1U);
  if (result == HAL_OK)
  {
    ADS1256_DelayUs(8U);
    result = HAL_SPI_TransmitReceive(device->spi, dummy, received, sizeof(received),
                                    ADS1256_SPI_TIMEOUT_MS);
  }
  ADS1256_Release();
  if (result != HAL_OK)
  {
    return ADS1256_Fail(device, result, "SPI1 sample read failed");
  }

  uint8_t index = device->active_index;
  uint32_t packed = ((uint32_t)received[0] << 16U) |
                    ((uint32_t)received[1] << 8U) | received[2];
  ADS1256_Sample *sample = &device->samples[index];
  sample->raw = (packed & 0x800000U) ? (int32_t)packed - 16777216 : (int32_t)packed;
  sample->tick = now;
  ++sample->count;
  sample->valid = 1U;

  result = ADS1256_SwitchInput(device, (index + 1U) % ADS1256_CHANNEL_COUNT);
  if (result != HAL_OK)
  {
    return ADS1256_Fail(device, result, "SPI1 input switch failed");
  }
  return HAL_OK;
}

int32_t ADS1256_VoltageUv(int32_t raw, uint32_t reference_uv)
{
  return (int32_t)(((int64_t)raw * 2 * reference_uv) / 8388608LL);
}
