#include <stdint.h>
#include <stdio.h>
#include <stdbool.h>
#include <assert.h>
#include <string.h>
#include "protocol.h"

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
#define BLIND_HOST_TEST
#define COUNT(a) (sizeof(a)/sizeof((a)[0]))
#define WAKE_MCU 1
#define WAKE_ZB 2
#define UART_TX_PB1 1
#define UART_RX_PB7 7
u32 now;
u8 network=1, live_position=1;
static struct {u16 tail;} config={10};
static u8 sent[24],wake;
static int txs, resets, rate;
static u32 drv_disable_irq(void){return 0;}
static void drv_restore_irq(u32 i){(void)i;}
static void drv_uart_pin_set(int t,int r){assert(t==1 && r==7);}
static void drv_uart_init(int r,u8 *b,int n,void (*irq)(void)){rate=r; assert(n>=256 && b && irq);}
static void gpio_write(int pin,int v){assert(pin==1);wake=v;}
static int gpio_read(int pin){assert(pin==2);return 1;}
static void trace(const char *s,const u8 *p,u16 n){(void)s;(void)p;(void)n;}
static void drv_uart_exceptionProcess(void){}
static int drv_uart_tx_start(u8 *p,u16 n){assert(!wake && n<=24);memcpy(sent,p,n);txs++;return 1;}
static int uart_tx_is_busy(void){return 0;}
static int zb_isDeviceFactoryNew(void){return 0;}
static void zb_resetDevice(void){assert(0);}
static void zb_factoryReset(void){resets++;}
#include "../src/serial.c"

static void inject(const u8 *data,int n) {
    assert(n<=256);
    dma[0]=n;
    memcpy((void *)(dma+1),data,n);
    rx_irq();serial_tick();
}
static void step(u32 ms){now+=ms;serial_tick();}
static void frame(u8 c,const void *data,int n) {
    u8 p[256]={0x55,0xaa,2,0,9,c,0,n};
    memcpy(p+8,data,n);
    for(int i=0;i<8+n;i++) p[n+8]+=p[i];
    inject(p,5);step(1);inject(p+5,n+4);
}
static void flush(void){
    for(int i=0;i<200 && (phase || count);i++) step(1);
    assert(!phase && !count && wake);
}
static void position(u8 percent) {
    frame(6,(u8[]){3,2,0,4,0,0,0,percent},8);flush();
    assert(state.pos==100-percent);
}
static void check_travel(void) {
    assert(motor_state==STOPPED);
    int total=txs;step(60000);flush();assert(txs==total);
    assert(issue(0,0));flush();
    assert(moving && motor_state==OPENING && target==0);
    step(1000);flush();
    assert(sent[5]==0x28 && sent[7]==1 && sent[8]==3);
    position(39);assert(moving && motor_state==OPENING);
    // Spontaneous measurements suppress redundant queries.
    step(600);position(56);total=txs;
    step(600);flush();assert(txs==total);
    position(100);assert(!moving && motor_state==STOPPED);
    assert(issue(5,70));flush();
    assert(moving && motor_state==CLOSING && target==70);
    // DP7 closing plus a sample must preserve the partial target (30% open).
    frame(0x2c,(u8[]){7,4,0,1,1,3,2,0,4,0,0,0,66},13);flush();
    assert(moving && target==70 && state.pos==34);
    position(30);assert(!moving && motor_state==STOPPED);
    // RF movement, reversal, and STOP have no local Zigbee command.
    frame(6,(u8[]){7,4,0,1,0},5);flush();assert(moving && motor_state==OPENING);
    position(47);
    frame(6,(u8[]){1,4,0,1,2},5);flush();assert(moving && motor_state==CLOSING);
    frame(6,(u8[]){1,4,0,1,1,7,4,0,1,0},10);flush();assert(!moving && motor_state==STOPPED);
    step(410);flush();assert(sent[5]==0x28 && !sent[7]);
    // A cached STOP in a status response must not trigger more requests.
    frame(6,(u8[]){1,4,0,1,1},5);flush();total=txs;step(450);flush();
    assert(!query && txs==total);
    frame(6,(u8[]){7,4,0,1,0,3,2,0,4,0,0,0,37},13);flush();
    assert(!moving && state.pos==63);
    // If only the all-DP query works, resume on fresh positions.
    assert(issue(0,0));flush();
    for(int i=0;i<3;i++) {
        step(1000);flush();assert(sent[5]==0x28 && sent[7]==(i<2));
        if(i<2) position(37);
    }
    position(54);step(1000);flush();assert(sent[5]==0x28 && !sent[7]);
    frame(6,(u8[]){1,4,0,1,1},5);flush();assert(!moving);
    position(58);
    // No answer: at most three probes. No made-up position. Deadline spans wrap.
    now=UINT32_MAX-1900;
    assert(issue(1,0));flush();total=txs;
    for(int i=0;i<10;i++) {step(1000);flush();}
    assert(txs==total+3 && state.pos==42 && moving);
    step(80000);flush();assert(!moving && motor_state==MOTION_UNKNOWN);
    step(410);flush();assert(sent[5]==0x28 && !sent[7]);
    // OFF still accepts real measurements. No extra reads in motion or idle.
    live_position=0;
    assert(issue(0,0));flush();total=txs;step(4000);flush();assert(txs==total);
    position(75);assert(moving);position(100);assert(!moving);
    live_position=1;
    // STOP takes precedence over a queued sample.
    assert(issue(1,0));flush();step(1000);assert(count && queue[0].cmd==0x28);
    assert(issue(2,0));assert(count==1 && queue[0].cmd==4 && queue[0].data[4]==1);
    flush();assert(!moving && motor_state==STOPPED);
    position(94);
    puts("PASS: live DP3, partial goal, DP1/DP7, RF reversal, fallback, wrap, OFF and STOP");
}
int main(void){
    const u8 cmd[]={0,2,1,5};
    const u8 expected[][17]={
        {0x55,0xaa,2,0,1,4,0,5,1,4,0,1,0,0x11},
        {0x55,0xaa,2,0,2,4,0,5,1,4,0,1,1,0x13},
        {0x55,0xaa,2,0,3,4,0,5,1,4,0,1,2,0x15},
        {0x55,0xaa,2,0,4,4,0,8,2,2,0,4,0,0,0,25,0x32}};
    Packet p={0};
    for(int i=0;i<4;i++) {
        p.seq=i+1;
        u8 buf[24];
        assert(cover(&p,cmd[i],75));
        int n=encode(&p,buf);
        assert(n==(i==3?17:14) && !memcmp(buf,expected[i],n));
    }
    assert(!cover(&p,5,101) && !cover(&p,4,0));
    assert(!setting(&p,16,5) && setting(&p,16,4));
    for(int i=0;i<=100;i++) {
        Report r={0};
        assert(cover(&p,5,i) && p.data[7]==100-i);
        assert(decode(&r,p.data,8) && !r.changes);
        p.data[0]=3;
        assert(decode(&r,p.data,8) && r.pos==i);
    }
    u8 scene[]={6,0,1,1,2,1,1,75};
    assert(scene_lift(scene,8)==75 && scene_lift(scene,7)<0);
    serial_init();step(201);flush();
    assert(txs==1 && rate==9600 && sent[5]==1 && !issue(0,0));
    step(1000); flush();
    assert(txs==2 && rate==115200 && sent[5]==1);
    const char pid[]="{\"p\":\"68nvbio9\",\"v\":\"1.0.0\"}";
    frame(1,"{}",2);
    u8 bad[]={0x55,0xaa,2,0,9,1,0,9,'{','"','p','"',':','"','x','"','}',0};
    inject(bad,sizeof bad);
    assert(!uart_ok && !issue(1,0));
    u8 noise[]={0x55,0x55,0xaa,2,0,9,1,255,255,0x55};
    inject(noise,sizeof noise);
    frame(1,pid,sizeof pid-1);flush();
    assert(uart_ok && sent[5]==2 && sent[8]==1);
    step(400);flush();assert(sent[5]==0x28 && txs==4);
    assert(issue(0,0)); step(1);
    assert(issue(5,75) && issue(2,0));flush();
    assert(sent[5]==4 && sent[8]==1 && sent[12]==1 && txs==5 && !moving);
    assert(issue(5,75));flush();assert(moving && sent[15]==25);
    u8 dp[]={3,2,0,4,0,0,0,25,13,2,0,4,0,0,0,98,12,5,0,1,0,5,4,0,1,1};
    frame(6,dp,sizeof dp-1);flush();assert(!sent[8] && state.pos==255);
    frame(6,dp,sizeof dp);flush();
    assert(sent[5]==6 && sent[8]==1 && sent[4]==9 && !moving);
    assert(state.pos==75 && state.battery==196 && !state.fault && state.direction==1);
    check_travel();
    u8 policy[14]={0};
    frame(0x26,policy,14);flush();assert(sent[5]==0x26 && !sent[8]);
    frame(0x2b,(u8[]){0,45},2);flush();assert(wake_ms==45 && sent[8]);
    frame(3,(u8[]){1},1);assert(!issue(1,0));flush();step(22);assert(resets==1);
    puts("PASS: UART, handshake, wake, STOP, 101 positions, DP, scenes, reset");
}
