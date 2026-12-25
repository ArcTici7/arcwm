#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "arcwm_dwindle.h"
#include "arcwm_throttle_core.h"
#include "arcwm_config.h"

static void test_smart_borders(void) {
	assert(arcwm_smart_border_width(true, 2, 0, false, false) == 0);
	assert(arcwm_smart_border_width(true, 2, 1, false, false) == 0);
	assert(arcwm_smart_border_width(true, 2, 2, false, false) == 2);
	assert(arcwm_smart_border_width(false, 2, 1, false, false) == 2);
	assert(arcwm_smart_border_width(true, 2, 3, true, false) == 0);
	assert(arcwm_smart_border_width(true, 2, 3, false, true) == 0);
	printf("[PASS] smart_borders (6 assertions)\n");
}

static void test_dwindle_single_and_split(void) {
	ArcwmRect area = {0, 0, 1920, 1080};
	ArcwmDwindleConfig cfg = {
		.gaps_in = 8,
		.gaps_out = 10,
		.border_px = 2,
		.smart_borders = true,
		.default_ratio = 0.5f,
	};
	ArcwmDwindlePlacement out[8];

	/* 1 tiled + 1 floating + 1 unmanaged => smart border still 0 on lone tiled */
	ArcwmDwindleInput in1[] = {
		{.id = 1},
		{.id = 2, .is_floating = true},
		{.id = 3, .is_unmanaged = true},
	};
	size_t n = arcwm_dwindle_layout(area, &cfg, in1, 3, out, 8);
	assert(n == 1);
	assert(out[0].id == 1);
	assert(out[0].border_px == 0);
	assert(out[0].geom.x == 10 && out[0].geom.y == 10);
	assert(out[0].geom.width == 1900 && out[0].geom.height == 1060);

	/* 3 tiled windows => horizontal then vertical dwindle split */
	ArcwmDwindleInput in3[] = {
		{.id = 10},
		{.id = 20},
		{.id = 30},
	};
	n = arcwm_dwindle_layout(area, &cfg, in3, 3, out, 8);
	assert(n == 3);
	assert(out[0].border_px == 2 && out[1].border_px == 2 && out[2].border_px == 2);
	/* Left half: (1900 - 8) / 2 = 946 */
	assert(out[0].geom.x == 10 && out[0].geom.width == 946 && out[0].geom.height == 1060);
	/* Right side split vertically: height 1060 >= width 946 */
	assert(out[1].geom.x == 10 + 946 + 8);
	assert(out[1].geom.width == 946);
	assert(out[1].geom.height == 526);
	assert(out[2].geom.y == 10 + 526 + 8);
	assert(out[2].geom.height == 526);

	/* Flip split on first window => vertical first */
	in3[0].split_flipped = true;
	n = arcwm_dwindle_layout(area, &cfg, in3, 3, out, 8);
	assert(n == 3);
	assert(out[0].geom.width == 1900 && out[0].geom.height == 526);
	printf("[PASS] dwindle_layout (single, ignore float/unmanaged, 3-win spiral, flip)\n");
}

static void test_throttle_deadline_math(void) {
	/* 60 fps => 16,666,666 ns */
	ArcwmThrottleState st = {
		.background_max_fps = 60,
		.mode = ARCWM_THROTTLE_UNFOCUSED,
		.focused = false,
		.visible = true,
		.captured = false,
	};
	int64_t interval = arcwm_throttle_interval_ns(&st);
	assert(interval == 16666666LL);

	/* Focused window is never capped */
	st.focused = true;
	assert(arcwm_throttle_interval_ns(&st) == 0);

	/* Captured unfocused window stays uncapped */
	st.focused = false;
	st.captured = true;
	assert(arcwm_throttle_interval_ns(&st) == 0);

	/* hidden mode leaves visible unfocused video on 2nd monitor alone */
	st.captured = false;
	st.mode = ARCWM_THROTTLE_HIDDEN;
	st.visible = true;
	assert(arcwm_throttle_interval_ns(&st) == 0);
	st.visible = false;
	assert(arcwm_throttle_interval_ns(&st) == 16666666LL);

	/* Running deadline prevents the 1/8 leak (68 fps = 14.7 ms blocked!) */
	int64_t next = arcwm_throttle_advance(1000000000LL, 0, interval);
	assert(next == 1016666666LL);
	assert(!arcwm_throttle_slot_open(1014700000LL, next));
	assert(arcwm_throttle_slot_open(1015666666LL, next));

	/* After long idle gap, restart from now instead of bursting */
	int64_t after_idle = arcwm_throttle_advance(2000000000LL, next, interval);
	assert(after_idle == 2000000000LL + interval);

	/* Single-deadline timeout is exact */
	assert(arcwm_throttle_timeout_ms(1000000000LL, next) == 16);
	printf("[PASS] background_max_fps_core (no leak, capture exempt, hidden mode, idle reset)\n");
}

static void test_config_parser_and_includes(void) {
	const char *toml =
		"include = [\"binds.toml\", \"rules.toml\"]\n"
		"[decoration]\n"
		"enabled = true\n"
		"blur = false\n"
		"smart_borders = true\n"
		"gaps_in = 8\n"
		"gaps_out = 12\n"
		"[misc]\n"
		"background_render = false\n"
		"background_max_fps_mode = \"hidden\"\n"
		"tearing = true\n"
		"direct_scanout = true\n"
		"[xwayland]\n"
		"scaling = false\n"
		"primary_monitor = \"DP-1\"\n"
		"[[rules]]\n"
		"app_id = \"steam_app_123\"\n"
		"tearing = true\n"
		"adaptive_sync = \"fullscreen\"\n"
		"background_max_fps = 30\n"
		"floating = false\n"
		"opacity = 1.0\n";
	ArcwmConfig cfg;
	char inc[8][256];
	size_t inc_n = 0;
	arcwm_config_defaults(&cfg);
	assert(arcwm_config_parse_string(&cfg, toml, inc, &inc_n, 8) == 0);
	assert(inc_n == 2 && !strcmp(inc[0], "binds.toml") && !strcmp(inc[1], "rules.toml"));
	assert(cfg.decoration_enabled && !cfg.blur && cfg.smart_borders);
	assert(cfg.gaps_in == 8 && cfg.gaps_out == 12);
	assert(!cfg.background_render && cfg.throttle_hidden_only && cfg.tearing && cfg.direct_scanout);
	assert(!cfg.xwayland_scaling && !strcmp(cfg.xwayland_primary, "DP-1"));
	assert(cfg.rule_count == 1);
	assert(!strcmp(cfg.rules[0].app_id, "steam_app_123"));
	assert(cfg.rules[0].tearing == 1 && cfg.rules[0].adaptive_sync == ARCWM_VRR_FULLSCREEN);
	assert(cfg.rules[0].background_max_fps == 30 && cfg.rules[0].floating == 0);

	/* Safe mode disables effects and gaps */
	ArcwmConfig safe;
	arcwm_config_safe_defaults(&safe);
	assert(safe.safe_mode && !safe.decoration_enabled && !safe.blur && !safe.shadows && !safe.animations_enabled);
	assert(safe.gaps_in == 0 && safe.gaps_out == 0);
	printf("[PASS] toml_config_parser (includes, rules, xwayland, safe_mode)\n");
}

static void test_include_cycle_detection(void) {
	FILE *a = fopen("/tmp/arcwm_cyc_a.toml", "w");
	FILE *b = fopen("/tmp/arcwm_cyc_b.toml", "w");
	assert(a && b);
	fputs("include = [\"arcwm_cyc_b.toml\"]\n", a);
	fputs("include = [\"arcwm_cyc_a.toml\"]\n", b);
	fclose(a);
	fclose(b);
	ArcwmConfig cfg;
	arcwm_config_defaults(&cfg);
	assert(arcwm_config_load_file(&cfg, "/tmp/arcwm_cyc_a.toml") == -3);
	remove("/tmp/arcwm_cyc_a.toml");
	remove("/tmp/arcwm_cyc_b.toml");
	printf("[PASS] include_cycle_detection (caught A->B->A)\n");
}

int main(void) {
	test_smart_borders();
	test_dwindle_single_and_split();
	test_throttle_deadline_math();
	test_config_parser_and_includes();
	test_include_cycle_detection();
	printf("\nAll 5 ArcWM headless C test suites passed.\n");
	return 0;
}
