/* The production FT task body, with virtual scheduling instead of a
 * FreeRTOS thread. p2_test_feed drives the 16 kHz audio input. */
#include "FreeRTOS.h"
typedef void *TaskHandle_t;
typedef uint32_t StackType_t;
#define portTASK_USES_FLOATING_POINT()
#define uxTaskGetStackHighWaterMark(p) (1024u)
#define tskIDLE_PRIORITY 0
#define xTaskCreate(cb,name,stack,arg,prio,ptr) ((void)0)
void p2_test_feed(uint32_t ms);
#define vTaskDelay(ms) p2_test_feed(ms)
#include "../../app/ft8_rx.c"
void p2_run_receiver(void)
{
    ft8_task(0);
}
