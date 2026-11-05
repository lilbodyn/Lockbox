/* Isolated experiments: no product measurements may use this ELF. */
#include "rtos_support.h"
#include "serial.h"
#include "perf.h"
#include "main.h"
#include "build_version.h"
#ifndef LB_EXPERIMENT
#define LB_EXPERIMENT 1
#endif
static TaskHandle_t controller, high_task, middle_task, low_task;
static SemaphoreHandle_t resource;
static QueueHandle_t overload;
static volatile uint32_t wait_us, high_count, middle_count, low_count;
static volatile uint32_t notify_at, notify_dt;
static volatile uint32_t low_before, low_after, idle_before, idle_after, busy_elapsed;
static void fixed_work(unsigned n)
{
    for (volatile unsigned i=0;i<n;++i) __asm volatile("nop");
}
static void high(void *arg)
{
    (void)arg;
    for (;;) {
        ulTaskNotifyTake(pdTRUE,portMAX_DELAY);
        uint32_t t=lb_rtos_clock();
        if (LB_EXPERIMENT==1 || LB_EXPERIMENT==2) {
            perf_probe(1,1);
            xSemaphoreTake(resource,portMAX_DELAY);
            wait_us=lb_rtos_clock()-t;
            perf_probe(1,0);
            xSemaphoreGive(resource);
        } else {
            notify_dt=t-notify_at;
        }
        ++high_count;
        xTaskNotifyGive(controller);
    }
}
static void middle(void *arg)
{
    (void)arg;
    for (;;) {
        ulTaskNotifyTake(pdTRUE,portMAX_DELAY);
        fixed_work(80000); ++middle_count;
    }
}
static void low(void *arg)
{
    (void)arg;
    for (;;) {
        ulTaskNotifyTake(pdTRUE,portMAX_DELAY);
        xSemaphoreTake(resource,portMAX_DELAY);
        perf_probe(3,1);
        xTaskNotifyGive(controller); /* Resource ownership admission barrier. */
        fixed_work(20000); ++low_count;
        perf_probe(3,0);
        xSemaphoreGive(resource);
    }
}
static void stack_victim(void *arg)
{
    (void)arg;
    ulTaskNotifyTake(pdTRUE,portMAX_DELAY);
    /* Probe a real out-of-bounds stack frame, not a direct hook call. */
    volatile uint8_t frame[512];
    for(unsigned i=0;i<sizeof frame;++i) frame[i]=(uint8_t)i;
    vTaskDelay(1);
    serial_line("LB EXP stack_survived=%u\r\n",frame[11]);
    for(;;) vTaskDelay(1000);
}
static void observer(void *arg)
{
    (void)arg;
    for (;;) {
        perf_probe(3,1); ++low_count; perf_probe(3,0);
        vTaskDelay(1);
    }
}
static void starver(void *arg)
{
    (void)arg;
    ulTaskNotifyTake(pdTRUE,portMAX_DELAY);
    low_before=low_count; idle_before=ulTaskGetIdleRunTimeCounter();
    perf_probe(1,1);
    uint32_t t=lb_rtos_clock();
    while(lb_rtos_clock()-t<2000000) ++high_count;
    busy_elapsed=lb_rtos_clock()-t;
    perf_probe(1,0);
    low_after=low_count; idle_after=ulTaskGetIdleRunTimeCounter();
    vTaskSuspend(NULL);
}
static void control(void *arg)
{
    (void)arg;
    serial_line("LB EXP start=%u tick=%u source=%s\r\n",LB_EXPERIMENT,LB_TICK_HZ,LB_SOURCE_REV);
    vTaskDelay(pdMS_TO_TICKS(100));
    if(LB_EXPERIMENT==1 || LB_EXPERIMENT==2) {
        for(unsigned i=0;i<30;++i) {
            xTaskNotifyGive(low_task);
            ulTaskNotifyTake(pdTRUE,portMAX_DELAY);
            xTaskNotifyGive(high_task); xTaskNotifyGive(middle_task);
            ulTaskNotifyTake(pdTRUE,portMAX_DELAY);
            serial_line("LB EXP inversion=%u n=%u wait_us=%lu high=%lu middle=%lu low=%lu\r\n",
                LB_EXPERIMENT,i,(unsigned long)wait_us,(unsigned long)high_count,
                (unsigned long)middle_count,(unsigned long)low_count);
            vTaskDelay(pdMS_TO_TICKS(50));
        }
    } else if(LB_EXPERIMENT==3 || LB_EXPERIMENT==4 || LB_EXPERIMENT==9) {
        serial_line("LB EXP stack_check=%u frame_bytes=512\r\n",LB_STACK_CHECK);
        vTaskDelay(pdMS_TO_TICKS(100));
        xTaskNotifyGive(high_task); vTaskDelay(pdMS_TO_TICKS(100));
    } else if(LB_EXPERIMENT==5) {
        lb_rtos_report(); xTaskNotifyGive(high_task);
        vTaskDelay(pdMS_TO_TICKS(2100)); lb_rtos_report();
        serial_line("LB EXP starve high_iterations=%lu elapsed_us=%lu lower_before=%lu lower_after=%lu idle_before_us=%lu idle_after_us=%lu\r\n",
            (unsigned long)high_count,(unsigned long)busy_elapsed,
            (unsigned long)low_before,(unsigned long)low_after,
            (unsigned long)idle_before,(unsigned long)idle_after);
    } else if(LB_EXPERIMENT==6) {
        uint32_t accepted=0,lost=0,value=0;
        for(unsigned i=0;i<1000;++i) {
            value=i;
            if(xQueueSend(overload,&value,0)==pdPASS)++accepted; else ++lost;
        }
        unsigned consumed=0;
        while(xQueueReceive(overload,&value,0)==pdPASS)++consumed;
        serial_line("LB EXP queue offered=1000 accepted=%lu lost=%lu consumed=%u capacity=8 timeout_ticks=0\r\n",
            (unsigned long)accepted,(unsigned long)lost,consumed);
    } else if(LB_EXPERIMENT==8) {
        for(unsigned i=0;i<100;++i) {
            notify_at=lb_rtos_clock(); xTaskNotifyGive(high_task);
            ulTaskNotifyTake(pdTRUE,portMAX_DELAY);
            serial_line("LB EXP notify n=%u us=%lu\r\n",i,(unsigned long)notify_dt);
            vTaskDelay(pdMS_TO_TICKS(10));
        }
    }
    vTaskDelay(pdMS_TO_TICKS(3000));
    lb_rtos_report(); serial_line("LB EXP done=%u\r\n",LB_EXPERIMENT);
    for(;;) vTaskDelay(pdMS_TO_TICKS(1000));
}
void lockbox_diag_start(void)
{
    perf_start(); serial_start();
    serial_line("LB EXP boot=%u source=%s\r\n",LB_EXPERIMENT,LB_SOURCE_REV);
    while(serial_free()!=1279) {} /* Drain version before deliberate allocation failure. */
    resource=LB_EXPERIMENT==2?xSemaphoreCreateBinary():xSemaphoreCreateMutex();
    configASSERT(resource);
    if(LB_EXPERIMENT==2)xSemaphoreGive(resource);
    overload=xQueueCreate(8,sizeof(uint32_t)); configASSERT(overload);
    configASSERT(xTaskCreate(control,"control",384,NULL,LB_EXPERIMENT==8?3:4,&controller)==pdPASS);
    if(LB_EXPERIMENT==3 || LB_EXPERIMENT==4 || LB_EXPERIMENT==9)
        configASSERT(xTaskCreate(stack_victim,"small",LB_EXPERIMENT==9?512:304,NULL,3,&high_task)==pdPASS);
    else if(LB_EXPERIMENT==5) {
        configASSERT(xTaskCreate(starver,"busy",128,NULL,3,&high_task)==pdPASS);
        configASSERT(xTaskCreate(observer,"observer",128,NULL,1,&low_task)==pdPASS);
    }
    else {
        configASSERT(xTaskCreate(high,"high",128,NULL,LB_EXPERIMENT==8?4:3,&high_task)==pdPASS);
        configASSERT(xTaskCreate(middle,"middle",128,NULL,2,&middle_task)==pdPASS);
        configASSERT(xTaskCreate(low,"low",128,NULL,1,&low_task)==pdPASS);
    }
    vTaskStartScheduler(); configASSERT(0);
}
