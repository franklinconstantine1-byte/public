#if APP_MQTT
/* Configuration is never part of the HEX or MQTT state. Store only on
 * explicit serial enrollment, in the last 2 KiB of a 512 KiB F103 HD.
 * Slot is owned only if its magic is ours, or if it is entirely erased. */
#include "mqtt_setup.h"
#include "bsp_uart.h"
#include "bsp.h"
#include "stm32f10x_flash.h"
#include <string.h>
#define SLOT 0x0807F800u
#define SIGN 0x514D5346u
typedef struct {
    uint32_t magic;
    NetworkConfig cfg;
    uint16_t sum;
} Slot;
static uint8_t frame[sizeof(NetworkConfig)+2u];
static volatile uint8_t pending;
static Slot request;

void Setup_Log(const char *s)
{
    while (*s) BSP_Uart1_Write((uint8_t)*s++);
    BSP_Uart1_Write('\r');
    BSP_Uart1_Write('\n');
}

static uint16_t crc(const NetworkConfig *cfg)
{
    const uint8_t *v = (const uint8_t *)cfg;
    unsigned i,j;
    uint16_t c = 0xffffu;
    for (i=0; i<sizeof(*cfg); ++i)
    {
        c ^= (uint16_t)v[i]<<8;
        for (j=0; j<8; ++j)
            c = (uint16_t)((c<<1) ^ ((c & 0x8000u) ? 0x1021u : 0u));
    }
    return c;
}

static int clean(const char *p, unsigned size)
{
    unsigned i;
    for (i=0; i<size; ++i)
    {
        if (!p[i]) return 1;
        if ((uint8_t)p[i] < 32u || p[i]==127) return 0;
    }
    return 0;
}

static int valid(const Slot *s)
{
    const NetworkConfig *c = &s->cfg;
    unsigned i,a=0,b=0,n=0,dots=0,digits=0;
    if (s->magic!=SIGN || crc(c)!=s->sum ||
        !c->ssid[0] || !clean(c->ssid,sizeof(c->ssid)) ||
        !clean(c->wifi,sizeof(c->wifi)) || strlen(c->wifi)<8 ||
        c->secret[32] || c->host[15]) return 0;
    for (i=0; i<32; ++i)
        if (!c->secret[i] || !strchr("0123456789abcdef",c->secret[i])) return 0;
    for (i=0; c->host[i]; ++i)
    {
        char x=c->host[i];
        if (x=='.' && digits && dots<3)
        {
            if (!dots) a=n;
            else if (dots==1) b=n;
            ++dots; n=digits=0;
        }
        else if (x>='0' && x<='9' && digits<3 && (!digits || n))
        {
            n=n*10u+x-'0';
            if (n>255) return 0;
            ++digits;
        }
        else return 0;
    }
    return dots==3 && digits && (a==10 || (a==192 && b==168) ||
                                 (a==172 && b>=16 && b<=31));
}

/* STX, wait for !READY, then 148 hex-encoded bytes and LF.
 * A new STX cancels a stale frame. Never echo credential data. */
uint8_t Setup_Byte(uint8_t b)
{
    static uint32_t last;
    static unsigned used;
    static uint8_t active, bad;
    uint32_t now=BSP_GetTick();
    if (b==2)
    {
        active=1; last=now; used=bad=0;
        Setup_Log(pending ? "!BUSY":"!READY");
        return 1;
    }
    if (!active) return 0;
    if (now-last>10000u) { active=0; memset(frame,0,sizeof(frame)); return 0; }
    last=now;
    if (b=='\n')
    {
        active=0;
        if (pending) Setup_Log("!BUSY");
        else if (!bad && !used) Setup_Log("!CANCEL");
        else if (!bad && used==2u*sizeof(frame))
        {
            request.magic=SIGN;
            memcpy(&request.cfg,frame,sizeof(NetworkConfig));
            request.sum=(uint16_t)(frame[sizeof(NetworkConfig)]*256u+frame[sizeof(NetworkConfig)+1]);
            if (valid(&request)) { __DMB(); pending=1; }
            else Setup_Log("!BAD");
        }
        else Setup_Log("!BAD");
        memset(frame,0,sizeof(frame));
        return 1;
    }
    if (b=='\r') return 1;
    if (b>='0' && b<='9') b-='0';
    else if (b>='a' && b<='f') b=(uint8_t)(10+b-'a');
    else bad=1;
    if (used>=2u*sizeof(frame)) bad=1;
    if (!bad)
    {
        if (used&1u) frame[used/2]|=b;
        else frame[used/2]=(uint8_t)(b<<4);
        ++used;
    }
    return 1;
}

static int supported(void)
{
    return *(volatile uint16_t *)0x1FFFF7E0u==512u &&
           ((DBGMCU->IDCODE & 0xfffu)==0x414u);
}

int Setup_Load(NetworkConfig *dst)
{
    const Slot *old=(const Slot *)SLOT;
    if (!supported() || !valid(old)) return 0;
    *dst=old->cfg;
    return 1;
}

int Setup_Pending(void) { return pending; }

static int save(void)
{
    unsigned i;
    FLASH_Status rc;
    const uint8_t *p=(const uint8_t *)&request;
    const Slot *old=(const Slot *)SLOT;
    if (!supported()) return 0;
    if (valid(old) && !memcmp(&old->cfg,&request.cfg,sizeof(NetworkConfig))) return 1;
    if (old->magic!=SIGN)
        for (i=0;i<2048u;i+=4u)
            if (*(volatile uint32_t *)(SLOT+i)!=0xffffffffu) return 0;
    FLASH_Unlock();
    FLASH_ClearFlag(FLASH_FLAG_EOP | FLASH_FLAG_PGERR | FLASH_FLAG_WRPRTERR);
    rc=FLASH_ErasePage(SLOT);
    for (i=0; rc==FLASH_COMPLETE && i<sizeof(Slot); i+=2u)
        rc=FLASH_ProgramHalfWord(SLOT+i,(uint16_t)(p[i]+256u*p[i+1]));
    FLASH_Lock();
    return rc==FLASH_COMPLETE && valid(old) && !memcmp(old,&request,sizeof(Slot));
}

int Setup_Commit(NetworkConfig *dst)
{
    int ok;
    if (!pending) return 0;
    __DMB();
    ok=save();
    *dst=request.cfg;
    memset(&request,0,sizeof(request));
    __DMB();
    pending=0;
    Setup_Log(ok ? "!SAVED" : "!RAM_ONLY");
    return 1;
}
#else
typedef int mqtt_setup_disabled;
#endif
