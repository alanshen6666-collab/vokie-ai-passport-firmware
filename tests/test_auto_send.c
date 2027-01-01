#include "auto_send.h"
#include "ptt_hold.h"
#include <assert.h>
#include <stdio.h>

static auto_send_down_cmd_t press_then_release(uint32_t press_ms,
                                               uint32_t release_ms,
                                               uint32_t press_ctx,
                                               uint32_t release_ctx)
{
    auto_send_down_t state = {0};
    assert(auto_send_down_press(&state, press_ms, press_ctx));
    // Duplicate PRESS events must not reset the hold deadline.
    assert(!auto_send_down_press(&state, press_ms + 200, press_ctx));
    return auto_send_down_release(&state, release_ms, release_ctx,
                                  AUTO_SEND_DOWN_LONG_MS);
}

static void test_down_gesture(void)
{
    // The existing click mapping requires the same ready host context.
    assert(press_then_release(1000, 1080, 1, 1) == AUTO_SEND_DOWN_CLICK);
    assert(press_then_release(1000, 1080, 0, 1) == AUTO_SEND_DOWN_NONE);
    assert(press_then_release(1000, 1080, 1, 0) == AUTO_SEND_DOWN_NONE);
    assert(press_then_release(1000, 1080, 1, 2) == AUTO_SEND_DOWN_NONE);

    // The old 650 ms UP/OK threshold and a sub-second release remain clicks.
    assert(press_then_release(1500, 2150, 1, 1) == AUTO_SEND_DOWN_CLICK);
    assert(press_then_release(2500, 3499, 1, 1) == AUTO_SEND_DOWN_CLICK);

    // A 1000 ms hold toggles offline; a 999 ms release does not.
    assert(press_then_release(4000, 5000, 0, 0) == AUTO_SEND_DOWN_TOGGLE);
    assert(press_then_release(5500, 6499, 0, 0) == AUTO_SEND_DOWN_NONE);

    // Timer expiry is idempotent and requires the real 1000 ms threshold.
    auto_send_down_t held = {0};
    assert(auto_send_down_press(&held, 7000, 1));
    assert(!auto_send_down_expire(&held, 7999, AUTO_SEND_DOWN_LONG_MS));
    assert(auto_send_down_expire(&held, 8000, AUTO_SEND_DOWN_LONG_MS));
    assert(!auto_send_down_expire(&held, 8100, AUTO_SEND_DOWN_LONG_MS));
    // Release after the timer toggled must not click or toggle again.
    assert(auto_send_down_release(&held, 8200, 1, AUTO_SEND_DOWN_LONG_MS) ==
           AUTO_SEND_DOWN_NONE);

    // A second press after a long hold starts a fresh short click.
    assert(auto_send_down_press(&held, 9000, 1));
    assert(auto_send_down_release(&held, 9080, 1, AUTO_SEND_DOWN_LONG_MS) ==
           AUTO_SEND_DOWN_CLICK);

    // The driver's 650 ms LONG callback does not toggle early; the dedicated
    // 1000 ms timer then triggers once, and later driver callbacks are ignored.
    assert(auto_send_down_press(&held, 10000, 1));
    assert(!auto_send_down_expire(&held, 10650, AUTO_SEND_DOWN_LONG_MS));
    assert(!auto_send_down_expire(&held, 10999, AUTO_SEND_DOWN_LONG_MS));
    assert(auto_send_down_expire(&held, 11000, AUTO_SEND_DOWN_LONG_MS));
    assert(!auto_send_down_expire(&held, 11050, AUTO_SEND_DOWN_LONG_MS));
    assert(auto_send_down_release(&held, 11100, 1, AUTO_SEND_DOWN_LONG_MS) ==
           AUTO_SEND_DOWN_NONE);

    // If the timer dies before release, the release itself crosses the
    // threshold exactly once; a late timer callback must be ignored.
    assert(auto_send_down_press(&held, 12000, 0));
    assert(auto_send_down_release(&held, 13000, 0, AUTO_SEND_DOWN_LONG_MS) ==
           AUTO_SEND_DOWN_TOGGLE);
    assert(!auto_send_down_expire(&held, 13010, AUTO_SEND_DOWN_LONG_MS));

    // 32-bit millisecond wrap-around preserves the hold duration.
    assert(auto_send_down_press(&held, UINT32_MAX - 100, 0));
    assert(!auto_send_down_expire(&held, 898, AUTO_SEND_DOWN_LONG_MS));
    assert(auto_send_down_expire(&held, 899, AUTO_SEND_DOWN_LONG_MS));
    assert(auto_send_down_release(&held, 950, 0, AUTO_SEND_DOWN_LONG_MS) ==
           AUTO_SEND_DOWN_NONE);

    // A stray release without press, or repeated release, does nothing.
    assert(auto_send_down_release(&held, 14000, 1, AUTO_SEND_DOWN_LONG_MS) ==
           AUTO_SEND_DOWN_NONE);
}

static void test_success_trigger(void)
{
    auto_send_result_t result = {0};
    // Host processing never begins a local PTT, including after success.
    assert(!auto_send_consume(&result, 1, 1, true, true));
    auto_send_begin(&result, 1, 1);
    auto_send_finish(&result, 1, 1, true);
    assert(!auto_send_waiting_ready(&result, true));
    // Success arms the result; only the following ready consumes it.
    auto_send_mark_success(&result, 1, 1);
    assert(!auto_send_waiting_ready(&result, false));
    assert(ptt_up_command(BUTTON_EDGE_PRESS, true, false,
                          auto_send_waiting_ready(&result, true), false,
                          BUTTON_ACTION_NONE) == PTT_UP_BLOCKED);
    const bool enter_pending = auto_send_consume(&result, 1, 1, true, true);
    assert(enter_pending);
    assert(!auto_send_waiting_ready(&result, true));
    assert(ptt_up_command(BUTTON_EDGE_PRESS, true, false, enter_pending, false,
                          BUTTON_ACTION_NONE) == PTT_UP_BLOCKED);
    assert(ptt_up_command(BUTTON_EDGE_RELEASE, true, false, false, false,
                          BUTTON_ACTION_CLICK) == PTT_UP_NONE);
    assert(ptt_up_command(BUTTON_EDGE_PRESS, true, false, false, false,
                          BUTTON_ACTION_NONE) == PTT_UP_START_PRESS);
    auto_send_finish(&result, 1, 1, true);
    auto_send_mark_success(&result, 1, 1);
    assert(!auto_send_consume(&result, 1, 1, true, true));

    // A ready before any success cancels the opportunity.
    auto_send_begin(&result, 7, 1);
    auto_send_finish(&result, 7, 1, true);
    assert(!auto_send_consume(&result, 7, 1, true, true));
    auto_send_mark_success(&result, 7, 1);
    assert(!auto_send_consume(&result, 7, 1, true, true));

    // Success reported before the submit is complete cannot qualify it.
    auto_send_begin(&result, 8, 1);
    auto_send_mark_success(&result, 8, 1);
    auto_send_finish(&result, 8, 1, true);
    assert(!auto_send_consume(&result, 8, 1, true, true));

    // OK during capture or a pending enqueue invalidates its later completion.
    auto_send_begin(&result, 2, 1);
    auto_send_cancel(&result);
    auto_send_finish(&result, 2, 1, true);
    assert(!auto_send_consume(&result, 2, 1, true, true));
    // OK, error or a disconnect after submission also revokes the result.
    auto_send_begin(&result, 3, 1);
    auto_send_finish(&result, 3, 1, true);
    auto_send_mark_success(&result, 3, 1);
    auto_send_cancel(&result);
    assert(!auto_send_waiting_ready(&result, true));
    assert(!auto_send_consume(&result, 3, 1, true, true));
    auto_send_begin(&result, 4, 1);
    auto_send_finish(&result, 4, 1, false);
    assert(!auto_send_consume(&result, 4, 1, true, true));

    // A stale worker cannot arm or cancel a new capture after reconnect.
    auto_send_begin(&result, 4, 2);
    auto_send_finish(&result, 4, 1, true);
    assert(!result.submitted);
    auto_send_finish(&result, 4, 2, true);
    auto_send_mark_success(&result, 3, 2);
    assert(!result.succeeded);
    auto_send_mark_success(&result, 4, 2);
    auto_send_finish(&result, 3, 2, false);
    assert(!auto_send_consume(&result, 4, 1, true, true));
    assert(auto_send_consume(&result, 4, 2, true, true));

    // Ready consumes the opportunity even when disabled or not ready.
    auto_send_begin(&result, 5, 2);
    auto_send_finish(&result, 5, 2, true);
    auto_send_mark_success(&result, 5, 2);
    assert(!auto_send_consume(&result, 5, 2, false, true));
    assert(!auto_send_consume(&result, 5, 2, true, true));
    auto_send_begin(&result, 6, 2);
    auto_send_finish(&result, 6, 2, true);
    auto_send_mark_success(&result, 6, 2);
    assert(!auto_send_consume(&result, 6, 2, true, false));
    assert(!auto_send_consume(&result, 6, 2, true, true));
}

int main(void)
{
    test_down_gesture();
    test_success_trigger();
    puts("Auto-send policy tests: PASS");
    return 0;
}
