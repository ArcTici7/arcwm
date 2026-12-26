/* ArcWM buffer pacing for background_max_fps (included from dwl.c).
 * Uses arcwm_throttle_core.h for running-deadline scheduling with 1 ms slack,
 * single-deadline timer updates, capture exemption, and flush-on-focus. */
#ifndef ARCWM_THROTTLE_H
#define ARCWM_THROTTLE_H

#include <time.h>
#include "arcwm_throttle_core.h"

#define ARCWM_MAX_HELD 16

struct arcwm_paced_surface {
	struct wlr_surface *surface;
	uint32_t held[ARCWM_MAX_HELD];
	int count;
	int64_t next_ns;
	struct wl_listener client_commit;
	struct wl_listener destroy;
	struct wl_list link;
};

static struct wl_list arcwm_paced_surfaces;
static struct wl_listener arcwm_new_surface_listener;
static struct wl_event_source *arcwm_throttle_timer;
static bool arcwm_throttle_armed;

static int64_t
arcwm_now_ns(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (int64_t)t.tv_sec * 1000000000LL + t.tv_nsec;
}

static int64_t
arcwm_surface_interval_ns(struct wlr_surface *surface)
{
	struct wlr_surface *root = wlr_surface_get_root_surface(surface);
	Client *c = NULL;
	ArcwmThrottleState st = {0};

	toplevel_from_wlr_surface(root, &c, NULL);
	if (!c || !c->mon || client_surface(c) != root)
		return 0;

	st.background_max_fps = c->background_max_fps;
	st.mode = arcwm_throttle_hidden_only
			? ARCWM_THROTTLE_HIDDEN : ARCWM_THROTTLE_UNFOCUSED;
	st.focused = (selmon && focustop(selmon) == c);
	st.visible = VISIBLEON(c, c->mon);
	st.captured = (c->image_capture_source
			&& !wl_list_empty(&c->image_capture_source->resources));
	st.killing = 0;

	return arcwm_throttle_interval_ns(&st);
}

static void
arcwm_release_oldest(struct arcwm_paced_surface *p, int64_t interval_ns)
{
	uint32_t seq = p->held[0];
	p->count--;
	for (int i = 0; i < p->count; i++)
		p->held[i] = p->held[i + 1];
	p->next_ns = interval_ns > 0
			? arcwm_throttle_advance(arcwm_now_ns(), p->next_ns, interval_ns)
			: 0;
	wlr_surface_unlock_cached(p->surface, seq);
}

static void
arcwm_throttle_rearm(void)
{
	int64_t now = arcwm_now_ns();
	int64_t earliest = 0;
	struct arcwm_paced_surface *p;

	wl_list_for_each(p, &arcwm_paced_surfaces, link) {
		if (p->count == 0)
			continue;
		if (earliest == 0 || p->next_ns < earliest)
			earliest = p->next_ns;
	}
	if (earliest == 0) {
		arcwm_throttle_armed = false;
		if (arcwm_throttle_timer)
			wl_event_source_timer_update(arcwm_throttle_timer, 0);
		return;
	}
	arcwm_throttle_armed = true;
	wl_event_source_timer_update(arcwm_throttle_timer,
			arcwm_throttle_timeout_ms(now, earliest));
}

static int
arcwm_throttle_handle_timer(void *data)
{
	int64_t now = arcwm_now_ns();
	struct arcwm_paced_surface *p;

	wl_list_for_each(p, &arcwm_paced_surfaces, link) {
		int64_t interval;
		if (p->count == 0)
			continue;
		interval = arcwm_surface_interval_ns(p->surface);
		if (interval == 0) {
			while (p->count > 0)
				arcwm_release_oldest(p, 0);
		} else if (arcwm_throttle_slot_open(now, p->next_ns)) {
			arcwm_release_oldest(p, interval);
		}
	}
	arcwm_throttle_rearm();
	return 0;
}

static void
arcwm_throttle_flush_client(Client *c)
{
	struct wlr_surface *root;
	struct arcwm_paced_surface *p;

	if (!c || !arcwm_throttle_timer)
		return;
	root = client_surface(c);
	wl_list_for_each(p, &arcwm_paced_surfaces, link) {
		if (p->surface != root || p->count == 0)
			continue;
		while (p->count > 0)
			arcwm_release_oldest(p, 0);
	}
	arcwm_throttle_rearm();
}

static void
arcwm_throttle_handle_commit(struct wl_listener *listener, void *data)
{
	struct arcwm_paced_surface *p =
			wl_container_of(listener, p, client_commit);
	struct wlr_surface *surface = p->surface;
	int64_t interval, now;

	if (!(surface->pending.committed & WLR_SURFACE_STATE_BUFFER)
			|| !surface->pending.buffer)
		return;
	interval = arcwm_surface_interval_ns(surface);
	if (interval == 0) {
		if (p->count > 0) {
			while (p->count > 0)
				arcwm_release_oldest(p, 0);
			arcwm_throttle_rearm();
		}
		return;
	}
	now = arcwm_now_ns();
	if (p->count == 0 && arcwm_throttle_slot_open(now, p->next_ns)) {
		p->next_ns = arcwm_throttle_advance(now, p->next_ns, interval);
		return;
	}
	if (p->count == ARCWM_MAX_HELD) {
		while (p->count > 0)
			arcwm_release_oldest(p, interval);
		return;
	}
	p->held[p->count++] = wlr_surface_lock_pending(surface);
	if (!arcwm_throttle_armed)
		arcwm_throttle_rearm();
}

static void
arcwm_throttle_forget(struct arcwm_paced_surface *p)
{
	wl_list_remove(&p->client_commit.link);
	wl_list_remove(&p->destroy.link);
	wl_list_remove(&p->link);
	free(p);
}

static void
arcwm_throttle_handle_destroy(struct wl_listener *listener, void *data)
{
	struct arcwm_paced_surface *p = wl_container_of(listener, p, destroy);
	arcwm_throttle_forget(p);
}

static void
arcwm_throttle_handle_new_surface(struct wl_listener *listener, void *data)
{
	struct wlr_surface *surface = data;
	struct arcwm_paced_surface *p = calloc(1, sizeof(*p));
	if (!p)
		return;
	p->surface = surface;
	p->client_commit.notify = arcwm_throttle_handle_commit;
	wl_signal_add(&surface->events.client_commit, &p->client_commit);
	p->destroy.notify = arcwm_throttle_handle_destroy;
	wl_signal_add(&surface->events.destroy, &p->destroy);
	wl_list_insert(&arcwm_paced_surfaces, &p->link);
}

static void
arcwm_throttle_init(void)
{
	wl_list_init(&arcwm_paced_surfaces);
	arcwm_throttle_timer = wl_event_loop_add_timer(event_loop,
			arcwm_throttle_handle_timer, NULL);
	arcwm_new_surface_listener.notify = arcwm_throttle_handle_new_surface;
	wl_signal_add(&compositor->events.new_surface, &arcwm_new_surface_listener);
}

static void
arcwm_throttle_finish(void)
{
	struct arcwm_paced_surface *p, *tmp;
	wl_list_for_each_safe(p, tmp, &arcwm_paced_surfaces, link)
		arcwm_throttle_forget(p);
	wl_list_remove(&arcwm_new_surface_listener.link);
	if (arcwm_throttle_timer)
		wl_event_source_remove(arcwm_throttle_timer);
	arcwm_throttle_timer = NULL;
}

#endif /* ARCWM_THROTTLE_H */
