/* Extracted verbatim (milestone 6) from Gabe's WiiNative
 * runtime/hle/wii_hle.h lines 1040-1067: button bits + host input
 * struct, so his actual wpad_hle.c compiles unchanged in the recomp
 * runtime without dragging in the 81KB interpreter HLE header.
 * GPL: see NOTICE/LICENSE. */
#ifndef WN_WII_HLE_INPUT_H
#define WN_WII_HLE_INPUT_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* Wiimote/Nunchuk button bits for WN_HLE_SC_INPUT_READ r3. WiiNative
 * internal layout: low 16 bits Wiimote, high 16 bits Nunchuk. */
enum {
    WN_WII_BTN_A = 1u << 0,
    WN_WII_BTN_B = 1u << 1,
    WN_WII_BTN_ONE = 1u << 2,
    WN_WII_BTN_TWO = 1u << 3,
    WN_WII_BTN_PLUS = 1u << 4,
    WN_WII_BTN_MINUS = 1u << 5,
    WN_WII_BTN_HOME = 1u << 6,
    WN_WII_BTN_UP = 1u << 7,
    WN_WII_BTN_DOWN = 1u << 8,
    WN_WII_BTN_LEFT = 1u << 9,
    WN_WII_BTN_RIGHT = 1u << 10,
    WN_WII_NUNCHUK_C = 1u << 16,
    WN_WII_NUNCHUK_Z = 1u << 17,
    /* Host-side sword-swing request (touch Sword / controller B).
     * Not a Wii Remote button: motion input is not modelled yet. */
    WN_WII_BTN_SWING = 1u << 20
};

/* Host-set controller state. Sticks are signed -128..127; the syscall
 * packs them into r4 as bytes [nunchuk_y, nunchuk_x, wiimote_y,
 * wiimote_x] from most to least significant. */
typedef struct {
    uint32_t buttons;
    int8_t wiimote_stick_x, wiimote_stick_y;
    int8_t nunchuk_stick_x, nunchuk_stick_y;
} wii_hle_input;
#ifdef __cplusplus
}
#endif
#endif
