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
	/* [decoration] */
	bool decoration_enabled;
	bool blur;
	bool shadows;
	bool smart_borders;
	int corner_radius;
	int border_px;
	int gaps_in;
	int gaps_out;
	/* [animations] */
	bool animations_enabled;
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
	cfg->decoration_enabled = true;
	cfg->blur = true;
	cfg->shadows = true;
	cfg->smart_borders = true;
	cfg->corner_radius = 8;
	cfg->border_px = 2;
	cfg->gaps_in = 6;
	cfg->gaps_out = 10;
	cfg->animations_enabled = true;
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

/* Parse a TOML buffer directly into cfg. Returns 0 on success, -1 on syntax error. */
static inline int
arcwm_config_parse_string(ArcwmConfig *cfg, const char *text,
		char out_includes[][256], size_t *out_include_count, size_t max_includes)
{
	char section[64] = "";
	char *copy = strdup(text);
	char *save = NULL;
	char *line;

	if (!copy)
		return -1;

	for (line = strtok_r(copy, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
		char *t;
		char *eq;
		char *key;
		char *val;
		bool b = false;

		arcwm_strip_comment(line);
		t = arcwm_trim(line);
		if (*t == '\0')
			continue;

		if (!strcmp(t, "[[rules]]")) {
			if (cfg->rule_count >= ARCWM_MAX_RULES) {
				free(copy);
				return -1;
			}
			arcwm_init_rule(&cfg->rules[cfg->rule_count++]);
			strcpy(section, "rules");
			continue;
		}
		if (t[0] == '[') {
			char *end = strchr(t, ']');
			if (!end) {
				free(copy);
				return -1;
			}
			*end = '\0';
			strncpy(section, arcwm_trim(t + 1), sizeof(section) - 1);
			section[sizeof(section) - 1] = '\0';
			continue;
		}

		eq = strchr(t, '=');
		if (!eq) {
			free(copy);
			return -1;
		}
		*eq = '\0';
		key = arcwm_trim(t);
		val = arcwm_trim(eq + 1);

		if (section[0] == '\0' && !strcmp(key, "include") && val[0] == '[') {
			char *p = val + 1;
			while (*p && *p != ']') {
				char *q;
				while (*p && (isspace((unsigned char)*p) || *p == ','))
					p++;
				if (*p != '"')
					break;
				p++;
				q = strchr(p, '"');
				if (!q)
					break;
				if (out_includes && out_include_count && *out_include_count < max_includes) {
					size_t n = (size_t)(q - p);
					if (n > 255)
						n = 255;
					memcpy(out_includes[*out_include_count], p, n);
					out_includes[*out_include_count][n] = '\0';
					(*out_include_count)++;
				}
				p = q + 1;
			}
		} else if (!strcmp(section, "decoration")) {
			if (!strcmp(key, "enabled") && arcwm_parse_bool(val, &b))
				cfg->decoration_enabled = b;
			else if (!strcmp(key, "blur") && arcwm_parse_bool(val, &b))
				cfg->blur = b;
			else if (!strcmp(key, "shadows") && arcwm_parse_bool(val, &b))
				cfg->shadows = b;
			else if (!strcmp(key, "smart_borders") && arcwm_parse_bool(val, &b))
				cfg->smart_borders = b;
			else if (!strcmp(key, "corner_radius"))
				cfg->corner_radius = atoi(val);
			else if (!strcmp(key, "border_px"))
				cfg->border_px = atoi(val);
			else if (!strcmp(key, "gaps_in"))
				cfg->gaps_in = atoi(val);
			else if (!strcmp(key, "gaps_out"))
				cfg->gaps_out = atoi(val);
		} else if (!strcmp(section, "animations")) {
			if (!strcmp(key, "enabled") && arcwm_parse_bool(val, &b))
				cfg->animations_enabled = b;
		} else if (!strcmp(section, "misc")) {
			if (!strcmp(key, "background_render") && arcwm_parse_bool(val, &b))
				cfg->background_render = b;
			else if (!strcmp(key, "background_max_fps_mode")) {
				char buf[32];
				arcwm_unquote(val, buf, sizeof(buf));
				cfg->throttle_hidden_only = strcmp(buf, "unfocused") != 0;
			} else if (!strcmp(key, "logs") && arcwm_parse_bool(val, &b))
				cfg->logs = b;
			else if (!strcmp(key, "tearing") && arcwm_parse_bool(val, &b))
				cfg->tearing = b;
			else if (!strcmp(key, "direct_scanout") && arcwm_parse_bool(val, &b))
				cfg->direct_scanout = b;
		} else if (!strcmp(section, "xwayland")) {
			if (!strcmp(key, "scaling") && arcwm_parse_bool(val, &b))
				cfg->xwayland_scaling = b;
			else if (!strcmp(key, "primary_monitor"))
				arcwm_unquote(val, cfg->xwayland_primary, sizeof(cfg->xwayland_primary));
		} else if (!strcmp(section, "rules") && cfg->rule_count > 0) {
			ArcwmWinRule *r = &cfg->rules[cfg->rule_count - 1];
			if (!strcmp(key, "app_id"))
				arcwm_unquote(val, r->app_id, sizeof(r->app_id));
			else if (!strcmp(key, "title"))
				arcwm_unquote(val, r->title, sizeof(r->title));
			else if (!strcmp(key, "monitor"))
				arcwm_unquote(val, r->monitor, sizeof(r->monitor));
			else if (!strcmp(key, "content_type"))
				arcwm_unquote(val, r->content_type, sizeof(r->content_type));
			else if (!strcmp(key, "workspace"))
				r->workspace = atoi(val);
			else if (!strcmp(key, "width"))
				r->width = atoi(val);
			else if (!strcmp(key, "height"))
				r->height = atoi(val);
			else if (!strcmp(key, "background_max_fps"))
				r->background_max_fps = atoi(val);
			else if (!strcmp(key, "opacity"))
				r->opacity = strtof(val, NULL);
			else if (!strcmp(key, "floating") && arcwm_parse_bool(val, &b))
				r->floating = b;
			else if (!strcmp(key, "fullscreen") && arcwm_parse_bool(val, &b))
				r->fullscreen = b;
			else if (!strcmp(key, "maximize") && arcwm_parse_bool(val, &b))
				r->maximize = b;
			else if (!strcmp(key, "tearing") && arcwm_parse_bool(val, &b))
				r->tearing = b;
			else if (!strcmp(key, "csd") && arcwm_parse_bool(val, &b))
				r->csd = b;
			else if (!strcmp(key, "overlay") && arcwm_parse_bool(val, &b))
				r->overlay = b;
			else if (!strcmp(key, "confine_pointer") && arcwm_parse_bool(val, &b))
				r->confine_pointer = b;
			else if (!strcmp(key, "keep_aspect_ratio") && arcwm_parse_bool(val, &b))
				r->keep_aspect_ratio = b;
			else if (!strcmp(key, "adaptive_sync")) {
				char buf[32];
				arcwm_unquote(val, buf, sizeof(buf));
				if (!strcmp(buf, "on"))
					r->adaptive_sync = ARCWM_VRR_ON;
				else if (!strcmp(buf, "fullscreen"))
					r->adaptive_sync = ARCWM_VRR_FULLSCREEN;
				else
					r->adaptive_sync = ARCWM_VRR_OFF;
			}
		}
	}

	free(copy);
	return 0;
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
