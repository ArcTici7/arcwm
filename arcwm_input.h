/* Keybinds, input devices, environment and autostart from the config.
 * Included from dwl.c. */
#define ARCWM_MAX_DEVICES 32

struct arcwm_device {
	struct wlr_input_device *device;
	struct wl_listener destroy;
};

static struct arcwm_device arcwm_devices[ARCWM_MAX_DEVICES];

static void
arcwm_device_gone(struct wl_listener *listener, void *data)
{
	struct arcwm_device *d = wl_container_of(listener, d, destroy);
	wl_list_remove(&d->destroy.link);
	d->device = NULL;
}

static void
arcwm_track_device(struct wlr_input_device *device)
{
	int i;
	for (i = 0; i < ARCWM_MAX_DEVICES; i++) {
		if (arcwm_devices[i].device)
			continue;
		arcwm_devices[i].device = device;
		arcwm_devices[i].destroy.notify = arcwm_device_gone;
		wl_signal_add(&device->events.destroy, &arcwm_devices[i].destroy);
		return;
	}
}

static void
arcwm_run(const char *cmd)
{
	const char *argv[] = {"/bin/sh", "-c", cmd, NULL};
	spawn(&(Arg){.v = argv});
}

static void
arcwm_autostart(int reload)
{
	size_t i;
	if (!reload)
		for (i = 0; i < arcwm_cfg.exec_once_count; i++)
			arcwm_run(arcwm_cfg.exec_once[i]);
	for (i = 0; i < arcwm_cfg.exec_count; i++)
		arcwm_run(arcwm_cfg.exec[i]);
}

/* Warn about key names xkbcommon does not know */
static int
arcwm_check_binds(const ArcwmConfig *cfg)
{
	size_t i;
	int bad = 0;
	for (i = 0; i < cfg->bind_count; i++) {
		if (xkb_keysym_from_name(cfg->binds[i].key, XKB_KEYSYM_CASE_INSENSITIVE)
				!= XKB_KEY_NoSymbol)
			continue;
		fprintf(stderr, "arcwm: warning: unknown key name \"%s\"\n", cfg->binds[i].key);
		bad++;
	}
	return bad;
}

/* Run the config's bind for this key, if any. Later binds win. */
static int
arcwm_handle_bind(uint32_t mods, xkb_keysym_t sym)
{
	ArcwmBind b;
	size_t i;
	uint32_t want;
	Arg a = {0};

	for (i = arcwm_cfg.bind_count; i > 0; i--) {
		const ArcwmBind *k = &arcwm_cfg.binds[i - 1];
		want = (k->mods & ARCWM_MOD_SUPER ? WLR_MODIFIER_LOGO : 0)
				| (k->mods & ARCWM_MOD_ALT ? WLR_MODIFIER_ALT : 0)
				| (k->mods & ARCWM_MOD_CTRL ? WLR_MODIFIER_CTRL : 0)
				| (k->mods & ARCWM_MOD_SHIFT ? WLR_MODIFIER_SHIFT : 0);
		if (CLEANMASK(mods) == CLEANMASK(want) && sym != XKB_KEY_NoSymbol) {
			xkb_keysym_t target = xkb_keysym_from_name(k->key, XKB_KEYSYM_CASE_INSENSITIVE);
			if (target != XKB_KEY_NoSymbol
					&& xkb_keysym_to_lower(sym) == xkb_keysym_to_lower(target))
				break;
		}
	}
	if (!i)
		return 0;
	/* copy: a reload bind replaces the config under our feet */
	b = arcwm_cfg.binds[i - 1];

	if (!strcmp(b.action, "exec")) {
		arcwm_run(b.arg);
	} else if (!strcmp(b.action, "close")) {
		killclient(&a);
	} else if (!strcmp(b.action, "quit")) {
		quit(&a);
	} else if (!strcmp(b.action, "reload")) {
		reloadconfig(&a);
	} else if (!strcmp(b.action, "toggle_floating")) {
		togglefloating(&a);
	} else if (!strcmp(b.action, "toggle_fullscreen")) {
		togglefullscreen(&a);
	} else if (!strcmp(b.action, "toggle_split")) {
		arcwm_togglesplit(&a);
	} else if (!strcmp(b.action, "focus_next") || !strcmp(b.action, "focus_prev")) {
		a.i = b.action[6] == 'n' ? 1 : -1;
		focusstack(&a);
	} else if (!strcmp(b.action, "workspace")) {
		a.ui = 1u << (atoi(b.arg) - 1);
		view(&a);
	} else if (!strcmp(b.action, "move_to_workspace")) {
		a.ui = 1u << (atoi(b.arg) - 1);
		tag(&a);
	} else if (!strcmp(b.action, "focus_monitor")) {
		a.i = !strcmp(b.arg, "left") ? WLR_DIRECTION_LEFT : WLR_DIRECTION_RIGHT;
		focusmon(&a);
	} else if (!strcmp(b.action, "move_to_monitor")) {
		a.i = !strcmp(b.arg, "left") ? WLR_DIRECTION_LEFT : WLR_DIRECTION_RIGHT;
		tagmon(&a);
	}
	/* "none" just swallows the key, which disables a built-in bind */
	return 1;
}
