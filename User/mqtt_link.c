#if APP_MQTT
/* 320-byte TX buffer supplied by caller. Handle split/coalesced +IPD streams
 * independently of the ESP command parser. */
#include "mqtt_link.h"
#include <string.h>
#define PREFIX "guide/cmd/"
#define STATE  "guide/state"
static uint8_t body[160], header;
static unsigned phase, ping, step, want, have;

static unsigned field(uint8_t *p, const char *s)
{
    unsigned n=(unsigned)strlen(s);
    p[0]=(uint8_t)(n>>8); p[1]=(uint8_t)n;
    memcpy(p+2,s,n);
    return n+2;
}
static int packet(uint8_t *out, uint8_t hdr, unsigned n)
{
    out[0]=hdr;
    if(n<128u)
    {
        memmove(out+2,out+3,n);
        out[1]=(uint8_t)n;
        return (int)n+2;
    }
    out[1]=(uint8_t)(128u|(n&127u));
    out[2]=(uint8_t)(n>>7);
    return (int)n+3;
}

int Link_Connect(uint8_t *out,const char *secret)
{
    uint8_t *p=out+3;
    unsigned n;
    if(strlen(secret)<16u || strlen(secret)>96u) return 0;
    n=field(p,"MQTT");
    p[n++]=4; p[n++]=0xc2; p[n++]=0; p[n++]=30;
    n+=field(p+n,"guide-f103");
    n+=field(p+n,"board");
    n+=field(p+n,secret);
    return packet(out,0x10,n);
}
int Link_Subscribe(uint8_t *out)
{
    uint8_t *p=out+3;
    unsigned n=2;
    p[0]=0; p[1]=1;
    n+=field(p+n,PREFIX "+"); p[n++]=0;
    return packet(out,0x82,n);
}
int Link_State(uint8_t *out,const char *json)
{
    unsigned n=field(out+3,STATE), j=(unsigned)strlen(json);
    if(j>280u) return 0;
    memcpy(out+3+n,json,j);
    return packet(out,0x30,n+j);
}

void Link_Clear(void) { phase=ping=step=want=have=0; }
unsigned Link_Phase(void) {return phase;}
void Link_PingSent(void) {ping=1;}
int Link_PingPending(void) {return (int)ping;}

static int dispatch(void)
{
    unsigned n, suffix, len;
    char key[12],value[16];
    if(!phase)
    {
        if(header!=0x20 || want!=2 || body[0] || body[1]) return -1;
        phase=1;
        return 0;
    }
    if(phase==1 && header==0x90)
    {
        if(want!=3 || body[0] || body[1]!=1 || body[2]) return -1;
        phase=2;
        return 0;
    }
    if(header==0xd0 && want==0){ ping=0; return 0; }
    if(header==0x31) return 0; /* no retained actuator commands on reconnect */
    if(header!=0x30 || want<2) return -1;
    n=256u*body[0]+body[1];
    if(n+2u>want) return -1;
    if(phase!=2 || n<=sizeof(PREFIX)-1 || memcmp(body+2,PREFIX,sizeof(PREFIX)-1)) return 0;
    suffix=n-(sizeof(PREFIX)-1); len=want-n-2u;
    if(suffix>=sizeof(key) || !len || len>=sizeof(value) || memchr(body+2,0,want-2u)) return 0;
    memcpy(key,body+2+sizeof(PREFIX)-1,suffix); key[suffix]=0;
    memcpy(value,body+2+n,len); value[len]=0;
    return MQTT_Command(key,value);
}

int Link_Rx(uint8_t b)
{
    if(step==0){ header=b; step=1; return 0; }
    if(step==1 || step==2)
    {
        if(step==1) want=b&127u;
        else want+=128u*(b&127u);
        if(want>sizeof(body)) return -1;
        if(b&128u){ if(step==2) return -1; step=2; return 0; }
        have=0; step=3;
        if(want) return 0;
    }
    else
    {
        body[have++]=b;
        if(have<want) return 0;
    }
    step=0;
    return dispatch();
}
#else
typedef int mqtt_link_disabled;
#endif
