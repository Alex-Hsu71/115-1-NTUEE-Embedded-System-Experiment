/* Application tasks for the DOA + KWD pipeline. */
#include "app.h"

#include <stdarg.h>
#include <stdio.h>

#include "FreeRTOS.h"
#include "task.h"
#include "cmsis_os.h"
#include "main.h"

#include "app_config.h"
#include "perf.h"

extern UART_HandleTypeDef huart1;

static osMutexId_t uart_mutex;
static osThreadId_t monitor_task;

static void MonitorTask(void *arg);

void uart_printf(const char *fmt, ...)
{
  static char buf[256];
  va_list ap;

  osMutexAcquire(uart_mutex, osWaitForever);
  va_start(ap, fmt);
  int len = vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
  if (len > (int)sizeof(buf) - 1) len = (int)sizeof(buf) - 1;
  if (len > 0) HAL_UART_Transmit(&huart1, (uint8_t *)buf, (uint16_t)len, HAL_MAX_DELAY);
  osMutexRelease(uart_mutex);
}

void app_start(void)
{
  static const osMutexAttr_t uart_mutex_attr = { .name = "uart" };
  static const osThreadAttr_t monitor_attr = {
    .name = "Monitor", .stack_size = 2048, .priority = osPriorityLow };

  perf_init();
  uart_mutex = osMutexNew(&uart_mutex_attr);
  monitor_task = osThreadNew(MonitorTask, NULL, &monitor_attr);
}

static void MonitorTask(void *arg)
{
  (void)arg;
  uart_printf("\r\n#BOOT firmware L4S5 sysclk=%lu\r\n",
              (unsigned long)HAL_RCC_GetSysClockFreq());

  uint32_t t_s = 0;
  for (;;) {
    osDelay(MONITOR_PERIOD_MS);
    t_s++;
    uart_printf("#STAT t=%lus heap_min=%u mon_stack_hwm=%lu\r\n",
                (unsigned long)t_s,
                (unsigned)xPortGetMinimumEverFreeHeapSize(),
                (unsigned long)(uxTaskGetStackHighWaterMark(monitor_task) * sizeof(StackType_t)));
  }
}
