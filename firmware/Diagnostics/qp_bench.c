/* Isolated QP/C timing target. No diagnostic handler is linked into Lockbox. */
#include "board_io.h"
#include "main.h"
#include "perf.h"
#include "qpc.h"
#include "rtos_support.h"
#include "semphr.h"
#include "serial.h"
#include <stdio.h>

enum {
  START = Q_USER_SIG,
  ACQUIRE,
  MEDIUM_WORK,
  READ_BUS,
  REPLY,
  LOGGER_READ,
  NEXT,
  DRAIN,
  SELF,
  WAKE_LOWER,
  TIMEOUT,
  LATE_REPLY,
  ALERT,
  STEP,
  BEGIN_NEXT
};
static QActive logger, middle, bus, client;
static QEvtPtr logger_q[8], middle_q[8], bus_q[8], client_q[16];
#ifndef LB_BENCH_MIDDLE_WORDS
#define LB_BENCH_MIDDLE_WORDS 160U
#endif
static StackType_t logger_s[400], middle_s[LB_BENCH_MIDDLE_WORDS], bus_s[256],
    client_s[384];
static uint32_t middle_min_free;
static QTimeEvt start_timer, late_timer, deadline_timer, poll_timer,
    completion_timer;
static StaticSemaphore_t mutex_memory;
static SemaphoreHandle_t mutex;
static QF_MPOOL_EL(QEvt) event_pool[1];
static volatile bool inject_burst, alarm_armed;
static volatile unsigned alarm_ticks;
static volatile uint32_t alert_issued;
static uint32_t log_started, log_finished, alert_received;
static unsigned peak_while_busy;
static unsigned slices_done;
static QEvt const ev_alarm = QEVT_INITIALIZER(ALERT),
                  ev_step = QEVT_INITIALIZER(STEP);
static unsigned next_completed;
static unsigned isr_accepted, isr_first, isr_second;
static unsigned trial, reads_ok, observed, consumed, starve_count, lower_runs;
static uint32_t request_at, acquired_at, response_at, busy_start;
static uint32_t minimum = UINT32_MAX, maximum, total, wait_max;
static register_bus_t io;
static unsigned last_id;
static bus_result_t read_result;
static QEvt const ev_request = QEVT_INITIALIZER(ACQUIRE),
                  ev_medium = QEVT_INITIALIZER(MEDIUM_WORK),
                  ev_bus = QEVT_INITIALIZER(READ_BUS),
                  ev_logger_read = QEVT_INITIALIZER(LOGGER_READ),
                  ev_reply = QEVT_INITIALIZER(REPLY),
                  ev_next = QEVT_INITIALIZER(NEXT),
                  ev_drain = QEVT_INITIALIZER(DRAIN),
                  ev_self = QEVT_INITIALIZER(SELF),
                  ev_lower = QEVT_INITIALIZER(WAKE_LOWER);

static void fixed_work(unsigned n) {
  for (volatile unsigned i = 0; i < n; ++i)
    __asm volatile("nop");
}
static void transaction(void) {
  uint8_t id = 0;
  read_result = io.read(io.context, 0x68, 0x75, &id, 1);
  last_id = id;
}
static void record_result(void) {
  response_at = lb_rtos_clock();
  uint32_t elapsed = response_at - request_at, wait = acquired_at - request_at;
  if (elapsed < minimum)
    minimum = elapsed;
  if (elapsed > maximum)
    maximum = elapsed;
  if (wait > wait_max)
    wait_max = wait;
  total += elapsed;
  if (read_result == BUS_OK && last_id == 0x68)
    ++reads_ok;
  perf_probe(1, 0);
  QACTIVE_POST(&logger, &ev_next, 0);
}
static QState logger_run(QActive *me, QEvt const *e) {
  switch (e->sig) {
  case START:
    if (LB_QP_BENCH >= 10 && LB_QP_BENCH <= 13) {
      log_started = lb_rtos_clock();
      slices_done = 0;
      alarm_ticks = 0;
      alarm_armed = true;
      perf_probe(3, 1);
      if (LB_QP_BENCH == 10 || LB_QP_BENCH == 12) {
        while ((int32_t)(lb_rtos_clock() - log_started) < 30000) {
          if (LB_QP_BENCH == 10)
            vTaskDelay(1);
        }
        peak_while_busy = uxQueueMessagesWaiting(me->eQueue);
        log_finished = lb_rtos_clock();
        perf_probe(3, 0);
        QACTIVE_POST(me, &ev_next, 0);
      } else if (LB_QP_BENCH == 11)
        QTimeEvt_armX(&poll_timer, 1, 1);
      else
        QTimeEvt_armX(&poll_timer, 1, 0);
      return Q_HANDLED();
    }
    if (LB_QP_BENCH == 15) {
      QACTIVE_POST(&middle, &ev_medium, 0);
      return Q_HANDLED();
    }
    if (LB_QP_BENCH == 14) {
      /* Inject a changed guard word inside a dedicated stack. All writes
         stay within its static allocation; no stack excursion is needed. */
      middle_s[0] = 0;
      QACTIVE_POST(&middle, &ev_medium, 0);
      return Q_HANDLED();
    }
    if (LB_QP_BENCH <= 2) {
      if (LB_QP_BENCH == 1) {
        xSemaphoreTake(mutex, portMAX_DELAY);
        transaction();
      } else {
        QACTIVE_POST(&bus, &ev_logger_read, 0);
      }
      /* Admit both competitors at one scheduling boundary. */
      vTaskSuspendAll();
      QACTIVE_POST(&middle, &ev_medium, 0);
      QACTIVE_POST(&client, &ev_request, 0);
      (void)xTaskResumeAll();
      perf_probe(3, 1);
      fixed_work(20000);
      perf_probe(3, 0);
      if (LB_QP_BENCH == 1)
        xSemaphoreGive(mutex);
    } else
      QACTIVE_POST(&client, &ev_request, 0);
    return Q_HANDLED();
  case STEP: {
    unsigned pending = uxQueueMessagesWaiting(me->eQueue);
    if (pending > peak_while_busy)
      peak_while_busy = pending;
    if (LB_QP_BENCH == 13) {
      uint32_t part = lb_rtos_clock();
      while ((int32_t)(lb_rtos_clock() - part) < 1000) {
      }
      ++slices_done;
    }
    if (LB_QP_BENCH == 13 ? slices_done < 30 : (int32_t)(lb_rtos_clock() - log_started) < 30000) {
      if (LB_QP_BENCH == 13)
        QTimeEvt_armX(&poll_timer, 1, 0);
    } else {
      if (LB_QP_BENCH == 11)
        QTimeEvt_disarm(&poll_timer);
      log_finished = lb_rtos_clock();
      perf_probe(3, 0);
      QACTIVE_POST(me, &ev_next, 0);
    }
    return Q_HANDLED();
  }
  case ALERT:
    alert_received = lb_rtos_clock();
    perf_probe(2, 1);
    return Q_HANDLED();
  case WAKE_LOWER:
    ++lower_runs;
    return Q_HANDLED();
  case NEXT:
    if (LB_QP_BENCH == 15) {
      serial_line("LB BENCH END declared_words=%u free_words=%lu\r\n",
                  LB_BENCH_MIDDLE_WORDS, (unsigned long)middle_min_free);
      return Q_HANDLED();
    }
    if (LB_QP_BENCH >= 10 && LB_QP_BENCH <= 13) {
      ++trial;
      serial_line("LB RTC trial=%u start=%lu finish=%lu alert=%lu handled=%lu "
                  "pending=%u\r\n",
                  trial, (unsigned long)log_started,
                  (unsigned long)log_finished, (unsigned long)alert_issued,
                  (unsigned long)alert_received, peak_while_busy);
      perf_probe(2, 0);
      peak_while_busy = 0;
      if (trial < 30)
        QTimeEvt_armX(&start_timer, 15, 0);
      else
        serial_line("LB BENCH END case=%u n=%u\r\n", LB_QP_BENCH, trial);
      return Q_HANDLED();
    }
    if (LB_QP_BENCH == 6) {
      ++trial;
      if (trial < 30)
        QTimeEvt_armX(&start_timer, 15, 0);
      else
        serial_line(
            "LB BENCH END case=6 n=%u late_ignored=%u second_completed=%u\r\n",
            trial, observed, next_completed);
      return Q_HANDLED();
    }
    if (LB_QP_BENCH <= 2 || LB_QP_BENCH == 4 || LB_QP_BENCH == 5) {
      ++trial;
      serial_line(
          "LB BENCH trial=%u req=%lu acquired=%lu reply=%lu id=%u code=%u\r\n",
          trial, (unsigned long)request_at, (unsigned long)acquired_at,
          (unsigned long)response_at, last_id, (unsigned)read_result);
      if (trial < 30)
        QTimeEvt_armX(&start_timer, 15, 0);
      else
        serial_line("LB BENCH END case=%u n=%u ok=%u min_us=%lu sum_us=%lu "
                    "max_us=%lu wait_max_us=%lu\r\n",
                    LB_QP_BENCH, trial, reads_ok, (unsigned long)minimum,
                    (unsigned long)total, (unsigned long)maximum,
                    (unsigned long)wait_max);
    } else {
      serial_line(
          "LB BENCH END case=%u drained=%u starve=%u lower=%u ignored=%u\r\n",
          LB_QP_BENCH, consumed, starve_count, lower_runs, observed);
    }
    return Q_HANDLED();
  default:
    return Q_SUPER(&QHsm_top);
  }
}
static QState middle_run(QActive *me, QEvt const *e) {
  if (e->sig == MEDIUM_WORK) {
    fixed_work(80000);
    if (LB_QP_BENCH == 15) {
      vTaskDelay(1);
      middle_min_free = uxTaskGetStackHighWaterMark(NULL);
      QACTIVE_POST(&logger, &ev_next, 0);
    }
    return Q_HANDLED();
  }
  return Q_SUPER(&QHsm_top);
}
static QState bus_run(QActive *me, QEvt const *e) {
  if (e->sig == LOGGER_READ) {
    transaction();
    return Q_HANDLED();
  }
  if (e->sig == READ_BUS) {
    acquired_at = lb_rtos_clock();
    if (LB_QP_BENCH == 4)
      vTaskDelay(pdMS_TO_TICKS(5));
    if (LB_QP_BENCH == 5) {
      uint32_t start = lb_rtos_clock();
      while (lb_rtos_clock() - start < 30000) {
      }
    }
    transaction();
    QACTIVE_POST(&client, &ev_reply, 0);
    return Q_HANDLED();
  }
  return Q_SUPER(&QHsm_top);
}
static QState awaiting(QActive *me, QEvt const *e);
static QState second_request(QActive *me, QEvt const *e);
static QState client_run(QActive *me, QEvt const *e) {
  switch (e->sig) {
  case ACQUIRE:
    request_at = lb_rtos_clock();
    perf_probe(1, 1);
    if (LB_QP_BENCH == 1) {
      xSemaphoreTake(mutex, portMAX_DELAY);
      acquired_at = lb_rtos_clock();
      transaction();
      xSemaphoreGive(mutex);
      record_result();
    } else if (LB_QP_BENCH == 2 || LB_QP_BENCH == 4 || LB_QP_BENCH == 5) {
      QACTIVE_POST(&bus, &ev_bus, 0);
    } else if (LB_QP_BENCH == 3) {
      unsigned accepted = 0;
      for (unsigned i = 0; i < 32; ++i)
        if (QACTIVE_POST_X(me, &ev_drain, 1, 0))
          ++accepted;
      QEvt *a = Q_NEW_X(QEvt, 0, DRAIN);
      QEvt *b = Q_NEW_X(QEvt, 0, DRAIN);
      serial_line("LB BENCH capacity=16 margin=1 offered=32 accepted=%u "
                  "rejected=%u pool_first=%u pool_second=%u\r\n",
                  accepted, 32 - accepted, a != 0, b != 0);
      if (a)
        QF_gc(a);
      if (b)
        QF_gc(b);
      QACTIVE_POST(&logger, &ev_lower, 0);
      busy_start = lb_rtos_clock();
      QACTIVE_POST(me, &ev_self, 0);
    } else if (LB_QP_BENCH == 7 || LB_QP_BENCH == 9) {
      inject_burst = true;
    } else if (LB_QP_BENCH == 8) {
      /* A second mandatory allocation must report a controlled QP error. */
      QEvt *first = Q_NEW(QEvt, DRAIN);
      QEvt *second = Q_NEW(QEvt, DRAIN);
      QF_gc(first);
      QF_gc(second);
    } else if (LB_QP_BENCH == 6) {
      QTimeEvt_armX(&deadline_timer, 4, 0);
      QTimeEvt_armX(&late_timer, 12, 0);
      return Q_TRAN(&awaiting);
    }
    return Q_HANDLED();
  case DRAIN:
    ++consumed;
    if (LB_QP_BENCH == 7 && consumed == isr_accepted) {
      serial_line("LB BENCH ISR offered=32 accepted=%u rejected=%u "
                  "pool_first=%u pool_second=%u\r\n",
                  isr_accepted, 32 - isr_accepted, isr_first, isr_second);
      QACTIVE_POST(&logger, &ev_next, 0);
    }
    return Q_HANDLED();
  case SELF:
    ++starve_count;
    if (lb_rtos_clock() - busy_start < 100000)
      QACTIVE_POST(me, &ev_self, 0);
    else {
      serial_line("LB BENCH high_us=%lu high_steps=%u lower_before_release=%u "
                  "drained=%u\r\n",
                  (unsigned long)(lb_rtos_clock() - busy_start), starve_count,
                  lower_runs, consumed);
      QACTIVE_POST(&logger, &ev_next, 0);
    }
    return Q_HANDLED();
  case REPLY:
    if (LB_QP_BENCH == 4 || LB_QP_BENCH == 5) {
      uint32_t end = lb_rtos_clock();
      serial_line("LB BENCH request_us=%lu handler_us=%lu reply_us=%lu code=%u "
                  "id=%u\r\n",
                  (unsigned long)request_at, (unsigned long)acquired_at,
                  (unsigned long)end, (unsigned)read_result, last_id);
    }
    record_result();
    return Q_HANDLED();
  case BEGIN_NEXT:
    QTimeEvt_armX(&completion_timer, 3, 0);
    return Q_TRAN(&second_request);
  case LATE_REPLY: {
    static QEvt const again = QEVT_INITIALIZER(BEGIN_NEXT);
    ++observed;
    serial_line("LB BENCH state=idle late_ignored_us=%lu\r\n",
                (unsigned long)lb_rtos_clock());
    QACTIVE_POST(me, &again, 0);
    return Q_HANDLED();
  }
  default:
    return Q_SUPER(&QHsm_top);
  }
}
static QState awaiting(QActive *me, QEvt const *e) {
  if (e->sig == TIMEOUT) {
    serial_line("LB BENCH state=awaiting timeout_us=%lu start_us=%lu\r\n",
                (unsigned long)lb_rtos_clock(), (unsigned long)request_at);
    return Q_TRAN(&client_run);
  }
  return Q_SUPER(&QHsm_top);
}
static QState second_request(QActive *me, QEvt const *e) {
  if (e->sig == REPLY) {
    ++next_completed;
    serial_line("LB BENCH state=second completed_us=%lu\r\n",
                (unsigned long)lb_rtos_clock());
    QACTIVE_POST(&logger, &ev_next, 0);
    return Q_TRAN(&client_run);
  }
  return Q_SUPER(&QHsm_top);
}
static QState initial(QActive *me, QEvt const *e) {
  (void)e;
  if (me == &logger) {
    QTimeEvt_armX(&start_timer, 1000, 0);
    return Q_TRAN(&logger_run);
  }
  if (me == &client)
    return Q_TRAN(&client_run);
  if (me == &middle)
    return Q_TRAN(&middle_run);
  return Q_TRAN(&bus_run);
}
void vApplicationGetIdleTaskMemory(StaticTask_t **t, StackType_t **s,
                                   uint32_t *n) {
  static StaticTask_t tcb;
  static StackType_t stk[configMINIMAL_STACK_SIZE];
  *t = &tcb;
  *s = stk;
  *n = configMINIMAL_STACK_SIZE;
}
void vApplicationTickHook(void) {
  BaseType_t woken = pdFALSE;
  QF_TICK_FROM_ISR(&woken, 0);
  if (alarm_armed && ++alarm_ticks == 5U) {
    alarm_armed = false;
    alert_issued = lb_rtos_clock();
    QACTIVE_POST_FROM_ISR(&logger, &ev_alarm, &woken, 0);
  }
  if (inject_burst) {
    inject_burst = false;
    if (LB_QP_BENCH == 7) {
      QEvt *a, *b;
      Q_NEW_X_FROM_ISR(a, QEvt, 0, DRAIN);
      Q_NEW_X_FROM_ISR(b, QEvt, 0, DRAIN);
      isr_first = a != 0;
      isr_second = b != 0;
      if (a)
        QF_gcFromISR(a);
      if (b)
        QF_gcFromISR(b);
      for (unsigned i = 0; i < 32; ++i)
        if (QACTIVE_POST_X_FROM_ISR(&client, &ev_drain, 1, &woken, 0))
          ++isr_accepted;
    } else if (LB_QP_BENCH == 9) {
      for (unsigned i = 0; i < 17; ++i)
        QACTIVE_POST_FROM_ISR(&client, &ev_drain, &woken, 0);
    }
  }
  portYIELD_FROM_ISR(woken);
}
void lb_rtos_edge_isr(void) {}
void lb_rtos_rx_isr(void) {}
void lockbox_start(void) {
  QF_init();
  perf_start();
  serial_start();
  board_io_start();
  io = board_register_bus();
  mutex = xSemaphoreCreateMutexStatic(&mutex_memory);
  QF_poolInit(event_pool, sizeof event_pool, sizeof event_pool[0]);
  QActive_ctor(&logger, Q_STATE_CAST(initial));
  QActive_ctor(&middle, Q_STATE_CAST(initial));
  QActive_ctor(&bus, Q_STATE_CAST(initial));
  QActive_ctor(&client, Q_STATE_CAST(initial));
  QTimeEvt_ctorX(&start_timer, &logger, START, 0);
  QTimeEvt_ctorX(&late_timer, &client, LATE_REPLY, 0);
  QTimeEvt_ctorX(&deadline_timer, &client, TIMEOUT, 0);
  QTimeEvt_ctorX(&poll_timer, &logger, STEP, 0);
  QTimeEvt_ctorX(&completion_timer, &client, REPLY, 0);
  QActive_start(&logger, 1, logger_q, Q_DIM(logger_q), logger_s,
                sizeof logger_s, 0);
  QActive_start(&middle, 2, middle_q, Q_DIM(middle_q), middle_s,
                sizeof middle_s, 0);
  QActive_start(&bus, 3, bus_q, Q_DIM(bus_q), bus_s, sizeof bus_s, 0);
  QActive_start(&client, 4, client_q, Q_DIM(client_q), client_s,
                sizeof client_s, 0);
}
void QF_onStartup(void) {
  serial_line("LB BENCH BEGIN case=%u hz=%u\r\n", LB_QP_BENCH, LB_TICK_HZ);
}
void QF_onCleanup(void) {}
void lockbox_rtos_start(void) { (void)QF_run(); }
void lockbox_poll(void) {}
Q_NORETURN Q_onError(char const *const module, int_t const id) {
  __disable_irq();
  char line[64];
  int size =
      snprintf(line, sizeof line, "LB QERROR %s %d\r\n", module, (int)id);
  for (int i = 0; i < size && i < (int)sizeof(line) - 1; ++i) {
    while (!(USART2->ISR & USART_ISR_TXE_TXFNF)) {
    }
    USART2->TDR = (uint8_t)line[i];
  }
  for (;;) {
  }
}
