#include "blind.h"

#define R ACCESS_CONTROL_READ
#define RW (R|ACCESS_CONTROL_WRITE)
#define RR (R|ACCESS_CONTROL_REPORTABLE)
#define A(id,type,access,var) {id,ZCL_DATA_TYPE_##type,access,(u8 *)&(var)}
#define REV A(0xfffd,UINT16,R,zcl_attr_global_clusterRevision)
#define COVER 0x0102
#define NV_SETTINGS (NV_ITEM_APP_GP_TRANS_TABLE+1)
#define NV_LIVE (NV_ITEM_APP_GP_TRANS_TABLE+2)

static u16 inputs[]={0,1,3,4,5,COVER}, outputs[]={0x19};
af_simple_descriptor_t ep={HA_PROFILE_ID,0x0202,1,0,0,COUNT(inputs),COUNT(outputs),inputs,outputs};

static u8 zver=3, appver=1, stackver=3, hw=1, power=3, type=0, flags=3, mode;
static u8 vendor[]="\x08" "bagaMann", model[]="\x0a" "BG-BLINDV1", build[]="\x06" "1.0.03";
static u8 names, scene_count, scene_id, valid, reverse=255, border=255, step=255;
static u16 group_id, identify;
static u32 tick, changed_at;
Settings config={250,50,10,1};
static Settings saved;
static bool dirty;
// Keep the 1.0.02 settings record and reporting table layout unchanged.
u8 live_position=1;
static u8 saved_live;
static u32 live_changed_at;
static bool live_dirty;
static const zclAttrInfo_t basic[]={
    A(0,UINT8,R,zver), A(1,UINT8,R,appver), A(2,UINT8,R,stackver), A(3,UINT8,R,hw),
    A(4,CHAR_STR,R,vendor), A(5,CHAR_STR,R,model), A(7,ENUM8,R,power),
    A(0x4000,CHAR_STR,R,build), REV};
static const zclAttrInfo_t battery[]={A(0x21,UINT8,RR,state.battery),REV};
static const zclAttrInfo_t identification[]={A(0,UINT16,RW,identify),REV};
static const zclAttrInfo_t groups[]={A(0,BITMAP8,R,names),REV};
static const zclAttrInfo_t scenes[]={
    A(0,UINT8,R,scene_count), A(1,UINT8,R,scene_id), A(2,UINT16,R,group_id),
    A(3,BOOLEAN,R,valid), A(4,BITMAP8,R,names), REV};
static const zclAttrInfo_t cover_attrs[]={
    A(0,ENUM8,R,type), A(7,BITMAP8,R,flags), A(8,UINT8,RR,state.pos),
    A(0x17,BITMAP8,R,mode),
    A(0xf100,UINT16,RW,config.idle), A(0xf101,UINT16,RW,config.moving),
    A(0xf102,UINT16,RW,config.tail), A(0xf103,BOOLEAN,RW,config.sleep),
    A(0xf104,BOOLEAN,RR,uart_ok), A(0xf105,BOOLEAN,RR,state.fault),
    A(0xf106,ENUM8,RR,state.direction),
    A(0xf107,ENUM8,RR,motor_state), A(0xf108,BOOLEAN,RW,live_position),
    A(0xf110,ENUM8,ACCESS_CONTROL_WRITE,reverse),
    A(0xf111,ENUM8,ACCESS_CONTROL_WRITE,border),
    A(0xf112,ENUM8,ACCESS_CONTROL_WRITE,step),REV};

static status_t identify_cb(zclIncomingAddrInfo_t *addr,u8 cmd,void *arg) {
    if(cmd==0 && arg) {identify=((zcl_identifyCmd_t *)arg)->identifyTime;tick=now;}
    return ZCL_STA_SUCCESS;
}
static status_t scene_cb(zclIncomingAddrInfo_t *addr,u8 cmd,void *arg) {
    zcl_sceneEntry_t *s=arg;
    if(!s) return ZCL_STA_FAILURE;
    if(cmd==ZCL_CMD_SCENE_STORE_SCENE) {
        s->extFieldLen=0;
        if(state.pos>100) return ZCL_STA_FAILURE;
        s->extField[0]=2; s->extField[1]=1; s->extField[2]=1;
        s->extField[3]=state.pos; s->extFieldLen=4;
    } else if(cmd==ZCL_CMD_SCENE_RECALL_SCENE) {
        if(s->extFieldLen>sizeof s->extField) return ZCL_STA_INVALID_VALUE;
        int pos=scene_lift(s->extField,s->extFieldLen);
        if(pos<0 || !issue(5,pos)) return ZCL_STA_FAILURE;
    }
    return ZCL_STA_SUCCESS;
}

/* The SDK's stock server drops 0x05 and discards command payloads. */
static status_t handle(zclIncoming_t *m) {
    u8 cmd=m->hdr.cmd;
    if(m->hdr.frmCtrl.bf.dir!=ZCL_FRAME_CLIENT_SERVER_DIR || (cmd>2 && cmd!=5))
        return ZCL_STA_UNSUP_CLUSTER_COMMAND;
    if(m->dataLen!=(cmd==5?1:0)) return ZCL_STA_MALFORMED_COMMAND;
    u8 pos=cmd==5?m->pData[0]:0;
    if(pos>100) return ZCL_STA_INVALID_VALUE;
    trace("ZCL",&cmd,1);
    if(!issue(cmd,pos)) return ZCL_STA_FAILURE;
    valid=0;
    return ZCL_STA_SUCCESS;
}
static status_t cover_register(u8 endpoint,u16 maker,u8 n,const zclAttrInfo_t *attrs,cluster_forAppCb_t cb) {
    return zcl_registerCluster(endpoint,COVER,maker,n,attrs,handle,cb);
}
#define CL(id,attrs,reg,cb) {id,MANUFACTURER_CODE_NONE,COUNT(attrs),attrs,reg,cb}
static zcl_specClusterInfo_t clusters[]={
    CL(0,basic,zcl_basic_register,NULL),
    CL(1,battery,zcl_powerCfg_register,NULL),
    CL(3,identification,zcl_identify_register,identify_cb),
    CL(4,groups,zcl_group_register,NULL),
    CL(5,scenes,zcl_scene_register,scene_cb),
    CL(COVER,cover_attrs,cover_register,NULL)
};

static bool sane(const Settings *s) {
    return s->idle>=100 && s->idle<=5000 && s->moving>=50 && s->moving<=1000 &&
        s->tail<=120 && s->sleep<=1;
}
void config_tick(void) {
    if(identify && now-tick>=1000) {identify--;tick=now;}
    if(reverse!=255) {option(5,reverse);reverse=255;}
    if(border!=255) {option(16,border);border=255;}
    if(step!=255) {option(20,step);step=255;}
    if(!sane(&config)) config=saved;
    if(memcmp(&saved,&config,sizeof config)) {
        saved=config;dirty=1;changed_at=now;
    }
    if(dirty && now-changed_at>=2000 && bdb_isIdle()) {
        dirty=nv_flashWriteNew(1,NV_MODULE_APP,NV_SETTINGS,sizeof saved,(u8 *)&saved)!=NV_SUCC;
        changed_at=now;
    }
    if(live_position>1) live_position=saved_live;
    if(live_position!=saved_live) {
        saved_live=live_position;live_changed_at=now;live_dirty=1;
    }
    if(live_dirty && now-live_changed_at>=2000 && bdb_isIdle()) {
        live_dirty=nv_flashWriteNew(1,NV_MODULE_APP,NV_LIVE,1,&saved_live)!=NV_SUCC;
        live_changed_at=now;
    }
}
/* In the pinned Telink SDK, zcl_cmdHandler only releases inMsg.attrCmd
 * when a foundation callback is registered. Never free that memory here. */
static void foundation_event(zclIncoming_t *m) {
    u16 cluster=m->msg->indInfo.cluster_id;
    u16 source=m->msg->indInfo.src_short_addr;
    u8 fields[]={source>>8,source,cluster>>8,cluster,m->hdr.cmd,m->hdr.seqNum};
    trace("ZCL foundation",fields,sizeof fields);
}
static void init_zcl(void) { zcl_init(foundation_event); }

void register_ep(void) {
    Settings v;
    if(nv_flashReadNew(1,NV_MODULE_APP,NV_SETTINGS,sizeof v,(u8 *)&v)==NV_SUCC && sane(&v)) config=v;
    saved=config;
    u8 enabled;
    if(nv_flashReadNew(1,NV_MODULE_APP,NV_LIVE,1,&enabled)==NV_SUCC && enabled<=1) live_position=enabled;
    saved_live=live_position;
    af_powerDescPowerModeUpdate(POWER_MODE_RECEIVER_COMES_PERIODICALLY);
    init_zcl();
    af_endpointRegister(1,&ep,zcl_rx_handler,NULL);
    zcl_reportingTabInit();
    zcl_register(1,COUNT(clusters),clusters);
}
