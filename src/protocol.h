#pragma once
/* Tuya Zigbee serial v2, big endian. No dependency on the radio stack. */
typedef unsigned char byte;
typedef unsigned short word;
typedef struct { word seq; byte cmd, n, data[12]; } Packet;
typedef struct { word n; byte buf[256]; } Parser;
typedef struct { byte pos, battery, fault, direction, action, changes; } Report;
enum { POSITION=1, BATTERY_DP=2, FAULT=4, DIRECTION=8, ACTION=16, WORK=32 };
enum { STOPPED=0, OPENING=1, CLOSING=2, MOTION_UNKNOWN=3 };
typedef void (*Receiver)(word seq, byte cmd, const byte *data, word n);
void feed(Parser *rx, byte b, Receiver receive);
word encode(const Packet *p, byte *out);
int decode(Report *report, const byte *data, word length);
int cover(Packet *out, byte command, byte lift);
int setting(Packet *out, byte dp, byte value);
int scene_lift(const byte *fields, word n);
