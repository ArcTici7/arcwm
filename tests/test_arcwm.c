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
	ArcwmDwindleInput in1[] = {
		{.id = 1},
		{.id = 2, .is_floating = true},
		{.id = 3, .is_unmanaged = true},
	};
	ArcwmDwindleInput in3[] = {
		{.id = 10},
		{.id = 20},
		{.id = 30},
	};
	size_t n;

	n = arcwm_dwindle_layout(area, &cfg, in1, 3, out, 8);
	assert(n == 1);
	assert(out[0].id == 1);
	assert(out[0].border_px == 0);
	assert(out[0].geom.x == 10 && out[0].geom.y == 10);
	assert(out[0].geom.width == 1900 && out[0].geom.height == 1060);

	n = arcwm_dwindle_layout(area, &cfg, in3, 3, out, 8);
	assert(n == 3);
	assert(out[0].border_px == 2 && out[1].border_px == 2 && out[2].border_px == 2);
	assert(out[0].geom.x == 10 && out[0].geom.width == 946 && out[0].geom.height == 1060);
	assert(out[1].geom.x == 10 + 946 + 8);
	assert(out[1].geom.width == 946);
	assert(out[1].geom.height == 526);
	assert(out[2].geom.y == 10 + 526 + 8);
	assert(out[2].geom.height == 526);

	in3[0].split_flipped = true;
	n = arcwm_dwindle_layout(area, &cfg, in3, 3, out, 8);
	assert(n == 3);
	assert(out[0].geom.width == 1900 && out[0].geom.height == 526);
	printf("[PASS] dwindle_layout (single, ignore float/unmanaged, 3-win spiral, flip)\n");
}

static void test_throttle_deadline_math(void) {
	ArcwmThrottleState st = {
		.background_max_fps = 60,
		.mode = ARCWM_THROTTLE_UNFOCUSED,
		.focused = false,
		.visible = true,
		.captured = false,
	};
	int64_t interval = arcwm_throttle_interval_ns(&st);
	int64_t next;
	int64_t after_idle;

	assert(interval == 16666666LL);

	st.focused = true;
	assert(arcwm_throttle_interval_ns(&st) == 0);

	st.focused = false;
	st.captured = true;
	assert(arcwm_throttle_interval_ns(&st) == 0);

	st.captured = false;
	st.mode = ARCWM_THROTTLE_HIDDEN;
	st.visible = true;
	assert(arcwm_throttle_interval_ns(&st) == 0);
	st.visible = false;
	assert(arcwm_throttle_interval_ns(&st) == 16666666LL);

	next = arcwm_throttle_advance(1000000000LL, 0, interval);
	assert(next == 1016666666LL);
	assert(!arcwm_throttle_slot_open(1014700000LL, next));
	assert(arcwm_throttle_slot_open(1015666666LL, next));

	after_idle = arcwm_throttle_advance(2000000000LL, next, interval);
	assert(after_idle == 2000000000LL + interval);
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
	ArcwmConfig safe;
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

	arcwm_config_safe_defaults(&safe);
	assert(safe.safe_mode && !safe.decoration_enabled && !safe.blur && !safe.shadows && !safe.animations_enabled);
	assert(safe.gaps_in == 0 && safe.gaps_out == 0);
	printf("[PASS] toml_config_parser (includes, rules, xwayland, safe_mode)\n");
}

static void test_include_cycle_detection(void) {
	FILE *a = fopen("/tmp/arcwm_cyc_a.toml", "w");
	FILE *b = fopen("/tmp/arcwm_cyc_b.toml", "w");
	ArcwmConfig cfg;

	assert(a && b);
	fputs("include = [\"arcwm_cyc_b.toml\"]\n", a);
	fputs("include = [\"arcwm_cyc_a.toml\"]\n", b);
	fclose(a);
	fclose(b);
	arcwm_config_defaults(&cfg);
	assert(arcwm_config_load_file(&cfg, "/tmp/arcwm_cyc_a.toml") == -3);
	remove("/tmp/arcwm_cyc_a.toml");
	remove("/tmp/arcwm_cyc_b.toml");
	printf("[PASS] include_cycle_detection (caught A->B->A)\n");
}

static void test_drag_float_and_rule_matching(void) {
	ArcwmRect orig = {10, 10, 946, 1060};
	ArcwmRect area = {0, 0, 1920, 1080};
	ArcwmRect shrunk = arcwm_drag_float_geom(orig, area, 400, 300);
	ArcwmWinRule r;

	assert(shrunk.width == 586 && shrunk.height == 640);
	assert(shrunk.x >= 0 && shrunk.y >= 0);
	assert(shrunk.x + shrunk.width <= area.width);
	assert(shrunk.y + shrunk.height <= area.height);

	memset(&r, 0, sizeof(r));
	strcpy(r.app_id, "steam_app_");
	assert(arcwm_rule_matches(&r, "steam_app_730", "Counter-Strike 2"));
	assert(!arcwm_rule_matches(&r, "foot", "zsh"));
	strcpy(r.title, "Counter-Strike");
	assert(arcwm_rule_matches(&r, "steam_app_730", "Counter-Strike 2"));
	assert(!arcwm_rule_matches(&r, "steam_app_730", "Terraria"));
	{
		char path[256];
		if (arcwm_config_default_path(path, sizeof(path)) == 0)
			assert(strstr(path, "/arcwm/config.toml") != NULL);
	}
	printf("[PASS] drag_float_and_rule_matching (clamp, shrink, substring match)\n");
}


static ArcwmRect find_rect(const ArcwmDwindleTreePlacement *out, size_t n, uintptr_t id) {
	size_t i;
	ArcwmRect empty = {0, 0, 0, 0};
	for (i = 0; i < n; i++) {
		if (out[i].id == id)
			return out[i].geom;
	}
	assert(0 && "id not found in placement list");
	return empty;
}

static void test_dwindle_bsp_tree(void) {
	ArcwmDwindleTree tree;
	ArcwmDwindleConfig cfg = {
		.gaps_in = 0,
		.gaps_out = 0,
		.border_px = 2,
		.smart_borders = true,
		.default_ratio = 0.5f,
	};
	ArcwmRect area = {0, 0, 1920, 1080};
	ArcwmDwindleTreePlacement out[16];
	ArcwmRect a, b, c, d;
	size_t n;
	bool horiz = false, first = false;
	uintptr_t ids[4];

	arcwm_dwindle_tree_init(&tree);

	/* 1. First window fills whole work area with smart border = 0 */
	assert(arcwm_dwindle_tree_insert(&tree, 1, 0, area, &cfg));
	n = arcwm_dwindle_tree_layout(&tree, area, &cfg, out, 16);
	assert(n == 1 && out[0].border_px == 0);
	a = find_rect(out, n, 1);
	assert(a.width == 1920 && a.height == 1080);

	/* 2. Opening window 2 splits wide window 1 horizontally (side-by-side) */
	assert(arcwm_dwindle_tree_insert(&tree, 2, 1, area, &cfg));
	n = arcwm_dwindle_tree_layout(&tree, area, &cfg, out, 16);
	assert(n == 2 && out[0].border_px == 2);
	a = find_rect(out, n, 1);
	b = find_rect(out, n, 2);
	assert(a.x == 0 && a.width == 960 && b.x == 960 && b.width == 960);

	/* 3. Focusing window 1 and opening window 3 splits WINDOW 1 (tall -> stacked!),
	 *    NOT window 2 (proving Hyprland-style focused-leaf BSP, not linear spiral). */
	assert(arcwm_dwindle_tree_insert(&tree, 3, 1, area, &cfg));
	n = arcwm_dwindle_tree_layout(&tree, area, &cfg, out, 16);
	assert(n == 3);
	a = find_rect(out, n, 1);
	b = find_rect(out, n, 2);
	c = find_rect(out, n, 3);
	assert(a.x == 0 && a.y == 0 && a.width == 960 && a.height == 540);
	assert(c.x == 0 && c.y == 540 && c.width == 960 && c.height == 540);
	assert(b.x == 960 && b.y == 0 && b.width == 960 && b.height == 1080);

	/* 4. toggle_split flips parent of focused window 1 (stacked <-> side-by-side) */
	assert(arcwm_dwindle_tree_toggle_split(&tree, 1, area, &cfg));
	n = arcwm_dwindle_tree_layout(&tree, area, &cfg, out, 16);
	a = find_rect(out, n, 1);
	c = find_rect(out, n, 3);
	assert(a.x == 0 && a.width == 480 && a.height == 1080);
	assert(c.x == 480 && c.width == 480 && c.height == 1080);

	/* 5. Removing window 3 promotes window 1 back to left half without disturbing 2 */
	assert(arcwm_dwindle_tree_remove(&tree, 3));
	n = arcwm_dwindle_tree_layout(&tree, area, &cfg, out, 16);
	assert(n == 2);
	a = find_rect(out, n, 1);
	b = find_rect(out, n, 2);
	assert(a.width == 960 && a.height == 1080 && b.width == 960);

	/* 6. Drop-side quadrant detection (left, right, top, bottom) */
	arcwm_dwindle_drop_side((ArcwmRect){0, 0, 1000, 1000}, 100, 500, &horiz, &first);
	assert(horiz && first);
	arcwm_dwindle_drop_side((ArcwmRect){0, 0, 1000, 1000}, 900, 500, &horiz, &first);
	assert(horiz && !first);
	arcwm_dwindle_drop_side((ArcwmRect){0, 0, 1000, 1000}, 500, 100, &horiz, &first);
	assert(!horiz && first);
	arcwm_dwindle_drop_side((ArcwmRect){0, 0, 1000, 1000}, 500, 900, &horiz, &first);
	assert(!horiz && !first);

	/* 7. Drag-and-drop re-tile: drag 1 onto TOP half of 2 -> 1 goes above 2 */
	assert(arcwm_dwindle_tree_insert_at(&tree, 1, 2, b, b.x + b.width / 2, b.y + 50, area, &cfg));
	n = arcwm_dwindle_tree_layout(&tree, area, &cfg, out, 16);
	assert(n == 2);
	a = find_rect(out, n, 1);
	b = find_rect(out, n, 2);
	assert(a.y == 0 && a.height == 540 && a.width == 1920);
	assert(b.y == 540 && b.height == 540 && b.width == 1920);

	/* 8. In-place tiled resize adjusts vertical split ratio cleanly */
	assert(arcwm_dwindle_tree_resize_leaf(&tree, 1, 0, 108, area, &cfg));
	n = arcwm_dwindle_tree_layout(&tree, area, &cfg, out, 16);
	a = find_rect(out, n, 1);
	b = find_rect(out, n, 2);
	assert(a.height > 620 && a.height < 670);
	assert(a.height + b.height == 1080);

	/* 9. Sync removes stale windows and inserts new ones splitting focus_id */
	ids[0] = 1; ids[1] = 2; ids[2] = 4;
	arcwm_dwindle_tree_sync(&tree, area, &cfg, ids, 3, 2);
	n = arcwm_dwindle_tree_layout(&tree, area, &cfg, out, 16);
	assert(n == 3);
	d = find_rect(out, n, 4);
	assert(d.width > 0 && d.height > 0);
	ids[0] = 4;
	arcwm_dwindle_tree_sync(&tree, area, &cfg, ids, 1, 4);
	n = arcwm_dwindle_tree_layout(&tree, area, &cfg, out, 16);
	assert(n == 1 && out[0].border_px == 0);
	assert(tree.count == 1);

	/* 10. Config parser accepts toggle_split bind */
	{
		ArcwmConfig ac;
		arcwm_config_defaults(&ac);
		assert(arcwm_config_parse_string(&ac, "[binds]\nSUPER+j = \"toggle_split\"\n", NULL, NULL, 0) == 0);
		assert(ac.bind_count == 1 && strcmp(ac.binds[0].action, "toggle_split") == 0);
	}


	/* 11. Hyprland dynamic aspect-ratio re-orientation (preserve_split = false) */
	{
		ArcwmDwindleTree dy;
		ArcwmRect tall_area = {0, 0, 800, 1200};
		ArcwmRect wide_area = {0, 0, 1920, 1080};
		ArcwmDwindleConfig dcfg = {
			.gaps_in = 0, .gaps_out = 0, .border_px = 0,
			.smart_borders = true, .default_ratio = 0.5f, .preserve_split = false,
		};
		ArcwmRect r1, r2;
		arcwm_dwindle_tree_init(&dy);
		assert(arcwm_dwindle_tree_insert(&dy, 1, 0, wide_area, &dcfg));
		assert(arcwm_dwindle_tree_insert(&dy, 2, 1, wide_area, &dcfg));
		/* Wide screen -> side-by-side */
		n = arcwm_dwindle_tree_layout(&dy, wide_area, &dcfg, out, 16);
		r1 = find_rect(out, n, 1); r2 = find_rect(out, n, 2);
		assert(r1.width == 960 && r2.x == 960);
		/* Same unlocked tree laid out in a tall box -> automatically stacks! */
		n = arcwm_dwindle_tree_layout(&dy, tall_area, &dcfg, out, 16);
		r1 = find_rect(out, n, 1); r2 = find_rect(out, n, 2);
		assert(r1.height == 600 && r2.y == 600);
		/* Locking split via toggle_split overrides dynamic re-orientation */
		assert(arcwm_dwindle_tree_toggle_split(&dy, 1, tall_area, &dcfg));
		n = arcwm_dwindle_tree_layout(&dy, tall_area, &dcfg, out, 16);
		r1 = find_rect(out, n, 1); r2 = find_rect(out, n, 2);
		assert(r1.width == 400 && r2.x == 400);
	}

	/* 12. Live drag placeholder rearranging + hysteresis + zero-jump commit */
	{
		ArcwmDwindleTree tr;
		ArcwmRect ph, r2;
		ArcwmDwindleConfig dcfg = {
			.gaps_in = 0, .gaps_out = 0, .border_px = 0,
			.smart_borders = true, .default_ratio = 0.5f, .preserve_split = false,
		};
		arcwm_dwindle_tree_init(&tr);
		assert(arcwm_dwindle_tree_insert(&tr, 10, 0, area, &dcfg));
		assert(arcwm_dwindle_tree_insert(&tr, 20, 10, area, &dcfg));
		/* Remove 10 when drag begins so 20 expands to full screen */
		assert(arcwm_dwindle_tree_remove(&tr, 10));
		n = arcwm_dwindle_tree_layout(&tr, area, &dcfg, out, 16);
		r2 = find_rect(out, n, 20);
		assert(r2.width == 1920 && r2.height == 1080);
		/* Drag cursor over TOP half of 20 -> live slot opens on top! */
		assert(arcwm_dwindle_tree_move_placeholder(&tr, 20, r2, 960, 120, area, &dcfg));
		n = arcwm_dwindle_tree_layout(&tr, area, &dcfg, out, 16);
		ph = find_rect(out, n, ARCWM_DWINDLE_PLACEHOLDER_ID);
		r2 = find_rect(out, n, 20);
		assert(ph.y == 0 && ph.height == 540 && r2.y == 540 && r2.height == 540);
		/* Hysteresis: cursor still inside open slot must NOT oscillate/change */
		assert(!arcwm_dwindle_tree_move_placeholder(&tr, 20, r2, 960, 200, area, &dcfg));
		/* Commit replaces placeholder with client 10 at exact same rect */
		assert(arcwm_dwindle_tree_commit_placeholder(&tr, 10));
		assert(arcwm_dwindle_find_leaf(&tr, ARCWM_DWINDLE_PLACEHOLDER_ID) < 0);
		n = arcwm_dwindle_tree_layout(&tr, area, &dcfg, out, 16);
		assert(find_rect(out, n, 10).height == 540 && find_rect(out, n, 10).y == 0);
	}

	/* 13. Config parser supports [dwindle] preserve_split and drops warnings for wired keys */
	{
		ArcwmConfig ac;
		arcwm_config_defaults(&ac);
		assert(arcwm_config_parse_string(&ac,
			"[dwindle]\npreserve_split = true\n"
			"[general]\nlogs = false\n"
			"[output.\"DP-1\"]\nadaptive_sync = \"fullscreen\"\n"
			"[[window_rule]]\nmatch = { app_id = \"mpv\" }\nfullscreen = true\nopacity = 0.9\n",
			NULL, NULL, 0) == 0);
		assert(ac.preserve_split == true && ac.logs == false);
		assert(ac.warnings == 0);
	}

	printf("[PASS] dwindle_bsp_tree (focused split, sibling promote, drop retile, toggle_split, resize)\n");
}

int main(void) {
	test_smart_borders();
	test_dwindle_single_and_split();
	test_throttle_deadline_math();
	test_config_parser_and_includes();
	test_include_cycle_detection();
	test_drag_float_and_rule_matching();
	test_dwindle_bsp_tree();
	printf("\nAll 7 ArcWM headless C test suites passed.\n");
	return 0;
}
