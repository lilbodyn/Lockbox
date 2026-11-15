#include "releases.h"
#include <assert.h>
#include <stdio.h>

int main(void)
{
    /* Reset happens between the old RTOS wake phase and the new release phase.
     * The actual release object owns the epoch; the old private phase must not
     * manufacture lateness. This models ticks, not a running MCU/FreeRTOS port. */
    for(unsigned offset=1;offset<20;++offset) {
        release_t r; release_init(&r,100000,20000,20000);
        release_init(&r,100000+offset*1000,20000,20000);
        uint32_t now=120000,first=0,count=0;
        for(unsigned i=0;i<4000;++i) {
            if(release_due(&r,now)) {
                if(!count)first=now;
                ++count; release_complete(&r,now+1000);
            }
            now+=release_wait_ticks(&r,now,1000)*1000;
        }
        assert(first==120000+offset*1000);
        assert(count>=3000 && r.late_max==0 && r.missed==0);
    }
    release_t wrap; release_init(&wrap,0xfffff000U,20000,20000);
    uint32_t now=0xfffff000U;
    assert(release_wait_ticks(&wrap,now,1000)==20);
    now+=20000; assert(release_due(&wrap,now));
    release_complete(&wrap,now+1000); assert(wrap.late_max==0);
    release_t slow; release_init(&slow,81000,20000,20000);
    assert(release_wait_ticks(&slow,81000,10000)==2);
    assert(release_wait_ticks(&slow,101000,10000)==1);
    assert(release_due(&slow,101000)); release_complete(&slow,101000);
    assert(slow.missed==0 && slow.deadline_misses==0);
    puts("PASS release epoch after stats reset: 19 offsets, thousands of releases, 32-bit wrap and 100Hz ticks (host model)");
}
