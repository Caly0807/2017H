#include "adc_console.h"
#include "ads1256.h"
#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ADC_REPORT_INTERVAL_MS 200U
#define ADC_RX_CAPACITY 128U

static ADS1256_HandleTypeDef adc = {.error = "not initialized"};
static UART_HandleTypeDef *adc_uart;
static uint32_t reference_uv = ADS1256_REFERENCE_UV;
static uint32_t last_report;
static uint8_t streaming;
static uint8_t rx_byte;
static uint8_t rx_buffer[ADC_RX_CAPACITY];
static volatile uint32_t rx_head;
static volatile uint32_t rx_tail;
static volatile uint8_t rx_fault;

static void ADC_Print(const char *format, ...)
{
  char output[160];
  va_list arguments;
  va_start(arguments, format);
  int length = vsnprintf(output, sizeof(output), format, arguments);
  va_end(arguments);
  if (length > 0)
  {
    uint16_t count = (uint16_t)((size_t)length < sizeof(output) ?
                               (size_t)length : sizeof(output) - 1U);
    HAL_UART_Transmit(adc_uart, (uint8_t *)output, count, 50U);
  }
}

static void ADC_Report(void)
{
  if (!adc.initialized)
  {
    ADC_Print("ERR ADC %s. Send ADC INIT.\r\n", adc.error);
    return;
  }
  uint32_t now = HAL_GetTick();
  for (uint32_t index = 0U; index < ADS1256_CHANNEL_COUNT; ++index)
  {
    unsigned channel = ADS1256_FIRST_CHANNEL + index;
    const ADS1256_Sample *sample = &adc.samples[index];
    uint32_t age = now - sample->tick;
    if (!sample->valid || age >= ADS1256_SAMPLE_TIMEOUT_MS)
    {
      ADC_Print("ADC AIN%u NO_FRESH_SAMPLE\r\n", channel);
      continue;
    }
    int32_t voltage = ADS1256_VoltageUv(sample->raw, reference_uv);
    uint32_t magnitude = (uint32_t)(voltage < 0 ? -voltage : voltage);
    ADC_Print("ADC AIN%u RAW=%ld U=%s%lu.%03lumV AGE=%lums N=%lu SAT=%u\r\n",
              channel, (long)sample->raw, voltage < 0 ? "-" : "",
              (unsigned long)(magnitude / 1000U), (unsigned long)(magnitude % 1000U),
              (unsigned long)age, (unsigned long)sample->count,
              (unsigned)(sample->raw == -8388608 || sample->raw == 8388607));
  }
}

static void ADC_Status(void)
{
  ADC_Print("ADC %s ID=%u AIN1,AIN2-AINCOM GAIN=1 RATE=%uSPS VREF=%lumV BUF=OFF STREAM=%s CAL=OFF\r\n",
            adc.initialized ? "OK" : "NOT_READY", (unsigned)adc.chip_id,
            ADS1256_RATE_SPS, (unsigned long)(reference_uv / 1000U), streaming ? "ON" : "OFF");
  ADC_Print("ADC DRDY_EDGES=%lu ERROR=%s\r\n", (unsigned long)adc.drdy_edges, adc.error);
}

static void ADC_Reinitialize(void)
{
  streaming = 0U;
  ADC_Print("ADC initializing...\r\n");
  ADS1256_Init(&adc);
  ADC_Status();
}

static void ADC_Command(char *line)
{
  for (char *cursor = line; *cursor != '\0'; ++cursor)
  {
    *cursor = (char)toupper((unsigned char)*cursor);
  }

  char *prefix = strtok(line, " \t");
  char *command = strtok(NULL, " \t");
  char *argument = strtok(NULL, " \t");
  if (prefix == NULL)
  {
    return;
  }
  if (strcmp(prefix, "ADC") != 0)
  {
    ADC_Print("ERR unknown command. Send ADC HELP.\r\n");
    return;
  }
  if (command != NULL && strcmp(command, "VREF") == 0 && argument != NULL &&
      strtok(NULL, " \t") == NULL)
  {
    char *end;
    unsigned long millivolts = strtoul(argument, &end, 10);
    if (*end == '\0' && millivolts >= 500UL && millivolts <= 5000UL)
    {
      reference_uv = (uint32_t)(millivolts * 1000UL);
      ADC_Print("OK ADC VREF=%lumV (software scaling)\r\n", millivolts);
    }
    else
    {
      ADC_Print("ERR ADC VREF expects 500..5000 mV\r\n");
    }
    return;
  }
  if (argument != NULL)
  {
    ADC_Print("ERR unexpected arguments. Send ADC HELP.\r\n");
    return;
  }
  if (command == NULL || strcmp(command, "HELP") == 0)
  {
    ADC_Print("ADC INIT | STATUS | READ | ON | OFF | VREF <mV> | HELP\r\n");
  }
  else if (strcmp(command, "INIT") == 0)
  {
    ADC_Reinitialize();
  }
  else if (strcmp(command, "STATUS") == 0)
  {
    ADC_Status();
    if (adc.initialized)
    {
      ADC_Report();
    }
  }
  else if (strcmp(command, "READ") == 0)
  {
    ADC_Report();
  }
  else if (strcmp(command, "ON") == 0)
  {
    if (adc.initialized)
    {
      streaming = 1U;
      last_report = HAL_GetTick();
      ADC_Print("OK ADC STREAM ON interval=%ums\r\n", ADC_REPORT_INTERVAL_MS);
    }
    ADC_Report();
  }
  else if (strcmp(command, "OFF") == 0)
  {
    streaming = 0U;
    ADC_Print("OK ADC STREAM OFF. Conversions continue.\r\n");
  }
  else
  {
    ADC_Print("ERR unknown command. Send ADC HELP.\r\n");
  }
}

void ADC_Console_Init(SPI_HandleTypeDef *spi, UART_HandleTypeDef *uart)
{
  adc.spi = spi;
  adc_uart = uart;
  HAL_UART_Receive_IT(adc_uart, &rx_byte, 1U);
  ADC_Print("ZGT6 ADS1256 dual-channel receiver. Send ADC HELP.\r\n");
  ADC_Reinitialize();
}

void ADC_Console_Process(void)
{
  static char line[48];
  static uint32_t length;
  static uint8_t discard_line;

  ADS1256_Poll(&adc);
  if (rx_fault)
  {
    uint32_t interrupt_state = __get_PRIMASK();
    __disable_irq();
    rx_tail = rx_head;
    rx_fault = 0U;
    __set_PRIMASK(interrupt_state);
    length = 0U;
    discard_line = 0U;
    ADC_Print("ERR UART input lost. Resend command.\r\n");
  }
  if (rx_tail != rx_head)
  {
    uint8_t byte = rx_buffer[rx_tail];
    rx_tail = (rx_tail + 1U) % ADC_RX_CAPACITY;
    if (byte == '\r' || byte == '\n')
    {
      if (discard_line)
      {
        ADC_Print("ERR command too long.\r\n");
      }
      else if (length > 0U)
      {
        line[length] = '\0';
        ADC_Command(line);
      }
      discard_line = 0U;
      length = 0U;
    }
    else if (length < sizeof(line) - 1U)
    {
      line[length++] = (char)byte;
    }
    else
    {
      discard_line = 1U;
    }
  }
  uint32_t now = HAL_GetTick();
  if (streaming && (uint32_t)(now - last_report) >= ADC_REPORT_INTERVAL_MS)
  {
    last_report = now;
    ADC_Report();
    if (!adc.initialized)
    {
      streaming = 0U;
    }
  }
}

void ADC_Console_DataReady(void)
{
  ++adc.drdy_edges;
}

void HAL_UART_RxCpltCallback(UART_HandleTypeDef *uart)
{
  if (uart == adc_uart)
  {
    uint32_t next = (rx_head + 1U) % ADC_RX_CAPACITY;
    if (next != rx_tail)
    {
      rx_buffer[rx_head] = rx_byte;
      rx_head = next;
    }
    else
    {
      rx_fault = 1U;
    }
    HAL_UART_Receive_IT(uart, &rx_byte, 1U);
  }
}

void HAL_UART_ErrorCallback(UART_HandleTypeDef *uart)
{
  if (uart == adc_uart)
  {
    rx_fault = 1U;
    if (uart->RxState == HAL_UART_STATE_READY)
    {
      HAL_UART_Receive_IT(uart, &rx_byte, 1U);
    }
  }
}
