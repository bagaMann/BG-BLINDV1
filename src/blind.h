#pragma once
#include "tl_common.h"
#include "zb_api.h"
#include "zcl_include.h"
#include "bdb.h"
#include "ota.h"
#include "protocol.h"
#define WAKE_ZB GPIO_PB4
#define WAKE_MCU GPIO_PC2
#define COUNT(a) (sizeof(a)/sizeof((a)[0]))
typedef struct { u16 idle, moving, tail; u8 sleep; } Settings;
extern Settings config;
extern Report state;
extern u8 uart_ok, network, moving, reset_request;
extern u8 motor_state, live_position;
extern u32 now, fast_until;
void trace(const char *what, const u8 *p, u16 n);
bool trace_poll(void);
void serial_init(void);
bool serial_tick(void);
bool issue(u8 cmd, u8 lift);
void net_notify(void);
void register_ep(void);
extern af_simple_descriptor_t ep;
void config_tick(void);
bool option(u8 id, u8 value);
