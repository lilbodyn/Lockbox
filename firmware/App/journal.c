#include "lockbox_ao.h"
#include "archive.h"
#include "analog.h"
#include "serial.h"
#include "board_pins.h"
#include "perf.h"

extern archive_media_t board_archive_media(void);
extern bool lockbox_flash_pending(void);
extern void lb_rtos_report(void);
static archive_t archive;
static command_input_t parser;
static guard_event_t recent[JOURNAL_CAPACITY], copy[JOURNAL_CAPACITY];
static unsigned head, count, cursor, limit;
static uint32_t overwritten, ticket_limit, next_status, rx_errors;
static bool history;
static QState receiving(QActive *me,QEvt const *e);
static QState exporting(QActive *me,QEvt const *e);
static QState console(QActive *me,QEvt const *e);
static void print_record(const char *label, guard_event_t const *ev)
{
    observation_t const *v=&ev->readings;
    serial_line("LB %s seq=%lu ms=%lu type=%s mode=%s cause=%u adc=%u ax=%ld ay=%ld az=%ld pir=%u imu_ok=%u adc_ok=%u\r\n",
        label,(unsigned long)ev->seq,(unsigned long)ev->ms,guard_event_name(ev->type),
        guard_mode_name(ev->mode),ev->causes,v->adc,(long)v->accel.x,(long)v->accel.y,
        (long)v->accel.z,v->pir,v->imu_ok,v->adc_ok);
}
static void persist(void)
{
    serial_line("LB PERSIST ticket=%lu boot=%lu pending=%u lost=%lu failures=%lu failed=%u recovered=%lu corrupt=%lu slot=%u phase=%u\r\n",
        (unsigned long)archive.ticket,(unsigned long)archive.boot,archive.count,
        (unsigned long)archive.lost,(unsigned long)archive.failures,archive.failed,
        (unsigned long)archive.accepted,(unsigned long)archive.corrupt,archive.slot,archive.phase);
}
static void done(command_t command,uint32_t received)
{
    uint32_t t=perf_now();
    perf_add(PERF_COMMAND_LATENCY,t-received);
    serial_line("LB COMMAND id=%u rx_us=%lu done_us=%lu latency_us=%lu\r\n",command,
        (unsigned long)received,(unsigned long)t,(unsigned long)(t-received));
}
static void help(void)
{
    serial_line("LB HELP status|arm|disarm|probe|nack|journal|help|imu 68|imu 69|stats|stats reset|persist|history|sample 20/10/5/2/1|TASKS|STACK|QSTAT; LF\r\n");
}
static bool command_line(command_t op,uint32_t received)
{
    switch(op) {
    case CMD_STATUS: case CMD_ARM: case CMD_DISARM:
        lockbox_send_command(&watch,op,received); return false;
    case CMD_PROBE: case CMD_NACK: case CMD_IMU68: case CMD_IMU69:
    case CMD_SAMPLE20: case CMD_SAMPLE10: case CMD_SAMPLE5: case CMD_SAMPLE2: case CMD_SAMPLE1:
        lockbox_send_command(&inputs,op,received); return false;
    case CMD_JOURNAL:
        serial_line("LB JOURNAL count=%u overwritten=%lu\r\n",count,(unsigned long)overwritten);
        for(unsigned i=0;i<count;++i) copy[i]=recent[(head+JOURNAL_CAPACITY-count+i)%JOURNAL_CAPACITY];
        cursor=0; limit=count; history=false; break;
    case CMD_HISTORY:
        cursor=0; limit=ARCHIVE_SLOTS; history=true; ticket_limit=archive.ticket;
        serial_line("LB HISTORY max_ticket=%lu physical_order=1\r\n",(unsigned long)ticket_limit);break;
    case CMD_HELP: help(); break;
    case CMD_STATS: perf_report(); lb_rtos_report(); lockbox_qstat(); persist(); break;
    case CMD_RESET_STATS: perf_reset(); serial_line("LB STATS reset=1\r\n"); break;
    case CMD_PERSIST: persist(); break;
    case CMD_QSTAT: lockbox_qstat(); break;
    case CMD_TASKS: case CMD_STACK: lb_rtos_report(); break;
    default: serial_line("LB COMMAND result=INVALID\r\n"); break;
    }
    done(op,received); return op==CMD_HISTORY || op==CMD_JOURNAL;
}
static bool receive(void)
{
    char c;
    bool start_export=false;
    for(unsigned n=0;n<32 && serial_receive(&c);++n) {
        uint32_t losses=serial_received_errors();
        if(losses!=rx_errors) { rx_errors=losses; parser.overflow=true; }
        command_t op=command_feed(&parser,c);
        if(op!=CMD_NONE && command_line(op,serial_received_at())) start_export=true;
    }
    return start_export;
}
QState panel_initial(QActive *me,QEvt const *e)
{
    (void)e; archive_open(&archive,board_archive_media());
    archive.media_pending=lockbox_flash_pending;
    /* The initial transition runs on MSP before the task exists. Queue the
       banner first so formatting and startup status use Journal's own stack. */
    static QEvt const boot = QEVT_INITIALIZER(BOOT_REPORT_SIG);
    QACTIVE_POST(me, &boot, 0);
    next_status=perf_ms()+500;
    /* Keep the release periodic even after a long command. At the nominal
       tick, the observed 97 ms command burst generates at most 20 releases. */
    uint32_t service_ticks = (5U * LB_TICK_HZ + 999U) / 1000U;
    QTimeEvt_armX(&service_timer, service_ticks, service_ticks);
    return Q_TRAN(&receiving);
}
static QState console(QActive *me,QEvt const *e)
{
    LockboxEvent const *msg=(LockboxEvent const *)e;
    switch(e->sig) {
    case BOOT_REPORT_SIG:
        serial_line("LB BOOT project=Lockbox lab=5 mode=OFF\r\n");
        persist();
        return Q_HANDLED();
    case SERVICE_SIG:
        if((int32_t)(perf_ms()-next_status)>=0) {
            next_status+=500;
            HAL_GPIO_TogglePin(Led_GPIO_Port,Led_Pin);
            static QEvt const request=QEVT_INITIALIZER(REPORT_SIG);
            QACTIVE_POST(&watch,&request,0);
        }
        if(archive.count && !archive.failed) {
            perf_probe(3,1); archive_step(&archive); perf_probe(3,0);
            if(archive.failed) persist();
        }
        /* An IRQ wake may be dropped when the queue is full. */
        /* fall through */
    case UART_SIG:
        if(receive()) return Q_TRAN(&exporting);
        return Q_HANDLED();
    case SELFTEST_SIG: {
        observation_t const *v=&msg->event.readings;
        serial_line("LB SELFTEST device=MPU6050 addr=0x68 expected_id=0x68 result=%s sample_ok=%u\r\n",mpu6050_result_name(msg->extra),v->imu_ok);
        serial_line("LB SELFTEST device=LDR result=%s adc=%u\r\n",v->adc_ok?"READABLE":"ERROR",v->adc);
        serial_line("LB SELFTEST device=PIR result=READABLE level=%u\r\n",v->pir);
        serial_line("LB STARTUP first_imu_us=%lu first_adc_us=%lu valid_imu=%u valid_adc=%u\r\n",(unsigned long)msg->time*1000,(unsigned long)msg->time*1000,v->imu_ok,v->adc_ok);
        serial_line("LB READY sample_ms=20 heartbeat_ms=500 debounce_ms=30 calibration_samples=25\r\n"); break;
    }
    case EVENT_SIG:
        recent[head]=msg->event; head=(head+1)%JOURNAL_CAPACITY;
        if(count<JOURNAL_CAPACITY) ++count; else ++overwritten;
        archive_enqueue(&archive,&msg->event);
        print_record("EVENT",&msg->event);
        if(msg->time) serial_line("LB LATENCY name=%s event_us=%lu response_us=%lu latency_us=%lu resolution_us=1000\r\n",
          (msg->event.type==EV_MOTION_ON || msg->event.type==EV_MOTION_OFF)?"pir":"button",
          (unsigned long)msg->time,(unsigned long)msg->extra,(unsigned long)(msg->extra-msg->time));
        break;
    case STATUS_SIG: {
        observation_t const *v=&msg->event.readings;
        serial_line("LB STATUS ms=%lu mode=%s cause=%u adc=%u mv=%lu ax=%ld ay=%ld az=%ld pir=%u imu_ok=%u adc_ok=%u records=%lu overwritten=%lu dropped=%lu rx_errors=%lu\r\n",
          (unsigned long)msg->time,guard_mode_name(msg->event.mode),msg->event.causes,v->adc,(unsigned long)adc_to_mv(v->adc),(long)v->accel.x,(long)v->accel.y,(long)v->accel.z,v->pir,v->imu_ok,v->adc_ok,(unsigned long)msg->event.seq,(unsigned long)msg->extra,(unsigned long)serial_dropped_lines(),(unsigned long)serial_rx_errors()); break;
    }
    case COMMAND_SIG:
        if(msg->command==CMD_IMU68 || msg->command==CMD_IMU69)
            serial_line("LB DIAG ms=%lu sampling_addr=0x%02x\r\n",(unsigned long)perf_ms(),msg->command==CMD_IMU68?0x68:0x69);
        if(msg->command>=CMD_SAMPLE20 && msg->command<=CMD_SAMPLE1) {
            static const uint16_t us[]={20000,10000,5000,2000,1000};
            serial_line("LB SAMPLE period_us=%u diagnostic=1\r\n",us[msg->command-CMD_SAMPLE20]);
        }
        done(msg->command,msg->time); break;
    case PROBE_SIG:
        serial_line("LB PROBE ms=%lu addr=0x%02x id=0x%02x result=%s raw=%02x,%02x,%02x,%02x,%02x,%02x ax=%ld ay=%ld az=%ld\r\n",
          (unsigned long)perf_ms(),msg->event.causes,msg->id,mpu6050_result_name(msg->extra),
          msg->raw[0],msg->raw[1],msg->raw[2],msg->raw[3],msg->raw[4],msg->raw[5],(long)msg->event.readings.accel.x,(long)msg->event.readings.accel.y,(long)msg->event.readings.accel.z);
        done(msg->command,msg->time); break;
    default: return Q_SUPER(&QHsm_top);
    }
    return Q_HANDLED();
}
static QState receiving(QActive *me,QEvt const *e)
{
    (void)e; return Q_SUPER(&console);
}
static QState exporting(QActive *me,QEvt const *e)
{
    if(e->sig!=SERVICE_SIG) return Q_SUPER(&console);
    if(serial_free()>=400 && cursor<limit) {
        if(history) {
            guard_event_t ev; uint32_t ticket,boot;
            if(archive_read(&archive,cursor,&ev,&ticket,&boot) && ticket<=ticket_limit) {
                serial_line("LB STORED ticket=%lu boot=%lu\r\n",(unsigned long)ticket,(unsigned long)boot);
                print_record("RECORD",&ev);
            }
        } else print_record("RECORD",&copy[cursor]);
        ++cursor;
    }
    QState action=console(me,e);
    if(action==Q_RET_TRAN) return action;
    if(cursor==limit) {
        if(history) serial_line("LB HISTORY end=1 live_scan=1\r\n");
        return Q_TRAN(&receiving);
    }
    return Q_HANDLED();
}
