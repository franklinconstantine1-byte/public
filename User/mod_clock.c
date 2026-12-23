/* STM32F103 RTC。时钟仅由 LCD 任务管理；串口任务只投递校时请求。
 * 首次启动使用本地编译时间，收到 @HH:MM:SS 后校时。备用电池供电时保留。
 * 不复位备份域。若时钟源已被其他程序占用或晶振未起振，使用 RTOS 时基。 */
#include "mod_clock.h"
#include "bsp.h"
#include "FreeRTOS.h"
#include "task.h"

#define RTC_TAG     0xD718u
#define DAY         86400u
static volatile uint32_t s_request; /* 秒数加 1，0 表示无请求 */
static uint32_t s_seconds, s_tick;
static uint8_t s_starting, s_rtc, s_userTime;
static const char s_build[] = __TIME__;

#if APP_MQTT
#include "mod_mqtt.h"
void MOD_Clock_SetSeconds(uint32_t seconds)
{
    if(seconds<DAY)
    {
        taskENTER_CRITICAL();
        s_request=seconds+1u;
        taskEXIT_CRITICAL();
    }
}
#endif

#if GUIDE_BOARD_TLS
#include "guide_tls.h"
/* UTC is an offset from the free-running 32-bit backup counter. The
 * display uses time-of-day only. Never derive certificate time from a
 * remotely set HH:MM:SS or from the compile date. The LCD task owns BKP. */
static volatile uint32_t usbUtc;
static volatile uint32_t utcBase, utcTick;
static uint32_t deltaUtc;
static uint8_t haveDelta;
static uint32_t rtc_count(void)
{
    uint32_t hi=RTC->CNTH;
    uint16_t lo=RTC->CNTL;
    if(hi!=RTC->CNTH){hi=RTC->CNTH;lo=RTC->CNTL;}
    return (hi<<16)|lo;
}
static void bind_utc(uint32_t utc)
{
    uint32_t count;
    PWR->CR|=PWR_CR_DBP;
    BKP->DR2=0;
    count=rtc_count();
    deltaUtc=utc-count;
    BKP->DR3=(uint16_t)deltaUtc;
    BKP->DR4=(uint16_t)(deltaUtc>>16);
    BKP->DR5=(uint16_t)~BKP->DR3;
    BKP->DR6=(uint16_t)~BKP->DR4;
    BKP->DR2=0x5ac3u;
    PWR->CR&=~PWR_CR_DBP;
    haveDelta=1;
}
void Guide_SetUTC(uint32_t t)
{
    taskENTER_CRITICAL();
    usbUtc=t;utcBase=0;
    taskEXIT_CRITICAL();
}
uint32_t Guide_UTC(void)
{
    uint32_t t,base;
    taskENTER_CRITICAL();
    base=utcBase; t=BSP_GetTick()-utcTick;
    taskEXIT_CRITICAL();
    if(!base || t>5000u)return 0;
    return base+t/1000u;
}
static void update_utc(void)
{
    uint32_t t,ms=BSP_GetTick();
    taskENTER_CRITICAL();
    t=usbUtc; usbUtc=0;
    taskEXIT_CRITICAL();
    if(t && s_rtc)bind_utc(t);
    if(s_rtc && haveDelta)t=rtc_count()+deltaUtc;
    taskENTER_CRITICAL();
    if(t){utcBase=t;utcTick=ms;}
    else if(utcBase){
        uint32_t seconds=(ms-utcTick)/1000u;
        utcBase+=seconds; utcTick+=seconds*1000u;
    }
    taskEXIT_CRITICAL();
}
#endif

static uint32_t pair(const char *p)
{
    return (uint32_t)(p[0] - '0') * 10u + (uint32_t)(p[1] - '0');
}

static uint32_t parse(const char *p)
{
    uint32_t h = pair(p), m = pair(p + 3), s = pair(p + 6);
    if (h > 23u || m > 59u || s > 59u) { return DAY; }
    return h * 3600u + m * 60u + s;
}

void MOD_Clock_Rx(uint8_t byte)
{
    static char buf[8];
    static uint8_t n;
    static uint32_t last;
    uint32_t now = BSP_GetTick();
    uint32_t sec;
    if (now - last > 3000u) { n = 0u; }
    last = now;
    if (byte == '@') { n = 1u; return; }
    if (n == 0u) { return; }
    if ((n == 3u || n == 6u) ? (byte != ':') : (byte < '0' || byte > '9'))
    {
        n = 0u;
        return;
    }
    buf[n - 1u] = (char)byte;
    if (++n == 9u)
    {
        n = 0u;
        sec = parse(buf);
        if (sec < DAY) { s_request = sec + 1u; }
    }
}

static uint8_t wait_rtc(uint16_t mask)
{
    uint32_t t = BSP_GetTick();
    while ((RTC->CRL & mask) != mask)
    {
        if (BSP_GetTick() - t >= 30u) { return 0u; }
        vTaskDelay(1u);
    }
    return 1u;
}

static uint8_t write_time(uint32_t sec)
{
    if (!wait_rtc(RTC_CRL_RTOFF)) { return 0u; }
    RTC->CRL |= RTC_CRL_CNF;
    RTC->PRLH = 0u;
    RTC->PRLL = 32767u;
    RTC->CNTH = (uint16_t)(sec >> 16);
    RTC->CNTL = (uint16_t)sec;
    RTC->CRL &= (uint16_t)~RTC_CRL_CNF;
    if (!wait_rtc(RTC_CRL_RTOFF)) { return 0u; }
    BKP->DR1 = RTC_TAG;
    return 1u;
}

static uint32_t read_time(void)
{
    uint32_t hi = RTC->CNTH;
    uint16_t lo = RTC->CNTL;
    if (hi != RTC->CNTH)
    {
        hi = RTC->CNTH;
        lo = RTC->CNTL;
    }
    return ((hi << 16) | lo) % DAY;
}

void MOD_Clock_Init(void)
{
    uint32_t source;
    s_seconds = parse(s_build) % DAY;
    s_tick = 0u;
    RCC->APB1ENR |= RCC_APB1ENR_PWREN | RCC_APB1ENR_BKPEN;
    source = RCC->BDCR & RCC_BDCR_RTCSEL;
    if (source != 0u && (source != RCC_BDCR_RTCSEL_LSE || BKP->DR1 != RTC_TAG))
    {
        return;
    }
    PWR->CR |= PWR_CR_DBP;
    RCC->BDCR |= RCC_BDCR_LSEON;
    PWR->CR &= ~PWR_CR_DBP;
    s_starting = 1u;
}

uint32_t MOD_Clock_Now(void)
{
    uint32_t now = BSP_GetTick();
    uint32_t elapsed = (now - s_tick) / 1000u;
    uint32_t request;
    s_tick += elapsed * 1000u;
    s_seconds = (s_seconds + elapsed) % DAY;
    taskENTER_CRITICAL();
    request = s_request;
    s_request = 0u;
    taskEXIT_CRITICAL();
    if (request)
    {
        s_seconds = request - 1u;
        s_tick = now;
        s_userTime = 1u;
    }

    /* 晶振异步启动，等待期间照常刷新界面。 */
    if (s_starting && (RCC->BDCR & RCC_BDCR_LSERDY))
    {
        s_starting = 0u;
        PWR->CR |= PWR_CR_DBP;
        RCC->BDCR |= RCC_BDCR_RTCSEL_LSE | RCC_BDCR_RTCEN;
        RTC->CRL &= (uint16_t)~RTC_CRL_RSF;
        if (wait_rtc(RTC_CRL_RSF))
        {
#if GUIDE_BOARD_TLS
            if(BKP->DR1==RTC_TAG && BKP->DR2==0x5ac3u &&
               (BKP->DR3^BKP->DR5)==0xffffu && (BKP->DR4^BKP->DR6)==0xffffu){
                deltaUtc=((uint32_t)BKP->DR4<<16)|BKP->DR3;
                haveDelta=1;
            }
            if(haveDelta && s_userTime){
                uint32_t stamp=rtc_count()+deltaUtc;
                BKP->DR2=0;
                s_rtc=write_time(s_seconds);
                if(s_rtc)bind_utc(stamp);
            }else
#endif
            s_rtc = (BKP->DR1 == RTC_TAG && !s_userTime) ? 1u : write_time(s_seconds);
        }
        PWR->CR &= ~PWR_CR_DBP;
    }
    else if (s_rtc && request)
    {
        PWR->CR |= PWR_CR_DBP;
#if GUIDE_BOARD_TLS
        if(haveDelta){
            uint32_t stamp=rtc_count()+deltaUtc;
            BKP->DR2=0;
            s_rtc=write_time(s_seconds);
            if(s_rtc)bind_utc(stamp);
        }else
#endif
        s_rtc = write_time(s_seconds);
        PWR->CR &= ~PWR_CR_DBP;
    }
    if (s_rtc)
    {
        if (RCC->BDCR & RCC_BDCR_LSERDY) { s_seconds = read_time(); }
        else { s_rtc = 0u; }
    }
#if GUIDE_BOARD_TLS
    update_utc();
#endif
    return s_seconds;
}
