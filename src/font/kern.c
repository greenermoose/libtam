/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Horizontal advance kerning for simple left-to-right text. */
#include "tam_font.h"

#include <stdbool.h>

struct table {
	const uint8_t *p;
	size_t len;
};

static struct table tail(struct table t, size_t off)
{
	if (off >= t.len)
		return (struct table){0};
	return (struct table){t.p + off, t.len - off};
}

static unsigned word(struct table t, size_t off)
{
	return off <= t.len && t.len - off >= 2 ?
		(unsigned)t.p[off] * 256 + t.p[off + 1] : 0;
}

static struct table child(struct table t, size_t off)
{
	unsigned at = word(t, off);
	return at != 0 ? tail(t, at) : (struct table){0};
}

/* Coverage returns the coverage index, or -1. Class definitions return
 * class zero for a glyph outside all ranges. */
static int glyph_index(struct table t, unsigned glyph, bool coverage)
{
	unsigned format = word(t, 0);
	if (!coverage && format == 1) {
		unsigned first = word(t, 2), n = word(t, 4);
		if (t.len >= 6 && n <= (t.len - 6) / 2 &&
		    glyph >= first && glyph - first < n)
			return (int)word(t, 6 + 2 * (glyph - first));
		return 0;
	}
	unsigned count = word(t, 2);
	unsigned stride = format == 2 ? 6 : 2;
	if ((format == 2 || (coverage && format == 1)) &&
	    t.len >= 4 && count <= (t.len - 4) / stride) {
		unsigned lo = 0, hi = count;
		while (lo < hi) {
			unsigned mid = lo + (hi - lo) / 2;
			size_t at = 4 + mid * stride;
			unsigned first = word(t, at);
			unsigned last = format == 2 ? word(t, at + 2) : first;
			if (glyph < first)
				hi = mid;
			else if (glyph > last)
				lo = mid + 1;
			else if (format == 1)
				return (int)mid;
			else
				return (int)(word(t, at + 4) +
					(coverage ? glyph - first : 0));
		}
	}
	return coverage ? -1 : 0;
}

static unsigned value_size(unsigned format)
{
	unsigned n = 0;
	for (; format; format >>= 1)
		n += (format & 1u) * 2;
	return n;
}

static bool pair_pos(struct table t, unsigned left, unsigned right, int *out)
{
	int index = glyph_index(child(t, 2), left, true);
	unsigned v1 = word(t, 4), v2 = word(t, 6);
	if (index < 0 || (v1 | v2) > 255)
		return false;
	unsigned stride = value_size(v1) + value_size(v2);
	size_t at;
	switch (word(t, 0)) {
	case 1: {
		unsigned sets = word(t, 8);
		if (t.len < 10 || sets > (t.len - 10) / 2 ||
		    (unsigned)index >= sets)
			return false;
		t = child(t, 10 + 2 * (unsigned)index);
		unsigned lo = 0, hi = word(t, 0);
		if (t.len < 2 || hi > (t.len - 2) / (stride + 2))
			return false;
		while (lo < hi) {
			unsigned mid = lo + (hi - lo) / 2;
			size_t pos = 2 + mid * (stride + 2);
			unsigned other = word(t, pos);
			if (other == right) {
				at = pos + 2;
				goto found;
			}
			if (other < right)
				lo = mid + 1;
			else
				hi = mid;
		}
		return false;
	}
	case 2: {
		struct table c1 = child(t, 8), c2 = child(t, 10);
		unsigned a = (unsigned)glyph_index(c1, left, false);
		unsigned b = (unsigned)glyph_index(c2, right, false);
		unsigned rows = word(t, 12), cols = word(t, 14);
		if (t.len < 16 || c1.len < 4 || c2.len < 4 ||
		    a >= rows || b >= cols ||
		    (stride != 0 && rows > (t.len - 16) / stride / cols))
			return false;
		at = 16 + ((size_t)a * cols + b) * stride;
		break;
	}
	default:
		return false;
	}
found:
	*out = v1 & 4 ? (int16_t)word(t, at + value_size(v1 & 3)) : 0;
	return true;
}

static struct table tagged(struct table list, uint32_t tag, unsigned i)
{
	size_t at = 2 + 6 * i;
	if (at > list.len || list.len - at < 6 ||
	    word(list, at) != (tag >> 16) ||
	    word(list, at + 2) != (tag & 65535))
		return (struct table){0};
	return child(list, at + 4);
}

static struct table kern_feature(struct table gpos)
{
	struct table scripts = child(gpos, 4), features = child(gpos, 6);
	struct table lang = {0};
	/* Prefer the Latin default language, then the default script. */
	const uint32_t tags[] = {0x6c61746e, 0x44464c54};
	for (unsigned j = 0; j < 2 && lang.len < 6; j++) {
		for (unsigned i = 0, n = word(scripts, 0);
		     i < n && 2 + 6 * (i + 1) <= scripts.len; i++) {
			lang = child(tagged(scripts, tags[j], i), 0);
			if (lang.len >= 6)
				break;
		}
	}
	unsigned count = word(lang, 4);
	if (lang.len < 6 || count > (lang.len - 6) / 2)
		return (struct table){0};
	for (unsigned i = 0; i <= count; i++) {
		unsigned idx = word(lang, i == 0 ? 2 : 4 + i * 2);
		if (idx >= word(features, 0))
			continue;
		struct table f = tagged(features, 0x6b65726e, idx);
		if (f.len >= 4)
			return f;
	}
	return (struct table){0};
}

static bool gpos_pair(struct table gpos, unsigned left, unsigned right, int *sum)
{
	if (word(gpos, 0) != 1)
		return false;
	struct table feature = kern_feature(gpos), lookups = child(gpos, 8);
	unsigned n = word(feature, 2);
	if (feature.len < 4 || n > 128 || n > (feature.len - 4) / 2)
		return false;
	bool found = false;
	for (unsigned i = 0; i < n; i++) {
		unsigned idx = word(feature, 4 + 2 * i);
		if (idx >= word(lookups, 0))
			continue;
		struct table lookup = child(lookups, 2 + 2 * idx);
		unsigned type = word(lookup, 0), subs = word(lookup, 4);
		if ((type != 2 && type != 9) || lookup.len < 6 ||
		    subs > 256 || subs > (lookup.len - 6) / 2)
			continue;
		for (unsigned j = 0; j < subs; j++) {
			struct table sub = child(lookup, 6 + 2 * j);
			if (type == 9) {
				if (word(sub, 0) != 1 || word(sub, 2) != 2)
					continue;
				size_t offset = (size_t)word(sub, 4) * 65536 + word(sub, 6);
				sub = offset >= 8 ? tail(sub, offset) : (struct table){0};
			}
			int value;
			if (pair_pos(sub, left, right, &value)) {
				*sum += value;
				found = true;
				break;
			}
		}
	}
	return found;
}

static int legacy_pair(struct table t, unsigned left, unsigned right)
{
	if (t.len < 4 || word(t, 0) != 0)
		return 0;
	unsigned tables = word(t, 2);
	t = tail(t, 4);
	int total = 0;
	for (unsigned i = 0; i < tables && t.len >= 6; i++) {
		unsigned len = word(t, 2), flags = word(t, 4);
		if (len < 6 || len > t.len)
			break;
		unsigned hi = word(t, 6), lo = 0;
		if ((flags & ~8u) == 1 && len >= 14 && hi <= (len - 14) / 6) {
			uint32_t pair = (uint32_t)left << 16 | right;
			while (lo < hi) {
				unsigned mid = lo + (hi - lo) / 2;
				size_t at = 14 + 6 * mid;
				uint32_t key = (uint32_t)word(t, at) << 16 | word(t, at + 2);
				if (key == pair) {
					int value = (int16_t)word(t, at + 4);
					total = flags & 8 ? value : total + value;
					break;
				}
				if (key < pair)
					lo = mid + 1;
				else
					hi = mid;
			}
		}
		t = tail(t, len);
	}
	return total;
}

int tam_ttf_kern(const struct tam_ttf *f, uint32_t left, uint32_t right)
{
	if (!left || !right || left >= f->num_glyphs || right >= f->num_glyphs)
		return 0;
	int value = 0;
	if (f->gpos_len && gpos_pair((struct table){f->data + f->gpos,
	    f->gpos_len}, left, right, &value))
		return value;
	return f->kern_len ? legacy_pair((struct table){f->data + f->kern,
		f->kern_len}, left, right) : 0;
}
