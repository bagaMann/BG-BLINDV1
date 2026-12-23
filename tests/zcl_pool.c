/* Native test of the actual SDK zcl.c. Only the transport and buffer pool
 * are simulated. No target IRQ or radio behavior is assumed here. */
#include "../src/endpoint.c"
#undef printf
extern int printf(const char *, ...);
extern void abort(void);
#define CHECK(expr) do { if(!(expr)) {printf("CHECK failed at %d: %s\n", __LINE__, #expr); __builtin_exit(1);} } while(0)

void zcl_cmdHandler(void *);
sys_diagnostics_t g_sysDiags;
u32 drv_u32Rand(void) {return 1;}
u8 uart_ok,motor_state;
Report state;
static unsigned int held, sent, hooks, peak;
static u8 pool[32][512], used[32];
static u8 expected;
void trace(const char *tag,const u8 *p,u16 len){hooks++;}
u8 *ev_buf_allocate(u16 size) {
    CHECK(size>0 && size<=512);
    for(unsigned int i=0;i<COUNT(pool);i++) if(!used[i]) {
        used[i]=1;
        if(++held>peak) peak=held;
        return pool[i];
    }
    return NULL;
}
buf_sts_t ev_buf_free(u8 *p) {
    for(unsigned int i=0;i<COUNT(pool);i++) if(p==pool[i]) {
        CHECK(used[i]);used[i]=0;held--;return BUFFER_SUCC;
    }
    abort();
}
u8 af_dataSend(u8 epNum,epInfo_t *dst,u16 cluster,u16 len,u8 *bytes,u8 *counter){
    CHECK(epNum==1 && bytes[2]==expected);
    if(expected==7) CHECK(len==4 && bytes[3]==0);
    if(expected==1) {
        CHECK(cluster==0 && len==18 && bytes[5]==0 && bytes[7]==10);
        CHECK(!memcmp(bytes+8,"BG-BLINDV1",10));
    }
    sent++;return RET_OK;
}
void ota_upgradeAbort(void){abort();}
reportCfgInfo_t *zcl_reportCfgInfoEntryFind(u8 e,u16 c,u16 a){return NULL;}
reportCfgInfo_t *zcl_reportCfgInfoEntryFreeGet(void){static reportCfgInfo_t r;return &r;}
void zcl_reportCfgInfoEntryRst(reportCfgInfo_t *p){}
void zcl_reportCfgInfoEntryUpdate(reportCfgInfo_t *p,u8 e,u16 pr,u16 c,zclCfgReportRec_t *a){}
nv_sts_t zcl_reportingTab_save(void){return NV_SUCC;}
static void packet(u16 c, const u8 *data,u8 len,u8 response) {
    apsdeDataInd_t *msg=(void *)ev_buf_allocate(sizeof(*msg)+len);
    CHECK(msg);
    memset(msg,0,sizeof(*msg));
    msg->indInfo.cluster_id=c; msg->indInfo.dst_ep=1;msg->indInfo.src_ep=1;
    msg->indInfo.profile_id=260;msg->indInfo.security_status=1;
    msg->asduLen=len;memcpy(msg->asdu,data,len);
    expected=response;
    unsigned int before=sent;
    zcl_cmdHandler(msg);
    CHECK(sent==before+(response!=0));
}
static void setup(void) {
    CHECK(zcl_registerCluster(1,0,0,COUNT(basic),basic,NULL,NULL)==0);
    CHECK(zcl_registerCluster(1,COVER,0,COUNT(cover_attrs),cover_attrs,NULL,NULL)==0);
}
int main(void){
    const u8 read[]={0x10,1,0,5,0};
    const u8 write[]={0x10,2,2,3,0xf1,0x10,0};
    const u8 report[]={0x10,3,6,0,8,0,0x20,1,0,60,0,1};
    const u8 def[]={0x10,4,0x0b,0x0a,0};
    zcl_init(NULL);setup();
    for(int i=0;i<16;i++)packet(0,read,sizeof read,1);
    printf("1.0.01: %u buffers retained after 16 modelId reads\n",held);
    CHECK(held==16);
    memset(used,0,sizeof used);peak=held=sent=0;
    init_zcl();setup();
    for(u8 i=0;i<4;i++){
        // One discrete record per frame. Motor state reports only on change.
        const u8 cfg[]={0x10,5,6,0,4+i,0xf1,i>=2?0x30:0x10,i==3?0:1,0,i==3?0:0x40,i==3?0:0x38};
        packet(COVER,cfg,sizeof cfg,7);CHECK(!held);
    }
    CHECK(sent==4 && hooks==4);
    const u8 off[]={0x10,2,2,8,0xf1,0x10,0};
    CHECK(live_position==1);packet(COVER,off,sizeof off,4);CHECK(!held && live_position==0);
    sent=hooks=0;
    for(int i=0;i<10000;i++){
        packet(0,read,sizeof read,1);CHECK(!held);
        packet(COVER,write,sizeof write,4);CHECK(!held && config.sleep==0);
        packet(COVER,report,sizeof report,7);CHECK(!held);
        packet(COVER,def,sizeof def,0);CHECK(!held);
    }
    CHECK(hooks==40000 && sent==30000);
    printf("1.0.03: %u ZCL frames, %u replies, held=%u, peak=%u\n",hooks,sent,held,peak);
}
