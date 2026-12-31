/* WPAD HLE implementation. Adapted from BlackKnightRecomp
 * runtime/input/wpad_hle.cpp and runtime/input/motion.cpp
 * (GPL-2.0-only; see NOTICE/LICENSE), translated to C for
 * WiiNative's interpreter trap seam. Channel 0 (touchscreen /
 * GameController / scripted host input) is always present with a
 * Nunchuk; channels 1-3 report no controller. No Bluetooth and
 * no Nunchuk extension encryption are involved on this path. */
#include "wpad_hle.h"
#include <string.h>

int wn_wpad_hle_add(wn_wpad_hle *h, uint32_t pc, int fn) {
  if (!h || !pc || fn < 0 || fn >= WN_WPAD_FN_COUNT) return -1;
  for (unsigned i = 0; i < h->count; i++)
    if (h->traps[i].pc == pc) { h->traps[i].fn = fn; h->enabled = 1; return 0; }
  if (h->count >= WN_WPAD_TRAP_MAX) return -1;
  h->traps[h->count++] = (wn_wpad_trap){pc, fn, 0, 0, 0, 0, 0};
  h->enabled = 1;
  return 0;
}

int wn_wpad_hle_add_defaults(wn_wpad_hle *h) {
  /* Verified USA (RENE8P) addresses, BlackKnightRecomp
   * tools/game_addrs.txt. */
  static const struct { uint32_t pc; int fn; } defaults[] = {
    {0x803D3750u, WN_WPAD_INIT},              /* WPADInit */
    {0x803D37D0u, WN_WPAD_GET_STATUS},        /* WPADGetStatus */
    {0x803D4B58u, WN_WPAD_PROBE},             /* WPADProbe */
    {0x803D4BE4u, WN_WPAD_SET_SAMPLING_CB},   /* WPADSetSamplingCallback */
    {0x803D4C6Cu, WN_WPAD_SET_CONNECT_CB},    /* WPADSetConnectCallback */
    {0x803D4CF4u, WN_WPAD_SET_EXTENSION_CB},  /* WPADSetExtensionCallback */
    {0x803D4D50u, WN_WPAD_GET_DATA_FORMAT},   /* WPADGetDataFormat */
    {0x803D4D94u, WN_WPAD_SET_DATA_FORMAT},   /* WPADSetDataFormat */
    {0x803D4EA0u, WN_WPAD_GET_INFO_ASYNC},    /* WPADGetInfoAsync */
    {0x803D50C0u, WN_WPAD_SET_MOTOR},         /* WPADControlMotor */
    {0x803D5488u, WN_WPAD_READ},              /* WPADRead */
    {0x80574558u, WN_WPAD_KPAD_READ_CORE},    /* KPADReadCore */
  };
  if (!h) return -1;
  for (unsigned i = 0; i < sizeof defaults / sizeof defaults[0]; i++)
    if (wn_wpad_hle_add(h, defaults[i].pc, defaults[i].fn) != 0)
      return -1;
  for (int c = 0; c < WN_WPAD_CHANNELS; c++)
    if (!h->channels[c].data_format)
      h->channels[c].data_format = 5; /* FREESTYLE_ACC_DPD */
  return 0;
}

const char *wn_wpad_fn_name(int fn) {
  switch (fn) {
  case WN_WPAD_INIT: return "init";
  case WN_WPAD_READ: return "read";
  case WN_WPAD_GET_STATUS: return "status";
  case WN_WPAD_SET_MOTOR: return "motor";
  case WN_WPAD_LOG: return "log";
  case WN_WPAD_PROBE: return "probe";
  case WN_WPAD_SET_SAMPLING_CB: return "sampling";
  case WN_WPAD_SET_CONNECT_CB: return "connect";
  case WN_WPAD_SET_EXTENSION_CB: return "extension";
  case WN_WPAD_SET_DATA_FORMAT: return "format";
  case WN_WPAD_GET_DATA_FORMAT: return "getformat";
  case WN_WPAD_GET_INFO_ASYNC: return "info";
  case WN_WPAD_KPAD_READ_CORE: return "kpad";
  default: return "?";
  }
}

static void be16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static void be32(uint8_t *p, uint32_t v) {
  p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16);
  p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v;
}
static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

unsigned wn_wpad_hle_pack(wn_wpad_hle *h, const wii_hle_input *in,
                          uint8_t *buf) {
  memset(buf, 0, WN_WPAD_DATA_SIZE);
  uint32_t b = in ? in->buttons : 0;
  /* WPAD button word (BlackKnightRecomp motion.cpp WPB_*):
   * Left 0x0001 Right 0x0002 Down 0x0004 Up 0x0008 Plus 0x0010
   * Two 0x0100 One 0x0200 B 0x0400 A 0x0800 Minus 0x1000
   * Z 0x2000 C 0x4000 Home 0x8000. */
  uint16_t w = 0;
  if (b & WN_WII_BTN_LEFT) w |= 0x0001;
  if (b & WN_WII_BTN_RIGHT) w |= 0x0002;
  if (b & WN_WII_BTN_DOWN) w |= 0x0004;
  if (b & WN_WII_BTN_UP) w |= 0x0008;
  if (b & WN_WII_BTN_PLUS) w |= 0x0010;
  if (b & WN_WII_BTN_TWO) w |= 0x0100;
  if (b & WN_WII_BTN_ONE) w |= 0x0200;
  if (b & WN_WII_BTN_B) w |= 0x0400;
  if (b & WN_WII_BTN_A) w |= 0x0800;
  if (b & WN_WII_BTN_MINUS) w |= 0x1000;
  if (b & WN_WII_NUNCHUK_Z) w |= 0x2000;
  if (b & WN_WII_NUNCHUK_C) w |= 0x4000;
  if (b & WN_WII_BTN_HOME) w |= 0x8000;
  be16(buf + 0x00, w);
  /* Accel: 100 counts per g, resting (0,0,+100) pointing at the
   * screen. Swing request synthesizes a short pulse so the
   * game's own motion detection recognises a sword swing. */
  int ax = 0, ay = 0, az = 100;
  if (h) {
    if ((b & WN_WII_BTN_SWING) && !(h->prev_buttons & WN_WII_BTN_SWING))
      h->swing_frames = 6;
    if (h->swing_frames) { ax = 350; az = -80; h->swing_frames--; }
    h->prev_buttons = b;
    h->reads++;
  }
  be16(buf + 0x02, (uint16_t)(int16_t)clampi(ax, -511, 511));
  be16(buf + 0x04, (uint16_t)(int16_t)clampi(ay, -511, 511));
  be16(buf + 0x06, (uint16_t)(int16_t)clampi(az, -511, 511));
  /* IR: two sensor-bar dots. Pointer follows the host wiimote
   * stick (touch drag / right stick) around screen centre;
   * dot spacing 360 keeps KPAD's distance estimate in range
   * (BlackKnightRecomp motion.cpp calibration). */
  float px = 0.5f, py = 0.5f;
  if (in) {
    px += in->wiimote_stick_x / 256.0f;
    py += in->wiimote_stick_y / 256.0f;
  }
  if (px < 0) px = 0;
  if (px > 1) px = 1;
  if (py < 0) py = 0;
  if (py > 1) py = 1;
  int cx = (int)(512 + (0.5f - px) * 460.0f);
  int cy = (int)(486 + (0.5f - py) * 452.0f);
  for (int i = 0; i < 2; i++) {
    uint8_t *o = buf + 0x08 + i * 8;
    be16(o + 0, (uint16_t)(cx + (i ? 180 : -180)));
    be16(o + 2, (uint16_t)cy);
    be16(o + 4, 3);      /* dot size */
    o[6] = (uint8_t)i;    /* dot id */
  }
  buf[0x28] = WN_WPAD_DEV_FREESTYLE; /* Remote + Nunchuk */
  buf[0x29] = 0;                     /* err: success */
  /* Nunchuk accel resting (0,0,+100), stick signed bytes. */
  be16(buf + 0x2A, 0);
  be16(buf + 0x2C, 0);
  be16(buf + 0x2E, 100);
  if (in) {
    buf[0x30] = (uint8_t)(int8_t)clampi(in->nunchuk_stick_x, -127, 127);
    buf[0x31] = (uint8_t)(int8_t)clampi(in->nunchuk_stick_y, -127, 127);
  }
  return WN_WPAD_DATA_SIZE;
}

static void queue_cb(wn_wpad_hle *h, uint32_t func, uint32_t r3,
                     uint32_t r4) {
  if (!func || h->pending_count >= WN_WPAD_PENDING_MAX) return;
  unsigned tail = (h->pending_head + h->pending_count) %
                  WN_WPAD_PENDING_MAX;
  h->pending[tail] = (wn_wpad_pending_cb){func, r3, r4};
  h->pending_count++;
  h->callbacks_queued++;
}

int wn_wpad_hle_pop_callback(wn_wpad_hle *h, wn_wpad_pending_cb *out) {
  if (!h || !out || !h->pending_count) return 0;
  *out = h->pending[h->pending_head];
  h->pending_head = (h->pending_head + 1) % WN_WPAD_PENDING_MAX;
  h->pending_count--;
  return 1;
}

void wn_wpad_hle_pump(wn_wpad_hle *h, int sampling_due) {
  if (!h) return;
  wn_wpad_channel *ch = &h->channels[0];
  if (ch->connect_cb && !ch->reported) {
    ch->reported = 1;
    queue_cb(h, ch->connect_cb, 0, (uint32_t)WN_WPAD_ERR_NONE);
  }
  if (ch->extension_cb && !ch->ext_notified) {
    ch->ext_notified = 1;
    queue_cb(h, ch->extension_cb, 0, WN_WPAD_DEV_FREESTYLE);
  }
  if (sampling_due && ch->sampling_cb) {
    /* Real remotes report ~200 Hz; KPADReadCore runs per frame,
     * so deliver a small batch of due samples (upstream pumps
     * by timebase; 4/frame at 60 fps approximates 240 Hz and
     * keeps KPAD's sample ring fed without flooding it). */
    for (int i = 0; i < 4; i++) {
      queue_cb(h, ch->sampling_cb, 0, 0);
      h->sampling_queued++;
    }
  }
}

wn_wpad_dispatch_result wn_wpad_hle_dispatch(
    wn_wpad_hle *h, int fn, uint32_t r3, uint32_t r4, uint32_t r5,
    const wii_hle_input *input) {
  wn_wpad_dispatch_result res;
  memset(&res, 0, sizeof res);
  if (!h) { res.r3 = (uint32_t)WN_WPAD_ERR_NO_CONTROLLER; return res; }
  int chan = (int)r3;
  wn_wpad_channel *ch =
      (chan >= 0 && chan < WN_WPAD_CHANNELS) ? &h->channels[chan] : NULL;
  int connected = (chan == 0);
  switch (fn) {
  case WN_WPAD_INIT:
    h->initialized = 1;
    res.r3 = 0;
    break;
  case WN_WPAD_GET_STATUS:
    res.r3 = 3; /* WPAD_STATE_SETUP */
    break;
  case WN_WPAD_PROBE:
    if (r4) {
      be32(res.buf, connected ? WN_WPAD_DEV_FREESTYLE
                              : WN_WPAD_DEV_NOT_FOUND);
      res.write_addr = r4; res.write_len = 4;
    }
    res.r3 = connected ? 0u : (uint32_t)WN_WPAD_ERR_NO_CONTROLLER;
    break;
  case WN_WPAD_SET_SAMPLING_CB:
    /* Upstream masks the channel with & 3 in the setters. */
    ch = &h->channels[chan & 3];
    res.r3 = ch->sampling_cb; ch->sampling_cb = r4;
    break;
  case WN_WPAD_SET_CONNECT_CB:
    ch = &h->channels[chan & 3];
    res.r3 = ch->connect_cb; ch->connect_cb = r4;
    ch->reported = 0;
    /* No immediate pump: upstream WPAD_Pump runs only from
     * KPADReadCore, so the connect callback fires after
     * KPADInit finishes registering every channel, not
     * re-entrantly inside WPADSetConnectCallback. */
    break;
  case WN_WPAD_SET_EXTENSION_CB:
    ch = &h->channels[chan & 3];
    res.r3 = ch->extension_cb; ch->extension_cb = r4;
    ch->ext_notified = 0;
    break;
  case WN_WPAD_SET_DATA_FORMAT:
    if (!connected) { res.r3 = (uint32_t)WN_WPAD_ERR_NO_CONTROLLER; break; }
    ch->data_format = r4;
    res.r3 = 0;
    break;
  case WN_WPAD_GET_DATA_FORMAT:
    res.r3 = h->channels[chan & 3].data_format;
    break;
  case WN_WPAD_GET_INFO_ASYNC:
    if (!connected) { res.r3 = (uint32_t)WN_WPAD_ERR_NO_CONTROLLER; break; }
    if (r4) {
      /* dpd, speaker, attach, lowBat, nearempty, battery, led,
       * protocol, firmware (BlackKnightRecomp WPADGetInfoAsync). */
      be32(res.buf + 0, 1);
      be32(res.buf + 4, 0);
      be32(res.buf + 8, 1);
      be32(res.buf + 12, 0);
      be32(res.buf + 16, 0);
      res.buf[20] = 4;                 /* battery full */
      res.buf[21] = (uint8_t)(1u << chan); /* LED */
      res.buf[22] = 0;
      res.buf[23] = 0;
      res.write_addr = r4; res.write_len = 24;
    }
    queue_cb(h, r5, (uint32_t)chan, (uint32_t)WN_WPAD_ERR_NONE);
    res.r3 = 0;
    break;
  case WN_WPAD_SET_MOTOR:
    if (ch) ch->motor = r4 != 0;
    res.r3 = 0;
    break;
  case WN_WPAD_READ:
    if (r4) {
      if (connected) {
        wn_wpad_hle_pack(h, input, res.buf);
      } else {
        memset(res.buf, 0, WN_WPAD_DATA_SIZE);
        res.buf[0x28] = WN_WPAD_DEV_NOT_FOUND;
        res.buf[0x29] = (uint8_t)WN_WPAD_ERR_NO_CONTROLLER;
      }
      res.write_addr = r4; res.write_len = WN_WPAD_DATA_SIZE;
    }
    res.r3 = 0;
    break;
  case WN_WPAD_KPAD_READ_CORE:
    /* Deliver due connect/extension/sampling callbacks, then
     * execute the original guest KPAD code (upstream
     * KPADReadCore override pumps, then calls original). */
    wn_wpad_hle_pump(h, 1);
    res.execute_guest = 1;
    res.r3 = r3;
    break;
  default:
    res.r3 = 0;
    break;
  }
  return res;
}
