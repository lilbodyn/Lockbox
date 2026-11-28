#include "main.h"
#include "lockbox_ao.h"
#include "perf.h"
#include "board_io.h"
#include "serial.h"
#include "rtos_support.h"

QActive watch, panel, inputs;
QTimeEvt watch_timer, service_timer, scan_timer, io_timer;
static QEvtPtr watch_queue[20], panel_queue[32], inputs_queue[12];
static StackType_t watch_stack[192], panel_stack[416], inputs_stack[176];
static QF_MPOOL_EL(LockboxEvent) event_pool[24];
void vApplicationGetIdleTaskMemory(StaticTask_t **tcb, StackType_t **stack, uint32_t *depth)
{
    static StaticTask_t idle;
    static StackType_t memory[configMINIMAL_STACK_SIZE];
    *tcb = &idle;
    *stack = memory;
    *depth = Q_DIM(memory);
}
static volatile bool running;
static uint32_t lost_edges, lost_wakes;
static unsigned peak[3];
uint32_t input_overruns;

static void post_isr(QActive *target, QEvt const *event, uint32_t *lost)
{
    if (!running) return;
    BaseType_t awakened = pdFALSE;
    if (!QACTIVE_POST_X_FROM_ISR(target, event, 1, &awakened, 0)) ++*lost;
    portYIELD_FROM_ISR(awakened);
}
void lb_rtos_edge_isr(void)
{
    static QEvt const event = QEVT_INITIALIZER(EDGE_SIG);
    post_isr(&watch, &event, &lost_edges);
}
void lb_rtos_rx_isr(void)
{
    static QEvt const event = QEVT_INITIALIZER(UART_SIG);
    post_isr(&panel, &event, &lost_wakes);
}
void vApplicationTickHook(void)
{
    BaseType_t awakened = pdFALSE;
    QF_TICK_FROM_ISR(&awakened, 0);
    QActive *const tasks[] = {&watch, &panel, &inputs};
    for (unsigned i=0; i<3; ++i) {
        unsigned n = uxQueueMessagesWaitingFromISR(tasks[i]->eQueue);
        if (n > peak[i]) peak[i] = n;
    }
    portYIELD_FROM_ISR(awakened);
}
void lockbox_qstat(void)
{
    serial_line("LB QSTAT tick_peak_watch=%u/20 panel=%u/32 inputs=%u/12 pool_min=%u/24 edge_drop=%lu rx_wake_drop=%lu scan_busy=%lu\r\n",
        peak[0],peak[1],peak[2],QF_getPoolMin(1),(unsigned long)lost_edges,
        (unsigned long)lost_wakes,(unsigned long)input_overruns);
}
void lockbox_send_command(QActive *receiver, command_t command, uint32_t received)
{
    LockboxEvent *msg = Q_NEW(LockboxEvent, COMMAND_SIG);
    msg->command = command;
    msg->time = received;
    QACTIVE_POST(receiver, &msg->super, 0);
}
void lockbox_start(void)
{
    QF_init();
    perf_start();
    serial_start();
    bool adc = board_io_start();
    extern void lockbox_adc_configured(bool ready);
    lockbox_adc_configured(adc);
    QF_poolInit(event_pool,sizeof(event_pool),sizeof(event_pool[0]));
    QActive_ctor(&watch, Q_STATE_CAST(watch_initial));
    QActive_ctor(&panel, Q_STATE_CAST(panel_initial));
    QActive_ctor(&inputs, Q_STATE_CAST(inputs_initial));
    QTimeEvt_ctorX(&watch_timer,&watch,BUTTON_SIG,0);
    QTimeEvt_ctorX(&service_timer,&panel,SERVICE_SIG,0);
    QTimeEvt_ctorX(&scan_timer,&inputs,SCAN_SIG,0);
    QTimeEvt_ctorX(&io_timer,&inputs,IO_STEP_SIG,0);
    QActive_setAttr(&panel,TASK_NAME_ATTR,"Journal");
    QActive_setAttr(&watch,TASK_NAME_ATTR,"Guard");
    QActive_setAttr(&inputs,TASK_NAME_ATTR,"Sampler");
    QActive_start(&panel,1,panel_queue,Q_DIM(panel_queue),panel_stack,sizeof(panel_stack),0);
    QActive_start(&watch,3,watch_queue,Q_DIM(watch_queue),watch_stack,sizeof(watch_stack),0);
    QActive_start(&inputs,4,inputs_queue,Q_DIM(inputs_queue),inputs_stack,sizeof(inputs_stack),0);
    lb_mode_task = watch.thread;
}
void QF_onStartup(void) { board_edges_start(); running=true; }
void QF_onCleanup(void) {}
void lockbox_rtos_start(void) { (void)QF_run(); }
void lockbox_poll(void) {}
Q_NORETURN Q_onError(char const * const module, int_t const id)
{
    /* A halted scheduler cannot drain the normal IRQ queue. */
    __disable_irq();
    char digits[11];
    unsigned n=0, number=(unsigned)id;
    do { digits[n++]=(char)('0'+number%10); number/=10; } while(number);
    const char *parts[]={"LB QERROR ",module," "};
    for(unsigned i=0;i<3;++i) for(const char *p=parts[i];*p;++p) {
        while(!(USART2->ISR & USART_ISR_TXE_TXFNF)) {}
        USART2->TDR=(uint8_t)*p;
    }
    while(n) { while(!(USART2->ISR & USART_ISR_TXE_TXFNF)) {} USART2->TDR=(uint8_t)digits[--n]; }
    while(!(USART2->ISR & USART_ISR_TXE_TXFNF)) {}
    USART2->TDR='\n';
    for (;;) {}
}
