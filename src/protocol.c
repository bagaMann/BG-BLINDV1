#include "protocol.h"

static word be16(const byte *p) {return ((word)p[0] << 8) | p[1];}
static byte sum(const byte *p, word n) {
    byte v=0;
    while(n--) v+=*p++;
    return v;
}

word encode(const Packet *p, byte *out) {
    if(p->n>sizeof p->data) return 0;
    out[0]=0x55; out[1]=0xaa; out[2]=2;
    out[3]=p->seq>>8; out[4]=p->seq;
    out[5]=p->cmd; out[6]=0; out[7]=p->n;
    for(byte i=0;i<p->n;i++) out[i+8]=p->data[i];
    out[8+p->n]=sum(out,8+p->n);
    return 9+p->n;
}

/* Re-scan on bad CRC or length, including possible embedded sync. */
void feed(Parser *rx, byte b, Receiver receive) {
    byte *p=rx->buf;
    p[rx->n++]=b;
    while(rx->n) {
        word skip=1;
        if(p[0]==0x55 && (rx->n<2 || p[1]==0xaa) && (rx->n<3 || p[2]==2)) {
            if(rx->n<8) return;
            word n=be16(p+6);
            if(n<=sizeof rx->buf-9) {
                if(rx->n<n+9) return;
                if(sum(p,8+n)==p[8+n]) {
                    receive(be16(p+3),p[5],p+8,n);
                    skip=n+9;
                }
            }
        }
        rx->n-=skip;
        for(word i=0;i<rx->n;i++) p[i]=p[i+skip];
    }
}

int setting(Packet *p, byte dp, byte value) {
    if(!((dp==1 && value<=2) || (dp==5 && value<=1) ||
         (dp==16 && value<=4) || (dp==20 && value<=1))) return 0;
    p->cmd=4; p->n=5;
    p->data[0]=dp; p->data[1]=4; p->data[2]=0; p->data[3]=1; p->data[4]=value;
    return 1;
}

int cover(Packet *p, byte command, byte lift) {
    static const byte actions[]={0,2,1}; /* ZCL open/close/stop -> Tuya */
    if(command<3) return setting(p,1,actions[command]);
    if(command!=5 || lift>100) return 0;
    p->cmd=4; p->n=8;
    p->data[0]=2; p->data[1]=2; p->data[2]=0; p->data[3]=4;
    p->data[4]=0; p->data[5]=0; p->data[6]=0; p->data[7]=100-lift;
    return 1;
}

/* Stage a complete report before applying any attribute. Never echo a
   target (DP2) as measured lift. 0xff retains its ZCL unknown meaning. */
int decode(Report *r, const byte *d, word n) {
    Report t=*r;
    t.changes=0;
    if(!n) return 0;
    while(n) {
        if(n<4) return 0;
        byte id=d[0], type=d[1];
        word len=be16(d+2);
        d+=4; n-=4;
        if(len>n) return 0;
        if((type==2 && len==4) || (type==4 && len==1) ||
           (type==1 && len==1) || (type==5 && (len==1||len==2||len==4))) {
            unsigned int v=0;
            for(byte i=0;i<len;i++) v=(v<<8)|d[i];
            if(id==3 && type==2 && v<=100) {t.pos=100-v; t.changes|=POSITION;}
            if(id==13 && type==2 && v<=100) {t.battery=2*v; t.changes|=BATTERY_DP;}
            if(id==12) {t.fault=v!=0; t.changes|=FAULT;}
            if(id==5 && type==4 && v<=1) {t.direction=v; t.changes|=DIRECTION;}
            if(id==1 && type==4 && v<=2) {t.action=v; t.changes|=ACTION;}
            // DP7 is direction of travel, separate from the DP5 reversal setting.
            // DP1, including an explicit STOP, wins regardless of record order.
            if(id==7 && type==4 && v<=1 && !(t.changes&ACTION)) {
                t.action=v?2:0; t.changes|=WORK;
            }
        }
        d+=len; n-=len;
    }
    *r=t;
    return 1;
}

int scene_lift(const byte *p, word n) {
    int value=-1;
    while(n) {
        if(n<3 || p[2]>n-3) return -1;
        if(p[0]==2 && p[1]==1 && p[2] && p[3]<=100) value=p[3];
        word len=3+p[2];
        n-=len; p+=len;
    }
    return value;
}
