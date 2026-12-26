/* ArcWM TOML config parser + include resolver (pure C, zero deps).
 *
 * Covers the v1 config contract:
 *  - include = ["binds.toml", "rules.toml", "monitors.toml"] with cycle check
 *  - [decoration] (enabled, blur, shadows, smart_borders, corner_radius)
 *  - [animations] (enabled, speed)
 *  - [misc] (background_render, background_max_fps_mode, logs, tearing, direct_scanout)
 *  - [xwayland] (scaling, primary_monitor)
 *  - [[rules]] (app_id, title, floating, fullscreen, maximize, background_max_fps,
 *               tearing, adaptive_sync, opacity, csd, overlay, confine_pointer,
 *               keep_aspect_ratio, content_type, monitor, workspace, width, height)
 *  - safe-mode defaults helper */
#ifndef ARCWM_CONFIG_H
#define ARCWM_CONFIG_H

#include <ctype.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ARCWM_MAX_RULES 64
#define ARCWM_MAX_INCLUDES 16
#define ARCWM_MAX_INCLUDE_DEPTH 8
#define ARCWM_MAX_OUTPUTS 8
#define ARCWM_MAX_BINDS 128
#define ARCWM_MAX_ENV 64
#define ARCWM_MAX_EXEC 16
#define ARCWM_MOD_SUPER 1u
#define ARCWM_MOD_ALT 2u
#define ARCWM_MOD_CTRL 4u
#define ARCWM_MOD_SHIFT 8u

typedef enum {
	ARCWM_VRR_OFF = 0,
	ARCWM_VRR_ON = 1,
	ARCWM_VRR_FULLSCREEN = 2,
} ArcwmVrrMode;

typedef struct {
	char app_id[64];
	char title[64];
	char monitor[32];
	char content_type[32];
	int workspace;           /* -1 unset */
	int width;               /* -1 unset */
	int height;              /* -1 unset */
	int floating;            /* -1 unset, 0/1 */
	int fullscreen;
	int maximize;
	int tearing;
	int csd;
	int overlay;
	int confine_pointer;
	int keep_aspect_ratio;
	int background_max_fps;  /* 0 unset */
	int adaptive_sync;       /* -1 unset, else ArcwmVrrMode */
	float opacity;           /* -1.0 unset */
} ArcwmWinRule;

typedef struct {
	char name[32];
	int width, height;       /* 0 unset */
	float refresh;           /* Hz, 0 unset */
	bool has_position;
	int x, y;
	float scale;             /* 0 unset */
	int adaptive_sync;       /* -1 unset, else ArcwmVrrMode */
} ArcwmOutput;

typedef struct {
	unsigned int mods;
	char key[32];
	char action[32];
	char arg[256];
} ArcwmBind;

typedef struct {
	char name[64];
	char value[256];
} ArcwmEnv;

typedef struct {
	/* [input]: empty string or -1 means the built-in default */
	char kb_layout[64], kb_variant[64], kb_options[128];
	int repeat_rate, repeat_delay;
	float accel_speed;
	bool has_accel_speed;
	int accel_flat, natural_scroll, tap_to_click, left_handed;
	int disable_while_typing, focus_follows_mouse;
	ArcwmBind binds[ARCWM_MAX_BINDS];
	size_t bind_count;
	ArcwmEnv env[ARCWM_MAX_ENV];
	size_t env_count;
	char exec_once[ARCWM_MAX_EXEC][256], exec[ARCWM_MAX_EXEC][256];
	size_t exec_once_count, exec_count;
	ArcwmOutput outputs[ARCWM_MAX_OUTPUTS];
	size_t output_count;
	int warnings;
	/* [decoration] */
	bool decoration_enabled;
	bool blur;
	bool shadows;
	bool smart_borders;
	int corner_radius;
	int border_px;
	int gaps_in;
	int gaps_out;
	/* [dwindle] */
	bool preserve_split;
	/* [animations] */
	bool animations_enabled;
	int anim_open_ms, anim_move_ms, anim_close_ms;
	float curve_open[4], curve_move[4], curve_close[4], curve_fade[4];
	bool anim_open_slide, anim_close_fade;
	int anim_close_drop;
	/* [misc] */
	bool background_render;
	bool throttle_hidden_only; /* true = "hidden", false = "unfocused" */
	bool logs;
	bool tearing;
	bool direct_scanout;
	/* [xwayland] */
	bool xwayland_scaling;
	char xwayland_primary[32];
	/* [misc] safe mode marker */
	bool safe_mode;
	/* [[rules]] */
	ArcwmWinRule rules[ARCWM_MAX_RULES];
	size_t rule_count;
} ArcwmConfig;

static inline void
arcwm_config_defaults(ArcwmConfig *cfg)
{
	memset(cfg, 0, sizeof(*cfg));
	cfg->repeat_rate = cfg->repeat_delay = -1;
	cfg->accel_flat = cfg->natural_scroll = cfg->tap_to_click = -1;
	cfg->left_handed = cfg->disable_while_typing = -1;
	cfg->focus_follows_mouse = -1;
	cfg->decoration_enabled = true;
	cfg->blur = true;
	cfg->shadows = true;
	cfg->smart_borders = true;
	cfg->corner_radius = 8;
	cfg->border_px = 2;
	cfg->gaps_in = 6;
	cfg->gaps_out = 10;
	cfg->preserve_split = false;
	cfg->animations_enabled = true;
	cfg->anim_open_ms = 400;
	cfg->anim_move_ms = 500;
	cfg->anim_close_ms = 800;
	memcpy(cfg->curve_open, (float[4]){0.46f, 1.0f, 0.29f, 1.0f}, sizeof(cfg->curve_open));
	memcpy(cfg->curve_move, cfg->curve_open, sizeof(cfg->curve_move));
	memcpy(cfg->curve_close, (float[4]){0.08f, 0.92f, 0.0f, 1.0f}, sizeof(cfg->curve_close));
	memcpy(cfg->curve_fade, (float[4]){0.5f, 0.5f, 0.5f, 0.5f}, sizeof(cfg->curve_fade));
	cfg->anim_open_slide = cfg->anim_close_fade = true;
	cfg->anim_close_drop = 80;
	cfg->background_render = false;
	cfg->throttle_hidden_only = true;
	cfg->logs = true;
	cfg->tearing = false;
	cfg->direct_scanout = true;
	cfg->xwayland_scaling = true;
}

static inline void
arcwm_config_safe_defaults(ArcwmConfig *cfg)
{
	arcwm_config_defaults(cfg);
	cfg->decoration_enabled = false;
	cfg->blur = false;
	cfg->shadows = false;
	cfg->corner_radius = 0;
	cfg->animations_enabled = false;
	cfg->gaps_in = 0;
	cfg->gaps_out = 0;
	cfg->tearing = false;
	cfg->safe_mode = true;
}

static inline char *
arcwm_trim(char *s)
{
	size_t len;
	while (*s && isspace((unsigned char)*s))
		s++;
	len = strlen(s);
	while (len > 0 && isspace((unsigned char)s[len - 1]))
		s[--len] = '\0';
	return s;
}

static inline void
arcwm_strip_comment(char *s)
{
	bool in_quote = false;
	for (; *s; s++) {
		if (*s == '"')
			in_quote = !in_quote;
		else if (*s == '#' && !in_quote) {
			*s = '\0';
			return;
		}
	}
}

static inline bool
arcwm_parse_bool(const char *v, bool *out)
{
	if (!strcmp(v, "true")) {
		*out = true;
		return true;
	}
	if (!strcmp(v, "false")) {
		*out = false;
		return true;
	}
	return false;
}

static inline void
arcwm_unquote(const char *src, char *dst, size_t dst_size)
{
	size_t len = strlen(src);
	if (len >= 2 && src[0] == '"' && src[len - 1] == '"') {
		src++;
		len -= 2;
	}
	if (len >= dst_size)
		len = dst_size - 1;
	memcpy(dst, src, len);
	dst[len] = '\0';
}

static inline void
arcwm_init_rule(ArcwmWinRule *r)
{
	memset(r, 0, sizeof(*r));
	r->workspace = -1;
	r->width = -1;
	r->height = -1;
	r->floating = -1;
	r->fullscreen = -1;
	r->maximize = -1;
	r->tearing = -1;
	r->csd = -1;
	r->overlay = -1;
	r->confine_pointer = -1;
	r->keep_aspect_ratio = -1;
	r->adaptive_sync = -1;
	r->opacity = -1.0f;
}

/* File being parsed, for messages */
static const char *arcwm_config_file = "config";

#define ARCWM_WARN(cfg, line, ...) do { \
	fprintf(stderr, "arcwm: %s:%d: warning: ", arcwm_config_file, (line)); \
	fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); (cfg)->warnings++; \
} while (0)

static inline bool
arcwm_get_int(const char *v, int *out)
{
	char *end;
	long n = strtol(v, &end, 10);
	if (end == v || *end || n < -100000 || n > 100000)
		return false;
	*out = (int)n;
	return true;
}

static inline bool
arcwm_get_float(const char *v, float *out)
{
	char *end;
	float f = strtof(v, &end);
	if (end == v || *end)
		return false;
	*out = f;
	return true;
}

static inline bool
arcwm_get_string(const char *v, char *dst, size_t size)
{
	size_t len = strlen(v);
	if (len < 2 || v[0] != '"' || v[len - 1] != '"')
		return false;
	arcwm_unquote(v, dst, size);
	return true;
}

static inline bool
arcwm_get_vrr(const char *v, int *out)
{
	if (!strcmp(v, "\"on\""))
		*out = ARCWM_VRR_ON;
	else if (!strcmp(v, "\"off\""))
		*out = ARCWM_VRR_OFF;
	else if (!strcmp(v, "\"fullscreen\""))
		*out = ARCWM_VRR_FULLSCREEN;
	else
		return false;
	return true;
}

/* 1 = applied, 0 = unknown key, -1 = bad value */
static inline int
arcwm_set_rule(ArcwmConfig *cfg, ArcwmWinRule *r, const char *k, const char *v, int line)
{
	bool b = false;
	int *flag = NULL;
	const char *later = NULL;

	if (!strcmp(k, "app_id"))
		return arcwm_get_string(v, r->app_id, sizeof(r->app_id)) ? 1 : -1;
	if (!strcmp(k, "title"))
		return arcwm_get_string(v, r->title, sizeof(r->title)) ? 1 : -1;
	if (!strcmp(k, "monitor"))
		return arcwm_get_string(v, r->monitor, sizeof(r->monitor)) ? 1 : -1;
	if (!strcmp(k, "workspace"))
		return arcwm_get_int(v, &r->workspace) ? 1 : -1;
	if (!strcmp(k, "width"))
		return arcwm_get_int(v, &r->width) ? 1 : -1;
	if (!strcmp(k, "height"))
		return arcwm_get_int(v, &r->height) ? 1 : -1;
	if (!strcmp(k, "background_max_fps"))
		return arcwm_get_int(v, &r->background_max_fps) ? 1 : -1;
	if (!strcmp(k, "content_type")) {
		ARCWM_WARN(cfg, line, "\"%s\" is not implemented yet", k);
		return arcwm_get_string(v, r->content_type, sizeof(r->content_type)) ? 1 : -1;
	}
	if (!strcmp(k, "opacity"))
		return arcwm_get_float(v, &r->opacity) ? 1 : -1;
	if (!strcmp(k, "adaptive_sync"))
		return arcwm_get_vrr(v, &r->adaptive_sync) ? 1 : -1;

	if (!strcmp(k, "floating"))
		flag = &r->floating;
	else if (!strcmp(k, "tearing"))
		flag = &r->tearing;
	else if (!strcmp(k, "fullscreen"))
		flag = &r->fullscreen;
	else if (!strcmp(k, "maximize"))
		later = k, flag = &r->maximize;
	else if (!strcmp(k, "csd"))
		later = k, flag = &r->csd;
	else if (!strcmp(k, "overlay"))
		later = k, flag = &r->overlay;
	else if (!strcmp(k, "confine_pointer"))
		later = k, flag = &r->confine_pointer;
	else if (!strcmp(k, "keep_aspect_ratio"))
		later = k, flag = &r->keep_aspect_ratio;
	else
		return 0;
	if (!arcwm_parse_bool(v, &b))
		return -1;
	*flag = b;
	if (later)
		ARCWM_WARN(cfg, line, "\"%s\" is not implemented yet", later);
	return 1;
}

/* match = { app_id = "x", title = "y" } */
static inline int
arcwm_set_match(ArcwmConfig *cfg, ArcwmWinRule *r, char *v, int line)
{
	size_t len = strlen(v);
	char *p, *q, *eq, *key;
	bool quoted = false;

	if (len < 2 || v[0] != '{' || v[len - 1] != '}')
		return -1;
	v[len - 1] = '\0';
	for (p = q = v + 1; ; q++) {
		char ch = *q;
		if (ch == '"')
			quoted = !quoted;
		if (ch && (ch != ',' || quoted))
			continue;
		*q = '\0';
		if (*arcwm_trim(p)) {
			if (!(eq = strchr(p, '=')))
				return -1;
			*eq = '\0';
			key = arcwm_trim(p);
			if (strcmp(key, "app_id") && strcmp(key, "title"))
				ARCWM_WARN(cfg, line, "cannot match on \"%s\"", key);
			else if (arcwm_set_rule(cfg, r, key, arcwm_trim(eq + 1), line) != 1)
				return -1;
		}
		if (!ch)
			return 1;
		p = q + 1;
	}
}

static inline int
arcwm_set_output(ArcwmOutput *o, const char *k, const char *v)
{
	if (!strcmp(k, "mode")) {
		char mode[32];
		int used = 0;
		if (!arcwm_get_string(v, mode, sizeof(mode))
				|| sscanf(mode, "%dx%d%n", &o->width, &o->height, &used) != 2
				|| o->width <= 0 || o->height <= 0)
			return -1;
		if (mode[used] == '@')
			return arcwm_get_float(mode + used + 1, &o->refresh) ? 1 : -1;
		return mode[used] ? -1 : 1;
	}
	if (!strcmp(k, "position")) {
		int used = 0;
		if (sscanf(v, "[ %d , %d ]%n", &o->x, &o->y, &used) != 2 || !used || v[used])
			return -1;
		o->has_position = true;
		return 1;
	}
	if (!strcmp(k, "scale"))
		return arcwm_get_float(v, &o->scale) && o->scale > 0 ? 1 : -1;
	if (!strcmp(k, "adaptive_sync"))
		return arcwm_get_vrr(v, &o->adaptive_sync) ? 1 : -1;
	return 0;
}

static inline int
arcwm_set_bool(const char *v, bool *out)
{
	return arcwm_parse_bool(v, out) ? 1 : -1;
}

static inline int
arcwm_set_int(const char *v, int *out)
{
	return arcwm_get_int(v, out) && *out >= 0 ? 1 : -1;
}

static inline int
arcwm_set_flag(const char *v, int *out)
{
	bool b;
	if (!arcwm_parse_bool(v, &b))
		return -1;
	*out = b;
	return 1;
}

static inline int
arcwm_set_input(ArcwmConfig *cfg, const char *k, const char *v)
{
#define STR(f) return arcwm_get_string(v, cfg->f, sizeof(cfg->f)) ? 1 : -1
	if (!strcmp(k, "kb_layout")) STR(kb_layout);
	if (!strcmp(k, "kb_variant")) STR(kb_variant);
	if (!strcmp(k, "kb_options")) STR(kb_options);
#undef STR
	if (!strcmp(k, "repeat_rate")) return arcwm_set_int(v, &cfg->repeat_rate);
	if (!strcmp(k, "repeat_delay")) return arcwm_set_int(v, &cfg->repeat_delay);
	if (!strcmp(k, "accel_speed")) {
		if (!arcwm_get_float(v, &cfg->accel_speed)
				|| cfg->accel_speed < -1.0f || cfg->accel_speed > 1.0f)
			return -1;
		cfg->has_accel_speed = true;
		return 1;
	}
	if (!strcmp(k, "accel_profile")) {
		if (strcmp(v, "\"flat\"") && strcmp(v, "\"adaptive\""))
			return -1;
		cfg->accel_flat = !strcmp(v, "\"flat\"");
		return 1;
	}
	if (!strcmp(k, "natural_scroll")) return arcwm_set_flag(v, &cfg->natural_scroll);
	if (!strcmp(k, "tap_to_click")) return arcwm_set_flag(v, &cfg->tap_to_click);
	if (!strcmp(k, "left_handed")) return arcwm_set_flag(v, &cfg->left_handed);
	if (!strcmp(k, "disable_while_typing")) return arcwm_set_flag(v, &cfg->disable_while_typing);
	if (!strcmp(k, "focus_follows_mouse")) return arcwm_set_flag(v, &cfg->focus_follows_mouse);
	return 0;
}

/* "SUPER+SHIFT+Return" = "exec foot" */
static inline int
arcwm_set_bind(ArcwmConfig *cfg, char *k, const char *v)
{
	static const char *const plain[] = {"close", "quit", "reload", "none",
		"toggle_floating", "toggle_fullscreen", "toggle_split", "focus_next", "focus_prev"};
	ArcwmBind *b;
	char chord[96], value[288], *part, *plus, *space;
	size_t i, len = strlen(k);
	bool ok = false;

	if (cfg->bind_count >= ARCWM_MAX_BINDS || !arcwm_get_string(v, value, sizeof(value)))
		return -1;
	b = &cfg->binds[cfg->bind_count];
	memset(b, 0, sizeof(*b));
	if (len >= 2 && k[0] == '"' && k[len - 1] == '"')
		arcwm_unquote(k, chord, sizeof(chord));
	else
		snprintf(chord, sizeof(chord), "%s", k);
	for (part = chord; (plus = strchr(part, '+')) && plus[1]; part = plus + 1) {
		*plus = '\0';
		if (!strcmp(part, "SUPER")) b->mods |= ARCWM_MOD_SUPER;
		else if (!strcmp(part, "ALT")) b->mods |= ARCWM_MOD_ALT;
		else if (!strcmp(part, "CTRL")) b->mods |= ARCWM_MOD_CTRL;
		else if (!strcmp(part, "SHIFT")) b->mods |= ARCWM_MOD_SHIFT;
		else return -1;
	}
	snprintf(b->key, sizeof(b->key), "%.31s", part);
	if ((space = strchr(value, ' ')))
		*space++ = '\0';
	snprintf(b->action, sizeof(b->action), "%.31s", value);
	snprintf(b->arg, sizeof(b->arg), "%.255s", space ? arcwm_trim(space) : "");

	for (i = 0; i < sizeof(plain) / sizeof(plain[0]); i++)
		if (!strcmp(b->action, plain[i]))
			ok = !b->arg[0];
	if (!strcmp(b->action, "exec"))
		ok = b->arg[0] != '\0';
	if (!strcmp(b->action, "workspace") || !strcmp(b->action, "move_to_workspace"))
		ok = strlen(b->arg) == 1 && b->arg[0] >= '1' && b->arg[0] <= '9';
	if (!strcmp(b->action, "focus_monitor") || !strcmp(b->action, "move_to_monitor"))
		ok = !strcmp(b->arg, "left") || !strcmp(b->arg, "right");
	if (!ok || !b->key[0])
		return -1;
	cfg->bind_count++;
	return 1;
}

static inline int
arcwm_set_env(ArcwmConfig *cfg, const char *k, const char *v)
{
	ArcwmEnv *e;
	if (cfg->env_count >= ARCWM_MAX_ENV || !*k)
		return -1;
	e = &cfg->env[cfg->env_count];
	snprintf(e->name, sizeof(e->name), "%.63s", k);
	if (!arcwm_get_string(v, e->value, sizeof(e->value)))
		return -1;
	cfg->env_count++;
	return 1;
}

/* exec_once = ["waybar", "foot"] (one line) */
static inline int
arcwm_set_list(const char *v, char list[][256], size_t *count)
{
	const char *p, *q;
	size_t len = strlen(v);
	if (len < 2 || v[0] != '[' || v[len - 1] != ']')
		return -1;
	for (p = strchr(v, '"'); p; p = strchr(q + 1, '"')) {
		if (!(q = strchr(p + 1, '"')) || *count >= ARCWM_MAX_EXEC)
			return -1;
		snprintf(list[(*count)++], 256, "%.*s", (int)(q - p - 1), p + 1);
	}
	return 1;
}

static inline int
arcwm_set_curve(const char *v, float *out)
{
	float c[4];
	int used = 0;
	if (sscanf(v, "[ %f , %f , %f , %f ]%n", &c[0], &c[1], &c[2], &c[3], &used) != 4
			|| !used || v[used] || c[0] < 0 || c[0] > 1 || c[2] < 0 || c[2] > 1)
		return -1;
	memcpy(out, c, sizeof(c));
	return 1;
}

static inline int
arcwm_set_general(ArcwmConfig *cfg, const char *s, const char *k, const char *v, int line)
{
	if (!strcmp(s, "decoration")) {
		if (!strcmp(k, "enabled")) return arcwm_set_bool(v, &cfg->decoration_enabled);
		if (!strcmp(k, "blur")) return arcwm_set_bool(v, &cfg->blur);
		if (!strcmp(k, "shadows")) return arcwm_set_bool(v, &cfg->shadows);
		if (!strcmp(k, "smart_borders")) return arcwm_set_bool(v, &cfg->smart_borders);
		if (!strcmp(k, "corner_radius")) return arcwm_set_int(v, &cfg->corner_radius);
		if (!strcmp(k, "border_px")) return arcwm_set_int(v, &cfg->border_px);
		if (!strcmp(k, "gaps_in")) return arcwm_set_int(v, &cfg->gaps_in);
		if (!strcmp(k, "gaps_out")) return arcwm_set_int(v, &cfg->gaps_out);
		return 0;
	}
	if (!strcmp(s, "general") || !strcmp(s, "misc")) {
		if (!strcmp(k, "tearing")) return arcwm_set_bool(v, &cfg->tearing);
		if (!strcmp(k, "direct_scanout")) return arcwm_set_bool(v, &cfg->direct_scanout);
		if (!strcmp(k, "background_render")) return arcwm_set_bool(v, &cfg->background_render);
		if (!strcmp(k, "logs"))
			return arcwm_set_bool(v, &cfg->logs);
		if (!strcmp(k, "background_max_fps_mode")) {
			if (strcmp(v, "\"hidden\"") && strcmp(v, "\"unfocused\""))
				return -1;
			cfg->throttle_hidden_only = !strcmp(v, "\"hidden\"");
			return 1;
		}
		return 0;
	}
	if (!strcmp(s, "dwindle") && !strcmp(k, "preserve_split"))
		return arcwm_set_bool(v, &cfg->preserve_split);
	if (!strcmp(s, "animations")) {
		if (!strcmp(k, "enabled")) return arcwm_set_bool(v, &cfg->animations_enabled);
		if (!strcmp(k, "duration_open")) return arcwm_set_int(v, &cfg->anim_open_ms);
		if (!strcmp(k, "duration_move")) return arcwm_set_int(v, &cfg->anim_move_ms);
		if (!strcmp(k, "duration_close")) return arcwm_set_int(v, &cfg->anim_close_ms);
		if (!strcmp(k, "close_drop")) return arcwm_set_int(v, &cfg->anim_close_drop);
		/* "curve" sets both opening and movement */
		if (!strcmp(k, "curve")) {
			int rc = arcwm_set_curve(v, cfg->curve_open);
			return rc == 1 ? arcwm_set_curve(v, cfg->curve_move) : rc;
		}
		if (!strcmp(k, "curve_open")) return arcwm_set_curve(v, cfg->curve_open);
		if (!strcmp(k, "curve_move")) return arcwm_set_curve(v, cfg->curve_move);
		if (!strcmp(k, "curve_close")) return arcwm_set_curve(v, cfg->curve_close);
		if (!strcmp(k, "curve_fade")) return arcwm_set_curve(v, cfg->curve_fade);
		if (!strcmp(k, "open_style")) {
			if (strcmp(v, "\"slide\"") && strcmp(v, "\"none\""))
				return -1;
			cfg->anim_open_slide = !strcmp(v, "\"slide\"");
			return 1;
		}
		if (!strcmp(k, "close_style")) {
			if (strcmp(v, "\"fade\"") && strcmp(v, "\"none\""))
				return -1;
			cfg->anim_close_fade = !strcmp(v, "\"fade\"");
			return 1;
		}
		return 0;
	}
	if (!strcmp(s, "xwayland")) {
		if (!strcmp(k, "scaling")) {
			ARCWM_WARN(cfg, line, "\"%s\" is not implemented yet", k);
			return arcwm_set_bool(v, &cfg->xwayland_scaling);
		}
		if (!strcmp(k, "primary_monitor")) {
			ARCWM_WARN(cfg, line, "\"%s\" is not implemented yet", k);
			return arcwm_get_string(v, cfg->xwayland_primary,
					sizeof(cfg->xwayland_primary)) ? 1 : -1;
		}
	}
	return 0;
}

/* Parse a TOML buffer into cfg. Unknown keys warn; syntax errors and bad
 * values return -1 so that the caller keeps the last good config. */
static inline int
arcwm_config_parse_string(ArcwmConfig *cfg, const char *text,
		char out_includes[][256], size_t *out_include_count, size_t max_includes)
{
	char section[64] = "";
	char *copy = strdup(text), *next, *line;
	ArcwmWinRule *rule = NULL;
	ArcwmOutput *output = NULL;
	int ln = 0, rc = 0;

	if (!copy)
		return -1;

	for (line = copy; line && rc >= 0; line = next) {
		char *t, *eq, *key, *val;

		if ((next = strchr(line, '\n')))
			*next++ = '\0';
		ln++;
		arcwm_strip_comment(line);
		t = arcwm_trim(line);
		if (*t == '\0')
			continue;

		if (t[0] == '[') {
			size_t len = strlen(t);
			rule = NULL;
			output = NULL;
			if (!strcmp(t, "[[window_rule]]") || !strcmp(t, "[[rules]]")) {
				if (cfg->rule_count >= ARCWM_MAX_RULES) {
					rc = -1;
					break;
				}
				rule = &cfg->rules[cfg->rule_count++];
				arcwm_init_rule(rule);
				strcpy(section, "window_rule");
				continue;
			}
			if (t[len - 1] != ']') {
				rc = -1;
				break;
			}
			t[len - 1] = '\0';
			snprintf(section, sizeof(section), "%s", arcwm_trim(t + 1));
			if (!strncmp(section, "output.", 7)) {
				if (cfg->output_count >= ARCWM_MAX_OUTPUTS) {
					rc = -1;
					break;
				}
				output = &cfg->outputs[cfg->output_count];
				memset(output, 0, sizeof(*output));
				output->adaptive_sync = -1;
				if (!arcwm_get_string(section + 7, output->name, sizeof(output->name))) {
					rc = -1;
					break;
				}
				cfg->output_count++;
			} else if (strcmp(section, "general") && strcmp(section, "misc")
					&& strcmp(section, "dwindle")
					&& strcmp(section, "decoration") && strcmp(section, "animations")
					&& strcmp(section, "xwayland") && strcmp(section, "input")
					&& strcmp(section, "binds") && strcmp(section, "env")
					&& strcmp(section, "autostart")) {
				ARCWM_WARN(cfg, ln, "unknown section \"%s\"", section);
				strcpy(section, "?");
			}
			continue;
		}

		if (!(eq = strchr(t, '='))) {
			rc = -1;
			break;
		}
		*eq = '\0';
		key = arcwm_trim(t);
		val = arcwm_trim(eq + 1);

		if (section[0] == '\0' && !strcmp(key, "include")) {
			char *p, *q;
			size_t len = strlen(val);
			if (len < 2 || val[0] != '[' || val[len - 1] != ']') {
				rc = -1;
				break;
			}
			for (p = strchr(val, '"'); p; p = strchr(q + 1, '"')) {
				if (!(q = strchr(p + 1, '"'))) {
					rc = -1;
					break;
				}
				if (out_includes && out_include_count && *out_include_count < max_includes)
					snprintf(out_includes[(*out_include_count)++], 256, "%.*s",
							(int)(q - p - 1), p + 1);
			}
			continue;
		}
		if (!strcmp(section, "?"))
			continue;

		if (rule)
			rc = !strcmp(key, "match") ? arcwm_set_match(cfg, rule, val, ln)
					: arcwm_set_rule(cfg, rule, key, val, ln);
		else if (output)
			rc = arcwm_set_output(output, key, val);
		else if (!strcmp(section, "input"))
			rc = arcwm_set_input(cfg, key, val);
		else if (!strcmp(section, "binds"))
			rc = arcwm_set_bind(cfg, key, val);
		else if (!strcmp(section, "env"))
			rc = arcwm_set_env(cfg, key, val);
		else if (!strcmp(section, "autostart") && !strcmp(key, "exec_once"))
			rc = arcwm_set_list(val, cfg->exec_once, &cfg->exec_once_count);
		else if (!strcmp(section, "autostart") && !strcmp(key, "exec"))
			rc = arcwm_set_list(val, cfg->exec, &cfg->exec_count);
		else
			rc = arcwm_set_general(cfg, section, key, val, ln);
		if (rc == 0)
			ARCWM_WARN(cfg, ln, "unknown key \"%s\"", key);
		else if (rc < 0)
			fprintf(stderr, "arcwm: %s:%d: error: bad value for \"%s\"\n",
					arcwm_config_file, ln, key);
	}
	if (rc < 0 && line)
		fprintf(stderr, "arcwm: %s:%d: config rejected\n", arcwm_config_file, ln);
	free(copy);
	return rc < 0 ? -1 : 0;
}

static inline int
arcwm_config_load_file_rec(ArcwmConfig *cfg, const char *path,
		const char **visited, size_t visited_count, int depth)
{
	FILE *fp;
	long sz;
	char *buf;
	size_t rd;
	size_t i;
	char includes[ARCWM_MAX_INCLUDES][256] = {{0}};
	size_t inc_count = 0;
	int rc;
	const char *next_visited[ARCWM_MAX_INCLUDE_DEPTH + 2];
	char dir[256] = "";
	const char *slash;

	if (depth > ARCWM_MAX_INCLUDE_DEPTH)
		return -2; /* include depth exceeded */
	for (i = 0; i < visited_count; i++) {
		if (!strcmp(visited[i], path))
			return -3; /* include cycle */
	}
	fp = fopen(path, "rb");
	if (!fp)
		return -1;
	fseek(fp, 0, SEEK_END);
	sz = ftell(fp);
	fseek(fp, 0, SEEK_SET);
	if (sz < 0) {
		fclose(fp);
		return -1;
	}
	buf = malloc((size_t)sz + 1);
	if (!buf) {
		fclose(fp);
		return -1;
	}
	rd = fread(buf, 1, (size_t)sz, fp);
	fclose(fp);
	buf[rd] = '\0';

	arcwm_config_file = path;
	rc = arcwm_config_parse_string(cfg, buf, includes, &inc_count, ARCWM_MAX_INCLUDES);
	free(buf);
	if (rc != 0)
		return rc;

	for (i = 0; i < visited_count; i++)
		next_visited[i] = visited[i];
	next_visited[visited_count] = path;

	slash = strrchr(path, '/');
	if (slash) {
		size_t dlen = (size_t)(slash - path + 1);
		if (dlen >= sizeof(dir))
			dlen = sizeof(dir) - 1;
		memcpy(dir, path, dlen);
		dir[dlen] = '\0';
	}

	for (i = 0; i < inc_count; i++) {
		char full[512];
		int plen;
		if (includes[i][0] == '/')
			plen = snprintf(full, sizeof(full), "%.255s", includes[i]);
		else
			plen = snprintf(full, sizeof(full), "%.255s%.255s", dir, includes[i]);
		if (plen < 0 || plen >= (int)sizeof(full))
			return -1;
		rc = arcwm_config_load_file_rec(cfg, full, next_visited, visited_count + 1, depth + 1);
		if (rc != 0)
			return rc;
	}
	return 0;
}

static inline int
arcwm_config_load_file(ArcwmConfig *cfg, const char *path)
{
	return arcwm_config_load_file_rec(cfg, path, NULL, 0, 0);
}

/* Return true when rule matches app_id and title (substring match).
 * Empty rule pattern matches everything. */
static inline bool
arcwm_rule_matches(const ArcwmWinRule *r, const char *app_id, const char *title)
{
	if (!r)
		return false;
	if (r->app_id[0] != '\0' && (!app_id || !strstr(app_id, r->app_id)))
		return false;
	if (r->title[0] != '\0' && (!title || !strstr(title, r->title)))
		return false;
	return r->app_id[0] != '\0' || r->title[0] != '\0';
}

/* Resolve default config path: $XDG_CONFIG_HOME/arcwm/config.toml or ~/.config/arcwm/config.toml. */
static inline int
arcwm_config_default_path(char *out, size_t out_size)
{
	const char *xdg = getenv("XDG_CONFIG_HOME");
	const char *home = getenv("HOME");
	int n;

	if (!out || out_size == 0)
		return -1;
	if (xdg && xdg[0] != '\0')
		n = snprintf(out, out_size, "%s/arcwm/config.toml", xdg);
	else if (home && home[0] != '\0')
		n = snprintf(out, out_size, "%s/.config/arcwm/config.toml", home);
	else
		return -1;
	return (n >= 0 && (size_t)n < out_size) ? 0 : -1;
}

#endif /* ARCWM_CONFIG_H */
