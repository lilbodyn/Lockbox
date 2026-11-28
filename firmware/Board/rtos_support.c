#include "rtos_support.h"
#include "main.h"
#include "serial.h"
#include "perf.h"
#include <stdio.h>
TaskHandle_t lb_mode_task, lb_worker_task;
static volatile uint32_t switches, irq_at, irq_count, irq_max;
static uint32_t tick_n, tick_min, tick_max;
static uint64_t tick_sum;
#ifdef LB_TRACE_DIAGNOSTIC
typedef struct { uint32_t us; uintptr_t task; } trace_t;
static trace_t trace[16];
static unsigned trace_head;
#endif
uint32_t lb_rtos_clock(void)
{
    uint32_t irq=__get_PRIMASK(); __disable_irq();
    uint32_t ms=HAL_GetTick(), val=SysTick->VAL;
    /* A pending tick is not yet included in HAL time. */
    if (SCB->ICSR & SCB_ICSR_PENDSTSET_Msk) { ms+=1000/LB_TICK_HZ; val=SysTick->VAL; }
    uint32_t us=ms*1000U+(SysTick->LOAD-val)/(SystemCoreClock/1000000U);
    __set_PRIMASK(irq);
    return us;
}
void lb_trace_switch(void *t)
{
    ++switches;
    GPIOB->BSRR=1U<<(t==lb_mode_task?6:22);
#ifdef LB_TRACE_DIAGNOSTIC
    trace[trace_head%16]=(trace_t){lb_rtos_clock(),(uintptr_t)t};
    ++trace_head;
#else
    (void)t;
#endif
}
#ifndef LB_QPC
void lb_rtos_edge_isr(void)
{
    if (!lb_mode_task) return;
    irq_at=lb_rtos_clock();
    BaseType_t woken=pdFALSE;
    vTaskNotifyGiveFromISR(lb_mode_task,&woken);
    portYIELD_FROM_ISR(woken);
}
void lb_rtos_rx_isr(void)
{
    if (!lb_worker_task) return;
    BaseType_t woken=pdFALSE;
    vTaskNotifyGiveFromISR(lb_worker_task,&woken);
    portYIELD_FROM_ISR(woken);
}
#endif
void lb_rtos_tick(void)
{
    extern void xPortSysTickHandler(void);
    uint32_t before=SysTick->VAL;
    for (unsigned i=0;i<1000/LB_TICK_HZ;++i) HAL_IncTick();
    xPortSysTickHandler();
    uint32_t after=SysTick->VAL;
    uint32_t dt=(before>=after?before-after:before+SysTick->LOAD+1-after)/(SystemCoreClock/1000000U);
    if (!tick_n || dt<tick_min) tick_min=dt;
    if (dt>tick_max) tick_max=dt;
    ++tick_n; tick_sum+=dt;
}
void lb_rtos_note_wake(void)
{
    if (!irq_at) return;
    uint32_t dt=lb_rtos_clock()-irq_at; irq_at=0;
    ++irq_count; if (dt>irq_max) irq_max=dt;
}
void lb_rtos_report(void)
{
    #ifndef LB_TASK_MAX
#define LB_TASK_MAX 4
#endif
    static TaskStatus_t st[LB_TASK_MAX];
    uint32_t total=0;
    UBaseType_t n=uxTaskGetSystemState(st,LB_TASK_MAX,&total);
    serial_line("LB RTOS hz=%u switches=%lu total_us=%lu tick_n=%lu tick_us=%lu,%lu,%lu irq=%lu,%lu\r\n",
        LB_TICK_HZ,(unsigned long)switches,(unsigned long)total,(unsigned long)tick_n,
        (unsigned long)tick_min,(unsigned long)(tick_n?tick_sum/tick_n:0),
        (unsigned long)tick_max,(unsigned long)irq_count,(unsigned long)irq_max);
    for (UBaseType_t i=0;i<n;++i)
        serial_line("LB TASK name=%s tcb=%lx run_us=%lu free_words=%u prio=%u state=%u\r\n",
            st[i].pcTaskName,(unsigned long)(uintptr_t)st[i].xHandle,
            (unsigned long)st[i].ulRunTimeCounter,(unsigned)st[i].usStackHighWaterMark,
            (unsigned)st[i].uxCurrentPriority,(unsigned)st[i].eCurrentState);
#ifdef LB_QPC
    serial_line("LB STACK msp_bytes=%lu reserved=1024 heap_rtos=0\r\n",(unsigned long)perf_stack_used());
#else
    serial_line("LB OSHEAP size=%u free=%u min=%u msp=%lu\r\n",configTOTAL_HEAP_SIZE,
        (unsigned)xPortGetFreeHeapSize(),(unsigned)xPortGetMinimumEverFreeHeapSize(),
        (unsigned long)perf_stack_used());
#endif
#ifdef LB_TRACE_DIAGNOSTIC
    /* Snapshot before printing: printing itself causes more switches. */
    static trace_t copy[16]; unsigned end;
    taskENTER_CRITICAL(); end=trace_head; for(unsigned i=0;i<16;++i)copy[i]=trace[i]; taskEXIT_CRITICAL();
    for (unsigned i=end>16?end-16:0;i<end;++i)
        serial_line("LB TRACE us=%lu task=%lx\r\n",(unsigned long)copy[i%16].us,(unsigned long)copy[i%16].task);
#endif
}
static void fatal(const char *message)
{
    __disable_irq();
    /* Fail-safe path bypasses queues and task mutexes. */
    for(const char *p=message;*p;++p) {
        while (!(USART2->ISR & USART_ISR_TXE_TXFNF)) {}
        USART2->TDR=(uint8_t)*p;
    }
    for (;;) {}
}
void lb_rtos_assert(const char *file, unsigned line) { (void)file; (void)line; fatal("LB FATAL assert\r\n"); }
void vApplicationStackOverflowHook(TaskHandle_t t, char *name) { (void)t; (void)name; fatal("LB FATAL stack\r\n"); }
void vApplicationMallocFailedHook(void) { fatal("LB FATAL heap\r\n"); }
