/* ArcWM native Hyprland-style dwindle layout engine (pure C, wlroots-free).
 *
 * Implements Hyprland's dwindle semantics:
 *  - Binary split tree per monitor/tag where new windows split the focused leaf
 *    along its longer axis (width >= height -> side-by-side, else stacked).
 *  - Dynamic aspect-ratio re-orientation (preserve_split = false by default):
 *    unlocked internal splits adapt to their box's aspect ratio as windows
 *    open, close, or resize. toggle_split or explicit drag-drop locks a split.
 *  - Live drag-and-drop placeholder leaf with hysteresis so windows behind a
 *    dragged window rearrange live without flicker or oscillation.
 *  - In-place ancestor split-ratio resizing for Alt+Right-Drag on tiled windows.
 *
 * Pure C (C90-friendly declarations) so it can be unit-tested headlessly
 * with gcc -Wall -Wextra -Werror before linking against dwl/wlroots. */
#ifndef ARCWM_DWINDLE_H
#define ARCWM_DWINDLE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ARCWM_DWINDLE_MAX_NODES 512
#define ARCWM_DWINDLE_PLACEHOLDER_ID (~(uintptr_t)0)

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
	uintptr_t id;
	ArcwmRect geom;
	unsigned int border_px;
} ArcwmDwindleTreePlacement;

typedef struct {
	int gaps_in;            /* gap between adjacent tiled windows */
	int gaps_out;           /* outer margin around monitor work area */
	unsigned int border_px; /* nominal border width */
	bool smart_borders;     /* 0 border when only 1 tiled window is visible */
	float default_ratio;    /* default split factor, e.g. 0.5f */
	bool force_vertical;    /* true = split top/bottom regardless of aspect */
	bool force_horizontal;  /* true = split left/right regardless of aspect */
	bool preserve_split;    /* false = Hyprland dynamic aspect-ratio split */
	bool has_cursor; /* new windows open on the cursor's half */
	int cursor_x, cursor_y;
} ArcwmDwindleConfig;

typedef struct {
	bool used;
	bool is_leaf;
	uintptr_t client_id;    /* valid when is_leaf */
	int parent;             /* -1 for root */
	int left;               /* first child (left or top) */
	int right;              /* second child (right or bottom) */
	bool horiz;             /* true = left|right split, false = top/bottom split */
	bool split_locked;      /* true after toggle_split or explicit drag-drop */
	float ratio;            /* fraction given to left child (0.1..0.9) */
} ArcwmDwindleNode;

typedef struct {
	int root;               /* -1 when empty */
	int count;              /* number of allocated nodes */
	ArcwmDwindleNode nodes[ARCWM_DWINDLE_MAX_NODES];
} ArcwmDwindleTree;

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

static inline ArcwmRect
arcwm_dwindle_inner_area(ArcwmRect work_area, const ArcwmDwindleConfig *cfg)
{
	int gaps_out = cfg ? cfg->gaps_out : 0;
	ArcwmRect inner;

	if (gaps_out < 0)
		gaps_out = 0;
	inner.x = work_area.x + gaps_out;
	inner.y = work_area.y + gaps_out;
	inner.width = work_area.width - 2 * gaps_out;
	inner.height = work_area.height - 2 * gaps_out;
	if (inner.width < 1)
		inner.width = 1;
	if (inner.height < 1)
		inner.height = 1;
	return inner;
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

/* Return the effective split orientation for an internal node given its box.
 * When preserve_split is false (Hyprland default), unlocked nodes dynamically
 * re-orient based on their current rectangle's aspect ratio. */
static inline bool
arcwm_dwindle_effective_horiz(const ArcwmDwindleNode *node, ArcwmRect box,
		const ArcwmDwindleConfig *cfg)
{
	if (node->split_locked || (cfg && cfg->preserve_split))
		return node->horiz;
	return arcwm_dwindle_split_horizontal(box, false, cfg);
}

static inline void
arcwm_dwindle_split_rect(ArcwmRect box, bool horiz, float ratio, int gaps_in,
		ArcwmRect *out_first, ArcwmRect *out_second)
{
	ArcwmRect a = box;
	ArcwmRect b = box;
	float r = arcwm_dwindle_clamp_ratio(ratio > 0.0f ? ratio : 0.5f);

	if (gaps_in < 0)
		gaps_in = 0;
	if (horiz) {
		int usable = box.width - gaps_in;
		int w1 = usable > 1 ? (int)((float)usable * r + 0.5f) : 1;
		if (w1 < 1)
			w1 = 1;
		if (usable > 1 && w1 >= usable)
			w1 = usable - 1;
		a.width = w1;
		b.x = box.x + w1 + gaps_in;
		b.width = usable > 1 ? usable - w1 : 1;
	} else {
		int usable = box.height - gaps_in;
		int h1 = usable > 1 ? (int)((float)usable * r + 0.5f) : 1;
		if (h1 < 1)
			h1 = 1;
		if (usable > 1 && h1 >= usable)
			h1 = usable - 1;
		a.height = h1;
		b.y = box.y + h1 + gaps_in;
		b.height = usable > 1 ? usable - h1 : 1;
	}
	if (out_first)
		*out_first = a;
	if (out_second)
		*out_second = b;
}

/* Determine which side of a target window rect a cursor drop landed on.
 * Sets *out_horiz (true = left/right, false = top/bottom) and
 * *out_insert_first (true = left/top half, false = right/bottom half). */
static inline void
arcwm_dwindle_drop_side(ArcwmRect target, int cursor_x, int cursor_y,
		bool *out_horiz, bool *out_insert_first)
{
	float w = target.width > 0 ? (float)target.width : 1.0f;
	float h = target.height > 0 ? (float)target.height : 1.0f;
	float dx = ((float)cursor_x - ((float)target.x + w * 0.5f)) / w;
	float dy = ((float)cursor_y - ((float)target.y + h * 0.5f)) / h;
	float adx = dx < 0.0f ? -dx : dx;
	float ady = dy < 0.0f ? -dy : dy;
	bool horiz = adx >= ady;

	if (out_horiz)
		*out_horiz = horiz;
	if (out_insert_first)
		*out_insert_first = horiz ? (dx < 0.0f) : (dy < 0.0f);
}

static inline bool
arcwm_rect_contains(ArcwmRect r, int x, int y)
{
	return x >= r.x && x < r.x + r.width && y >= r.y && y < r.y + r.height;
}

/* ---- BSP / Dwindle tree operations ---- */

static inline void
arcwm_dwindle_tree_init(ArcwmDwindleTree *t)
{
	int i;
	if (!t)
		return;
	t->root = -1;
	t->count = 0;
	for (i = 0; i < ARCWM_DWINDLE_MAX_NODES; i++) {
		t->nodes[i].used = false;
		t->nodes[i].is_leaf = false;
		t->nodes[i].client_id = 0;
		t->nodes[i].parent = -1;
		t->nodes[i].left = -1;
		t->nodes[i].right = -1;
		t->nodes[i].horiz = true;
		t->nodes[i].split_locked = false;
		t->nodes[i].ratio = 0.5f;
	}
}

static inline int
arcwm_dwindle_alloc_node(ArcwmDwindleTree *t)
{
	int i;
	for (i = 0; i < ARCWM_DWINDLE_MAX_NODES; i++) {
		if (!t->nodes[i].used) {
			t->nodes[i].used = true;
			t->nodes[i].is_leaf = false;
			t->nodes[i].client_id = 0;
			t->nodes[i].parent = -1;
			t->nodes[i].left = -1;
			t->nodes[i].right = -1;
			t->nodes[i].horiz = true;
			t->nodes[i].split_locked = false;
			t->nodes[i].ratio = 0.5f;
			t->count++;
			return i;
		}
	}
	return -1;
}

static inline void
arcwm_dwindle_free_node(ArcwmDwindleTree *t, int idx)
{
	if (idx < 0 || idx >= ARCWM_DWINDLE_MAX_NODES || !t->nodes[idx].used)
		return;
	t->nodes[idx].used = false;
	t->nodes[idx].client_id = 0;
	t->nodes[idx].parent = -1;
	t->nodes[idx].left = -1;
	t->nodes[idx].right = -1;
	t->nodes[idx].split_locked = false;
	t->count--;
}

static inline int
arcwm_dwindle_find_leaf(const ArcwmDwindleTree *t, uintptr_t id)
{
	int i;
	if (!t || id == 0)
		return -1;
	for (i = 0; i < ARCWM_DWINDLE_MAX_NODES; i++) {
		if (t->nodes[i].used && t->nodes[i].is_leaf && t->nodes[i].client_id == id)
			return i;
	}
	return -1;
}

static inline int
arcwm_dwindle_leaf_count(const ArcwmDwindleTree *t)
{
	int i, n = 0;
	if (!t)
		return 0;
	for (i = 0; i < ARCWM_DWINDLE_MAX_NODES; i++) {
		if (t->nodes[i].used && t->nodes[i].is_leaf)
			n++;
	}
	return n;
}

static inline int
arcwm_dwindle_rightmost_leaf(const ArcwmDwindleTree *t)
{
	int cur;
	if (!t || t->root < 0)
		return -1;
	cur = t->root;
	while (cur >= 0 && !t->nodes[cur].is_leaf) {
		if (t->nodes[cur].right >= 0)
			cur = t->nodes[cur].right;
		else
			cur = t->nodes[cur].left;
	}
	return cur;
}

static inline bool
arcwm_dwindle_leaf_rect(const ArcwmDwindleTree *t, int target_idx,
		ArcwmRect work_area, const ArcwmDwindleConfig *cfg, ArcwmRect *out_rect)
{
	int path[ARCWM_DWINDLE_MAX_NODES];
	int depth = 0;
	int cur = target_idx;
	int gaps_in = cfg ? cfg->gaps_in : 0;
	ArcwmRect box;

	if (!t || target_idx < 0 || !t->nodes[target_idx].used)
		return false;
	while (cur >= 0 && depth < ARCWM_DWINDLE_MAX_NODES) {
		path[depth++] = cur;
		cur = t->nodes[cur].parent;
	}
	box = arcwm_dwindle_inner_area(work_area, cfg);
	while (depth > 1) {
		int p = path[depth - 1];
		int child = path[depth - 2];
		bool horiz = arcwm_dwindle_effective_horiz(&t->nodes[p], box, cfg);
		ArcwmRect a, b;
		arcwm_dwindle_split_rect(box, horiz, t->nodes[p].ratio,
				gaps_in, &a, &b);
		box = (child == t->nodes[p].left) ? a : b;
		depth--;
	}
	if (out_rect)
		*out_rect = box;
	return true;
}

/* Remove a client leaf, collapsing its parent split and promoting its sibling. */
static inline bool
arcwm_dwindle_tree_remove(ArcwmDwindleTree *t, uintptr_t id)
{
	int leaf = arcwm_dwindle_find_leaf(t, id);
	int parent, sibling, grand;

	if (leaf < 0)
		return false;
	parent = t->nodes[leaf].parent;
	if (parent < 0) {
		t->root = -1;
		arcwm_dwindle_free_node(t, leaf);
		return true;
	}
	sibling = (t->nodes[parent].left == leaf)
			? t->nodes[parent].right : t->nodes[parent].left;
	grand = t->nodes[parent].parent;
	if (sibling >= 0)
		t->nodes[sibling].parent = grand;
	if (grand < 0) {
		t->root = sibling;
	} else if (t->nodes[grand].left == parent) {
		t->nodes[grand].left = sibling;
	} else {
		t->nodes[grand].right = sibling;
	}
	arcwm_dwindle_free_node(t, leaf);
	arcwm_dwindle_free_node(t, parent);
	return true;
}

/* Split an existing leaf index into a split node containing the existing leaf
 * and a new leaf for new_id. */
static inline bool
arcwm_dwindle_split_leaf(ArcwmDwindleTree *t, int target_idx, uintptr_t new_id,
		bool horiz, bool insert_first, bool locked, float ratio)
{
	int split_idx, new_leaf, parent;

	if (!t || target_idx < 0 || !t->nodes[target_idx].used || !t->nodes[target_idx].is_leaf)
		return false;
	if (t->count + 2 > ARCWM_DWINDLE_MAX_NODES)
		return false;

	split_idx = arcwm_dwindle_alloc_node(t);
	new_leaf = arcwm_dwindle_alloc_node(t);
	if (split_idx < 0 || new_leaf < 0) {
		if (split_idx >= 0)
			arcwm_dwindle_free_node(t, split_idx);
		if (new_leaf >= 0)
			arcwm_dwindle_free_node(t, new_leaf);
		return false;
	}

	parent = t->nodes[target_idx].parent;
	t->nodes[new_leaf].is_leaf = true;
	t->nodes[new_leaf].client_id = new_id;
	t->nodes[new_leaf].parent = split_idx;

	t->nodes[split_idx].is_leaf = false;
	t->nodes[split_idx].horiz = horiz;
	t->nodes[split_idx].split_locked = locked;
	t->nodes[split_idx].ratio = arcwm_dwindle_clamp_ratio(ratio > 0.0f ? ratio : 0.5f);
	t->nodes[split_idx].parent = parent;
	if (insert_first) {
		t->nodes[split_idx].left = new_leaf;
		t->nodes[split_idx].right = target_idx;
	} else {
		t->nodes[split_idx].left = target_idx;
		t->nodes[split_idx].right = new_leaf;
	}

	t->nodes[target_idx].parent = split_idx;
	if (parent < 0) {
		t->root = split_idx;
	} else if (t->nodes[parent].left == target_idx) {
		t->nodes[parent].left = split_idx;
	} else {
		t->nodes[parent].right = split_idx;
	}
	return true;
}

/* Hyprland-style insert: splits focus_id (or rightmost leaf if unset/missing)
 * along the longer axis of that leaf's actual rectangle. Split stays unlocked
 * so preserve_split = false can dynamically re-orient when siblings close. */
static inline bool
arcwm_dwindle_tree_insert(ArcwmDwindleTree *t, uintptr_t id, uintptr_t focus_id,
		ArcwmRect work_area, const ArcwmDwindleConfig *cfg)
{
	int target_idx;
	ArcwmRect target_box;
	float def_ratio = cfg && cfg->default_ratio > 0.0f ? cfg->default_ratio : 0.5f;
	bool horiz, first = false;

	if (!t || id == 0)
		return false;
	if (arcwm_dwindle_find_leaf(t, id) >= 0)
		return true;
	if (t->root < 0) {
		int root = arcwm_dwindle_alloc_node(t);
		if (root < 0)
			return false;
		t->nodes[root].is_leaf = true;
		t->nodes[root].client_id = id;
		t->nodes[root].parent = -1;
		t->root = root;
		return true;
	}
	target_idx = arcwm_dwindle_find_leaf(t, focus_id);
	if (target_idx < 0)
		target_idx = arcwm_dwindle_rightmost_leaf(t);
	if (!arcwm_dwindle_leaf_rect(t, target_idx, work_area, cfg, &target_box))
		target_box = arcwm_dwindle_inner_area(work_area, cfg);
	horiz = arcwm_dwindle_split_horizontal(target_box, false, cfg);
	if (cfg && cfg->has_cursor
			&& cfg->cursor_x >= target_box.x && cfg->cursor_x < target_box.x + target_box.width
			&& cfg->cursor_y >= target_box.y && cfg->cursor_y < target_box.y + target_box.height)
		first = horiz ? cfg->cursor_x < target_box.x + target_box.width / 2
				: cfg->cursor_y < target_box.y + target_box.height / 2;
	return arcwm_dwindle_split_leaf(t, target_idx, id, horiz, first, false, def_ratio);
}

/* Drop/re-tile insert: removes id if present, then splits target_id on the
 * quadrant/edge matching (drop_x, drop_y). Locks the dropped split orientation
 * so the user's chosen side sticks. */
static inline bool
arcwm_dwindle_tree_insert_at(ArcwmDwindleTree *t, uintptr_t id, uintptr_t target_id,
		ArcwmRect target_rect, int drop_x, int drop_y,
		ArcwmRect work_area, const ArcwmDwindleConfig *cfg)
{
	int target_idx;
	float def_ratio = cfg && cfg->default_ratio > 0.0f ? cfg->default_ratio : 0.5f;
	bool horiz = true;
	bool insert_first = false;

	if (!t || id == 0)
		return false;
	arcwm_dwindle_tree_remove(t, id);
	target_idx = (target_id != 0 && target_id != id)
			? arcwm_dwindle_find_leaf(t, target_id) : -1;
	if (target_idx < 0)
		return arcwm_dwindle_tree_insert(t, id, 0, work_area, cfg);
	arcwm_dwindle_drop_side(target_rect, drop_x, drop_y, &horiz, &insert_first);
	return arcwm_dwindle_split_leaf(t, target_idx, id, horiz, insert_first, true, def_ratio);
}

/* Live drag-over-window rearranging with zero-oscillation hysteresis.
 * Returns true if the placeholder moved and the caller should re-arrange. */
static inline bool
arcwm_dwindle_tree_move_placeholder(ArcwmDwindleTree *t, uintptr_t target_id,
		ArcwmRect target_rect, int cursor_x, int cursor_y,
		ArcwmRect work_area, const ArcwmDwindleConfig *cfg)
{
	int ph_idx;
	ArcwmRect ph_rect;
	bool horiz = true;
	bool insert_first = false;
	int target_idx;

	if (!t)
		return false;
	ph_idx = arcwm_dwindle_find_leaf(t, ARCWM_DWINDLE_PLACEHOLDER_ID);
	if (ph_idx >= 0 && arcwm_dwindle_leaf_rect(t, ph_idx, work_area, cfg, &ph_rect)) {
		if (arcwm_rect_contains(ph_rect, cursor_x, cursor_y))
			return false; /* hysteresis: cursor is already inside the open slot */
	}
	if (target_id == 0 || target_id == ARCWM_DWINDLE_PLACEHOLDER_ID)
		return false;
	target_idx = arcwm_dwindle_find_leaf(t, target_id);
	if (target_idx < 0)
		return false;

	arcwm_dwindle_drop_side(target_rect, cursor_x, cursor_y, &horiz, &insert_first);
	if (ph_idx >= 0 && t->nodes[ph_idx].parent == t->nodes[target_idx].parent
			&& t->nodes[ph_idx].parent >= 0) {
		int p = t->nodes[ph_idx].parent;
		bool cur_first = (t->nodes[p].left == ph_idx);
		if (t->nodes[p].horiz == horiz && cur_first == insert_first
				&& t->nodes[p].split_locked)
			return false;
	}
	return arcwm_dwindle_tree_insert_at(t, ARCWM_DWINDLE_PLACEHOLDER_ID,
			target_id, target_rect, cursor_x, cursor_y, work_area, cfg);
}

/* Commit the live drag placeholder directly into client_id (zero jump on drop). */
static inline bool
arcwm_dwindle_tree_commit_placeholder(ArcwmDwindleTree *t, uintptr_t client_id)
{
	int ph_idx;

	if (!t || client_id == 0)
		return false;
	ph_idx = arcwm_dwindle_find_leaf(t, ARCWM_DWINDLE_PLACEHOLDER_ID);
	if (ph_idx < 0)
		return false;
	arcwm_dwindle_tree_remove(t, client_id);
	ph_idx = arcwm_dwindle_find_leaf(t, ARCWM_DWINDLE_PLACEHOLDER_ID);
	if (ph_idx < 0)
		return false;
	t->nodes[ph_idx].client_id = client_id;
	return true;
}

static inline bool
arcwm_dwindle_tree_clear_placeholder(ArcwmDwindleTree *t)
{
	return arcwm_dwindle_tree_remove(t, ARCWM_DWINDLE_PLACEHOLDER_ID);
}

/* Flip the effective split orientation (horizontal <-> vertical) of leaf id's
 * parent split and lock it so manual overrides persist. */
static inline bool
arcwm_dwindle_tree_toggle_split(ArcwmDwindleTree *t, uintptr_t id,
		ArcwmRect work_area, const ArcwmDwindleConfig *cfg)
{
	int leaf = arcwm_dwindle_find_leaf(t, id);
	int parent;
	ArcwmRect pbox;
	bool cur_horiz;

	if (leaf < 0)
		return false;
	parent = t->nodes[leaf].parent;
	if (parent < 0)
		return false;
	if (arcwm_dwindle_leaf_rect(t, parent, work_area, cfg, &pbox))
		cur_horiz = arcwm_dwindle_effective_horiz(&t->nodes[parent], pbox, cfg);
	else
		cur_horiz = t->nodes[parent].horiz;
	t->nodes[parent].horiz = !cur_horiz;
	t->nodes[parent].split_locked = true;
	return true;
}

/* Resize a tiled leaf by adjusting its nearest horizontal and vertical ancestor
 * split ratios by pixel deltas (delta_x, delta_y). */
static inline bool
arcwm_dwindle_tree_resize_leaf(ArcwmDwindleTree *t, uintptr_t id,
		int delta_x, int delta_y, ArcwmRect work_area, const ArcwmDwindleConfig *cfg)
{
	int leaf = arcwm_dwindle_find_leaf(t, id);
	int cur, parent;
	bool adjusted_x = false;
	bool adjusted_y = false;

	if (leaf < 0 || (delta_x == 0 && delta_y == 0))
		return false;

	cur = leaf;
	while ((parent = t->nodes[cur].parent) >= 0 && (!adjusted_x || !adjusted_y)) {
		ArcwmRect pbox;
		bool is_horiz;

		if (!arcwm_dwindle_leaf_rect(t, parent, work_area, cfg, &pbox))
			break;
		is_horiz = arcwm_dwindle_effective_horiz(&t->nodes[parent], pbox, cfg);

		if (is_horiz && !adjusted_x && delta_x != 0) {
			float span = pbox.width > 1 ? (float)pbox.width : 1.0f;
			float d = (float)delta_x / span;
			t->nodes[parent].ratio = arcwm_dwindle_clamp_ratio(
					t->nodes[parent].ratio + d);
			adjusted_x = true;
		} else if (!is_horiz && !adjusted_y && delta_y != 0) {
			float span = pbox.height > 1 ? (float)pbox.height : 1.0f;
			float d = (float)delta_y / span;
			t->nodes[parent].ratio = arcwm_dwindle_clamp_ratio(
					t->nodes[parent].ratio + d);
			adjusted_y = true;
		}
		cur = parent;
	}
	return adjusted_x || adjusted_y;
}

/* Synchronize tree membership with the currently visible tiled client IDs. */
static inline void
arcwm_dwindle_tree_sync(ArcwmDwindleTree *t, ArcwmRect work_area,
		const ArcwmDwindleConfig *cfg, const uintptr_t *visible_ids, size_t count,
		uintptr_t focused_id)
{
	uintptr_t stale[ARCWM_DWINDLE_MAX_NODES];
	size_t n_stale = 0;
	int i;
	size_t j;

	if (!t)
		return;
	for (i = 0; i < ARCWM_DWINDLE_MAX_NODES; i++) {
		uintptr_t cid;
		bool found = false;
		if (!t->nodes[i].used || !t->nodes[i].is_leaf)
			continue;
		cid = t->nodes[i].client_id;
		for (j = 0; j < count; j++) {
			if (visible_ids[j] == cid) {
				found = true;
				break;
			}
		}
		if (!found && n_stale < ARCWM_DWINDLE_MAX_NODES)
			stale[n_stale++] = cid;
	}
	for (j = 0; j < n_stale; j++)
		arcwm_dwindle_tree_remove(t, stale[j]);

	for (j = 0; j < count; j++) {
		if (visible_ids[j] == 0)
			continue;
		if (arcwm_dwindle_find_leaf(t, visible_ids[j]) >= 0)
			continue;
		arcwm_dwindle_tree_insert(t, visible_ids[j], focused_id, work_area, cfg);
		if (focused_id == 0 || arcwm_dwindle_find_leaf(t, focused_id) < 0)
			focused_id = visible_ids[j];
	}
}

static inline void
arcwm_dwindle_walk(const ArcwmDwindleTree *t, int idx, ArcwmRect box,
		const ArcwmDwindleConfig *cfg, unsigned int bw,
		ArcwmDwindleTreePlacement *out, size_t out_cap, size_t *written)
{
	int gaps_in = cfg ? cfg->gaps_in : 0;
	bool horiz;
	ArcwmRect a, b;

	if (idx < 0 || !t->nodes[idx].used || *written >= out_cap)
		return;
	if (t->nodes[idx].is_leaf) {
		out[*written].id = t->nodes[idx].client_id;
		out[*written].geom = box;
		out[*written].border_px = bw;
		(*written)++;
		return;
	}
	horiz = arcwm_dwindle_effective_horiz(&t->nodes[idx], box, cfg);
	arcwm_dwindle_split_rect(box, horiz, t->nodes[idx].ratio, gaps_in, &a, &b);
	arcwm_dwindle_walk(t, t->nodes[idx].left, a, cfg, bw, out, out_cap, written);
	arcwm_dwindle_walk(t, t->nodes[idx].right, b, cfg, bw, out, out_cap, written);
}

static inline size_t
arcwm_dwindle_tree_layout(const ArcwmDwindleTree *t, ArcwmRect work_area,
		const ArcwmDwindleConfig *cfg,
		ArcwmDwindleTreePlacement *out, size_t out_cap)
{
	int n_leaves = arcwm_dwindle_leaf_count(t);
	unsigned int base_bw = cfg ? cfg->border_px : 1;
	bool smart = cfg ? cfg->smart_borders : true;
	unsigned int bw;
	ArcwmRect inner;
	size_t written = 0;

	if (!t || t->root < 0 || n_leaves == 0 || out_cap == 0)
		return 0;
	bw = arcwm_smart_border_width(smart, base_bw, n_leaves, false, false);
	inner = arcwm_dwindle_inner_area(work_area, cfg);
	arcwm_dwindle_walk(t, t->root, inner, cfg, bw, out, out_cap, &written);
	return written;
}

/* Legacy stateless dwindle helper kept for API/test compatibility. */
static inline size_t
arcwm_dwindle_layout(ArcwmRect work_area, const ArcwmDwindleConfig *cfg,
		const ArcwmDwindleInput *inputs, size_t count,
		ArcwmDwindlePlacement *out, size_t out_cap)
{
	ArcwmDwindleTree tree;
	ArcwmDwindleTreePlacement placements[256];
	uintptr_t ids[256];
	size_t n = 0, i, placed, last_tiled = 0;

	arcwm_dwindle_tree_init(&tree);
	for (i = 0; i < count && n < 256; i++) {
		if (inputs[i].is_floating || inputs[i].is_fullscreen || inputs[i].is_unmanaged)
			continue;
		ids[n] = (uintptr_t)(i + 1);
		arcwm_dwindle_tree_insert(&tree, ids[n], n > 0 ? ids[n - 1] : 0, work_area, cfg);
		if (n > 0) {
			int leaf = arcwm_dwindle_find_leaf(&tree, ids[n]);
			if (leaf >= 0 && tree.nodes[leaf].parent >= 0) {
				int p = tree.nodes[leaf].parent;
				if (inputs[last_tiled].split_ratio > 0.0f)
					tree.nodes[p].ratio = arcwm_dwindle_clamp_ratio(
							inputs[last_tiled].split_ratio);
				if (inputs[last_tiled].split_flipped) {
					tree.nodes[p].horiz = !tree.nodes[p].horiz;
					tree.nodes[p].split_locked = true;
				}
			}
		}
		last_tiled = i;
		n++;
	}
	if (n == 0 || out_cap == 0)
		return 0;
	placed = arcwm_dwindle_tree_layout(&tree, work_area, cfg, placements,
			out_cap < 256 ? out_cap : 256);
	for (i = 0; i < placed; i++) {
		size_t orig = (size_t)placements[i].id - 1;
		out[i].id = inputs[orig].id;
		out[i].geom = placements[i].geom;
		out[i].border_px = placements[i].border_px;
	}
	return placed;
}

/* Compute shrunk floating geometry when dragging a tiled window out. */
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
