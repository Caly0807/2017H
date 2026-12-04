#ifndef ADS1256_H
#define ADS1256_H

#include "main.h"

#define ADS1256_FIRST_CHANNEL 1U
#define ADS1256_CHANNEL_COUNT 2U
#define ADS1256_RATE_SPS 100U
#define ADS1256_REFERENCE_UV 2500000UL
#define ADS1256_SAMPLE_TIMEOUT_MS 1000U

typedef struct
{
  int32_t raw;
  uint32_t tick;
  uint32_t count;
  uint8_t valid;
} ADS1256_Sample;

typedef struct
{
  SPI_HandleTypeDef *spi;
  ADS1256_Sample samples[ADS1256_CHANNEL_COUNT];
  volatile uint32_t drdy_edges;
  uint32_t previous_edge;
  uint32_t conversion_start;
  const char *error;
  uint8_t active_index;
  uint8_t chip_id;
  uint8_t initialized;
} ADS1256_HandleTypeDef;

HAL_StatusTypeDef ADS1256_Init(ADS1256_HandleTypeDef *device);
HAL_StatusTypeDef ADS1256_Poll(ADS1256_HandleTypeDef *device);
int32_t ADS1256_VoltageUv(int32_t raw, uint32_t reference_uv);

#endif
