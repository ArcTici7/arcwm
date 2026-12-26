/* ArcWM background_max_fps deadline scheduler (pure C, wlroots-free).
 *
 * Fixes both issues from the original MangoWM max_fps patch:
 *  1. Running deadline (next_ns) with 1 ms slack instead of 1/8-interval drift.
 *  2. Exact single-deadline wake time (no 4 ms polling skew).
 * Also adds:
 *  - hidden vs unfocused mode selection
 *  - capture exemption (streaming/recording an unfocused window stays uncapped)
 *  - flush-on-focus helper support */
#ifndef ARCWM_THROTTLE_CORE_H
#define ARCWM_THROTTLE_CORE_H

#include <stdbool.h>
#include <stdint.h>

#define ARCWM_THROTTLE_SLACK_NS 1000000LL /* 1 ms */

typedef enum {
	ARCWM_THROTTLE_UNFOCUSED = 0,
	ARCWM_THROTTLE_HIDDEN = 1,
} ArcwmThrottleMode;

typedef struct {
	int background_max_fps;  /* 0 disables throttling */
	ArcwmThrottleMode mode;
	bool focused;
	bool visible;
	bool captured;           /* true while screencopy/image-capture is active */
	bool killing;
} ArcwmThrottleState;

/* Minimum nanoseconds between released buffers, or 0 if uncapped. */
static inline int64_t
arcwm_throttle_interval_ns(const ArcwmThrottleState *st)
{
	if (!st || st->background_max_fps <= 0 || st->killing || st->captured)
		return 0;
	if (st->mode == ARCWM_THROTTLE_HIDDEN) {
		if (st->visible)
			return 0;
	} else {
		if (st->focused && st->visible)
			return 0;
	}
	return 1000000000LL / (int64_t)st->background_max_fps;
}

static inline bool
arcwm_throttle_slot_open(int64_t now_ns, int64_t next_ns)
{
	return now_ns >= next_ns - ARCWM_THROTTLE_SLACK_NS;
}

/* Advance the running deadline without bursting after an idle gap. */
static inline int64_t
arcwm_throttle_advance(int64_t now_ns, int64_t next_ns, int64_t interval_ns)
{
	int64_t base = (next_ns == 0 || now_ns - next_ns > interval_ns)
			? now_ns : next_ns;
	return base + interval_ns;
}

/* Milliseconds until next_ns (minimum 1 ms when overdue or soon). */
static inline int
arcwm_throttle_timeout_ms(int64_t now_ns, int64_t next_ns)
{
	int64_t diff = (next_ns - ARCWM_THROTTLE_SLACK_NS) - now_ns;
	int64_t ms;
	if (diff <= 0)
		return 1;
	ms = (diff + 999999LL) / 1000000LL;
	if (ms < 1)
		return 1;
	if (ms > 1000)
		return 1000;
	return (int)ms;
}

#endif /* ARCWM_THROTTLE_CORE_H */
