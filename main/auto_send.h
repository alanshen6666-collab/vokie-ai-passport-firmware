// main/auto_send.h
// Pure policy for the device-local auto-send option and the DOWN long press.
// Kept free of ESP-IDF/LVGL so host tests cover press/expire/release and the
// host-success trigger without hardware.
//
// Auto-send is off by default. A 1000 ms DOWN hold toggles it locally and
// never emits a host button event. When enabled, a PTT result that reports
// host_state success and then ready sends one synthetic DOWN click to reuse
// the existing Vokie send_enter mapping; the BLE V1 wire format is unchanged.
#pragma once

#include <stdbool.h>
#include <stdint.h>

// A shorter DOWN hold remains a normal click that sends Enter. Keep this
// separate from the 650 ms UP/OK buttons so accidental sends do not toggle it.
#define AUTO_SEND_DOWN_LONG_MS 1000U

typedef enum {
    AUTO_SEND_DOWN_NONE = 0,
    AUTO_SEND_DOWN_CLICK,  // Short release under the same ready host context.
    AUTO_SEND_DOWN_TOGGLE, // 1000 ms hold threshold reached.
} auto_send_down_cmd_t;

typedef struct {
    bool pressed;
    bool long_fired;
    uint32_t started_ms;
    uint32_t context;
} auto_send_down_t;

// Button timer task only. Duplicate PRESS events must not restart the deadline.
static inline bool auto_send_down_press(auto_send_down_t *s, uint32_t now_ms,
                                        uint32_t context)
{
    if (s->pressed) return false;
    s->pressed = true;
    s->long_fired = false;
    s->started_ms = now_ms;
    s->context = context;
    return true;
}

// Timer or driver long edge. Returns true once when the threshold is reached
// while the key is still down, including while the host is offline.
static inline bool auto_send_down_expire(auto_send_down_t *s, uint32_t now_ms,
                                         uint32_t long_ms)
{
    if (!s->pressed || s->long_fired) return false;
    if ((uint32_t)(now_ms - s->started_ms) < long_ms) return false;
    s->long_fired = true;
    return true;
}

// Release still classifies a hold whose timer callback never ran, while never
// emitting a click after the long threshold or a host epoch change.
static inline auto_send_down_cmd_t auto_send_down_release(auto_send_down_t *s,
        uint32_t now_ms, uint32_t context, uint32_t long_ms)
{
    if (!s->pressed) return AUTO_SEND_DOWN_NONE;
    const bool held = (uint32_t)(now_ms - s->started_ms) >= long_ms;
    const bool already = s->long_fired;
    const bool valid = s->context != 0 && s->context == context;
    s->pressed = false;
    s->long_fired = false;
    if (held) return already ? AUTO_SEND_DOWN_NONE : AUTO_SEND_DOWN_TOGGLE;
    return valid ? AUTO_SEND_DOWN_CLICK : AUTO_SEND_DOWN_NONE;
}

// Only local capture and successful ptt_up enqueue can arm a result. Host
// processing updates are deliberately not inputs to this state machine.
typedef struct {
    uint32_t session;
    uint32_t epoch;
    bool submitted;
    bool succeeded;
} auto_send_result_t;

static inline void auto_send_begin(auto_send_result_t *r, uint32_t session, uint32_t epoch)
{
    *r = (auto_send_result_t){ .session = session, .epoch = epoch };
}

static inline void auto_send_cancel(auto_send_result_t *r)
{
    *r = (auto_send_result_t){0};
}

static inline void auto_send_finish(auto_send_result_t *r, uint32_t session,
                                    uint32_t epoch, bool submitted)
{
    // Cancellation or reconnect may race the worker's bounded BLE retries.
    if (!session || session != r->session || epoch != r->epoch) return;
    if (submitted) r->submitted = true;
    else auto_send_cancel(r);
}

static inline void auto_send_mark_success(auto_send_result_t *r, uint32_t session,
                                          uint32_t epoch)
{
    if (!r->submitted || session != r->session || epoch != r->epoch) return;
    r->succeeded = true;
}

static inline bool auto_send_waiting_ready(const auto_send_result_t *r, bool enabled)
{
    return r->succeeded && enabled;
}

// Host ready follows success after result processing/paste completes. Sending
// Enter on success raced ahead of that host state and was ignored.
static inline bool auto_send_consume(auto_send_result_t *r, uint32_t session,
                                     uint32_t epoch, bool enabled, bool host_ready)
{
    if (session != r->session || epoch != r->epoch) return false;
    const bool send = auto_send_waiting_ready(r, enabled) && host_ready;
    auto_send_cancel(r);
    return send;
}
