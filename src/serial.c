#ifndef BLIND_HOST_TEST
#include "blind.h"
#include "drv_uart.h"
#include "uart.h"
#endif

/* J2 pins 1..6 (as measured): TX PB1, RX PB7, wake in PB4,
 * wake out PC2, 3V3, GND. Both wake signals are active low. */
static volatile u32 dma[80] __attribute__((aligned(4)));
static volatile u8 fifo[512];
static volatile u16 rd,wr;
static volatile u8 overflow;
static Parser parser;
static Packet queue[8];
static u8 count, phase, speed, probes, query;
static u16 wake_ms=10;
static u16 seq;
static u32 phase_at, last_probe, guard, motion_at, last_rx, query_at;
static u16 requested_wake;
u8 uart_ok, moving, reset_request;
u32 fast_until;
Report state={255,255,255,255,255,0};

static void rx_irq(void) {
    u32 n=dma[0];
    volatile u8 *p=(volatile u8 *)(dma+1);
    if(n>sizeof dma-4) overflow=1;
    else for(u32 i=0;i<n;i++) {
        u16 next=(wr+1)&511;
        if(next==rd) {overflow=1;break;}
        fifo[wr]=p[i];wr=next;
    }
    dma[0]=0;
}
static void baud(u8 high) {
    u32 irq=drv_disable_irq();
    rd=wr=0;dma[0]=0;parser.n=0;
    drv_uart_pin_set(UART_TX_PB1,UART_RX_PB7);
    drv_uart_init(high?115200:9600,(u8 *)dma,sizeof dma,rx_irq);
    drv_restore_irq(irq);
    speed=high;
    trace(high?"UART 115200":"UART 9600",0,0);
}
void serial_init(void) {
    gpio_write(WAKE_MCU,1);
    baud(0);
    last_probe=now-800;
}
static word next_seq(void) {
    if(seq>=0xfff0) seq=0;
    return ++seq;
}
static int push(Packet p) {
    if(count==COUNT(queue)) {trace("TX FULL",0,0);return 0;}
    queue[count++]=p;return 1;
}
static void request(u8 cmd) {
    Packet p={next_seq(),cmd,0,{0}};
    push(p);
}
static void reply(u16 id,u8 cmd,u8 n,u8 val) {
    Packet p={id,cmd,n,{val}};
    push(p);
}
void net_notify(void) {
    if(uart_ok) reply(next_seq(),2,1,network);
}
static void motion(u8 on) {
    moving=on;
    motion_at=now;
    fast_until=now+(u32)config.tail*1000;
}
static void refresh(void) {query=1;query_at=now;}
bool issue(u8 cmd,u8 lift) {
    Packet p={0};
    if(!uart_ok || reset_request || !cover(&p,cmd,lift)) return false;
    /* Supersede queued motion. A pending STOP always precedes new travel. */
    u8 keep=0;
    for(u8 i=0;i<count;i++) {
        Packet q=queue[i];
        if(q.cmd!=4 || (cmd!=2 && q.data[0]==1 && q.data[4]==1))
            queue[keep++]=q;
    }
    count=keep;
    p.seq=next_seq();
    if(cmd==2) {
        if(count==COUNT(queue)) count--;
        for(u8 i=count;i;i--) queue[i]=queue[i-1];
        queue[0]=p;count++;
    } else if(!push(p)) return false;
    motion(cmd!=2);
    if(cmd==2) refresh(); else query=0;
    return true;
}
/* Require a product ID field in the MCU response, without tying it
 * to one region or firmware release. */
static int product(const byte *p,word n) {
    while(n && p[n-1]<=32) n--;
    if(n<9 || p[0]!='{' || p[n-1]!='}') return 0;
    for(word i=1;i+6<n;i++) {
        if(p[i]!='"' || p[i+1]!='p' || p[i+2]!='"') continue;
        word j=i+3;
        while(j<n && p[j]<=32) j++;
        if(j>=n || p[j++]!=':') continue;
        while(j<n && p[j]<=32) j++;
        if(j+2>=n || p[j++]!='"' || p[j]=='"') continue;
        while(j<n && p[j]!='"') j++;
        if(j<n-1) return 1;
    }
    return 0;
}
static void receive(word id,byte cmd,const byte *data,word n) {
    trace("RX",parser.buf,n+9);
    if(cmd==1 && product(data,n)) {
        uart_ok=1;
        trace(speed?"READY 115200":"READY 9600",0,0);
        net_notify();refresh();return;
    }
    if(!uart_ok) return;
    if((cmd==5 || cmd==6 || cmd==0x2c) && n>=4) {
        int ok=decode(&state,data,n);
        reply(id,cmd,1,ok);
        if(!ok) return;
        if(state.changes&ACTION) motion(state.action!=1);
        if(state.changes&POSITION) {motion(0);query=0;}
        trace("lift bat2 fault",(u8 *)&state,3);
    } else if(cmd==0x20 && !n) reply(id,cmd,1,network);
    else if(cmd==0x25 && !n) reply(id,cmd,1,2);
    else if(cmd==0x2b && n==2) {
        requested_wake=((word)data[0]<<8)|data[1];
        if(requested_wake>=3 && requested_wake<=300) {
            wake_ms=requested_wake<10?10:requested_wake;
            reply(id,cmd,1,1);
        } else reply(id,cmd,1,0);
    } else if(cmd==0x26 && n==14) {
        /* Do not silently restore the original 5 s poll policy. */
        trace("MCU poll ignored",data+6,2);reply(id,cmd,1,0);
    } else if(cmd==3 && n==1 && data[0]<=1) {
        count=0;reply(id,cmd,0,0);reset_request=1;
    }
}

bool serial_tick(void) {
    drv_uart_exceptionProcess();
    if(overflow) {overflow=0;parser.n=0;trace("RX overflow",0,0);}
    if(parser.n && now-last_rx>250) parser.n=0;
    while(rd!=wr) {
        u8 v=fifo[rd]; rd=(rd+1)&511;
        last_rx=now;guard=now;
        feed(&parser,v,receive);
    }
    if(!gpio_read(WAKE_ZB)) guard=now;
    if(moving && now-motion_at>=90000) {motion(0); refresh();}
    if(query && now-query_at>=400 && !reset_request) {query=0;request(0x28);}
    if(!uart_ok && !phase && !count && now-last_probe>=(probes<8?1000:15000)) {
        if(probes) baud(!speed);
        if(probes<8) probes++;
        last_probe=now;request(1);
    }
    if(!phase && count) {
        gpio_write(WAKE_MCU,0);phase=1;phase_at=now;
    } else if(phase==1 && now-phase_at>=wake_ms && count) {
        u8 wire[24];
        u16 len=encode(&queue[0],wire);
        if(drv_uart_tx_start(wire,len)) {
            trace("TX",wire,len);
            count--;
            for(u8 i=0;i<count;i++) queue[i]=queue[i+1];
            phase=2;phase_at=now;
        } else if(now-phase_at>wake_ms+80u) {
            count=phase=0;gpio_write(WAKE_MCU,1);trace("TX dropped",0,0);
        }
    } else if(phase==2 && now-phase_at>=2 && !uart_tx_is_busy()) {
        gpio_write(WAKE_MCU,1);phase=3;phase_at=guard=now;
    } else if(phase==2 && now-phase_at>150) {
        gpio_write(WAKE_MCU,1);count=phase=uart_ok=probes=0;baud(speed);
    } else if(phase==3 && now-phase_at>=2) phase=0;
    if(reset_request && !phase && !count && now-guard>20) {
        reset_request=0;
        if(zb_isDeviceFactoryNew()) zb_resetDevice(); else zb_factoryReset();
    }
    return phase || count || query || parser.n || now-guard<200 || (!uart_ok && (probes<8 || now-last_probe<800)) || reset_request;
}
bool option(u8 id,u8 value) {
    Packet p={0};
    if(!uart_ok || reset_request || !setting(&p,id,value)) return false;
    p.seq=next_seq();
    return push(p);
}
