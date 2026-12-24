/* Procedural rendering of Powerline separators (U+E0B0..U+E0BF, U+E0D2,
 * U+E0D4), git-branch commit graph symbols (U+F5D0..U+F60D), and Unicode
 * Legacy Computing sextants and smooth mosaic wedges (U+1FB00..U+1FB6F). */
#include "box.h"

#include <math.h>
#include <string.h>

static uint8_t cov_from_alpha(float a)
{
	if (a <= 0.0f)
		return 0;
	if (a >= 1.0f)
		return 255;
	return (uint8_t)(a * 255.0f + 0.5f);
}

static void blend_max(uint8_t *mask, int w, int x, int y, uint8_t cov)
{
	uint8_t *dst = &mask[(size_t)y * (size_t)w + (size_t)x];
	if (cov > *dst)
		*dst = cov;
}

static void fill_rect(uint8_t *mask, int w, int h, int x0, int y0, int x1,
	int y1, uint8_t cov)
{
	if (x0 < 0)
		x0 = 0;
	if (y0 < 0)
		y0 = 0;
	if (x1 > w)
		x1 = w;
	if (y1 > h)
		y1 = h;
	for (int y = y0; y < y1; y++) {
		uint8_t *row = mask + (size_t)y * (size_t)w;
		for (int x = x0; x < x1; x++) {
			if (cov > row[x])
				row[x] = cov;
		}
	}
}

/* Distance from point (px, py) to segment (ax, ay)-(bx, by). */
static float dist_seg(float px, float py, float ax, float ay, float bx,
	float by)
{
	float dx = bx - ax, dy = by - ay;
	float l2 = dx * dx + dy * dy;
	if (l2 <= 1e-8f)
		return hypotf(px - ax, py - ay);
	float t = ((px - ax) * dx + (py - ay) * dy) / l2;
	if (t < 0.0f)
		t = 0.0f;
	else if (t > 1.0f)
		t = 1.0f;
	return hypotf(px - (ax + t * dx), py - (ay + t * dy));
}

static void draw_seg(uint8_t *mask, int w, int h, float ax, float ay,
	float bx, float by, float half, float alpha_scale)
{
	for (int y = 0; y < h; y++) {
		float py = (float)y + 0.5f;
		for (int x = 0; x < w; x++) {
			float px = (float)x + 0.5f;
			float d = dist_seg(px, py, ax, ay, bx, by);
			float a = (half + 0.5f - d) * alpha_scale;
			if (a > 0.0f)
				blend_max(mask, w, x, y, cov_from_alpha(a));
		}
	}
}

/* Signed distance to line from (ax, ay) to (bx, by), positive on the side of
 * sign_dir (+1 or -1). */
static void fill_halfplane(uint8_t *mask, int w, int h, float ax, float ay,
	float bx, float by, float sign_dir)
{
	float dx = bx - ax, dy = by - ay;
	float norm = hypotf(dx, dy);
	if (norm <= 1e-8f)
		return;
	for (int y = 0; y < h; y++) {
		float py = (float)y + 0.5f;
		for (int x = 0; x < w; x++) {
			float px = (float)x + 0.5f;
			float cross = dx * (py - ay) - dy * (px - ax);
			float sd = (cross * sign_dir) / norm;
			float a = sd + 0.5f;
			if (a > 0.0f)
				blend_max(mask, w, x, y, cov_from_alpha(a));
		}
	}
}

static void draw_powerline_semicircle(uint8_t *mask, int w, int h,
	bool right_facing, bool thin_stroke, bool invert)
{
	float fw = (float)w, fh = (float)h;
	float rx = fw > 0.5f ? fw : 0.5f;
	float ry = fh * 0.5f;
	if (ry < 0.5f)
		ry = 0.5f;
	int lt = h / 14;
	if (lt < 1)
		lt = 1;
	float half = (float)lt * 0.5f;
	float cx = right_facing ? 0.0f : fw;
	float cy = fh * 0.5f;

	for (int y = 0; y < h; y++) {
		float py = (float)y + 0.5f;
		float ny = (py - cy) / ry;
		for (int x = 0; x < w; x++) {
			float px = (float)x + 0.5f;
			float nx = (px - cx) / rx;
			/* Approximate Euclidean signed distance to ellipse boundary:
			 * f(x,y) = nx^2 + ny^2 - 1; |grad f| = 2 * hypot(nx/rx, ny/ry). */
			float f = nx * nx + ny * ny - 1.0f;
			float g = 2.0f * hypotf(nx / rx, ny / ry);
			float sd = g > 1e-6f ? f / g : -1.0f;
			float a;
			if (thin_stroke) {
				a = half + 0.5f - fabsf(sd);
			} else {
				a = 0.5f - sd;
				if (invert)
					a = 1.0f - (a < 0.0f ? 0.0f : a > 1.0f ? 1.0f : a);
			}
			if (a > 0.0f)
				blend_max(mask, w, x, y, cov_from_alpha(a));
		}
	}
}

static void draw_powerline(uint8_t *mask, int w, int h, uint32_t cp)
{
	float fw = (float)w, fh = (float)h;
	int lt = h / 14;
	if (lt < 1)
		lt = 1;
	float half = (float)lt * 0.5f;

	switch (cp) {
	case 0xE0B0: /* solid right-pointing triangle */
	case 0xE0B2: /* solid left-pointing triangle */ {
		bool right = (cp == 0xE0B0);
		float n1 = hypotf(fw, fh * 0.5f);
		if (n1 <= 1e-8f)
			return;
		for (int y = 0; y < h; y++) {
			float py = (float)y + 0.5f;
			for (int x = 0; x < w; x++) {
				float px = right ? ((float)x + 0.5f) :
					(fw - ((float)x + 0.5f));
				/* Inside if below (0,0)-(fw,fh/2) and above (0,fh)-(fw,fh/2). */
				float d_top = (fw * py - (fh * 0.5f) * px) / n1;
				float d_bot = (fw * (fh - py) - (fh * 0.5f) * px) / n1;
				float d = d_top < d_bot ? d_top : d_bot;
				float a = d + 0.5f;
				if (a > 0.0f)
					blend_max(mask, w, x, y, cov_from_alpha(a));
			}
		}
		break;
	}
	case 0xE0B1: /* right-pointing chevron */
		draw_seg(mask, w, h, 0.0f, 0.0f, fw, fh * 0.5f, half, 1.0f);
		draw_seg(mask, w, h, fw, fh * 0.5f, 0.0f, fh, half, 1.0f);
		break;
	case 0xE0B3: /* left-pointing chevron */
		draw_seg(mask, w, h, fw, 0.0f, 0.0f, fh * 0.5f, half, 1.0f);
		draw_seg(mask, w, h, 0.0f, fh * 0.5f, fw, fh, half, 1.0f);
		break;
	case 0xE0B4: /* right solid semicircle */
		draw_powerline_semicircle(mask, w, h, true, false, false);
		break;
	case 0xE0B5: /* right thin semicircle */
		draw_powerline_semicircle(mask, w, h, true, true, false);
		break;
	case 0xE0B6: /* left solid semicircle */
		draw_powerline_semicircle(mask, w, h, false, false, false);
		break;
	case 0xE0B7: /* left thin semicircle */
		draw_powerline_semicircle(mask, w, h, false, true, false);
		break;
	case 0xE0D2: /* inverted left semicircle */
		draw_powerline_semicircle(mask, w, h, false, false, true);
		break;
	case 0xE0D4: /* inverted right semicircle */
		draw_powerline_semicircle(mask, w, h, true, false, true);
		break;
	case 0xE0B8: /* lower-left solid triangle */
		fill_halfplane(mask, w, h, 0.0f, 0.0f, fw, fh, 1.0f);
		break;
	case 0xE0B9: /* backslash line */
	case 0xE0BF:
		draw_seg(mask, w, h, 0.0f, 0.0f, fw, fh, half, 1.0f);
		break;
	case 0xE0BA: /* lower-right solid triangle */
		fill_halfplane(mask, w, h, fw, 0.0f, 0.0f, fh, -1.0f);
		break;
	case 0xE0BB: /* slash line */
	case 0xE0BD:
		draw_seg(mask, w, h, 0.0f, fh, fw, 0.0f, half, 1.0f);
		break;
	case 0xE0BC: /* upper-left solid triangle */
		fill_halfplane(mask, w, h, 0.0f, fh, fw, 0.0f, -1.0f);
		break;
	case 0xE0BE: /* upper-right solid triangle */
		fill_halfplane(mask, w, h, 0.0f, 0.0f, fw, fh, -1.0f);
		break;
	default:
		break;
	}
}

static void draw_quad_bezier(uint8_t *mask, int w, int h, float x0, float y0,
	float cx, float cy, float x1, float y1, float half)
{
	enum { STEPS = 12 };
	float px = x0, py = y0;
	for (int i = 1; i <= STEPS; i++) {
		float t = (float)i / (float)STEPS;
		float u = 1.0f - t;
		float nx = u * u * x0 + 2.0f * u * t * cx + t * t * x1;
		float ny = u * u * y0 + 2.0f * u * t * cy + t * t * y1;
		draw_seg(mask, w, h, px, py, nx, ny, half, 1.0f);
		px = nx;
		py = ny;
	}
}

static void draw_git_branch(uint8_t *mask, int w, int h, uint32_t cp)
{
	int lt = h / 14;
	if (lt < 1)
		lt = 1;
	float half = (float)lt * 0.5f;
	float cx = (float)(w / 2) + (float)(lt % 2) * 0.5f;
	float cy = (float)(h / 2) + (float)(lt % 2) * 0.5f;
	float fw = (float)w, fh = (float)h;
	/* 0=up, 1=down, 2=left, 3=right */
	float ex[4] = { cx, cx, 0.0f, fw };
	float ey[4] = { 0.0f, fh, cy, cy };

	if (cp >= 0xF5EE) {
		/* Filled/hollow commit circles + 4-arm connections (kitty PRs #7681/#7805). */
		static const uint8_t connections[16] = {
			0, 4, 8, 12, 2, 1, 3, 10, 6, 9, 5, 11, 7, 14, 13, 15
		};
		uint8_t arms = connections[(cp - 0xF5EE) / 2];
		bool hollow = (cp & 1u) != 0;
		float r = fw * 0.32f;
		if (r < (float)lt)
			r = (float)lt;

		for (int arm = 0; arm < 4; arm++) {
			if (!(arms & (1u << arm)))
				continue;
			float dx = ex[arm] - cx, dy = ey[arm] - cy;
			float len = hypotf(dx, dy);
			if (len > r) {
				float sx = cx + dx * (r / len);
				float sy = cy + dy * (r / len);
				draw_seg(mask, w, h, sx, sy, ex[arm], ey[arm],
					half, 1.0f);
			}
		}

		for (int y = 0; y < h; y++) {
			float py = (float)y + 0.5f;
			for (int x = 0; x < w; x++) {
				float px = (float)x + 0.5f;
				float d = hypotf(px - cx, py - cy);
				float a = hollow ?
					(half + 0.5f - fabsf(d - r)) :
					(r + 0.5f - d);
				if (a > 0.0f)
					blend_max(mask, w, x, y,
						cov_from_alpha(a));
			}
		}
		return;
	}

	if (cp <= 0xF5D1) {
		if (cp == 0xF5D0)
			draw_seg(mask, w, h, 0.0f, cy, fw, cy, half, 1.0f);
		else
			draw_seg(mask, w, h, cx, 0.0f, cx, fh, half, 1.0f);
		return;
	}

	if (cp <= 0xF5D5) {
		/* Faded stubs: 0=up, 1=down, 2=left, 3=right */
		int dir = cp == 0xF5D2 ? 3 : cp == 0xF5D3 ? 2 :
			  cp == 0xF5D4 ? 1 : 0;
		int opp = dir ^ 1;
		float ax = ex[opp], ay = ey[opp];
		float bx = ex[dir], by = ey[dir];
		float dx = bx - ax, dy = by - ay;
		float l2 = dx * dx + dy * dy;
		if (l2 <= 1e-8f)
			return;
		for (int y = 0; y < h; y++) {
			float py = (float)y + 0.5f;
			for (int x = 0; x < w; x++) {
				float px = (float)x + 0.5f;
				float t = ((px - ax) * dx + (py - ay) * dy) / l2;
				if (t < 0.0f)
					t = 0.0f;
				else if (t > 1.0f)
					t = 1.0f;
				float d = hypotf(px - (ax + t * dx),
					py - (ay + t * dy));
				float fade = t <= 0.35f ? 1.0f :
					(1.0f - (t - 0.35f) / 0.65f);
				float a = (half + 0.5f - d) * fade;
				if (a > 0.0f)
					blend_max(mask, w, x, y,
						cov_from_alpha(a));
			}
		}
		return;
	}

	/* Curved branch/merge connectors (U+F5D6..U+F5ED). */
	static const uint8_t curves[24] = {
		1, 2, 4, 8, 8, 1, 9, 4, 2, 6, 2, 1,
		3, 4, 8, 12, 12, 3, 8, 4, 1, 2, 8, 4
	};
	static const uint8_t straight[24] = {
		0, 0, 0, 0, 3, 3, 0, 3, 3, 0, 12, 12,
		0, 12, 12, 0, 3, 3, 7, 11, 11, 7, 14, 14
	};
	static const uint8_t vert[4] = { 1, 1, 0, 0 };
	static const uint8_t horiz[4] = { 3, 2, 2, 3 };
	uint32_t idx = cp - 0xF5D6;

	for (int arm = 0; arm < 4; arm++) {
		if (straight[idx] & (1u << arm))
			draw_seg(mask, w, h, cx, cy, ex[arm], ey[arm],
				half, 1.0f);
	}
	for (int c = 0; c < 4; c++) {
		if (curves[idx] & (1u << c)) {
			int v = vert[c], hr = horiz[c];
			draw_quad_bezier(mask, w, h, ex[v], ey[v], cx, cy,
				ex[hr], ey[hr], half);
		}
	}
}

static void draw_sextant(uint8_t *mask, int w, int h, uint32_t cp)
{
	unsigned m = (cp - 0x1FB00u) + 1u;
	if (m >= 0x15u)
		m++;
	if (m >= 0x2Au)
		m++;
	for (int r = 0; r < 3; r++) {
		int y0 = (r * h) / 3;
		int y1 = ((r + 1) * h) / 3;
		for (int c = 0; c < 2; c++) {
			if (!(m & (1u << (r * 2 + c))))
				continue;
			int x0 = (c * w) / 2;
			int x1 = ((c + 1) * w) / 2;
			fill_rect(mask, w, h, x0, y0, x1, y1, 255);
		}
	}
}

static void draw_legacy_wedge(uint8_t *mask, int w, int h, uint32_t cp)
{
	float fw = (float)w, fh = (float)h;
	if (cp <= 0x1FB67) {
		struct cut {
			uint8_t x0, y0, x1, y1;
			bool right;
		};
		static const struct cut cuts[22] = {
			{ 0, 2, 1, 3, false }, { 0, 2, 2, 3, false },
			{ 0, 1, 1, 3, false }, { 0, 1, 2, 3, false },
			{ 0, 0, 1, 3, false }, { 0, 1, 1, 0, true },
			{ 0, 1, 2, 0, true },  { 0, 2, 1, 0, true },
			{ 0, 2, 2, 0, true },  { 0, 3, 1, 0, true },
			{ 0, 2, 2, 1, true },  { 1, 3, 2, 2, true },
			{ 0, 3, 2, 2, true },  { 1, 3, 2, 1, true },
			{ 0, 3, 2, 1, true },  { 1, 3, 2, 0, true },
			{ 1, 0, 2, 1, false }, { 0, 0, 2, 1, false },
			{ 1, 0, 2, 2, false }, { 0, 0, 2, 2, false },
			{ 1, 0, 2, 3, false }, { 0, 1, 2, 2, false },
		};
		bool inv = cp >= 0x1FB52;
		const struct cut *c = &cuts[(cp - 0x1FB3C) % 22];
		float ax = (float)c->x0 * fw * 0.5f;
		float ay = (float)c->y0 * fh / 3.0f;
		float bx = (float)c->x1 * fw * 0.5f;
		float by = (float)c->y1 * fh / 3.0f;
		float ref_x = c->right ? fw : 0.0f;
		float ref_y = fh;
		float cross = (bx - ax) * (ref_y - ay) - (by - ay) * (ref_x - ax);
		float sign = cross < 0.0f ? -1.0f : 1.0f;
		if (inv)
			sign = -sign;
		fill_halfplane(mask, w, h, ax, ay, bx, by, sign);
		return;
	}

	/* U+1FB68..U+1FB6F: edge-to-center triangles (68..6B inverted, 6C..6F solid). */
	uint32_t edge = (cp - 0x1FB68) % 4;
	bool inv = cp < 0x1FB6C;
	float vx[4] = { 0.0f, 0.0f, fw, fw };
	float vy[4] = { fh, 0.0f, 0.0f, fh };
	float ax = fw * 0.5f, ay = fh * 0.5f;
	float bx = vx[edge], by = vy[edge];
	float cx = vx[(edge + 1) % 4], cy = vy[(edge + 1) % 4];
	/* Triangle edges: a->b, b->c, c->a (clockwise in screen coords). */
	float ex[3] = { bx - ax, cx - bx, ax - cx };
	float ey[3] = { by - ay, cy - by, ay - cy };
	float ox[3] = { ax, bx, cx };
	float oy[3] = { ay, by, cy };
	float norm[3];
	for (int i = 0; i < 3; i++) {
		norm[i] = hypotf(ex[i], ey[i]);
		if (norm[i] <= 1e-8f)
			return;
	}
	/* Ensure positive cross product at triangle centroid. */
	float gx = (ax + bx + cx) / 3.0f, gy = (ay + by + cy) / 3.0f;
	float orient = ((ex[0] * (gy - oy[0]) - ey[0] * (gx - ox[0])) < 0.0f) ?
		-1.0f : 1.0f;

	for (int y = 0; y < h; y++) {
		float py = (float)y + 0.5f;
		for (int x = 0; x < w; x++) {
			float px = (float)x + 0.5f;
			float dmin = 1e9f;
			for (int i = 0; i < 3; i++) {
				float sd = ((ex[i] * (py - oy[i]) -
					ey[i] * (px - ox[i])) * orient) / norm[i];
				if (sd < dmin)
					dmin = sd;
			}
			float a = dmin + 0.5f;
			if (inv)
				a = 1.0f - (a < 0.0f ? 0.0f : a > 1.0f ? 1.0f : a);
			if (a > 0.0f)
				blend_max(mask, w, x, y, cov_from_alpha(a));
		}
	}
}

bool tam_vte_symbols_draw(uint32_t cp, uint8_t *mask, int w, int h)
{
	if (w <= 0 || h <= 0)
		return false;
	if ((cp >= 0xE0B0 && cp <= 0xE0BF) || cp == 0xE0D2 || cp == 0xE0D4) {
		memset(mask, 0, (size_t)w * (size_t)h);
		draw_powerline(mask, w, h, cp);
		return true;
	}
	if (cp >= 0xF5D0 && cp <= 0xF60D) {
		memset(mask, 0, (size_t)w * (size_t)h);
		draw_git_branch(mask, w, h, cp);
		return true;
	}
	if (cp >= 0x1FB00 && cp <= 0x1FB3B) {
		memset(mask, 0, (size_t)w * (size_t)h);
		draw_sextant(mask, w, h, cp);
		return true;
	}
	if (cp >= 0x1FB3C && cp <= 0x1FB6F) {
		memset(mask, 0, (size_t)w * (size_t)h);
		draw_legacy_wedge(mask, w, h, cp);
		return true;
	}
	return false;
}
