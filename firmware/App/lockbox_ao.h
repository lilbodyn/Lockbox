#ifndef LOCKBOX_AO_H
#define LOCKBOX_AO_H
#include "qpc.h"
#include "guard.h"
#include "commands.h"

enum LockboxSignal {
    BUTTON_SIG = Q_USER_SIG, SCAN_SIG, SERVICE_SIG, UART_SIG, EDGE_SIG,
    READING_SIG, COMMAND_SIG, EVENT_SIG, STATUS_SIG, REPORT_SIG, RECORD_SIG,
    PROBE_SIG, SELFTEST_SIG, IO_STEP_SIG, CHANGE_PERIOD_SIG, BOOT_REPORT_SIG
};
typedef struct {
    QEvt super;
    guard_event_t event;
    uint32_t time, extra;
    command_t command;
    uint8_t raw[6],id;
} LockboxEvent;

extern QActive watch, panel, inputs;
extern QTimeEvt watch_timer, service_timer, scan_timer, io_timer;
extern uint32_t input_overruns;
QState watch_initial(QActive *me, QEvt const *e);
QState panel_initial(QActive *me, QEvt const *e);
QState inputs_initial(QActive *me, QEvt const *e);
void lockbox_qstat(void);
void lockbox_send_command(QActive *receiver, command_t command, uint32_t received);
#endif
