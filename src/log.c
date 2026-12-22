#include "blind.h"
/* TLSRPGM SWS mailbox format used by pvvx and BG-PIR. The linker keeps
 * this area out of the stack. No UART pins, blocking or IRQ printing. */
static volatile struct { u8 id,len,data[253],reserved; } box
    __attribute__((section(".sws_mailbox"),aligned(4)));
static u8 queue[768];
static u16 head,tail;
static u32 sent;
static const char hex[]="0123456789ABCDEF";
static void put(u8 c) {
    queue[head++]=c;
    if(head==sizeof queue) head=0;
}
static void number(u8 v) {put(hex[v>>4]);put(hex[v&15]);}
static void decimal(u32 value, u8 digits) {
    u8 d[4];
    for(u8 i=0;i<digits;i++) {d[i]='0'+value%10;value/=10;}
    while(digits) put(d[--digits]);
}
static void timestamp(u32 ms) {
    u32 seconds=ms/1000, hours=seconds/3600;
    put('[');
    decimal(hours,hours<100?2:hours<1000?3:4);put(':');
    decimal((seconds/60)%60,2);put(':');
    decimal(seconds%60,2);put('.');
    decimal(ms%1000,3);put(']');put(' ');
}
void trace(const char *what,const u8 *p,u16 n) {
    static u8 initialized;
    if(!initialized) {box.id=0x55;box.len=0;initialized=1;}
    if(box.len==255) return;
    if(n>70) n=70;
    if((tail+sizeof queue-head-1)%sizeof queue < 40+3*n) return;
    timestamp(now);
    for(u8 i=0;what[i] && i<18;i++) put(what[i]);
    while(n--) {put(' '); number(*p++);}
    put(13);put(10);
}
bool trace_poll(void) {
    box.id=0x55;
    if(box.len==255) return false;
    if(box.len) {
        if(now-sent>80) {box.len=255;tail=head;return false;}
        return true;
    }
    if(tail==head && now-sent<300) return true;
    u8 n=0;
    while(tail!=head && n<253) {
        u8 c=queue[tail++];
        if(tail==sizeof queue) tail=0;
        box.data[n++]=c;
        if(c==10) break;
    }
    if(!n) box.data[n++]=13;
    sent=now;box.len=n;
    return true;
}
