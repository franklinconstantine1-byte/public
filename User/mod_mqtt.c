#if APP_MQTT
/* Dedicated priority-1 network task. ESP8266 normal single-link mode.
 * Byte counts delimit MQTT even if the binary stream contains CR, ':' or "OK". */
#include "mod_mqtt.h"
#if GUIDE_BOARD_TLS
#include "guide_tls.h"
#endif
#include "mqtt_link.h"
#include "bsp_esp8266.h"
#include "mod_sos.h"
#include "bsp.h"
#include "FreeRTOS.h"
#include "task.h"
#include <stdio.h>
#include <string.h>

static NetworkConfig config;
static uint8_t tx[320];
static char text[240], line[128];
static unsigned used, remaining, changed, s_joining;
static uint32_t lastData;
enum { NONE, OK, PROMPT, SENT, REJECT, LOST };

/* ESP-AT preflight. Never relay raw AT lines, SSIDs, certificate
 * contents or credentials to USB. Only the network task owns USART3. */
enum { DIAG_NONE, DIAG_VER, DIAG_CONF, DIAG_CN, DIAG_PART };
static unsigned diagKind, diagFound, diagDone;
static char atVersion[20], sdkVersion[20];

static void version_number(char *dst, const char *src)
{
    unsigned i=0;
    while (*src==' ') ++src;
    if (*src=='v' || *src=='V') ++src;
    if (*src<'0' || *src>'9') return;
    while (i<19u && ((src[i]>='0' && src[i]<='9') || src[i]=='.'))
    {
        dst[i]=src[i];
        ++i;
    }
    dst[i]=0;
}

static void diag_line(const char *p)
{
    if (diagKind==DIAG_VER)
    {
        if (!strncmp(p,"AT version:",11)) version_number(atVersion,p+11);
        else if (!strncmp(p,"SDK version:",12)) version_number(sdkVersion,p+12);
    }
    else if (diagKind==DIAG_CONF && !strncmp(p,"+CIPSSLCCONF:",13))
        diagFound=1;
    else if (diagKind==DIAG_CN && !strncmp(p,"+CIPSSLCCN:",11))
        diagFound=1;
    else if (diagKind==DIAG_PART && !strncmp(p,"+SYSFLASH:",10))
    {
        if (!diagFound) diagFound=1;
        p+=10;
        while (*p==' ') ++p;
        if (!strncmp(p,"\"client_ca\",",12) || !strncmp(p,"client_ca,",10))
            diagFound=2;
    }
}


int MQTT_Command(const char *name,const char *v)
{
    unsigned i,h,m,s;
    if(!strcmp(name,"led") && strlen(v)==1 && *v>='0' && *v<='7')
        MOD_IrqCtrl_SetLED((uint8_t)(*v-'0'));
    else if(!strcmp(name,"buzzer") && (!strcmp(v,"ON") || !strcmp(v,"OFF")))
    {
        taskENTER_CRITICAL();
        if(v[1]=='N') MOD_SOS_Start(); else MOD_SOS_Stop();
        taskEXIT_CRITICAL();
    }
    else if(!strcmp(name,"page") && strlen(v)==1 && *v>='1' && *v<'1'+PAGE_COUNT)
        MOD_Display_SetPage((uint8_t)(*v-'1'));
    else if(!strcmp(name,"clock") && strlen(v)==8)
    {
        for(i=0;i<8;i++)
            if((i==2 || i==5) ? v[i]!=':' : (v[i]<'0' || v[i]>'9')) return 0;
        h=(v[0]-'0')*10u+v[1]-'0';
        m=(v[3]-'0')*10u+v[4]-'0';
        s=(v[6]-'0')*10u+v[7]-'0';
        if(h>=24 || m>=60 || s>=60) return 0;
        MOD_Clock_SetSeconds(h*3600u+m*60u+s);
    }
    else return 0;
    changed=1;
    return 1;
}

static int state_packet(void)
{
    LCD_View v;
    MOD_Display_Snapshot(&v);
    /* Bounded integer fields, no floating-point printf. */
    sprintf(text,"{\"status\":%u,\"temp10\":%d,\"rh10\":%u,\"seconds\":%lu,"
            "\"led\":%u,\"buzzer\":%u,\"page\":%u,"
            "\"steps\":%lu,\"cadence\":%u,\"stepStatus\":%u}",
            (unsigned)v.status,(int)v.temp10,(unsigned)v.rh10,(unsigned long)v.seconds,
            (unsigned)MOD_IrqCtrl_LED(),(unsigned)MOD_SOS_IsRunning(),v.page+1u,
            (unsigned long)v.steps,(unsigned)v.cadence,(unsigned)v.stepStatus);
    return Link_State(tx,text);
}

static int parse_esp(uint8_t c)
{
    unsigned i,n;
    if(remaining)
    {
        --remaining;
        lastData=BSP_GetTick();
#if GUIDE_BOARD_TLS
        if(Setup_Cloud())return Guide_Feed(c) ? NONE : LOST;
#endif
        return Link_Rx(c)<0 ? LOST : NONE;
    }
    if(c=='>' && !used) return PROMPT;
    if(c=='\r' || (c==' ' && !used)) return NONE;
    if(c==':' && used>=5 && !memcmp(line,"+IPD,",5))
    {
        for(i=5,n=0;i<used;i++)
        {
            if(line[i]<'0' || line[i]>'9') return LOST;
            n=n*10u+line[i]-'0';
            if(n>4096u) return LOST;
        }
        used=0; remaining=n; lastData=BSP_GetTick();
        return n ? NONE : LOST;
    }
    if(c!='\n')
    {
        if(used<sizeof(line)-1) line[used++]=(char)c;
        else return LOST;
        return NONE;
    }
    line[used]=0; used=0;
    if (diagKind) diag_line(line);
    if(!strcmp(line,"OK") || !strcmp(line,"no change")) return OK;
    if(!strcmp(line,"SEND OK")) return SENT;
    if(!strcmp(line,"ERROR") || !strcmp(line,"FAIL") || !strcmp(line,"SEND FAIL") ||
        !strncmp(line,"busy",4)) return REJECT;
    /* Joining a different AP may first disconnect the previous one.
     * Still require CWJAP's final OK. Monitor drops normally once joined. */
    if(!strcmp(line,"WIFI DISCONNECT")) return s_joining ? NONE : LOST;
    if(!strcmp(line,"CLOSED") ||
       !strcmp(line,"link is not valid")) return LOST;
    return NONE;
}

static int wait_for(unsigned timeout,int event,unsigned phase)
{
    uint32_t begin=BSP_GetTick();
    unsigned burst=0;
    int b,ev;
    while(!Setup_Pending() && BSP_GetTick()-begin<timeout)
    {
#if GUIDE_BOARD_TLS
        /* Only drain decrypted data outside a nested CIPSEND wait. */
        if(!event && Setup_Cloud() && !burst && !Guide_Read())return LOST;
#endif
        if(phase && Link_Phase()>=phase) return OK;
        b=ESP_Receive();
        if(b==-2 || (remaining && BSP_GetTick()-lastData>3000u)) return LOST;
        if(b<0){burst=0;vTaskDelay(2u); continue;}
        ev=parse_esp((uint8_t)b);
        if(ev==LOST || ev==REJECT || (event && ev==event)) return ev;
        if(++burst==128){burst=0; vTaskDelay(1u);}
    }
    return (event || phase || Setup_Pending()) ? LOST : NONE;
}

static int send_text(const char *p)
{
    return ESP_Transmit((const uint8_t *)p,(unsigned)strlen(p));
}
static int at(const char *s,unsigned ms)
{
    if(!send_text(s) || !send_text("\r\n")) return LOST;
    return wait_for(ms,OK,0);
}
int Guide_Raw(const uint8_t *data,unsigned len)
{
    if(!len || len>512u)return 0;
    sprintf(text,"AT+CIPSEND=%u\r\n",len);
    if(!send_text(text) || wait_for(3000,PROMPT,0)!=PROMPT)return 0;
    if(!ESP_Transmit(data,len))return 0;
    return wait_for(5000,SENT,0)==SENT;
}
static int send_packet(int len)
{
    if(len<=0 || len>(int)sizeof(tx))return 0;
#if GUIDE_BOARD_TLS
    if(Setup_Cloud())return Guide_Write(tx,(unsigned)len);
#endif
    return Guide_Raw(tx,(unsigned)len);
}
static char *quote_at(char *p,const char *s)
{
    *p++='"';
    while(*s)
    {
        if(*s=='"' || *s=='\\' || *s==',') *p++='\\';
        *p++=*s++;
    }
    *p++='"'; *p=0;
    return p;
}
static int join_ap(const char *prefix)
{
    char *p;
    int rc;
    strcpy(text,prefix);
    p=quote_at(text+strlen(text),config.ssid);
    *p++=',';
    quote_at(p,config.wifi);
    s_joining=1;
    rc=at(text,27000);
    s_joining=0;
    memset(text,0,sizeof(text));
    return rc;
}

static int start_radio(void)
{
    unsigned i;
    Link_Clear(); used=remaining=0;
    ESP_Reset(1); vTaskDelay(120);
    ESP_Reset(0); vTaskDelay(1800);
    /* Boot ROM prints at a different baud. Clear framing errors and garbage. */
    ESP_Reset(0);
    for(i=0;i<3 && !Setup_Pending();i++)
    {
        if(at("AT",1000)==OK) break;
        used=remaining=0;
        vTaskDelay(250);
    }
    if(Setup_Pending()) return 0;
    if(i==3) {Setup_Log("MQTT: check ESP AT 115200");return 0;}
    if(at("ATE0",1200)!=OK) return 0;
    return 1;
}

/* Only run once per power-up. A supported command is NOT proof of
 * trusted certificates. No TLS, password or partition settings are changed. */
static const char *diag_query(unsigned kind, const char *cmd, int *synced)
{
    int rc;
    if (!*synced || Setup_Pending()) return "SKIP";
    diagKind=kind;
    diagFound=0;
    rc=at(cmd,1500u);
    diagKind=DIAG_NONE;
    if (rc==REJECT) return "ERROR";
    if (rc!=OK)
    {
        *synced=0;
        return "NO_REPLY";
    }
    if (kind==DIAG_VER) return "OK";
    if (!diagFound) return "NO_DATA";
    if (kind==DIAG_PART) return diagFound==2u ? "FOUND" : "NOT_LISTED";
    return "REPLY";
}

static int diag_once(void)
{
    const char *gmr, *conf, *cn, *part;
    int synced=1;
    if (diagDone) return 1;
    atVersion[0]=sdkVersion[0]=0;
    gmr=diag_query(DIAG_VER,"AT+GMR",&synced);
    conf=diag_query(DIAG_CONF,"AT+CIPSSLCCONF?",&synced);
    cn=diag_query(DIAG_CN,"AT+CIPSSLCCN?",&synced);
    part=diag_query(DIAG_PART,"AT+SYSFLASH?",&synced);
    if (Setup_Pending()) return 0;
    diagDone=1;
    sprintf(text,"ESP: AT=%s SDK=%s GMR=%s",
            atVersion[0]?atVersion:"?",sdkVersion[0]?sdkVersion:"?",gmr);
    Setup_Log(text);
    sprintf(text,"ESP: SSL_CONF=%s SSL_CN=%s CA_PART=%s",conf,cn,part);
    Setup_Log(text);
    return synced;
}

#if GUIDE_BOARD_TLS
static int connect_tls(void)
{
    uint32_t begin;
    int rc;
    if(Guide_Open()!=0)return 0;
    sprintf(text,"AT+CIPSTART=\"TCP\",\"%s\",%u",GUIDE_HOST_IP,(unsigned)GUIDE_TLS_PORT);
    if(at(text,14000)!=OK){Setup_Log("TLS: check TCP 8883");return 0;}
    Setup_Log("TLS: handshake");
    begin=BSP_GetTick();
    while(!Setup_Pending() && BSP_GetTick()-begin<35000u){
        rc=Guide_Handshake();
        if(rc!=0)return rc>0;
        if(wait_for(8u,0,0)!=NONE){Setup_Log("TLS: transport lost");return 0;}
    }
    Setup_Log("TLS: timeout");
    return 0;
}
#endif
static int start_link(void)
{
    int rc,b;
#if GUIDE_BOARD_TLS
    Guide_Close();
    if(Setup_Cloud()){
        while(!MOD_Display_FlashWindow() && !Setup_Pending())vTaskDelay(20);
        if(Setup_Pending())return 0;
        if(!Setup_ReserveBoot()){Setup_Log("TLS: fresh USB setup required");return 0;}
    }
#endif
    if (!start_radio()) return 0;
    /* A late probe reply must not count as a successful network command. */
    if (!diag_once() && (Setup_Pending() || !start_radio())) return 0;
    rc=at("AT+CWMODE_CUR=1",1800);
    if(rc!=OK && at("AT+CWMODE=1",2000)!=OK) return 0;
    if(at("AT+CIPMUX=0",2000)!=OK || at("AT+CIPMODE=0",2000)!=OK) return 0;
    /* Old and new AT firmware differ on _CUR. Only retry on explicit error. */
    Setup_Log("MQTT: WiFi");
    rc=join_ap("AT+CWJAP_CUR=");
    if(rc==REJECT) rc=join_ap("AT+CWJAP=");
    if(rc!=OK) { Setup_Log("MQTT: WiFi failed"); return 0; }
#if GUIDE_BOARD_TLS
    if(Setup_Cloud()){
        if(!connect_tls())return 0;
        b=send_packet(Link_Connect(tx,Setup_Secret()));
    }else
#endif
    {
        sprintf(text,"AT+CIPSTART=\"TCP\",\"%s\",1883",config.host);
        if(at(text,12000)!=OK) {Setup_Log("MQTT: check PC and 1883");return 0;}
        b=send_packet(Link_Connect(tx,config.secret));
    }
    memset(tx,0,sizeof(tx));
    if(!b || wait_for(5000,0,1)!=OK) {Setup_Log("MQTT: CONNECT failed");return 0;}
    if(!send_packet(Link_Subscribe(tx)) || wait_for(5000,0,2)!=OK) return 0;
#if GUIDE_BOARD_TLS
    if(Setup_Cloud()){
        Setup_Log("MQTT: cloud online");
#ifndef GUIDE_HOST
        sprintf(text,"TLS: stack free %lu bytes",(unsigned long)uxTaskGetStackHighWaterMark(NULL)*4ul);
        Setup_Log(text);
#endif
    }else
#endif
    Setup_Log("MQTT: online");
    return 1;
}

static void online(void)
{
    uint32_t now, sent, ping;
    ping=sent=BSP_GetTick();
    changed=1;
    while(!Setup_Pending())
    {
        if(wait_for(20,0,0)!=NONE) return;
        now=BSP_GetTick();
        if(Link_PingPending() && now-ping>=7000u) return;
        if(now-ping>=15000u)
        {
            ping=now;
            tx[0]=0xc0; tx[1]=0;
            Link_PingSent();
            if(!send_packet(2)) return;
        }
        if(changed || now-sent>=2000u)
        {
            changed=0; sent=now;
            if(!send_packet(state_packet())) return;
        }
    }
}

void MOD_Mqtt_Task(void *pv)
{
    int ready;
    unsigned wait,backoff=2;
    (void)pv;
    ESP_Init();
    ready=Setup_Load(&config);
    if(!ready)
    {
        Setup_Log("MQTT: USB setup required");
        /* Also report on a blank board, before enrollment. */
        if(!Setup_Pending() && start_radio()) (void)diag_once();
        ESP_Reset(1);
    }
    for(;;)
    {
        if(Setup_Pending())
        {
            ESP_Reset(1);
            /* Only write flash away from a DHT11 acquisition. */
            while(!MOD_Display_FlashWindow()) vTaskDelay(20);
            ready=Setup_Commit(&config); backoff=2;
        }
        if(!ready) { vTaskDelay(50); continue; }
        if(start_link()) { backoff=2; online(); }
#if GUIDE_BOARD_TLS
        Guide_Close();
#endif
        ESP_Reset(1);
        if(!Setup_Pending()) Setup_Log("MQTT: retry");
        for(wait=0;wait<backoff*10u && !Setup_Pending();wait++) vTaskDelay(100);
        if(backoff<32u) backoff*=2;
    }
}
#else
typedef int mod_mqtt_disabled;
#endif
