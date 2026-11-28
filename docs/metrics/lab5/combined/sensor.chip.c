#include "wokwi-api.h"
/* Synthetic inputs for this owner's guard combinations. No physical sensor claim. */
typedef struct {
    timer_t timer;
    pin_t pir, adc;
    unsigned reg, offset, first, phase;
    bool ready, shock;
} state_t;
static state_t s;
static void next(state_t *p, uint32_t delay) { timer_start(p->timer,delay,false); }
static void timer_cb(void *ctx)
{
    state_t *p=ctx;
    switch(p->phase++) {
    case 0:p->ready=true;next(p,2000000);break; /* t=4, IMU recovery */
    case 1:pin_mode(p->pir,OUTPUT_HIGH);next(p,1000000);break; /* t=6, OFF PIR */
    case 2:pin_mode(p->pir,OUTPUT_LOW);next(p,1000000);break;
    case 3:p->shock=true;pin_dac_write(p->adc,.8f);next(p,1000000);break; /* t=8, OFF inputs */
    case 4:p->shock=false;next(p,1000000);break;
    case 5:pin_dac_write(p->adc,2.75f);next(p,10000000);break; /* t=10 */
    case 6:pin_mode(p->pir,OUTPUT_HIGH);next(p,1000000);break; /* t=20, ARMED PIR */
    case 7:pin_mode(p->pir,OUTPUT_LOW);next(p,4000000);break;
    case 8:p->shock=true;pin_dac_write(p->adc,.8f);break; /* t=25, SHOCK+LIGHT */
    }
}
static bool connect_cb(void *ctx,uint32_t addr,bool read)
{
    state_t *p=ctx;(void)addr;if(!read)p->first=1;return p->ready;
}
static bool write_cb(void *ctx,uint8_t value)
{
    state_t *p=ctx;if(p->first){p->reg=value;p->offset=0;p->first=0;}return true;
}
static uint8_t read_cb(void *ctx)
{
    state_t *p=ctx;unsigned reg=p->reg+p->offset++;
    if(reg==0x75)return 0x68;
    if(reg==0x3b)return p->shock?0x0c:0;
    if(reg==0x3c)return p->shock?0xcc:0;
    if(reg==0x3f)return 0x20;
    return 0;
}
void chip_init(void)
{
    s.pir=pin_init("PIR",OUTPUT_LOW);s.adc=pin_init("ADC",ANALOG);pin_dac_write(s.adc,2.75f);
    timer_config_t timer={.user_data=&s,.callback=timer_cb};s.timer=timer_init(&timer);next(&s,4000000);
    i2c_config_t bus={.user_data=&s,.address=0x68,.scl=pin_init("SCL",INPUT),.sda=pin_init("SDA",INPUT),.connect=connect_cb,.read=read_cb,.write=write_cb};i2c_init(&bus);
}
