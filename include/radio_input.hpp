/*
 * ps5-native-app-boilerplate - ProsperoLight component.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef RADIO_INPUT_HPP
#define RADIO_INPUT_HPP

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    RADIO_INPUT_CROSS,
    RADIO_INPUT_CIRCLE,
    RADIO_INPUT_SQUARE,
    RADIO_INPUT_TRIANGLE,
    RADIO_INPUT_OPTIONS,
    RADIO_INPUT_L1,
    RADIO_INPUT_R1,
    RADIO_INPUT_UP,
    RADIO_INPUT_DOWN,
    RADIO_INPUT_LEFT,
    RADIO_INPUT_RIGHT,
    RADIO_INPUT_COUNT
} radio_input_key_t;

typedef struct {
    radio_input_key_t key;
    bool pressed;
} radio_input_event_t;

#define RADIO_INPUT_TOUCH_CAPACITY 2U

typedef struct {
    uint16_t x;
    uint16_t y;
    int8_t id;
} radio_input_touch_t;

typedef struct {
    uint32_t buttons;
    uint8_t left_x, left_y, right_x, right_y;
    uint8_t left_trigger, right_trigger;
    uint8_t touch_count;
    radio_input_touch_t touches[RADIO_INPUT_TOUCH_CAPACITY];
    float orientation_x, orientation_y, orientation_z, orientation_w;
    float acceleration_x, acceleration_y, acceleration_z;
    float angular_velocity_x, angular_velocity_y, angular_velocity_z;
    uint64_t timestamp;
    bool connected;
} radio_input_pad_state_t;

/* scePad button bit of a physical touchpad click. */
#define RADIO_INPUT_PAD_BUTTON_TOUCHPAD 0x00100000U

/* scePad bits of the Options + Triangle chord that stands in for the PS
 * button during a stream: the jailbroken console's own system takes the real
 * PS button, so the app never sees it. */
#define RADIO_INPUT_PAD_BUTTON_OPTIONS 0x00000008U
#define RADIO_INPUT_PAD_BUTTON_TRIANGLE 0x00001000U

/* True while Options and Triangle are both held; clears both from *buttons so
 * only the PS button reaches the remote console. */
static inline bool radio_input_take_ps_chord(uint32_t *buttons)
{
    const uint32_t chord = RADIO_INPUT_PAD_BUTTON_OPTIONS | RADIO_INPUT_PAD_BUTTON_TRIANGLE;
    if ((*buttons & chord) != chord)
        return false;
    *buttons &= ~chord;
    return true;
}

/* How many of pad's touchpad contacts to send to the console. With touch
 * forwarding off they go out only while the touchpad is physically pressed:
 * a click still carries its position (games that tell left- from right-half
 * presses), but a finger that only rests on the pad is never sent, since PS5
 * Remote Play can turn that into a touchpad click (chiaki-ng issue 894). */
static inline uint8_t radio_input_forwarded_touch_count(const radio_input_pad_state_t *pad,
                                                        bool forward_touch)
{
    if (forward_touch || (pad->buttons & RADIO_INPUT_PAD_BUTTON_TOUCHPAD) != 0)
        return pad->touch_count;
    return 0;
}

bool radio_input_init(void);
void radio_input_poll(void);
bool radio_input_next(radio_input_event_t * event);
bool radio_input_pressed(radio_input_key_t key);
bool radio_input_pad_state(radio_input_pad_state_t *state);
bool radio_input_reset_orientation(void);
bool radio_input_set_vibration(uint8_t low_frequency, uint8_t high_frequency);
bool radio_input_clear_haptic_audio(void);
bool radio_input_set_haptic_audio(const int16_t *samples, size_t frame_count,
                                  uint8_t intensity);
/* Call before a stream starts: its first haptic frame then tries native
 * DualSense haptics (vibration audio port + advanced vibration mode). */
void radio_input_begin_haptics(void);
/* Call when the stream ends: closes the vibration audio port, restores
 * compatible vibration and ignores late haptic frames until the next begin. */
void radio_input_end_haptics(void);
bool radio_input_set_trigger_effects(uint8_t left_type, const uint8_t left[10],
                                     uint8_t right_type, const uint8_t right[10],
                                     uint8_t intensity);
bool radio_input_clear_trigger_effects(void);
/* Local DualSense check without a cloud stream.
 * mode 0=clear, 1=feedback, 2=weapon, 3=vibration.
 * Returns the raw scePadSetTriggerEffect result (0 on success). */
int radio_input_run_trigger_test(int mode);
int radio_input_last_privilege_result(void);
int radio_input_last_trigger_result(void);
void radio_input_shutdown(void);

#ifdef __cplusplus
}
#endif

#endif
