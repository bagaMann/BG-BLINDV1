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
void trace(const char *what,const u8 *p,u16 n) {
    static u8 initialized;
    if(!initialized) {box.id=0x55;box.len=0;initialized=1;}
    if(box.len==255) return;
    if(n>70) n=70;
    if((tail+sizeof queue-head-1)%sizeof queue < 32+3*n) return;
    number(now>>24);number(now>>16);number(now>>8);number(now);put(' ');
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
