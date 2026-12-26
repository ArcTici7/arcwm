/* ArcWM native Hyprland-style dwindle layout engine (pure C, wlroots-free).
 *
 * Designed so it can be compiled and exhaustively unit-tested headlessly
 * with gcc before linking against dwl/wlroots. */
#ifndef ARCWM_DWINDLE_H
#define ARCWM_DWINDLE_H

#include <stdbool.h>
#include <stddef.h>

typedef struct {
	int x;
	int y;
	int width;
	int height;
} ArcwmRect;

typedef struct {
	int id;                 /* opaque client identifier */
	bool is_floating;
	bool is_fullscreen;
	bool is_unmanaged;
	bool split_flipped;     /* toggled via toggle_split */
	float split_ratio;      /* 0.1..0.9, or 0 for config default */
} ArcwmDwindleInput;

typedef struct {
	int id;
	ArcwmRect geom;         /* final outer box including border */
	unsigned int border_px; /* 0 when smart_borders applies to a lone tiled window */
} ArcwmDwindlePlacement;

typedef struct {
	int gaps_in;            /* gap between adjacent tiled windows */
	int gaps_out;           /* outer margin around monitor work area */
	unsigned int border_px; /* nominal border width */
	bool smart_borders;     /* 0 border when only 1 tiled window is visible */
	float default_ratio;    /* default split factor, e.g. 0.5f */
	bool force_vertical;    /* true = split top/bottom regardless of aspect */
	bool force_horizontal;  /* true = split left/right regardless of aspect */
} ArcwmDwindleConfig;

/* Compute effective border width for a client on a monitor.
 * Smart borders only apply to normal managed tiled windows; floating,
 * unmanaged X11 popups, and fullscreen windows do not count toward n_tiled. */
static inline unsigned int
arcwm_smart_border_width(bool smart_borders, unsigned int base_border_px,
		int n_tiled, bool is_fullscreen, bool is_unmanaged)
{
	if (is_fullscreen || is_unmanaged)
		return 0;
	if (smart_borders && n_tiled <= 1)
		return 0;
	return base_border_px;
}

static inline float
arcwm_dwindle_clamp_ratio(float r)
{
	if (r < 0.1f)
		return 0.1f;
	if (r > 0.9f)
		return 0.9f;
	return r;
}

/* Decide whether to split horizontally (side-by-side) or vertically (stacked). */
static inline bool
arcwm_dwindle_split_horizontal(ArcwmRect r, bool flipped,
		const ArcwmDwindleConfig *cfg)
{
	bool horiz;
	if (cfg && cfg->force_horizontal)
		horiz = true;
	else if (cfg && cfg->force_vertical)
		horiz = false;
	else
		horiz = r.width >= r.height;
	return flipped ? !horiz : horiz;
}

/* Compute dwindle placements for inputs[0..count-1].
 * Only non-floating, non-fullscreen, non-unmanaged inputs are tiled.
 * Returns number of placements written to out (<= out_cap). */
static inline size_t
arcwm_dwindle_layout(ArcwmRect work_area, const ArcwmDwindleConfig *cfg,
		const ArcwmDwindleInput *inputs, size_t count,
		ArcwmDwindlePlacement *out, size_t out_cap)
{
	size_t tiled_idx[256];
	size_t n = 0;
	size_t i;
	size_t written = 0;
	int gaps_in = cfg ? cfg->gaps_in : 0;
	int gaps_out = cfg ? cfg->gaps_out : 0;
	unsigned int base_bw = cfg ? cfg->border_px : 1;
	unsigned int bw;
	bool smart = cfg ? cfg->smart_borders : true;
	float def_ratio = cfg && cfg->default_ratio > 0.0f
			? arcwm_dwindle_clamp_ratio(cfg->default_ratio) : 0.5f;
	ArcwmRect rem;

	if (gaps_in < 0)
		gaps_in = 0;
	if (gaps_out < 0)
		gaps_out = 0;

	for (i = 0; i < count && n < 256; i++) {
		if (inputs[i].is_floating || inputs[i].is_fullscreen || inputs[i].is_unmanaged)
			continue;
		tiled_idx[n++] = i;
	}
	if (n == 0 || out_cap == 0)
		return 0;

	rem.x = work_area.x + gaps_out;
	rem.y = work_area.y + gaps_out;
	rem.width = work_area.width - 2 * gaps_out;
	rem.height = work_area.height - 2 * gaps_out;
	if (rem.width < 1)
		rem.width = 1;
	if (rem.height < 1)
		rem.height = 1;

	bw = arcwm_smart_border_width(smart, base_bw, (int)n, false, false);

	for (i = 0; i < n && written < out_cap; i++) {
		const ArcwmDwindleInput *in = &inputs[tiled_idx[i]];
		float ratio;
		bool horiz;
		ArcwmRect cur;

		if (i == n - 1) {
			out[written].id = in->id;
			out[written].geom = rem;
			out[written].border_px = bw;
			written++;
			break;
		}

		ratio = in->split_ratio > 0.0f
				? arcwm_dwindle_clamp_ratio(in->split_ratio) : def_ratio;
		horiz = arcwm_dwindle_split_horizontal(rem, in->split_flipped, cfg);

		cur = rem;
		if (horiz) {
			int usable = rem.width - gaps_in;
			int w1 = usable > 1 ? (int)((float)usable * ratio + 0.5f) : 1;
			if (w1 < 1)
				w1 = 1;
			if (usable > 1 && w1 >= usable)
				w1 = usable - 1;
			cur.width = w1;
			rem.x += w1 + gaps_in;
			rem.width = usable > 1 ? usable - w1 : 1;
		} else {
			int usable = rem.height - gaps_in;
			int h1 = usable > 1 ? (int)((float)usable * ratio + 0.5f) : 1;
			if (h1 < 1)
				h1 = 1;
			if (usable > 1 && h1 >= usable)
				h1 = usable - 1;
			cur.height = h1;
			rem.y += h1 + gaps_in;
			rem.height = usable > 1 ? usable - h1 : 1;
		}

		out[written].id = in->id;
		out[written].geom = cur;
		out[written].border_px = bw;
		written++;
	}

	return written;
}

/* Compute shrunk floating geometry when dragging a tiled window out.
 * Replicates Hyprland/MangoWM drag-to-float: shrinks to ~62% of tiled size
 * (clamped to readable bounds), centers horizontally under cursor, and clamps
 * inside work_area so the window never vanishes off-screen. */
static inline ArcwmRect
arcwm_drag_float_geom(ArcwmRect orig, ArcwmRect work_area, int cursor_x, int cursor_y)
{
	ArcwmRect out;
	int w = (orig.width * 62) / 100;
	int h = (orig.height * 62) / 100;
	int min_w = work_area.width < 320 ? work_area.width : 320;
	int min_h = work_area.height < 200 ? work_area.height : 200;
	int max_w = work_area.width < 960 ? work_area.width : 960;
	int max_h = work_area.height < 640 ? work_area.height : 640;

	if (w < min_w)
		w = min_w;
	if (h < min_h)
		h = min_h;
	if (w > max_w)
		w = max_w;
	if (h > max_h)
		h = max_h;

	out.width = w;
	out.height = h;
	out.x = cursor_x - w / 2;
	out.y = cursor_y - h / 4;

	if (out.x < work_area.x)
		out.x = work_area.x;
	if (out.y < work_area.y)
		out.y = work_area.y;
	if (out.x + out.width > work_area.x + work_area.width)
		out.x = work_area.x + work_area.width - out.width;
	if (out.y + out.height > work_area.y + work_area.height)
		out.y = work_area.y + work_area.height - out.height;
	return out;
}

#endif /* ARCWM_DWINDLE_H */
