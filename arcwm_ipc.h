/* ArcWM IPC: Unix socket serving JSON state queries and effects toggle to arctl. */
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>

static int ipc_fd = -1;
static struct wl_event_source *ipc_source;
static struct sockaddr_un ipc_addr;

static void
ipc_string(FILE *f, const char *s)
{
	fputc('"', f);
	for (; s && *s; s++) {
		unsigned char ch = (unsigned char)*s;
		if (ch == '"' || ch == '\\')
			fprintf(f, "\\%c", ch);
		else if (ch < 0x20)
			fprintf(f, "\\u%04x", ch);
		else
			fputc(ch, f);
	}
	fputc('"', f);
}

static void
ipc_clients(FILE *f)
{
	Client *c, *focused = selmon ? focustop(selmon) : NULL;
	const char *sep = "";

	fputc('[', f);
	wl_list_for_each(c, &clients, link) {
		fprintf(f, "%s\n {\"app_id\": ", sep);
		ipc_string(f, client_get_appid(c));
		fputs(", \"title\": ", f);
		ipc_string(f, client_get_title(c));
		fputs(", \"monitor\": ", f);
		ipc_string(f, c->mon ? c->mon->wlr_output->name : "");
		fprintf(f, ", \"tags\": %u, \"xwayland\": %s, \"floating\": %s, "
				"\"fullscreen\": %s, \"focused\": %s, "
				"\"tearing_rule\": %s, \"adaptive_sync_rule\": %d, "
				"\"background_max_fps\": %d, "
				"\"x\": %d, \"y\": %d, \"width\": %d, \"height\": %d}",
				(unsigned)c->tags,
				client_is_x11(c) ? "true" : "false",
				c->isfloating ? "true" : "false",
				c->isfullscreen ? "true" : "false",
				c == focused ? "true" : "false",
				c->tearing_rule > 0 ? "true" : "false",
				c->adaptive_sync_rule,
				c->background_max_fps,
				c->geom.x, c->geom.y, c->geom.width, c->geom.height);
		sep = ",";
	}
	fputs("\n]\n", f);
}

static void
ipc_outputs(FILE *f)
{
	Monitor *m;
	const char *sep = "";

	fputc('[', f);
	wl_list_for_each(m, &mons, link) {
		struct wlr_output *o = m->wlr_output;
		fprintf(f, "%s\n {\"name\": ", sep);
		ipc_string(f, o->name);
		fprintf(f, ", \"enabled\": %s, \"width\": %d, \"height\": %d, "
				"\"refresh_mhz\": %d, \"scale\": %.2f, "
				"\"adaptive_sync\": %s, \"focused\": %s, "
				"\"direct_scanout_enabled\": %s, \"tearing_enabled\": %s, "
				"\"background_render\": %s, \"effects_enabled\": %s}",
				o->enabled ? "true" : "false", o->width, o->height,
				o->refresh, (double)o->scale,
				o->adaptive_sync_status == WLR_OUTPUT_ADAPTIVE_SYNC_ENABLED
					? "true" : "false",
				m == selmon ? "true" : "false",
				arcwm_direct_scanout ? "true" : "false",
				arcwm_tearing_enabled ? "true" : "false",
				arcwm_background_render ? "true" : "false",
				arcwm_effects_enabled ? "true" : "false");
		sep = ",";
	}
	fputs("\n]\n", f);
}

static Client *
ipc_fullscreen_on(Monitor *m)
{
	Client *c;
	wl_list_for_each(c, &fstack, flink) {
		if (VISIBLEON(c, m) && c->isfullscreen)
			return c;
	}
	return NULL;
}

static void
ipc_ds(FILE *f)
{
	Monitor *m;
	const char *sep = "";

	fputc('[', f);
	wl_list_for_each(m, &mons, link) {
		Client *fs = ipc_fullscreen_on(m);
		fprintf(f, "%s\n {\"name\": ", sep);
		ipc_string(f, m->wlr_output->name);
		fprintf(f, ", \"engaged\": %s, \"config_enabled\": %s, "
				"\"fullscreen_client\": ",
				m->ds_engaged ? "true" : "false",
				arcwm_direct_scanout ? "true" : "false");
		ipc_string(f, fs ? client_get_appid(fs) : "");
		fprintf(f, ", \"frames_engaged\": %llu, \"frames_composited\": %llu}",
				(unsigned long long)m->ds_frames,
				(unsigned long long)m->composited_frames);
		sep = ",";
	}
	fputs("\n]\n", f);
}

static void
ipc_tearing(FILE *f)
{
	Monitor *m;
	const char *sep = "";

	fputc('[', f);
	wl_list_for_each(m, &mons, link) {
		Client *fs = ipc_fullscreen_on(m);
		fprintf(f, "%s\n {\"name\": ", sep);
		ipc_string(f, m->wlr_output->name);
		fprintf(f, ", \"engaged\": %s, \"requested\": %s, "
				"\"client_hint_async\": %s, \"config_enabled\": %s, "
				"\"rule_enabled\": %s, \"fullscreen_client\": ",
				m->tearing_engaged ? "true" : "false",
				m->tearing_requested ? "true" : "false",
				m->tearing_hint_async ? "true" : "false",
				arcwm_tearing_enabled ? "true" : "false",
				(fs && fs->tearing_rule > 0) ? "true" : "false");
		ipc_string(f, fs ? client_get_appid(fs) : "");
		fprintf(f, ", \"frames_torn\": %llu, \"frames_vsync\": %llu}",
				(unsigned long long)m->tearing_frames,
				(unsigned long long)m->vsync_frames);
		sep = ",";
	}
	fputs("\n]\n", f);
}

static void
ipc_effects(FILE *f, const char *arg)
{
	if (!arg || !*arg || !strcmp(arg, "status")) {
		/* query only */
	} else if (!strcmp(arg, "off") || !strcmp(arg, "on")
			|| !strcmp(arg, "toggle") || !strcmp(arg, "reset")) {
		if (!strcmp(arg, "reset"))
			arcwm_effects_override = -1;
		else if (!strcmp(arg, "toggle"))
			arcwm_effects_override = !arcwm_effects_enabled;
		else
			arcwm_effects_override = !strcmp(arg, "on");
		arcwm_effects_enabled = arcwm_effects_override >= 0
				? arcwm_effects_override : arcwm_cfg.decoration_enabled;
		arcwm_apply_effects();
	} else {
		fputs("{\"error\": \"usage: effects [on|off|reset|toggle|status]\"}\n", f);
		return;
	}
	fprintf(f, "{\"effects\": %s}\n", arcwm_effects_enabled ? "true" : "false");
}

static int
ipc_request(int fd, uint32_t mask, void *data)
{
	struct wl_event_source **source = data;
	char cmd[64], *reply = NULL, *arg;
	size_t len = 0;
	ssize_t n = read(fd, cmd, sizeof(cmd) - 1);
	FILE *f;

	if (n > 0 && (f = open_memstream(&reply, &len))) {
		cmd[n] = '\0';
		cmd[strcspn(cmd, "\n")] = '\0';
		arg = strchr(cmd, ' ');
		if (arg)
			*arg++ = '\0';
		if (!strcmp(cmd, "clients"))
			ipc_clients(f);
		else if (!strcmp(cmd, "outputs"))
			ipc_outputs(f);
		else if (!strcmp(cmd, "ds"))
			ipc_ds(f);
		else if (!strcmp(cmd, "tearing"))
			ipc_tearing(f);
		else if (!strcmp(cmd, "effects"))
			ipc_effects(f, arg);
		else if (!strcmp(cmd, "version")) {
			fprintf(f, "{\"version\": \"%s\", \"safe_mode\": %s, \"effects\": %s, "
					"\"config_loaded\": %s, \"config_path\": ",
					VERSION, arcwm_safe_mode ? "true" : "false",
					arcwm_effects_enabled ? "true" : "false",
					arcwm_config_loaded ? "true" : "false");
			ipc_string(f, arcwm_config_path);
			fputs("}\n", f);
		} else
			fputs("{\"error\": \"unknown command\"}\n", f);
		fclose(f);
		if (send(fd, reply, len, MSG_NOSIGNAL) < 0)
			wlr_log(WLR_ERROR, "ipc: failed to send reply");
		free(reply);
	}
	wl_event_source_remove(*source);
	free(source);
	close(fd);
	return 0;
}

static int
ipc_accept(int fd, uint32_t mask, void *data)
{
	struct timeval timeout = {.tv_usec = 100000};
	struct wl_event_source **source;
	int client = accept(fd, NULL, NULL);

	if (client < 0)
		return 0;
	fcntl(client, F_SETFD, FD_CLOEXEC);
	setsockopt(client, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
	source = ecalloc(1, sizeof(*source));
	*source = wl_event_loop_add_fd(event_loop, client, WL_EVENT_READABLE,
			ipc_request, source);
	return 0;
}

static void
ipc_init(const char *display)
{
	const char *dir = getenv("XDG_RUNTIME_DIR");

	if (!dir)
		return;
	ipc_addr.sun_family = AF_UNIX;
	if (snprintf(ipc_addr.sun_path, sizeof(ipc_addr.sun_path), "%s/arcwm-%s.sock",
			dir, display) >= (int)sizeof(ipc_addr.sun_path))
		return;
	if ((ipc_fd = socket(AF_UNIX, SOCK_STREAM, 0)) < 0)
		return;
	fcntl(ipc_fd, F_SETFD, FD_CLOEXEC);
	unlink(ipc_addr.sun_path);
	if (bind(ipc_fd, (struct sockaddr *)&ipc_addr, sizeof(ipc_addr)) < 0
			|| listen(ipc_fd, 8) < 0) {
		wlr_log(WLR_ERROR, "ipc: cannot listen on %s", ipc_addr.sun_path);
		close(ipc_fd);
		ipc_fd = -1;
		return;
	}
	setenv("ARCWM_SOCKET", ipc_addr.sun_path, 1);
	ipc_source = wl_event_loop_add_fd(event_loop, ipc_fd, WL_EVENT_READABLE,
			ipc_accept, NULL);
}

static void
ipc_finish(void)
{
	if (ipc_fd < 0)
		return;
	wl_event_source_remove(ipc_source);
	close(ipc_fd);
	unlink(ipc_addr.sun_path);
	ipc_fd = -1;
}
