#include "blind.h"

u32 now;
u8 network;
static u32 last, attempt;
static u8 ota_active, started, retries, running;
static u16 poll_ms;
static u32 poll_error_at;
static u8 poll_error;
static void clock_update(void) {
    u32 delta=(clock_time()-last)/16000;
    now+=delta; last+=delta*16000;
}
static void poll_update(void) {
    if(network!=1) return;
    if((s32)(fast_until-now)<=0) fast_until=now;
    u16 rate=ota_active?50:(moving || fast_until!=now)?config.moving:config.idle;
    if(rate!=poll_ms && (!poll_error || now-poll_error_at>=500)) {
        u8 result=zb_setPollRate(rate);
        if(result!=SUCCESS) {
            trace("POLL error",&result,1);
            poll_error_at=now;poll_error=1;
            return;
        }
        poll_error=0;poll_ms=rate;
        trace("POLL ms LE",(u8 *)&poll_ms,2);
    }
}
static void ota_event(u8 event,u8 status) {
    if(event==OTA_EVT_START) ota_active=status==ZCL_STA_SUCCESS;
    if(event==OTA_EVT_IMAGE_DONE || event==OTA_EVT_COMPLETE) ota_active=0;
    if(event==OTA_EVT_COMPLETE) {
        if(status==ZCL_STA_SUCCESS) ota_mcuReboot();
        else ota_queryStart(43200);
    }
}
static ota_callBack_t ota_cb={ota_event};
static ota_preamble_t info={.fileVer=FILE_VERSION,.imageType=IMAGE_TYPE,.manufacturerCode=MANUFACTURER_CODE_TELINK};
static void set_net(u8 n) {
    if(n!=network) {network=n;net_notify();trace("NET",&network,1);}
}
static void online(void) {
    running=0; retries=0;poll_ms=0;poll_error=0;
    set_net(1);fast_until=now+15000;
    poll_update();ota_queryStart(43200);
}
static void init_done(u8 status,u8 joined) {
    started=1;
    if(joined && status==BDB_INIT_STATUS_SUCCESS) online();
    else {set_net(joined?2:0);attempt=now+800;}
}
static void commission_done(u8 status,void *arg) {
    trace("BDB",&status,1);
    if(status==BDB_COMMISSION_STA_IN_PROGRESS) return;
    running=0;
    if(status==BDB_COMMISSION_STA_SUCCESS) {online();return;}
    set_net(zb_isDeviceFactoryNew()?0:2);
    if(retries<20) retries++;
    attempt=now+(status==BDB_COMMISSION_STA_PARENT_LOST?500:retries<12?4000:60000);
}
static void steering(void) {
    if(!started || network==1 || !bdb_isIdle() || (s32)(now-attempt)<0) return;
    attempt=now+60000;
    running=1;
    if(zb_isDeviceFactoryNew()) {
        set_net(3);bdb_networkSteerStart();
    } else {
        set_net(2);zb_rejoinSecModeSet(REJOIN_SECURITY);
        zb_rejoinReq(zb_apsChannelMaskGet(),g_bdbAttrs.scanDuration);
    }
}
static void identify_cb(u8 ep_id,u16 addr,u16 time) { trace("IDENTIFY",0,0); }
static bdb_appCb_t callbacks={init_done,commission_done,identify_cb,NULL};
static zdo_appIndCb_t zdo={bdb_zdoStartDevCnf};
static bdb_commissionSetting_t commission={
    .linkKey.tcLinkKey.keyType=SS_GLOBAL_LINK_KEY,
    .linkKey.tcLinkKey.key=(u8 *)tcLinkKeyCentralDefault,
    .linkKey.distributeLinkKey.keyType=MASTER_KEY,
    .linkKey.distributeLinkKey.key=(u8 *)linkKeyDistributedMaster,
    .linkKey.touchLinkKey.keyType=MASTER_KEY,
    .linkKey.touchLinkKey.key=(u8 *)touchLinkKeyMaster,
    .touchlinkEnable=0,.touchlinkChannel=DEFAULT_CHANNEL,.touchlinkLqiThreshold=0xa0
};

/* Suspend retains the DMA buffer and UART. Respect the earlier of the
 * application poll deadline and the next stack timer. */
static void standby(void) {
    if(!config.sleep || ota_active || !started || running || now<30000 ||
       tl_stackBusy() || !zb_isTaskDone()) return;
    apsCleanToStopSecondClock();
    u32 irq=drv_disable_irq();
    ev_timer_event_t *t=ev_timer_nearestGet();
    u32 ms=(network==1 && poll_ms)?poll_ms:500;
    if(ms>500) ms=500;
    if(t && t->timeout<ms) ms=t->timeout;
    if(ms>=5 && gpio_read(WAKE_ZB) && !tl_stackBusy() && zb_isTaskDone()) {
        wd_stop();
        rf_paShutDown();
        drv_pm_sleep(PM_SLEEP_MODE_SUSPEND,PM_WAKEUP_SRC_PAD|PM_WAKEUP_SRC_TIMER,ms);
        drv_wd_clear();drv_wd_start();
    }
    drv_restore_irq(irq);
}
static void task(void) {
    clock_update();
    config_tick();
    bool busy=serial_tick();
    steering();
    poll_update();
    if(bdb_isIdle()) {
        report_handler();
        if(!trace_poll() && !busy) standby();
    }
}
static void on_error(void) {SYSTEM_RESET();}
void user_init(bool retention) {
    last=clock_time();
    if(retention) {SYSTEM_RESET();return;}
    trace("BG-BLINDV1 1.0.01",0,0);
    zb_init();
    zb_zdoCbRegister(&zdo);
    register_ep();
    ota_init(OTA_TYPE_CLIENT,&ep,&info,&ota_cb);
    drv_pm_pinCfg_t wake={WAKE_ZB,PM_WAKEUP_LEVEL_LOW};
    drv_pm_wakeupPinConfig(&wake,1);
    serial_init();
    sys_exceptHandlerRegister(on_error);
    ev_on_poll(EV_POLL_IDLE,task);
    bdb_init(&ep,&commission,&callbacks,1);
}
