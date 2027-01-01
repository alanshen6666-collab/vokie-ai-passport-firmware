#include "ptt_hold.h"
#include <assert.h>
#include <stdio.h>

static ptt_up_cmd_t cmd(bool host_ready, bool recording, bool busy, bool hold,
                        button_edge_t edge, button_action_t action)
{
    return ptt_up_command(edge, host_ready, recording, busy, hold, action);
}

static void test_transitions(void)
{
    button_gesture_t gesture = {0};
    const button_edge_t press = BUTTON_EDGE_PRESS, release = BUTTON_EDGE_RELEASE;
    const button_edge_t timer = BUTTON_EDGE_LONG;
#define STEP(edge, ms, epoch, recording, busy, hold) \
    ptt_up_command(edge, (epoch) != 0, recording, busy, hold, \
                   button_gesture_update(&gesture, edge, ms, epoch, 650))

    // Idle press starts capture immediately; a short release leaves the
    // click-toggled capture running because the caller clears hold on release.
    assert(STEP(press, 0, 1, false, false, false) == PTT_UP_START_PRESS);
    assert(STEP(release, 80, 1, true, false, true) == PTT_UP_NONE);

    // A press during an existing capture waits for the release click to stop.
    assert(STEP(press, 100, 1, true, false, false) == PTT_UP_NONE);
    assert(STEP(release, 180, 1, true, false, false) == PTT_UP_STOP_CLICK);

    // Report busy once on press, whether or not it clears before release.
    assert(STEP(press, 200, 1, false, true, false) == PTT_UP_BLOCKED);
    assert(STEP(release, 280, 1, false, true, false) == PTT_UP_NONE);
    assert(STEP(press, 300, 1, false, true, false) == PTT_UP_BLOCKED);
    assert(STEP(release, 380, 1, false, false, false) == PTT_UP_NONE);

    assert(STEP(press, 400, 1, false, true, false) == PTT_UP_BLOCKED);
    assert(STEP(timer, 1050, 1, false, true, false) == PTT_UP_NONE);
    assert(STEP(release, 1051, 1, false, true, false) == PTT_UP_NONE);

    // Classify just below, at, and above the threshold without a LONG event.
    for (uint32_t held_ms = 649; held_ms <= 651; ++held_ms) {
        uint32_t t = 2000 + (held_ms - 649) * 700;
        assert(STEP(press, t, 1, false, false, false) == PTT_UP_START_PRESS);
        assert(STEP(release, t + held_ms, 1, true, false, true) ==
               (held_ms < 650 ? PTT_UP_NONE : PTT_UP_STOP_HOLD));
    }

    // Host error or disconnect cancels recording before release; release is safe.
    for (uint32_t epoch = 1; epoch <= 2; ++epoch) {
        uint32_t t = 4000 + epoch * 1000;
        assert(STEP(press, t, 1, false, false, false) == PTT_UP_START_PRESS);
        assert(STEP(timer, t + 650, 1, true, false, true) == PTT_UP_NONE);
        assert(STEP(release, t + 800, epoch, false, false, true) == PTT_UP_NONE);
    }
    // A release after reconnect also ends without producing input.
    assert(STEP(press, 7000, 2, false, false, false) == PTT_UP_START_PRESS);
    assert(STEP(release, 7080, 3, false, false, false) == PTT_UP_NONE);
#undef STEP
}

int main(void)
{
    test_transitions();
    // Idle press only starts when the host is ready and not busy.
    assert(cmd(true, false, false, false, BUTTON_EDGE_PRESS, BUTTON_ACTION_NONE) == PTT_UP_START_PRESS);
    assert(cmd(false, false, false, false, BUTTON_EDGE_PRESS, BUTTON_ACTION_NONE) == PTT_UP_NONE);
    assert(cmd(true, true, false, false, BUTTON_EDGE_PRESS, BUTTON_ACTION_NONE) == PTT_UP_NONE);
    assert(cmd(true, false, true, false, BUTTON_EDGE_PRESS, BUTTON_ACTION_NONE) == PTT_UP_BLOCKED);

    // A short release of a press-owned capture keeps recording.
    assert(cmd(true, true, false, true, BUTTON_EDGE_RELEASE, BUTTON_ACTION_CLICK) == PTT_UP_NONE);
    // Held release submits even while busy or after host loss.
    assert(cmd(true, true, false, true, BUTTON_EDGE_RELEASE, BUTTON_ACTION_LONG) == PTT_UP_STOP_HOLD);
    assert(cmd(true, true, false, true, BUTTON_EDGE_RELEASE, BUTTON_ACTION_NONE) == PTT_UP_STOP_HOLD);
    assert(cmd(true, true, true, true, BUTTON_EDGE_RELEASE, BUTTON_ACTION_NONE) == PTT_UP_STOP_HOLD);
    assert(cmd(false, true, false, true, BUTTON_EDGE_RELEASE, BUTTON_ACTION_NONE) == PTT_UP_STOP_HOLD);
    // Release after that capture was already cancelled clears state safely.
    assert(cmd(true, false, false, true, BUTTON_EDGE_RELEASE, BUTTON_ACTION_NONE) == PTT_UP_NONE);
    assert(cmd(true, false, false, true, BUTTON_EDGE_RELEASE, BUTTON_ACTION_CLICK) == PTT_UP_NONE);

    // Click stop on a pre-existing capture; busy does not block the stop.
    assert(cmd(true, true, false, false, BUTTON_EDGE_RELEASE, BUTTON_ACTION_CLICK) == PTT_UP_STOP_CLICK);
    assert(cmd(true, true, true, false, BUTTON_EDGE_RELEASE, BUTTON_ACTION_CLICK) == PTT_UP_STOP_CLICK);
    // Busy was already reported at press.
    assert(cmd(true, false, true, false, BUTTON_EDGE_RELEASE, BUTTON_ACTION_CLICK) == PTT_UP_NONE);
    // No host handshake ignores every gesture.
    assert(cmd(false, false, false, false, BUTTON_EDGE_RELEASE, BUTTON_ACTION_CLICK) == PTT_UP_NONE);
    assert(cmd(false, false, false, false, BUTTON_EDGE_LONG, BUTTON_ACTION_LONG) == PTT_UP_NONE);
    assert(cmd(false, true, false, false, BUTTON_EDGE_RELEASE, BUTTON_ACTION_CLICK) == PTT_UP_NONE);

    // Long edge never starts or toggles a capture; capture state only changes
    // on press/release. Long press during an existing capture is ignored.
    assert(cmd(true, false, false, false, BUTTON_EDGE_LONG, BUTTON_ACTION_LONG) == PTT_UP_NONE);
    assert(cmd(true, true, false, false, BUTTON_EDGE_LONG, BUTTON_ACTION_LONG) == PTT_UP_NONE);
    assert(cmd(true, true, false, false, BUTTON_EDGE_RELEASE, BUTTON_ACTION_NONE) == PTT_UP_NONE);

    // Combined gesture + policy trace: zero-latency hold-to-talk.
    button_gesture_t g = {0};
    bool host = true, recording = false, busy = false, hold = false;
    button_action_t a = button_gesture_update(&g, BUTTON_EDGE_PRESS, 1000, 1, 650);
    assert(a == BUTTON_ACTION_NONE);
    assert(ptt_up_command(BUTTON_EDGE_PRESS, host, recording, busy, hold, a) == PTT_UP_START_PRESS);
    recording = true;
    hold = true;
    a = button_gesture_update(&g, BUTTON_EDGE_LONG, 1650, 1, 650);
    assert(a == BUTTON_ACTION_LONG);
    assert(ptt_up_command(BUTTON_EDGE_LONG, host, recording, busy, hold, a) == PTT_UP_NONE);
    // A duplicate driver LONG edge is ignored.
    a = button_gesture_update(&g, BUTTON_EDGE_LONG, 1660, 1, 650);
    assert(a == BUTTON_ACTION_NONE);
    a = button_gesture_update(&g, BUTTON_EDGE_RELEASE, 1900, 1, 650);
    assert(a == BUTTON_ACTION_NONE);
    assert(ptt_up_command(BUTTON_EDGE_RELEASE, host, recording, busy, hold, a) == PTT_UP_STOP_HOLD);
    recording = false;
    hold = false;

    // Click toggle: start on press, keep capture on short release, stop on the
    // next short release.
    assert(button_gesture_update(&g, BUTTON_EDGE_PRESS, 2000, 1, 650) == BUTTON_ACTION_NONE);
    assert(ptt_up_command(BUTTON_EDGE_PRESS, host, recording, busy, hold, BUTTON_ACTION_NONE) == PTT_UP_START_PRESS);
    recording = true;
    hold = true;
    a = button_gesture_update(&g, BUTTON_EDGE_RELEASE, 2080, 1, 650);
    assert(a == BUTTON_ACTION_CLICK);
    assert(ptt_up_command(BUTTON_EDGE_RELEASE, host, recording, busy, hold, a) == PTT_UP_NONE);
    hold = false;
    assert(button_gesture_update(&g, BUTTON_EDGE_PRESS, 2400, 1, 650) == BUTTON_ACTION_NONE);
    assert(ptt_up_command(BUTTON_EDGE_PRESS, host, recording, busy, hold, BUTTON_ACTION_NONE) == PTT_UP_NONE);
    a = button_gesture_update(&g, BUTTON_EDGE_RELEASE, 2480, 1, 650);
    assert(a == BUTTON_ACTION_CLICK);
    assert(ptt_up_command(BUTTON_EDGE_RELEASE, host, recording, busy, hold, a) == PTT_UP_STOP_CLICK);
    recording = false;

    // A long press that begins while click capture is active stays ignored,
    // and its release leaves the capture running.
    recording = true;
    assert(button_gesture_update(&g, BUTTON_EDGE_PRESS, 3000, 1, 650) == BUTTON_ACTION_NONE);
    assert(ptt_up_command(BUTTON_EDGE_PRESS, host, recording, busy, hold, BUTTON_ACTION_NONE) == PTT_UP_NONE);
    a = button_gesture_update(&g, BUTTON_EDGE_LONG, 3650, 1, 650);
    assert(a == BUTTON_ACTION_LONG);
    assert(ptt_up_command(BUTTON_EDGE_LONG, host, recording, busy, hold, a) == PTT_UP_NONE);
    a = button_gesture_update(&g, BUTTON_EDGE_RELEASE, 3800, 1, 650);
    assert(a == BUTTON_ACTION_NONE);
    assert(ptt_up_command(BUTTON_EDGE_RELEASE, host, recording, busy, hold, a) == PTT_UP_NONE);

    puts("PTT hold gesture tests: PASS");
    return 0;
}
