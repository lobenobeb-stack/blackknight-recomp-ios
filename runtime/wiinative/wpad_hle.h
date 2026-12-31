/* API-level WPAD HLE for the standalone Sonic and the Black Knight
 * iOS port: the Bluetooth stack is never started for this path.
 * Instead the WPAD API functions KPAD and the game use are trapped
 * at their guest entry PCs; a Wii Remote + Nunchuk (FREESTYLE) is
 * reported on channel 0 and samples are synthesised from host
 * input (touchscreen / GameController / scripted boot presses).
 * The virtual Bluetooth stack in ios_ipc.c remains as fallback
 * when no HLE traps are registered; the ack-plain Nunchuk
 * extension-encryption diagnostic is not used on this path.
 *
 * Adapted from BlackKnightRecomp runtime/input/wpad_hle.cpp and
 * runtime/input/motion.cpp (GPL-2.0-only), translated to C and to
 * WiiNative's trap/dispatch seam, under Gabe's 2026-12-27 GPL
 * decision. See NOTICE and LICENSE. Verified USA (RENE8P) entry
 * addresses are from BlackKnightRecomp tools/game_addrs.txt.
 */
#ifndef WN_WPAD_HLE_H
#define WN_WPAD_HLE_H
#include <stdint.h>
#include "wii_hle_input.h" /* extracted verbatim from WiiNative wii_hle.h (milestone 6) */
#ifdef __cplusplus
extern "C" {
#endif
/* WN_WPAD_LOG records hits/last r3/r4/r5/LR and lets guest code
 * execute (no HLE return): verify a candidate entry/calling
 * convention before activating an emulating kind at the same
 * address. Enum values 0..4 are checkpoint-serialized; append
 * new kinds after WN_WPAD_LOG only. */
enum wn_wpad_fn { WN_WPAD_INIT=0, WN_WPAD_READ, WN_WPAD_GET_STATUS,
  WN_WPAD_SET_MOTOR, WN_WPAD_LOG,
  WN_WPAD_PROBE, WN_WPAD_SET_SAMPLING_CB, WN_WPAD_SET_CONNECT_CB,
  WN_WPAD_SET_EXTENSION_CB, WN_WPAD_SET_DATA_FORMAT,
  WN_WPAD_GET_DATA_FORMAT, WN_WPAD_GET_INFO_ASYNC,
  WN_WPAD_KPAD_READ_CORE, WN_WPAD_FN_COUNT };
#define WN_WPAD_TRAP_MAX 16
#define WN_WPAD_CHANNELS 4
#define WN_WPAD_PENDING_MAX 16
/* WPAD device types / errors (BlackKnightRecomp wpad_hle.cpp). */
enum { WN_WPAD_DEV_CORE=0, WN_WPAD_DEV_FREESTYLE=1,
  WN_WPAD_DEV_CLASSIC=2, WN_WPAD_DEV_NOT_FOUND=253 };
enum { WN_WPAD_ERR_NONE=0, WN_WPAD_ERR_NO_CONTROLLER=-1,
  WN_WPAD_ERR_BUSY=-2 };
typedef struct { uint32_t pc; int fn; uint64_t hits;
  uint32_t last_r3, last_r4, last_r5, last_lr; } wn_wpad_trap;
const char *wn_wpad_fn_name(int fn);
typedef struct {
  uint32_t sampling_cb, connect_cb, extension_cb;
  int reported;       /* connection state last reported to guest */
  int ext_notified;
  uint32_t data_format; /* WPAD_FMT_FREESTYLE_ACC_DPD = 5 */
  int motor;
} wn_wpad_channel;
typedef struct { uint32_t func, r3, r4; } wn_wpad_pending_cb;
typedef struct {
  wn_wpad_trap traps[WN_WPAD_TRAP_MAX]; unsigned count;
  int enabled, initialized; uint64_t reads;
  uint32_t prev_buttons, swing_frames;
  wn_wpad_channel channels[WN_WPAD_CHANNELS];
  wn_wpad_pending_cb pending[WN_WPAD_PENDING_MAX];
  unsigned pending_head, pending_count;
  uint64_t callbacks_queued, sampling_queued;
} wn_wpad_hle;
/* WPADRead status struct (WPADData, big-endian, 0x36 bytes;
 * layout per BlackKnightRecomp motion.cpp Motion_FillStatus):
 * +0x00 u16 buttons (incl. Nunchuk C/Z bits), +0x02 s16 accel
 * x/y/z (100 counts per g), +0x08 IR dots (4 x 8 bytes),
 * +0x28 u8 dev_type, +0x29 s8 err, +0x2A s16 nunchuk accel
 * x/y/z, +0x30 s8 nunchuk stick x, +0x31 s8 stick y. */
#define WN_WPAD_DATA_SIZE 0x36
/* Register/replace a trap at pc. Re-registering the same pc
 * replaces its kind (so a CLI log trap can override a default). */
int wn_wpad_hle_add(wn_wpad_hle*, uint32_t pc, int fn);
/* Register the verified USA WPAD/KPAD entry points. */
int wn_wpad_hle_add_defaults(wn_wpad_hle*);
/* Pack current host input into buf[WN_WPAD_DATA_SIZE] for a
 * connected channel 0; swing synthesizes an accel pulse.
 * Returns bytes written. */
unsigned wn_wpad_hle_pack(wn_wpad_hle*, const wii_hle_input*,
                          uint8_t *buf);
/* Queue due guest callbacks: connect/extension notifications for
 * channel 0 plus, when sampling is due, KPAD sampling callbacks.
 * Called from the KPADReadCore trap before guest KPAD code runs. */
void wn_wpad_hle_pump(wn_wpad_hle*, int sampling_due);
/* Pop one queued guest callback; returns 1 if one was returned. */
int wn_wpad_hle_pop_callback(wn_wpad_hle*, wn_wpad_pending_cb *out);
typedef struct {
  uint32_t r3;            /* guest return value */
  uint32_t write_addr;    /* guest buffer to fill, or 0 */
  unsigned write_len;     /* bytes valid in buf */
  uint8_t buf[WN_WPAD_DATA_SIZE];
  int execute_guest;      /* KPADReadCore: run original guest code
                             after queued callbacks are delivered */
} wn_wpad_dispatch_result;
/* Emulate one trapped WPAD/KPAD call. r3/r4/r5 are guest args.
 * Callbacks the call registers/completes are queued for the
 * session to invoke in guest code. */
wn_wpad_dispatch_result wn_wpad_hle_dispatch(
    wn_wpad_hle*, int fn, uint32_t r3, uint32_t r4, uint32_t r5,
    const wii_hle_input *input);
#ifdef __cplusplus
}
#endif
#endif
