#include "lockbox_ao.h"
#include "serial.h"
static QState waiting(QActive *me,QEvt const *e)
{
    if (e->sig==SERVICE_SIG) { serial_line("LB PORT tick=1\r\n"); lockbox_qstat(); return Q_HANDLED(); }
    return Q_SUPER(&QHsm_top);
}
void lockbox_adc_configured(bool ready) { (void)ready; }
QState watch_initial(QActive *me,QEvt const *e) { (void)e; return Q_TRAN(&waiting); }
QState inputs_initial(QActive *me,QEvt const *e) { (void)e; return Q_TRAN(&waiting); }
QState panel_initial(QActive *me,QEvt const *e)
{
    (void)e; QTimeEvt_armX(&service_timer,500,500); return Q_TRAN(&waiting);
}
