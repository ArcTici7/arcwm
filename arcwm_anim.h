/* Window animations. The technique (interpolating the whole box and scaling
 * buffers every frame) and the default timings follow Mango
 * (github.com/mangowm/mango, GPL-3.0). Included from dwl.c. */
#define ARCWM_MAX_CLOSING 16

struct arcwm_closing {
	struct wlr_scene_node *node;
	int x, y;
	int64_t start;
};

static struct arcwm_closing arcwm_closing[ARCWM_MAX_CLOSING];

static int64_t
arcwm_anim_ms(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static int
arcwm_anim_on(void)
{
	return arcwm_effects_enabled && arcwm_cfg.animations_enabled && !arcwm_safe_mode;
}

/* y of the cubic bezier (0,0) (x1,y1) (x2,y2) (1,1) at horizontal position x */
static double
arcwm_ease(const float *c, double x)
{
	double lo = 0, hi = 1, t = x, u;
	int i;

	if (x <= 0 || x >= 1)
		return x <= 0 ? 0 : 1;
	for (i = 0; i < 24; i++) {
		t = (lo + hi) / 2;
		u = 1 - t;
		if (3 * u * u * t * c[0] + 3 * u * t * t * c[2] + t * t * t < x)
			lo = t;
		else
			hi = t;
	}
	u = 1 - t;
	return 3 * u * u * t * c[1] + 3 * u * t * t * c[3] + t * t * t;
}

struct arcwm_scale {
	float x, y;
	struct wlr_box clip;
};

/* Stretch each buffer of a window; applies to this frame only if the client
 * commits again, so it is redone on every tick */
static void
arcwm_scale_buffer(struct wlr_scene_buffer *buffer, int sx, int sy, void *data)
{
	struct arcwm_scale *s = data;
	struct wlr_scene_surface *ss = wlr_scene_surface_try_from_buffer(buffer);
	int w, h;

	if (!ss)
		return;
	/* the size wlroots would show: the surface cut down to the window clip */
	w = ss->surface->current.width - s->clip.x;
	h = ss->surface->current.height - s->clip.y;
	if (s->clip.width > 0 && s->clip.width < w)
		w = s->clip.width;
	if (s->clip.height > 0 && s->clip.height < h)
		h = s->clip.height;
	if (w > 0 && h > 0)
		wlr_scene_buffer_set_dest_size(buffer,
				(int)fmaxf(1, roundf((float)w * s->x)),
				(int)fmaxf(1, roundf((float)h * s->y)));
}

/* Draw a window's decorations and content at a given size */
static void
arcwm_anim_draw(Client *c, int w, int h)
{
	int bw = (int)c->bw;
	int radius = cornerradius(c);
	int outer = radius ? radius + bw : 0;
	int cw = w - 2 * bw > 1 ? w - 2 * bw : 1;
	int ch = h - 2 * bw > 1 ? h - 2 * bw : 1;
	int tw = c->geom.width - 2 * bw, th = c->geom.height - 2 * bw;
	struct arcwm_scale s = {
		.x = tw > 0 ? (float)cw / (float)tw : 1,
		.y = th > 0 ? (float)ch / (float)th : 1,
	};

	c->drawn_w = w;
	c->drawn_h = h;
	wlr_scene_rect_set_size(c->border, cw + 2 * bw, ch + 2 * bw);
	wlr_scene_rect_set_clipped_region(c->border, (struct clipped_region){
			.area = { bw, bw, cw, ch }, .corners = corner_radii_all(radius) });
	wlr_scene_shadow_set_size(c->shadow, w + 2 * shadow_sigma, h + 2 * shadow_sigma);
	wlr_scene_shadow_set_clipped_region(c->shadow, (struct clipped_region){
			.area = { shadow_sigma, shadow_sigma, w, h },
			.corners = corner_radii_all(outer) });
	wlr_scene_blur_set_size(c->blur, cw, ch);
	client_get_clip(c, &s.clip);
	wlr_scene_node_for_each_buffer(&c->scene_surface->node, arcwm_scale_buffer, &s);
}

static void
arcwm_anim_schedule(void)
{
	Monitor *m;
	wl_list_for_each(m, &mons, link)
		if (m->wlr_output->enabled)
			wlr_output_schedule_frame(m->wlr_output);
}

/* Place a window, gliding and resizing there unless the user is dragging */
static void
arcwm_anim_place(Client *c)
{
	int x = c->geom.x, y = c->geom.y;
	int w = c->geom.width, h = c->geom.height;
	int opening = !c->anim_shown && !client_is_unmanaged(c)
			&& arcwm_cfg.anim_open_slide;
	int direct = !arcwm_anim_on() || c->isfullscreen || client_is_unmanaged(c)
			|| !c->scene->node.enabled || cursor_mode == CurResize
			|| (cursor_mode == CurMove && c == grabc);

	c->anim_shown = 1;
	if (!direct && !opening && c->anim_to_x == x && c->anim_to_y == y
			&& c->anim_to_w == w && c->anim_to_h == h)
		return; /* already there or on the way */
	c->anim_to_x = x;
	c->anim_to_y = y;
	c->anim_to_w = w;
	c->anim_to_h = h;
	c->anim_active = 0;
	if (direct) {
		c->drawn_w = w;
		c->drawn_h = h;
		wlr_scene_node_set_position(&c->scene->node, x, y);
		return;
	}
	c->anim_from_x = opening ? x : c->scene->node.x;
	/* slide in from the bottom edge of the monitor */
	c->anim_from_y = opening && c->mon ? c->mon->m.y + c->mon->m.height
			: c->scene->node.y;
	c->anim_from_w = opening || !c->drawn_w ? w : c->drawn_w;
	c->anim_from_h = opening || !c->drawn_h ? h : c->drawn_h;
	c->anim_duration = opening ? arcwm_cfg.anim_open_ms : arcwm_cfg.anim_move_ms;
	c->anim_opening = opening;
	c->anim_start = arcwm_anim_ms();
	c->anim_active = 1;
	wlr_scene_node_set_position(&c->scene->node, c->anim_from_x, c->anim_from_y);
	arcwm_anim_schedule();
}

static void
arcwm_fade(struct wlr_scene_node *node, float alpha)
{
	struct wlr_scene_node *child;
	struct wlr_scene_tree *tree;

	if (node->type == WLR_SCENE_NODE_BUFFER) {
		wlr_scene_buffer_set_opacity(wlr_scene_buffer_from_node(node), alpha);
	} else if (node->type == WLR_SCENE_NODE_TREE) {
		tree = wlr_scene_tree_from_node(node);
		wl_list_for_each(child, &tree->children, link)
			arcwm_fade(child, alpha);
	} else {
		/* borders, shadows and blur disappear at once */
		wlr_scene_node_set_enabled(node, 0);
	}
}

/* Keep a copy of a closing window on screen. Returns 0 if not animating. */
static int
arcwm_anim_close(Client *c)
{
	struct wlr_scene_node *copy;
	int i;

	c->anim_shown = c->anim_active = 0;
	if (!arcwm_anim_on() || !arcwm_cfg.anim_close_fade || arcwm_cfg.anim_close_ms <= 0)
		return 0;
	for (i = 0; i < ARCWM_MAX_CLOSING && arcwm_closing[i].node; i++);
	if (i == ARCWM_MAX_CLOSING
			|| !(copy = snapshot(&c->scene->node, c->scene->node.parent, NULL)))
		return 0;
	arcwm_closing[i] = (struct arcwm_closing){
		.node = copy, .x = copy->x, .y = copy->y, .start = arcwm_anim_ms()};
	arcwm_anim_schedule();
	return 1;
}

/* Advance every animation; called once per output frame */
static void
arcwm_anim_tick(void)
{
	Client *c;
	int64_t now = arcwm_anim_ms();
	double p, e;
	int i, busy = 0;

	wl_list_for_each(c, &clients, link) {
		if (!c->anim_active)
			continue;
		p = c->anim_duration > 0 ? (double)(now - c->anim_start) / c->anim_duration : 1;
		e = arcwm_ease(c->anim_opening ? arcwm_cfg.curve_open
				: arcwm_cfg.curve_move, p);
		wlr_scene_node_set_position(&c->scene->node,
				c->anim_from_x + (int)round(e * (c->anim_to_x - c->anim_from_x)),
				c->anim_from_y + (int)round(e * (c->anim_to_y - c->anim_from_y)));
		arcwm_anim_draw(c,
				c->anim_from_w + (int)round(e * (c->anim_to_w - c->anim_from_w)),
				c->anim_from_h + (int)round(e * (c->anim_to_h - c->anim_from_h)));
		c->anim_active = p < 1;
		busy |= c->anim_active;
	}
	for (i = 0; i < ARCWM_MAX_CLOSING; i++) {
		struct arcwm_closing *g = &arcwm_closing[i];
		if (!g->node)
			continue;
		p = (double)(now - g->start) / arcwm_cfg.anim_close_ms;
		if (p >= 1 || arcwm_cfg.anim_close_ms <= 0) {
			wlr_scene_node_destroy(g->node);
			g->node = NULL;
			continue;
		}
		e = arcwm_ease(arcwm_cfg.curve_close, p);
		wlr_scene_node_set_position(g->node, g->x,
				g->y + (int)round(e * arcwm_cfg.anim_close_drop));
		e = arcwm_ease(arcwm_cfg.curve_fade, p);
		arcwm_fade(g->node, (float)fmin(1, fmax(0, 1 - e)));
		busy = 1;
	}
	if (busy)
		arcwm_anim_schedule();
}
