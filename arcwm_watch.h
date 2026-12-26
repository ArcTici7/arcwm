/* Reload the config when a .toml file next to it is saved. Included from
 * dwl.c. Watches directories, because editors often save by renaming. */
#include <sys/inotify.h>

static int arcwm_watch_fd = -1;
static struct wl_event_source *arcwm_watch_source, *arcwm_watch_timer;

static int
arcwm_watch_fire(void *data)
{
	arcwm_load_config(1);
	arcwm_autostart(1);
	return 0;
}

static int
arcwm_watch_read(int fd, uint32_t mask, void *data)
{
	char buf[4096] __attribute__((aligned(__alignof__(struct inotify_event))));
	const struct inotify_event *ev;
	ssize_t n, off;
	size_t len;

	while ((n = read(fd, buf, sizeof(buf))) > 0) {
		for (off = 0; off < n; off += (ssize_t)(sizeof(*ev) + ev->len)) {
			ev = (const struct inotify_event *)(buf + off);
			len = ev->len ? strlen(ev->name) : 0;
			/* wait for the editor to finish before reloading */
			if (len > 5 && !strcmp(ev->name + len - 5, ".toml"))
				wl_event_source_timer_update(arcwm_watch_timer, 150);
		}
	}
	return 0;
}

static void
arcwm_watch_dir(const char *file)
{
	char dir[512];
	char *slash;

	snprintf(dir, sizeof(dir), "%s", file);
	if (!(slash = strrchr(dir, '/')))
		return;
	*slash = '\0';
	if (inotify_add_watch(arcwm_watch_fd, dir, IN_CLOSE_WRITE | IN_MOVED_TO) < 0)
		wlr_log(WLR_INFO, "not watching %s for config changes", dir);
}

static void
arcwm_watch_init(void)
{
	char path[512];
	char *real;

	if (arcwm_safe_mode || arcwm_config_default_path(path, sizeof(path)))
		return;
	if ((arcwm_watch_fd = inotify_init()) < 0)
		return;
	fcntl(arcwm_watch_fd, F_SETFD, FD_CLOEXEC);
	fcntl(arcwm_watch_fd, F_SETFL, O_NONBLOCK);
	arcwm_watch_timer = wl_event_loop_add_timer(event_loop, arcwm_watch_fire, NULL);
	arcwm_watch_source = wl_event_loop_add_fd(event_loop, arcwm_watch_fd,
			WL_EVENT_READABLE, arcwm_watch_read, NULL);
	arcwm_watch_dir(path);
	/* a symlinked config (dotfiles) is edited somewhere else */
	if ((real = realpath(path, NULL))) {
		arcwm_watch_dir(real);
		free(real);
	}
}

static void
arcwm_watch_finish(void)
{
	if (arcwm_watch_fd < 0)
		return;
	wl_event_source_remove(arcwm_watch_source);
	wl_event_source_remove(arcwm_watch_timer);
	close(arcwm_watch_fd);
	arcwm_watch_fd = -1;
}
