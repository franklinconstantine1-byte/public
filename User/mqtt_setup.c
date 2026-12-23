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
#if GUIDE_BOARD_TLS
#include "guide_tls.h"
#define CLOUD_SIGN 0x32534C54u
typedef struct {
    char ssid[33], wifi[64], secret[97];
    uint8_t seed[32], epoch[4];
} CloudBody;
typedef struct {uint32_t magic; CloudBody cfg; uint16_t sum;} CloudSlot;
typedef char check_cloud_size[(sizeof(CloudSlot)==236u)?1:-1];
static CloudSlot cloudRequest;
static uint8_t frame[sizeof(CloudBody)+2u],cloudFrame,cloudPending,cloudMode;
static int cloudSeeded;
static char cloudPassword[97];
int Setup_Cloud(void){return cloudMode;}
const char *Setup_Secret(void){return cloudPassword;}
static uint32_t epoch_of(const CloudBody *cfg)
{
    const uint8_t *t=cfg->epoch;
    return ((uint32_t)t[0]<<24)|((uint32_t)t[1]<<16)|((uint32_t)t[2]<<8)|t[3];
}
#else
static uint8_t frame[sizeof(NetworkConfig)+2u];
#endif
static volatile uint8_t pending;
static Slot request;

void Setup_Log(const char *s)
{
    while (*s) BSP_Uart1_Write((uint8_t)*s++);
    BSP_Uart1_Write('\r');
    BSP_Uart1_Write('\n');
}

static uint16_t checksum(const uint8_t *v, unsigned size)
{
    unsigned i,j;
    uint16_t c = 0xffffu;
    for (i=0; i<size; ++i)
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
    if (s->magic!=SIGN || checksum((const uint8_t *)c,sizeof(*c))!=s->sum ||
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

#if GUIDE_BOARD_TLS
static int valid_cloud(const CloudSlot *s)
{
    unsigned i;
    const CloudBody *c=&s->cfg;
    if(s->magic!=CLOUD_SIGN || checksum((const uint8_t *)c,sizeof(*c))!=s->sum ||
       !clean(c->ssid,sizeof(c->ssid)) || !*c->ssid ||
       !clean(c->wifi,sizeof(c->wifi)) || strlen(c->wifi)<8 ||
       !clean(c->secret,sizeof(c->secret)) || strlen(c->secret)<16 ||
       epoch_of(c)<1767225600u || epoch_of(c)>=2145916800u) return 0;
    for(i=1;i<sizeof(c->seed);i++)if(c->seed[i]!=c->seed[0])return 1;
    return 0;
}
static void select_cloud(NetworkConfig *dst,const CloudBody *c)
{
    memset(dst,0,sizeof(*dst));
    memcpy(dst->ssid,c->ssid,sizeof(c->ssid));
    memcpy(dst->wifi,c->wifi,sizeof(c->wifi));
    strcpy(dst->host,GUIDE_HOST_IP);
    memcpy(cloudPassword,c->secret,sizeof(cloudPassword));
    cloudMode=1;
}
#endif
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
#if GUIDE_BOARD_TLS
        cloudFrame=0;
#endif
        Setup_Log(pending ? "!BUSY":"!READY");
        return 1;
    }
    if (!active) return 0;
    if (now-last>10000u) { active=0; memset(frame,0,sizeof(frame)); return 0; }
    last=now;
#if GUIDE_BOARD_TLS
    if(!used && !bad && !pending && !cloudFrame && b=='T'){
        cloudFrame=1; Setup_Log("!TLS_READY"); return 1;
    }
#endif
    if (b=='\n')
    {
        active=0;
        if (pending) Setup_Log("!BUSY");
        else if (!bad && !used) Setup_Log("!CANCEL");
        #if GUIDE_BOARD_TLS
        else if(cloudFrame){
            if(!bad && used==2u*sizeof(frame)){
                cloudRequest.magic=CLOUD_SIGN;
                memcpy(&cloudRequest.cfg,frame,sizeof(CloudBody));
                cloudRequest.sum=(uint16_t)(frame[sizeof(CloudBody)]*256u+frame[sizeof(CloudBody)+1]);
                if(valid_cloud(&cloudRequest)){cloudPending=1;__DMB(); pending=1;}
                else {memset(&cloudRequest,0,sizeof(cloudRequest));Setup_Log("!BAD");}
            } else Setup_Log("!BAD");
        }
#endif
        else if (!bad && used==2u*(sizeof(NetworkConfig)+2u))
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
#if defined(STM32F10X_HD)
    uint32_t id;
    /* This F103ZE target reserves 0x0807F800..0x0807FFFF in the linker.
     * ES0340 2.2.2: in normal operation the debug ID can read as 0.
     * Require the factory 512 KiB size and reject other readable IDs. */
    if (*(volatile uint16_t *)0x1FFFF7E0u != 512u) return 0;
    id = DBGMCU->IDCODE;
    return id == 0u || (id & 0xfffu) == 0x414u;
#else
    return 0;
#endif
}

#if GUIDE_BOARD_TLS
/* After byte 256 reserve a half-word per cold start. Advance before
 * seeding, never erase on reconnect, never reuse a partial write.
 * After 896 boots require a NEW USB seed instead of wrapping. */
int Setup_ReserveBoot(void)
{
    unsigned i;
    FLASH_Status r;
    const CloudSlot *old=(const CloudSlot *)SLOT;
    const volatile uint16_t *marker=(const volatile uint16_t *)(SLOT+256u);
    if(!cloudMode || cloudSeeded)return 1;
    if(!supported() || !valid_cloud(old))return 0;
    for(i=896u;i && marker[i-1u]==0xffffu;--i){}
    if(i==896u)return 0;
    FLASH_Unlock();
    FLASH_ClearFlag(FLASH_FLAG_EOP|FLASH_FLAG_PGERR|FLASH_FLAG_WRPRTERR);
    r=FLASH_ProgramHalfWord(SLOT+256u+2u*i,0);
    FLASH_Lock();
    if(r!=FLASH_COMPLETE || marker[i]!=0)return 0;
    cloudSeeded=Guide_Seed(old->cfg.seed,i+1u);
    return cloudSeeded;
}
#endif
int Setup_Load(NetworkConfig *dst)
{
    const Slot *old=(const Slot *)SLOT;
#if GUIDE_BOARD_TLS
    if(supported() && valid_cloud((const CloudSlot *)SLOT)){
        select_cloud(dst,&((const CloudSlot *)SLOT)->cfg);
        return 1;
    }
#endif
    if (!supported() || !valid(old)) return 0;
    *dst=old->cfg;
    return 1;
}

int Setup_Pending(void) { return pending; }

static int save(void)
{
    unsigned i;
    FLASH_Status rc;
    unsigned size=sizeof(Slot);
    const uint8_t *p=(const uint8_t *)&request;
    const Slot *old=(const Slot *)SLOT;
    if (!supported()) { Setup_Log("!FLASH_CHIP"); return 0; }
#if GUIDE_BOARD_TLS
    if(cloudPending){
        p=(const uint8_t *)&cloudRequest;
        size=sizeof(CloudSlot);
        if(valid_cloud((const CloudSlot *)SLOT) &&
           !memcmp(((const CloudSlot *)SLOT)->cfg.seed,cloudRequest.cfg.seed,32)){
            Setup_Log("!FLASH_SEED"); return 0;
        }
    }
    if(!cloudPending && valid(old) && !memcmp(&old->cfg,&request.cfg,sizeof(NetworkConfig)))return 1;
    if(old->magic!=SIGN && old->magic!=CLOUD_SIGN)
#else
    if (valid(old) && !memcmp(&old->cfg,&request.cfg,sizeof(NetworkConfig))) return 1;
    if (old->magic!=SIGN)
#endif
        for (i=0;i<2048u;i+=4u)
            if (*(volatile uint32_t *)(SLOT+i)!=0xffffffffu)
            { Setup_Log("!FLASH_OCCUPIED"); return 0; }
    FLASH_Unlock();
    FLASH_ClearFlag(FLASH_FLAG_EOP | FLASH_FLAG_PGERR | FLASH_FLAG_WRPRTERR);
    rc=FLASH_ErasePage(SLOT);
    for (i=0; rc==FLASH_COMPLETE && i<size; i+=2u)
        rc=FLASH_ProgramHalfWord(SLOT+i,(uint16_t)(p[i]+256u*p[i+1]));
    FLASH_Lock();
    if (rc!=FLASH_COMPLETE)
    {
        Setup_Log(i==0u ? "!FLASH_ERASE" : "!FLASH_PROGRAM");
        return 0;
    }
    #if GUIDE_BOARD_TLS
    if(!(cloudPending ? valid_cloud((const CloudSlot *)SLOT) : valid(old)) || memcmp(old,p,size))
#else
    if (!valid(old) || memcmp(old,&request,sizeof(Slot)))
#endif
    { Setup_Log("!FLASH_VERIFY"); return 0; }
    return 1;
}

int Setup_Commit(NetworkConfig *dst)
{
    int ok;
    if (!pending) return 0;
    __DMB();
    ok=save();
#if GUIDE_BOARD_TLS
    Guide_Wipe(); cloudMode=0;cloudSeeded=0;
    memset(cloudPassword,0,sizeof(cloudPassword));
    if(cloudPending){
        if(ok){
            select_cloud(dst,&cloudRequest.cfg);
            Guide_SetUTC(epoch_of(&cloudRequest.cfg));
        }else memset(dst,0,sizeof(*dst));
        memset(&cloudRequest,0,sizeof(cloudRequest));
        cloudPending=0; __DMB(); pending=0;
        Setup_Log(ok ? "!TLS_SAVED":"!TLS_FAILED");
        return ok;
    }
#endif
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
