#include "archive.h"
#include "main.h"
#include "perf.h"
#include <string.h>

#define FIRST_ARCHIVE_PAGE 14U
#define MEDIA_BASE (FLASH_BASE+FIRST_ARCHIVE_PAGE*ARCHIVE_PAGE_BYTES)
static bool active;
static uint32_t issued;

bool lockbox_flash_pending(void) { return active; }
static bool media_read(void *ctx,uint32_t offset,void *out,size_t n)
{
    (void)ctx;
    if(offset>4096 || n>4096-offset || active) return false;
    memcpy(out,(void const *)(MEDIA_BASE+offset),n); return true;
}
static bool issue(bool erase,unsigned offset,const uint8_t *data)
{
    uint32_t address=MEDIA_BASE+offset;
    if(!active) {
        if((FLASH->SR & (FLASH_SR_BSY1|FLASH_SR_CFGBSY)) || HAL_FLASH_Unlock()!=HAL_OK) return false;
        FLASH->SR=FLASH_FLAG_ALL_ERRORS|FLASH_SR_EOP;
        issued=perf_ms(); active=true;
        if(erase) {
            MODIFY_REG(FLASH->CR,FLASH_CR_PNB|FLASH_CR_PER,
                FLASH_CR_PER|((FIRST_ARCHIVE_PAGE+offset/ARCHIVE_PAGE_BYTES)<<FLASH_CR_PNB_Pos));
            SET_BIT(FLASH->CR,FLASH_CR_STRT);
        } else {
            uint32_t words[2]; memcpy(words,data,sizeof words);
            SET_BIT(FLASH->CR,FLASH_CR_PG);
            *(volatile uint32_t *)address=words[0];
            __ISB();
            *(volatile uint32_t *)(address+4)=words[1];
        }
        return false;
    }
    if(FLASH->SR & (FLASH_SR_BSY1|FLASH_SR_CFGBSY)) {
        if(perf_ms()-issued<100) return false;
        active=false; return false;
    }
    active=false;
    CLEAR_BIT(FLASH->CR,FLASH_CR_PER|FLASH_CR_PNB|FLASH_CR_PG);
    bool good=!(FLASH->SR & FLASH_FLAG_ALL_ERRORS);
    if(HAL_FLASH_Lock()!=HAL_OK || !good) return false;
    if(!erase) return memcmp((void const *)address,data,8)==0;
    for(unsigned off=0;off<ARCHIVE_PAGE_BYTES;off+=4)
        if(*(volatile uint32_t *)(address+off)!=UINT32_MAX) return false;
    return true;
}
static bool erase_page(void *ctx,unsigned page)
{
    (void)ctx; return page<2 && issue(true,page*ARCHIVE_PAGE_BYTES,NULL);
}
static bool program_word(void *ctx,uint32_t offset,uint8_t const data[8])
{
    (void)ctx; return offset<=4088 && !(offset&7) && issue(false,offset,data);
}
archive_media_t board_archive_media(void)
{
    return (archive_media_t){NULL,media_read,erase_page,program_word};
}
