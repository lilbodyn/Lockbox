#include "lockbox_ao.h"
#include "board_io.h"
#include "perf.h"

static guard_t locker;
static bool button, marker;
static QState guard_root(QActive *me,QEvt const *e);
static QState inactive(QActive *me,QEvt const *e);
static QState monitoring(QActive *me,QEvt const *e);
static void note(void *ignored,guard_event_t const *event)
{
    (void)ignored;
    LockboxEvent *msg=Q_NEW(LockboxEvent,EVENT_SIG);
    msg->event=*event;
    bool motion=event->type==EV_MOTION_ON || event->type==EV_MOTION_OFF;
    uint32_t edge=button || motion?board_edge(motion?1:0):0;
    msg->time=edge; msg->extra=perf_now();
    if(edge) { marker=!marker; perf_probe(2,marker); }
    QACTIVE_POST(&panel,&msg->super,0);
}
static void snapshot(void)
{
    LockboxEvent *msg=Q_NEW(LockboxEvent,STATUS_SIG);
    msg->event.mode=locker.mode;
    msg->event.causes=locker.causes;
    msg->event.readings=locker.current;
    msg->event.seq=locker.journal_count;
    msg->extra=locker.overwritten;
    msg->time=perf_ms();
    QACTIVE_POST(&panel,&msg->super,0);
}
QState watch_initial(QActive *me,QEvt const *e)
{
    (void)e; guard_init(&locker,board_button_pressed(),perf_ms());
    locker.on_event=note;
    QTimeEvt_armX(&watch_timer,1,1);
    return Q_TRAN(&inactive);
}
static QState guard_root(QActive *me,QEvt const *e)
{
    bool was_off=locker.mode==GUARD_OFF;
    switch(e->sig) {
    case EDGE_SIG: case BUTTON_SIG:
        button=true; guard_button(&locker,board_button_pressed(),perf_ms()); button=false;
        break;
    case READING_SIG:
        guard_observe(&locker,((LockboxEvent const *)e)->event.readings,perf_ms());
        break;
    case REPORT_SIG: snapshot(); return Q_HANDLED();
    case COMMAND_SIG: {
        LockboxEvent const *msg=(LockboxEvent const *)e;
        if(msg->command==CMD_ARM) guard_arm(&locker,perf_ms());
        else if(msg->command==CMD_DISARM) guard_disarm(&locker,perf_ms());
        else if(msg->command==CMD_STATUS) snapshot();
        lockbox_send_command(&panel,msg->command,msg->time);
        break;
    }
    default: return Q_SUPER(&QHsm_top);
    }
    board_alarm(locker.causes!=0);
    if(was_off && locker.mode!=GUARD_OFF) return Q_TRAN(&monitoring);
    if(!was_off && locker.mode==GUARD_OFF) return Q_TRAN(&inactive);
    return Q_HANDLED();
}
static QState inactive(QActive *me,QEvt const *e)
{
    (void)e;
    return Q_SUPER(&guard_root);
}
static QState monitoring(QActive *me,QEvt const *e)
{
    (void)e;
    return Q_SUPER(&guard_root);
}
