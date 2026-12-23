/* One owner (the MQTT task). The radio transports opaque TLS records only.
 * All allocations use the dedicated arena. No libc heap and no system CA. */
#include "guide_tls.h"
#include "mqtt_setup.h"
#include "mqtt_link.h"
#include "mbedtls/ssl.h"
#include "mbedtls/hmac_drbg.h"
#include "mbedtls/memory_buffer_alloc.h"
#include "mbedtls/platform.h"
#include "mbedtls/platform_util.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#ifdef GUIDE_HOST
#include "test_ca.h"
#else
#include "guide_ca.h"
#endif

static union { uint64_t align; unsigned char buf[24576]; } arena;
static mbedtls_ssl_context ssl;
static mbedtls_ssl_config cfg;
static mbedtls_x509_crt root;
static mbedtls_hmac_drbg_context random_ctx;
static unsigned char fifo[4096], plain[192];
static unsigned rd_tls,wr_tls,allocated,verified,seeded;
static unsigned char material[40];
static uint32_t serial;

static mbedtls_time_t wall(mbedtls_time_t *out)
{
    mbedtls_time_t t=(mbedtls_time_t)Guide_UTC();
    if(out) *out=t;
    return t;
}
mbedtls_ms_time_t mbedtls_ms_time(void)
{
    return (mbedtls_ms_time_t)Guide_UTC()*1000;
}
/* Calendar conversion for Unix time from the trusted USB enrollment only.
 * The device refuses a handshake when its RTC has lost its date. */
struct tm *mbedtls_platform_gmtime_r(const mbedtls_time_t *tt, struct tm *tm)
{
    static const unsigned char days[]={31,28,31,30,31,30,31,31,30,31,30,31};
    uint32_t secs=(uint32_t)*tt, d=secs/86400u;
    unsigned y=1970,m=0,n;
    if(secs<1767225600u || secs>=2145916800u) return NULL;
    memset(tm,0,sizeof(*tm));
    for(;;){
        n=365u+(y%4u==0u);
        if(d<n)break;
        d-=n; ++y;
    }
    tm->tm_yday=(int)d;
    for(;;){
        n=days[m]+(m==1u && y%4u==0u);
        if(d<n)break;
        d-=n; ++m;
    }
    tm->tm_year=(int)y-1900; tm->tm_mon=(int)m; tm->tm_mday=(int)d+1;
    tm->tm_hour=(int)(secs/3600u%24u); tm->tm_min=(int)(secs/60u%60u);
    tm->tm_sec=(int)(secs%60u);
    return tm;
}

void Guide_Close(void)
{
    verified=0;
    if(allocated){
#ifdef GUIDE_HOST
        size_t peak,count;
        mbedtls_memory_buffer_alloc_max_get(&peak,&count);
        printf("TLS arena peak %lu bytes + headers (%lu blocks)\n",(unsigned long)peak,(unsigned long)count);
#endif
        mbedtls_ssl_free(&ssl);
        mbedtls_ssl_config_free(&cfg);
        mbedtls_x509_crt_free(&root);
        mbedtls_hmac_drbg_free(&random_ctx);
        mbedtls_memory_buffer_alloc_free();
        mbedtls_platform_zeroize(arena.buf,sizeof(arena.buf));
        allocated=0;
    }
    rd_tls=wr_tls=0;
    mbedtls_platform_zeroize(plain,sizeof(plain));
}
void Guide_Wipe(void)
{
    Guide_Close();
    mbedtls_platform_zeroize(material,sizeof(material));
    seeded=serial=0;
}
int Guide_Seed(const uint8_t seed[32],unsigned boot)
{
    Guide_Wipe();
    if(!boot)return 0;
    memcpy(material,seed,32);
    memcpy(material+32,&boot,4);
    seeded=1;
    return 1;
}
int Guide_Feed(uint8_t b)
{
    unsigned next=(wr_tls+1u)&4095u;
    if(!allocated || next==rd_tls)return 0;
    fifo[wr_tls]=b;
    wr_tls=next;
    return 1;
}
static int pull(void *ctx,unsigned char *p,size_t sz)
{
    unsigned n=0;
    (void)ctx;
    while(n<sz && rd_tls!=wr_tls){
        p[n++]=fifo[rd_tls];
        rd_tls=(rd_tls+1u)&4095u;
    }
    return n ? (int)n : MBEDTLS_ERR_SSL_WANT_READ;
}
static int push(void *ctx,const unsigned char *p,size_t sz)
{
    unsigned chunk=sz>512u?512u:(unsigned)sz;
    (void)ctx;
    if(!chunk || !Guide_Raw(p,chunk))return MBEDTLS_ERR_SSL_INTERNAL_ERROR;
    return (int)chunk;
}
static int fail_tls(int rc)
{
    char msg[88];
    uint32_t flags=mbedtls_ssl_get_verify_result(&ssl);
    sprintf(msg,"TLS: failed -%04X verify=%08lX",(unsigned)(-rc),(unsigned long)flags);
    Setup_Log(msg);
    verified=0;
    return -1;
}
#define TLS_CHECK(call) do { rc=(call); if(rc!=0) return fail_tls(rc); } while(0)
int Guide_Open(void)
{
    int rc;
    uint32_t now=Guide_UTC();
    Guide_Close();
    if(!seeded || serial==0xffffffffu){ Setup_Log("TLS: USB seed required");return -1; }
    if(now<1767225600u || now>=2145916800u){ Setup_Log("TLS: USB clock required");return -1; }
    /* Browser CSPRNG seed, non-reused flash boot slot and per-boot session.
     * Reserve the session number even if initialization fails. */
    ++serial; memcpy(material+36,&serial,4);
    mbedtls_memory_buffer_alloc_init(arena.buf,sizeof(arena.buf));
    mbedtls_ssl_init(&ssl); mbedtls_ssl_config_init(&cfg);
    mbedtls_x509_crt_init(&root); mbedtls_hmac_drbg_init(&random_ctx);
    allocated=1;
    TLS_CHECK(mbedtls_platform_set_time(wall));
    TLS_CHECK(mbedtls_hmac_drbg_seed_buf(&random_ctx,mbedtls_md_info_from_type(MBEDTLS_MD_SHA256),material,sizeof(material)));
    TLS_CHECK(mbedtls_x509_crt_parse_der_nocopy(&root,guide_ca,sizeof(guide_ca)));
    TLS_CHECK(mbedtls_ssl_config_defaults(&cfg,MBEDTLS_SSL_IS_CLIENT,MBEDTLS_SSL_TRANSPORT_STREAM,MBEDTLS_SSL_PRESET_DEFAULT));
    mbedtls_ssl_conf_authmode(&cfg,MBEDTLS_SSL_VERIFY_REQUIRED);
    mbedtls_ssl_conf_ca_chain(&cfg,&root,NULL);
    mbedtls_ssl_conf_rng(&cfg,mbedtls_hmac_drbg_random,&random_ctx);
    /* 4 KiB RX for the project chain, 1 KiB TX. No symmetric MFL request. */
    TLS_CHECK(mbedtls_ssl_setup(&ssl,&cfg));
    TLS_CHECK(mbedtls_ssl_set_hostname(&ssl,GUIDE_HOST_IP));
    mbedtls_ssl_set_bio(&ssl,NULL,push,pull,NULL);
    return 0;
}
int Guide_Handshake(void)
{
    int r=mbedtls_ssl_handshake(&ssl);
    if(r==MBEDTLS_ERR_SSL_WANT_READ || r==MBEDTLS_ERR_SSL_WANT_WRITE)return 0;
    if(r || mbedtls_ssl_get_verify_result(&ssl)!=0u || !Guide_UTC())
        return fail_tls(r?r:MBEDTLS_ERR_X509_CERT_VERIFY_FAILED);
    verified=1;
    Setup_Log("TLS: verified");
    return 1;
}
int Guide_Write(const uint8_t *buf,unsigned len)
{
    int n;
    if(!verified)return 0;
    n=mbedtls_ssl_write(&ssl,buf,len);
    if(n!=(int)len){fail_tls(n);return 0;}
    return 1;
}
int Guide_Read(void)
{
    int i,n;
    if(!verified)return 1;
    while(rd_tls!=wr_tls || mbedtls_ssl_check_pending(&ssl)){
        n=mbedtls_ssl_read(&ssl,plain,sizeof(plain));
        if(n==MBEDTLS_ERR_SSL_WANT_READ)return 1;
        if(n<=0){fail_tls(n);return 0;}
        for(i=0;i<n;++i)if(Link_Rx(plain[i])<0)return 0;
    }
    return 1;
}

#if defined(__CC_ARM)
#include "FreeRTOS.h"
#include "task.h"
void Guide_Fatal(int status)
{
    (void)status;
    Setup_Log("TLS: allocator integrity error, reset required");
    for(;;)vTaskDelay(1000u);
}
#endif
