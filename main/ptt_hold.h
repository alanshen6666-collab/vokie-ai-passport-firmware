// main/ptt_hold.h
// Pure decision policy for the UP voice key. Kept free of ESP-IDF/LVGL so the
// click-toggle and hold-to-talk rules can be covered by host tests.
//
// A press while idle starts capture immediately so the first spoken word is
// not lost to gesture disambiguation. Releasing before the hold threshold
// keeps the capture running (the existing click-to-toggle start); holding
// past the threshold makes the release finish the current frame and submit
// the recording. A press during an existing capture still waits for the
// release click to stop it.
#pragma once

#include "button_gesture.h"
#include <stdbool.h>

typedef enum {
    PTT_UP_NONE = 0,
    PTT_UP_START_PRESS,
    PTT_UP_STOP_CLICK,
    PTT_UP_STOP_HOLD,
    PTT_UP_BLOCKED,
} ptt_up_cmd_t;

// host_ready: connection established and host handshake completed.
// recording: capture currently active.
// busy: finishing a capture, waiting for the host result or auto-sending.
// hold_active: current capture was started by this UP press.
// action: classified button_gesture_update() action for this edge.
//
// Release is evaluated before the host check so a press-started capture can
// never remain open; the caller clears its own hold flag on every release.
static inline ptt_up_cmd_t ptt_up_command(button_edge_t edge,
                                          bool host_ready, bool recording,
                                          bool busy, bool hold_active,
                                          button_action_t action)
{
    if (edge == BUTTON_EDGE_PRESS) {
        if (!host_ready || recording) return PTT_UP_NONE;
        return busy ? PTT_UP_BLOCKED : PTT_UP_START_PRESS;
    }
    if (edge == BUTTON_EDGE_RELEASE) {
        if (hold_active) {
            if (!recording) return PTT_UP_NONE;
            // A short release is the click-to-start toggle: keep recording.
            // Any held release finishes and submits the recording.
            return action == BUTTON_ACTION_CLICK ? PTT_UP_NONE : PTT_UP_STOP_HOLD;
        }
        if (host_ready && recording && action == BUTTON_ACTION_CLICK)
            return PTT_UP_STOP_CLICK;
    }
    return PTT_UP_NONE;
}
