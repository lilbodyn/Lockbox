#include "lockbox_ao.h"
#include "board_pins.h"
#include "board_io.h"
#include "perf.h"
#include <string.h>

/* Each invocation checks one peripheral flag or transfers one byte. */
typedef enum { SELECT_REG, RECEIVE, CONFIGURE, ADC_ONLY } Transfer;
static const uint8_t setup[][2] = {{0x6b,0},{0x1a,3},{0x19,9},{0x1c,8}};
static uint8_t addr=0x68, target, reg, config_index, data[6], pos, bytes;
/* The I2C interrupt captures bytes between Sampler's 1 ms state steps. */
static volatile uint8_t rx_data[6], rx_count;
void I2C1_IRQHandler(void)
{
    if ((I2C1->ISR & I2C_ISR_RXNE) != 0) {
        uint8_t value = (uint8_t)I2C1->RXDR;
        if (rx_count < sizeof rx_data) {
            rx_data[rx_count] = value;
            ++rx_count;
        }
    }
}
static uint8_t identity;
static Transfer transfer;
static bool adc_enabled, configured, first=true, diagnostic;
static uint32_t deadline, retry_at, began, requested, period_ms=20;
static command_t probe_command;
static observation_t latest;
static QState idle(QActive *me,QEvt const *e);
static QState working(QActive *me,QEvt const *e);
static QState sampler(QActive *me,QEvt const *e);
void lockbox_adc_configured(bool ready)
{
    adc_enabled=ready;
    if (ready) ADC1->CR |= ADC_CR_ADEN;
}
static void phase(Transfer next,uint8_t length)
{
    I2C1->CR1 &= ~I2C_CR1_RXIE;
    transfer=next; pos=0; bytes=length;
    if (next == RECEIVE) {
        rx_count = 0;
        I2C1->CR1 |= I2C_CR1_RXIE;
    }
    I2C1->ICR=I2C_ICR_NACKCF|I2C_ICR_STOPCF|I2C_ICR_BERRCF|I2C_ICR_ARLOCF;
    I2C1->CR2=((uint32_t)target<<1)|((uint32_t)length<<16)|I2C_CR2_AUTOEND|
        I2C_CR2_START|(next==RECEIVE?I2C_CR2_RD_WRN:0);
    deadline=perf_ms()+12;
}
static void publish(uint8_t code)
{
    I2C1->CR1 &= ~I2C_CR1_RXIE;
    uint32_t now=perf_ms();
    latest.pir=board_pir_level();
    latest.adc_ok=adc_enabled && (ADC1->ISR & ADC_ISR_EOC);
    if(latest.adc_ok) latest.adc=(uint16_t)ADC1->DR;
    LB_ADC_MARK_PORT->BRR=LB_ADC_MARK_PIN;
    if(code==MPU_OK) latest.accel=(acceleration_t){mpu6050_to_mg(data[0],data[1]),
        mpu6050_to_mg(data[2],data[3]),mpu6050_to_mg(data[4],data[5])};
    if(diagnostic) {
        LockboxEvent *reply=Q_NEW(LockboxEvent,PROBE_SIG);
        reply->time=requested; reply->command=probe_command; reply->extra=code;
        reply->event.readings=latest; reply->event.causes=target;
        memcpy(reply->raw,data,sizeof data); reply->id=identity;
        QACTIVE_POST(&panel,&reply->super,0);
    } else {
        latest.imu_ok=code==MPU_OK;
        if(!latest.imu_ok && configured) { configured=false; retry_at=now+1000; }
        LockboxEvent *reading=Q_NEW(LockboxEvent,READING_SIG);
        reading->event.readings=latest; reading->time=began;
        QACTIVE_POST(&watch,&reading->super,0);
        if(first) {
            LockboxEvent *boot=Q_NEW(LockboxEvent,SELFTEST_SIG);
            boot->event.readings=latest; boot->time=now; boot->extra=code;
            QACTIVE_POST(&panel,&boot->super,0); first=false;
        }
    }
    perf_probe(1,0);
}
static void start_adc(void)
{
    if(adc_enabled && (ADC1->ISR & ADC_ISR_ADRDY)) {
        LB_ADC_MARK_PORT->BSRR=LB_ADC_MARK_PIN;
        ADC1->CR |= ADC_CR_ADSTART;
    }
}
static void begin(bool probe)
{
    began=perf_ms(); diagnostic=probe;
    target=probe && probe_command==CMD_NACK?0x69:addr;
    reg=(configured && !probe)?0x3b:0x75;
    identity=0; memset(data,0,sizeof data);
    start_adc();
    perf_probe(1,1); phase(SELECT_REG,1);
}
/* Returns -1 while the transfer remains active. */
static int progress(void)
{
    uint32_t flags=I2C1->ISR;
    if(flags & I2C_ISR_NACKF) return MPU_NACK;
    if(flags & (I2C_ISR_ARLO|I2C_ISR_BERR)) return MPU_BUS_ERROR;
    if((int32_t)(perf_ms()-deadline)>=0) return MPU_TIMEOUT;
    if (transfer == RECEIVE) {
        if (rx_count < bytes) return -1;
        I2C1->CR1 &= ~I2C_CR1_RXIE;
        for (unsigned i = 0; i < bytes; ++i) data[i] = rx_data[i];
    } else if(pos<bytes) {
        if(flags&I2C_ISR_TXIS) {
            I2C1->TXDR=transfer==CONFIGURE?setup[config_index][pos]:reg;
            ++pos;
        }
        return -1;
    }
    if(!(flags&I2C_ISR_STOPF)) return -1;
    if(transfer==SELECT_REG) { phase(RECEIVE,reg==0x75?1:6); return -1; }
    if(transfer==CONFIGURE) {
        if(++config_index<Q_DIM(setup)) phase(CONFIGURE,2);
        else { configured=true; reg=0x3b; phase(SELECT_REG,1); }
        return -1;
    }
    if(reg==0x75) {
        identity=data[0]; if(identity!=0x68) return MPU_WRONG_ID;
        if(diagnostic) { reg=0x3b; phase(SELECT_REG,1); }
        else { config_index=0; phase(CONFIGURE,2); }
        return -1;
    }
    return MPU_OK;
}
QState inputs_initial(QActive *me,QEvt const *e)
{
    (void)e;
    HAL_NVIC_SetPriority(I2C1_IRQn, 0, 0);
    HAL_NVIC_EnableIRQ(I2C1_IRQn);
    QTimeEvt_armX(&scan_timer,1,period_ms/(1000/LB_TICK_HZ));
    return Q_TRAN(&idle);
}
static QState sampler(QActive *me,QEvt const *e)
{
    if(e->sig==COMMAND_SIG) {
        LockboxEvent const *msg=(LockboxEvent const *)e;
        switch(msg->command) {
        case CMD_IMU68: case CMD_IMU69:
            addr=msg->command==CMD_IMU68?0x68:0x69; configured=false; retry_at=0; break;
        case CMD_SAMPLE20: case CMD_SAMPLE10: case CMD_SAMPLE5: case CMD_SAMPLE2: case CMD_SAMPLE1: {
            static const uint8_t ms[]={20,10,5,2,1};
            period_ms=ms[msg->command-CMD_SAMPLE20];
            uint32_t ticks=(period_ms*LB_TICK_HZ+999)/1000;
            QTimeEvt_disarm(&scan_timer); QTimeEvt_armX(&scan_timer,ticks,ticks); break;
        }
        default: return Q_HANDLED();
        }
        lockbox_send_command(&panel,msg->command,msg->time);
        return Q_HANDLED();
    }
    return Q_SUPER(&QHsm_top);
}
static QState idle(QActive *me,QEvt const *e)
{
    bool probe=false;
    if(e->sig==COMMAND_SIG) {
        LockboxEvent const *msg=(LockboxEvent const *)e;
        if(msg->command!=CMD_PROBE && msg->command!=CMD_NACK) return Q_SUPER(&sampler);
        probe=true; requested=msg->time; probe_command=msg->command;
    } else if(e->sig!=SCAN_SIG) return Q_SUPER(&sampler);
    if(!probe && !configured && (int32_t)(perf_ms()-retry_at)<0) {
        /* The independent ADC/PIR continue to acquire on scheduled releases. */
        diagnostic=false;
        began=perf_ms();
        transfer=ADC_ONLY;
        deadline=began+2;
        perf_probe(1,1);
        start_adc();
        return Q_TRAN(&working);
    }
    if(!probe && !configured) retry_at=perf_ms()+1000;
    begin(probe); return Q_TRAN(&working);
}
static QState working(QActive *me,QEvt const *e)
{
    if(e->sig==Q_ENTRY_SIG) { QTimeEvt_armX(&io_timer,1,1); return Q_HANDLED(); }
    if(e->sig==Q_EXIT_SIG) { QTimeEvt_disarm(&io_timer); return Q_HANDLED(); }
    if(e->sig==SCAN_SIG) { ++input_overruns; return Q_HANDLED(); }
    if(e->sig==COMMAND_SIG) {
        LockboxEvent const *msg=(LockboxEvent const *)e;
        if(msg->command==CMD_PROBE || msg->command==CMD_NACK) {
            LockboxEvent *r=Q_NEW(LockboxEvent,PROBE_SIG);
            r->time=msg->time; r->command=msg->command; r->extra=MPU_BUS_ERROR;
            r->event.readings=(observation_t){0}; r->event.causes=msg->command==CMD_NACK?0x69:addr;
            r->id=0; memset(r->raw,0,sizeof r->raw);
            QACTIVE_POST(&panel,&r->super,0); return Q_HANDLED();
        }
        if(msg->command==CMD_IMU68 || msg->command==CMD_IMU69) {
            I2C1->CR2|=I2C_CR2_STOP;
            publish(MPU_BUS_ERROR); (void)sampler(me,e); return Q_TRAN(&idle);
        }
    }
    if(e->sig!=IO_STEP_SIG) return Q_SUPER(&sampler);
    if(transfer==ADC_ONLY) {
        if(adc_enabled && !(ADC1->ISR & ADC_ISR_EOC) &&
           (int32_t)(perf_ms()-deadline)<0) return Q_HANDLED();
        publish(MPU_NACK);
        return Q_TRAN(&idle);
    }
    int result=progress();
    if(result<0) return Q_HANDLED();
    if(result!=MPU_OK) I2C1->CR2|=I2C_CR2_STOP;
    publish((uint8_t)result); return Q_TRAN(&idle);
}
