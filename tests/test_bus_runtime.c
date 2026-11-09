/* Actual sample_task + Board register adapter + MPU/Guard, fake peripheral.
 * Synthetic time and mutexes are NOT FreeRTOS/Wokwi/hardware measurements. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../firmware/Board/runtime.c"

enum fault { HEALTHY, NACK, BUSERR, ARLO, BURST_RX_TIMEOUT, BURST_STOP_TIMEOUT,
             POINTER_TX_TIMEOUT, POINTER_STOP_TIMEOUT };
static struct {
    uint64_t us, ready_at;
    uint32_t cr2;
    uint8_t registers[128], pointer, requested_reg;
    unsigned length, position, transfers, aborts, read_bursts;
    unsigned starts, fault_events, recovered_events, rejected_events;
    uint32_t retry_at[16];
    unsigned retry_count;
    unsigned take_bus, give_bus, take_state_count, give_state_count;
    unsigned pause_us;
    bool reading, active, pause_done, bus_held, state_held;
    enum fault fault;
} model;

uint32_t perf_now(void) { ++model.us; return (uint32_t)(model.us / 1000) * 1000U; }
uint32_t perf_ms(void) { return (uint32_t)(model.us / 1000); }
uint32_t fake_systick_val(void) { ++model.us; return 47999U-(uint32_t)(model.us%1000)*48U; }
uint32_t fake_systick_load(void) { return 47999; }
uint32_t fake_read_cr2(void) { return model.cr2; }
void fake_write_icr(uint32_t bits)
{
    assert(bits==(I2C_ICR_NACKCF|I2C_ICR_STOPCF|I2C_ICR_BERRCF|I2C_ICR_ARLOCF));
}
void fake_register_request(uint8_t address,uint8_t reg,size_t length)
{
    assert(address==0x68 && length>0);model.requested_reg=reg;
}
void fake_write_cr2(uint32_t bits)
{
    model.cr2=bits;
    if (bits & I2C_CR2_STOP) { ++model.aborts; model.active=false; }
    if (bits & I2C_CR2_START) {
        ++model.transfers; model.active=true;
        model.reading=(bits & I2C_CR2_RD_WRN)!=0;
        model.length=(bits>>16)&255; model.position=0;
        model.ready_at=model.us+90;
        if(model.reading && model.length==6) ++model.read_bursts;
    }
    if (!bits) model.active=false;
}
uint32_t fake_read_isr(void)
{
    ++model.us;
    if(!model.active) return 0;
    if(model.fault==NACK) return I2C_ISR_NACKF;
    if(model.fault==BUSERR) return I2C_ISR_BERR;
    if(model.fault==ARLO) return I2C_ISR_ARLO;
    if(!model.reading && model.requested_reg==0x3b) {
        if(model.fault==POINTER_TX_TIMEOUT && model.position==0) return 0;
        if(model.fault==POINTER_STOP_TIMEOUT && model.position==model.length) return 0;
    }
    if(model.reading && model.length==6) {
        if(!model.pause_done && model.pause_us) {
            model.us+=model.pause_us; model.pause_done=true;
        }
        if(model.fault==BURST_RX_TIMEOUT) return 0;
        if(model.fault==BURST_STOP_TIMEOUT && model.position==model.length) return 0;
    }
    if(model.us<model.ready_at) return 0;
    if(model.position==model.length) return I2C_ISR_STOPF;
    return model.reading ? I2C_ISR_RXNE : I2C_ISR_TXIS;
}
uint32_t fake_read_rxdr(void)
{
    assert(model.reading && model.position<model.length);
    uint8_t value=model.registers[model.pointer++];
    ++model.position; model.ready_at=model.us+90;
    return value;
}
void fake_write_txdr(uint32_t value)
{
    assert(!model.reading && model.position<model.length);
    if(model.position==0) {
        model.pointer=(uint8_t)value;
        if(model.pointer==0x75) ++model.starts;
    } else model.registers[model.pointer++]=(uint8_t)value;
    ++model.position; model.ready_at=model.us+90;
}
BaseType_t xSemaphoreTake(SemaphoreHandle_t semaphore, TickType_t timeout)
{
    assert(timeout==portMAX_DELAY);
    if(semaphore==bus_lock) { assert(!model.bus_held && !model.state_held); model.bus_held=true; ++model.take_bus; }
    else { assert(semaphore==state_lock && !model.state_held && !model.bus_held); model.state_held=true; ++model.take_state_count; }
    return pdTRUE;
}
BaseType_t xSemaphoreGive(SemaphoreHandle_t semaphore)
{
    if(semaphore==bus_lock) { assert(model.bus_held); model.bus_held=false; ++model.give_bus; }
    else { assert(semaphore==state_lock && model.state_held); model.state_held=false; ++model.give_state_count; }
    return pdTRUE;
}
HAL_StatusTypeDef HAL_ADC_Start(ADC_HandleTypeDef *a) { (void)a; return HAL_OK; }
HAL_StatusTypeDef HAL_ADC_Stop(ADC_HandleTypeDef *a) { (void)a; return HAL_OK; }
HAL_StatusTypeDef HAL_ADC_PollForConversion(ADC_HandleTypeDef *a,uint32_t timeout) { (void)a; assert(timeout==2); return HAL_OK; }
uint32_t HAL_ADC_GetValue(ADC_HandleTypeDef *a) { (void)a; return 3413; }
GPIO_PinState HAL_GPIO_ReadPin(GPIO_TypeDef *p,uint16_t pin) { (void)p;(void)pin;return GPIO_PIN_RESET; }
void HAL_GPIO_WritePin(GPIO_TypeDef *p,uint16_t pin,GPIO_PinState s) { (void)p;(void)pin;(void)s; }

static void observe(void *context,const guard_event_t *e)
{
    (void)context;
    if(e->type==EV_IMU_FAULT) ++model.fault_events;
    if(e->type==EV_IMU_RECOVERED) ++model.recovered_events;
    if(e->type==EV_ARM_REJECTED) ++model.rejected_events;
}
static void reset_model(void)
{
    memset(&model,0,sizeof model);
    model.registers[0x75]=0x68; model.registers[0x3f]=0x20;
    retry=0; imu_ready=false; adc_ready=true; rtos_live=true;
    state_lock=(void *)1; bus_lock=(void *)2;
    imu=(mpu6050_t){board_register_bus(),0x68};
    guard_init(&guard,false,0); guard.on_event=observe;
    acceleration=(acceleration_t){0}; light=3413;
    /* Observed startup postcondition established through actual MPU driver. */
    uint8_t raw[6]; assert(mpu6050_start(&imu)==MPU_OK);
    assert(mpu6050_read(&imu,&acceleration,raw)==MPU_OK);
    assert(acceleration.z==1000); imu_ready=true;
    guard_observe(&guard,(observation_t){acceleration,light,true,true,false},perf_ms());
}
static void sample_at(uint32_t ms)
{
    if(model.us<(uint64_t)ms*1000) model.us=(uint64_t)ms*1000;
    uint32_t previous_retry=retry;
    sample_task();
    if(retry!=previous_retry) {
        assert(model.retry_count<16);
        model.retry_at[model.retry_count++]=retry;
        if(model.retry_count>1)
            assert(model.retry_at[model.retry_count-1]-model.retry_at[model.retry_count-2]>=1000);
    }
    assert(model.take_bus==model.give_bus && model.take_state_count==model.give_state_count);
}
int main(void)
{
    reset_model(); guard_arm(&guard,perf_ms());
    for(unsigned i=1;i<=5000;++i) sample_at(i*20);
    assert(guard.mode==GUARD_ARMED && model.fault_events==0 && model.rejected_events==0);
    printf("healthy_actual_sample_task releases=5000 faults=%u armed=1\n",model.fault_events);

    reset_model(); model.fault=BURST_RX_TIMEOUT;
    sample_at(40); assert(!guard.current.imu_ok && model.fault_events==1);
    guard_arm(&guard,558);
    for(unsigned ms=60;ms<=3000;ms+=20) sample_at(ms);
    assert(guard.mode==GUARD_OFF && model.rejected_events==1);
    assert(model.starts<=4); /* startup plus one retry per second */
    uint8_t id=0; assert(mpu6050_identify(&imu,&id)==MPU_OK && id==0x68);
    acceleration_t before=acceleration; uint8_t raw[6]; memset(raw,0x5a,sizeof raw);
    assert(mpu6050_read(&imu,&acceleration,raw)==MPU_TIMEOUT);
    assert(memcmp(&before,&acceleration,sizeof before)==0 && raw[0]==0x5a);
    printf("injected_burst_timeout id=%u fault=%u arm_rejected=%u causes=%u retry_identifies=%u\n",id,model.fault_events,model.rejected_events,guard.causes,model.starts);
    unsigned prior=model.starts; model.fault=HEALTHY;
    for(unsigned ms=3020;ms<=4100;ms+=20) sample_at(ms);
    /* A successful identify/setup with a failed burst keeps imu_ready true;
       the next ordinary burst can recover without another initialization. */
    assert(guard.current.imu_ok && model.recovered_events==1 && model.starts==prior);
    guard_arm(&guard,perf_ms());
    for(unsigned i=1;i<=25;++i) sample_at(perf_ms()+20);
    assert(guard.mode==GUARD_ARMED && guard.causes==0);
    puts("actual_sample_task recovery=1 rearm=1 no_stale_shock=1");

    reset_model(); model.fault=NACK;
    for(unsigned ms=20;ms<=3000;ms+=20) sample_at(ms);
    assert(!guard.current.imu_ok && model.retry_count==3);
    model.fault=HEALTHY;
    for(unsigned ms=3020;ms<=4100;ms+=20) sample_at(ms);
    assert(guard.current.imu_ok && model.recovered_events==1 && model.retry_count==4);
    printf("actual_sample_task NACK_retry_ms=%u,%u,%u,%u recovered=1\n",
        model.retry_at[0],model.retry_at[1],model.retry_at[2],model.retry_at[3]);

    for(unsigned f=NACK;f<=POINTER_STOP_TIMEOUT;++f) {
        for(unsigned repetition=0;repetition<30;++repetition) {
            reset_model(); model.fault=(enum fault)f;
            uint32_t start=perf_now(); acceleration_t value={7,8,9}; uint8_t bytes[6]={0};
            mpu_result_t result=mpu6050_read(&imu,&value,bytes);
            uint32_t elapsed=perf_now()-start;
            assert(result!=MPU_OK && value.x==7 && value.y==8 && value.z==9);
            assert(model.aborts==1 && elapsed<=11000);
            model.fault=HEALTHY;
            assert(mpu6050_start(&imu)==MPU_OK && mpu6050_read(&imu,&value,bytes)==MPU_OK && value.z==1000);
        }
    }
    puts("actual_register_adapter fault_abort_recovery=210 NACK_BERR_ARLO_RXNE_STOPF_pointer_TXIS_STOPF");
    const unsigned pauses[]={0,500,2000,11000};
    for(unsigned i=0;i<4;++i) {
        unsigned min=UINT32_MAX,max=0; uint64_t sum=0;
        mpu_result_t result=MPU_OK;
        for(unsigned n=0;n<30;++n) {
            reset_model();model.us+=n*31;model.pause_us=pauses[i];model.pause_done=false;
            acceleration_t value={7,8,9};uint8_t bytes[6]={0};
            uint32_t start=perf_now();result=mpu6050_read(&imu,&value,bytes);
            if(pauses[i]>=10000) assert(result==MPU_TIMEOUT && value.z==9);
            else assert(result==MPU_OK && value.z==1000);
            unsigned elapsed=perf_now()-start;
            if(elapsed<min)min=elapsed;
            if(elapsed>max)max=elapsed;
            sum+=elapsed;
        }
        printf("synthetic_pause_us=%u n=30 driver_result=%s modeled_elapsed_us=%u,%u,%u\n",
            pauses[i],mpu6050_result_name(result),min,(unsigned)(sum/30),max);
    }
    for(unsigned i=0;i<30;++i) {
        reset_model();model.us=(uint64_t)UINT32_MAX-500+i*7;
        acceleration_t value={0};uint8_t bytes[6];
        assert(mpu6050_read(&imu,&value,bytes)==MPU_OK && value.z==1000);
    }
    puts("microsecond_wrap_reads=30 healthy=1\nlimits=synthetic_mmio_time_and_mutexes_not_FreeRTOS_Wokwi_or_physical_timing");
    return 0;
}
