/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Pure, OS-free D-Bus v1 binary wire encoder and decoder for systemd-logind. */
#include "tam_session_internal.h"
#include <string.h>

static size_t align_up(size_t pos, size_t align) {
	if (align <= 1u)
		return pos;
	return (pos + align - 1u) & ~(align - 1u);
}

static uint16_t read_u16_raw(const uint8_t *p, bool swap) {
	uint16_t v = (uint16_t)p[0] | ((uint16_t)p[1] << 8);
	if (swap)
		v = (uint16_t)((v >> 8) | (v << 8));
	return v;
}

static uint32_t read_u32_raw(const uint8_t *p, bool swap) {
	if (!swap) {
		return (uint32_t)p[0]
			| ((uint32_t)p[1] << 8)
			| ((uint32_t)p[2] << 16)
			| ((uint32_t)p[3] << 24);
	}
	return ((uint32_t)p[0] << 24)
		| ((uint32_t)p[1] << 16)
		| ((uint32_t)p[2] << 8)
		| (uint32_t)p[3];
}

static void write_u32_le(uint8_t *p, uint32_t v) {
	p[0] = (uint8_t)(v & 0xffu);
	p[1] = (uint8_t)((v >> 8) & 0xffu);
	p[2] = (uint8_t)((v >> 16) & 0xffu);
	p[3] = (uint8_t)((v >> 24) & 0xffu);
}

static bool b_pad(struct tam_dbus_builder *b, size_t align) {
	if (b->overflow)
		return false;
	size_t next = align_up(b->len, align);
	if (next > b->cap) {
		b->overflow = true;
		return false;
	}
	if (next > b->len)
		memset(b->buf + b->len, 0, next - b->len);
	b->len = next;
	return true;
}

static bool b_append(struct tam_dbus_builder *b, const void *src, size_t n) {
	if (b->overflow)
		return false;
	if (n > b->cap - b->len) {
		b->overflow = true;
		return false;
	}
	if (n > 0)
		memcpy(b->buf + b->len, src, n);
	b->len += n;
	return true;
}

static bool b_byte(struct tam_dbus_builder *b, uint8_t v) {
	return b_append(b, &v, 1u);
}

bool tam_dbus_build_u32(struct tam_dbus_builder *b, uint32_t val) {
	uint8_t tmp[4];
	if (!b_pad(b, 4u))
		return false;
	write_u32_le(tmp, val);
	return b_append(b, tmp, 4u);
}

bool tam_dbus_build_bool(struct tam_dbus_builder *b, bool val) {
	return tam_dbus_build_u32(b, val ? 1u : 0u);
}

bool tam_dbus_build_string(struct tam_dbus_builder *b, const char *str) {
	if (!str)
		return false;
	size_t slen = strlen(str);
	if (slen > UINT32_MAX - 1u) {
		b->overflow = true;
		return false;
	}
	if (!tam_dbus_build_u32(b, (uint32_t)slen))
		return false;
	if (!b_append(b, str, slen))
		return false;
	return b_byte(b, 0u);
}

static bool b_sig(struct tam_dbus_builder *b, const char *sig) {
	size_t slen = strlen(sig);
	if (slen > 255u) {
		b->overflow = true;
		return false;
	}
	if (!b_byte(b, (uint8_t)slen))
		return false;
	if (!b_append(b, sig, slen))
		return false;
	return b_byte(b, 0u);
}

static bool b_header_field_str(struct tam_dbus_builder *b, uint8_t code,
	char type_char, const char *val) {
	if (!val)
		return true;
	char sig[2] = { type_char, '\0' };
	if (!b_pad(b, 8u))
		return false;
	if (!b_byte(b, code))
		return false;
	if (!b_sig(b, sig))
		return false;
	if (type_char == 'g')
		return b_sig(b, val);
	return tam_dbus_build_string(b, val);
}

bool tam_dbus_build_call_begin(struct tam_dbus_builder *b,
	uint8_t *buf, size_t cap, uint32_t serial, uint8_t flags,
	const char *dest, const char *path, const char *iface,
	const char *member, const char *sig) {
	if (!b || !buf || cap < 16u || serial == 0u || !path || !member)
		return false;
	memset(b, 0, sizeof(*b));
	b->buf = buf;
	b->cap = cap;

	uint8_t fixed[16];
	memset(fixed, 0, sizeof(fixed));
	fixed[0] = 'l'; /* little-endian */
	fixed[1] = TAM_DBUS_MSG_METHOD_CALL;
	fixed[2] = flags;
	fixed[3] = 1u;  /* protocol version 1 */
	write_u32_le(fixed + 8, serial);
	if (!b_append(b, fixed, sizeof(fixed)))
		return false;
	b->fields_len_off = 12u;

	if (!b_header_field_str(b, TAM_DBUS_HDR_PATH, 'o', path))
		return false;
	if (iface && *iface &&
		!b_header_field_str(b, TAM_DBUS_HDR_INTERFACE, 's', iface))
		return false;
	if (!b_header_field_str(b, TAM_DBUS_HDR_MEMBER, 's', member))
		return false;
	if (dest && *dest &&
		!b_header_field_str(b, TAM_DBUS_HDR_DESTINATION, 's', dest))
		return false;
	if (sig && *sig &&
		!b_header_field_str(b, TAM_DBUS_HDR_SIGNATURE, 'g', sig))
		return false;

	uint32_t fields_len = (uint32_t)(b->len - 16u);
	write_u32_le(b->buf + b->fields_len_off, fields_len);
	if (!b_pad(b, 8u))
		return false;
	b->body_off = b->len;
	return true;
}

bool tam_dbus_build_finish(struct tam_dbus_builder *b, size_t *out_len) {
	if (!b || b->overflow || b->len < b->body_off)
		return false;
	uint32_t body_len = (uint32_t)(b->len - b->body_off);
	write_u32_le(b->buf + 4u, body_len);
	if (out_len)
		*out_len = b->len;
	return true;
}

/* ---- Reader ---- */

void tam_dbus_reader_init(struct tam_dbus_reader *r,
	const uint8_t *buf, size_t len, size_t body_off, uint8_t endian) {
	r->buf = buf;
	r->len = len;
	r->pos = body_off;
	r->swap = (endian == 'B');
}

static bool r_align(struct tam_dbus_reader *r, size_t align) {
	size_t next = align_up(r->pos, align);
	if (next > r->len)
		return false;
	r->pos = next;
	return true;
}

static bool r_byte(struct tam_dbus_reader *r, uint8_t *out) {
	if (r->pos >= r->len)
		return false;
	*out = r->buf[r->pos++];
	return true;
}

bool tam_dbus_read_u32(struct tam_dbus_reader *r, uint32_t *out) {
	if (!r_align(r, 4u) || r->len - r->pos < 4u)
		return false;
	uint32_t v = read_u32_raw(r->buf + r->pos, r->swap);
	r->pos += 4u;
	if (out)
		*out = v;
	return true;
}

bool tam_dbus_read_bool(struct tam_dbus_reader *r, bool *out) {
	uint32_t v = 0;
	if (!tam_dbus_read_u32(r, &v) || v > 1u)
		return false;
	if (out)
		*out = (v != 0u);
	return true;
}

bool tam_dbus_read_string(struct tam_dbus_reader *r, char *out, size_t cap) {
	uint32_t slen = 0;
	if (!tam_dbus_read_u32(r, &slen))
		return false;
	if (slen >= r->len - r->pos)
		return false;
	if (r->buf[r->pos + slen] != '\0')
		return false;
	if (out && cap > 0u) {
		size_t copy = slen < cap - 1u ? slen : cap - 1u;
		if (copy > 0u)
			memcpy(out, r->buf + r->pos, copy);
		out[copy] = '\0';
	}
	r->pos += (size_t)slen + 1u;
	return true;
}

bool tam_dbus_read_signature(struct tam_dbus_reader *r, char *out, size_t cap) {
	uint8_t slen = 0;
	if (!r_byte(r, &slen))
		return false;
	if ((size_t)slen >= r->len - r->pos)
		return false;
	if (r->buf[r->pos + slen] != '\0')
		return false;
	if (out && cap > 0u) {
		size_t copy = slen < cap - 1u ? slen : cap - 1u;
		if (copy > 0u)
			memcpy(out, r->buf + r->pos, copy);
		out[copy] = '\0';
	}
	r->pos += (size_t)slen + 1u;
	return true;
}

static size_t type_alignment(char c) {
	switch (c) {
	case 'y':
	case 'g':
	case 'v':
		return 1u;
	case 'n':
	case 'q':
		return 2u;
	case 'b':
	case 'i':
	case 'u':
	case 'h':
	case 's':
	case 'o':
	case 'a':
		return 4u;
	case 'x':
	case 't':
	case 'd':
	case '(':
	case '{':
		return 8u;
	default:
		return 0u;
	}
}

/* Advance *sig past one complete type without consuming reader bytes. */
static bool advance_sig_type(const char **sig, unsigned depth) {
	if (depth > 16u || !*sig || !**sig)
		return false;
	char c = **sig;
	(*sig)++;
	switch (c) {
	case 'y': case 'b': case 'n': case 'q':
	case 'i': case 'u': case 'x': case 't':
	case 'd': case 'h': case 's': case 'o':
	case 'g': case 'v':
		return true;
	case 'a':
		return advance_sig_type(sig, depth + 1u);
	case '(':
		if (**sig == ')')
			return false;
		while (**sig && **sig != ')') {
			if (!advance_sig_type(sig, depth + 1u))
				return false;
		}
		if (**sig != ')')
			return false;
		(*sig)++;
		return true;
	case '{':
		if (!advance_sig_type(sig, depth + 1u))
			return false;
		if (!advance_sig_type(sig, depth + 1u))
			return false;
		if (**sig != '}')
			return false;
		(*sig)++;
		return true;
	default:
		return false;
	}
}

bool tam_dbus_skip_value(struct tam_dbus_reader *r, const char **sig,
	unsigned depth) {
	if (depth > 16u || !r || !sig || !*sig || !**sig)
		return false;
	char c = **sig;
	(*sig)++;
	switch (c) {
	case 'y': {
		uint8_t v = 0;
		return r_byte(r, &v);
	}
	case 'n':
	case 'q': {
		if (!r_align(r, 2u) || r->len - r->pos < 2u)
			return false;
		(void)read_u16_raw(r->buf + r->pos, r->swap);
		r->pos += 2u;
		return true;
	}
	case 'b': {
		bool b = false;
		return tam_dbus_read_bool(r, &b);
	}
	case 'i':
	case 'u':
	case 'h': {
		uint32_t v = 0;
		return tam_dbus_read_u32(r, &v);
	}
	case 'x':
	case 't':
	case 'd': {
		if (!r_align(r, 8u) || r->len - r->pos < 8u)
			return false;
		r->pos += 8u;
		return true;
	}
	case 's':
	case 'o':
		return tam_dbus_read_string(r, NULL, 0u);
	case 'g':
		return tam_dbus_read_signature(r, NULL, 0u);
	case 'v': {
		char vsig[64];
		if (!tam_dbus_read_signature(r, vsig, sizeof(vsig)))
			return false;
		const char *vp = vsig;
		if (!tam_dbus_skip_value(r, &vp, depth + 1u))
			return false;
		return *vp == '\0';
	}
	case 'a': {
		size_t elem_align = type_alignment(**sig);
		if (elem_align == 0u)
			return false;
		uint32_t byte_len = 0;
		if (!tam_dbus_read_u32(r, &byte_len))
			return false;
		if (!r_align(r, elem_align))
			return false;
		if (byte_len > r->len - r->pos)
			return false;
		r->pos += byte_len;
		return advance_sig_type(sig, depth + 1u);
	}
	case '(': {
		if (!r_align(r, 8u) || **sig == ')')
			return false;
		while (**sig && **sig != ')') {
			if (!tam_dbus_skip_value(r, sig, depth + 1u))
				return false;
		}
		if (**sig != ')')
			return false;
		(*sig)++;
		return true;
	}
	case '{': {
		if (!r_align(r, 8u))
			return false;
		if (!tam_dbus_skip_value(r, sig, depth + 1u))
			return false;
		if (!tam_dbus_skip_value(r, sig, depth + 1u))
			return false;
		if (**sig != '}')
			return false;
		(*sig)++;
		return true;
	}
	default:
		return false;
	}
}

int tam_dbus_peek_message(const uint8_t *buf, size_t len, size_t *out_total) {
	if (!buf || len < 16u)
		return 0;
	uint8_t endian = buf[0];
	if (endian != 'l' && endian != 'B')
		return -1;
	if (buf[3] != 1u)
		return -1;
	bool swap = (endian == 'B');
	uint32_t body_len = read_u32_raw(buf + 4u, swap);
	uint32_t fields_len = read_u32_raw(buf + 12u, swap);
	if (fields_len > TAM_DBUS_MAX_MSG || body_len > TAM_DBUS_MAX_MSG)
		return -1;
	size_t body_off = align_up(16u + (size_t)fields_len, 8u);
	size_t total = body_off + (size_t)body_len;
	if (total > TAM_DBUS_MAX_MSG)
		return -1;
	if (len < total)
		return 0;
	if (out_total)
		*out_total = total;
	return 1;
}

bool tam_dbus_parse_header(const uint8_t *buf, size_t len,
	struct tam_dbus_header *out) {
	if (!buf || !out || len < 16u)
		return false;
	memset(out, 0, sizeof(*out));
	size_t total = 0;
	if (tam_dbus_peek_message(buf, len, &total) != 1)
		return false;

	out->endian = buf[0];
	out->type = buf[1];
	out->flags = buf[2];
	out->version = buf[3];
	bool swap = (out->endian == 'B');
	out->body_len = read_u32_raw(buf + 4u, swap);
	out->serial = read_u32_raw(buf + 8u, swap);
	uint32_t fields_len = read_u32_raw(buf + 12u, swap);
	out->body_offset = align_up(16u + (size_t)fields_len, 8u);
	out->total_len = total;
	if (out->serial == 0u)
		return false;

	struct tam_dbus_reader r;
	tam_dbus_reader_init(&r, buf, 16u + (size_t)fields_len, 16u, out->endian);
	while (r.pos < r.len) {
		if (!r_align(&r, 8u))
			return false;
		if (r.pos == r.len)
			break;
		uint8_t code = 0;
		char vsig[16];
		if (!r_byte(&r, &code))
			return false;
		if (!tam_dbus_read_signature(&r, vsig, sizeof(vsig)))
			return false;
		switch (code) {
		case TAM_DBUS_HDR_PATH:
			if (strcmp(vsig, "o") != 0 ||
				!tam_dbus_read_string(&r, out->path, sizeof(out->path)))
				return false;
			break;
		case TAM_DBUS_HDR_INTERFACE:
			if (strcmp(vsig, "s") != 0 ||
				!tam_dbus_read_string(&r, out->interface, sizeof(out->interface)))
				return false;
			break;
		case TAM_DBUS_HDR_MEMBER:
			if (strcmp(vsig, "s") != 0 ||
				!tam_dbus_read_string(&r, out->member, sizeof(out->member)))
				return false;
			break;
		case TAM_DBUS_HDR_ERROR_NAME:
			if (strcmp(vsig, "s") != 0 ||
				!tam_dbus_read_string(&r, out->error_name, sizeof(out->error_name)))
				return false;
			break;
		case TAM_DBUS_HDR_REPLY_SERIAL:
			if (strcmp(vsig, "u") != 0 ||
				!tam_dbus_read_u32(&r, &out->reply_serial))
				return false;
			break;
		case TAM_DBUS_HDR_SIGNATURE:
			if (strcmp(vsig, "g") != 0 ||
				!tam_dbus_read_signature(&r, out->signature, sizeof(out->signature)))
				return false;
			break;
		case TAM_DBUS_HDR_UNIX_FDS:
			if (strcmp(vsig, "u") != 0 ||
				!tam_dbus_read_u32(&r, &out->unix_fds))
				return false;
			break;
		default: {
			const char *vp = vsig;
			if (!tam_dbus_skip_value(&r, &vp, 0u) || *vp != '\0')
				return false;
			break;
		}
		}
	}
	return true;
}

/* ---- High-level logind body decoders ---- */

bool tam_dbus_decode_prop_bool(const struct tam_dbus_header *hdr,
	const uint8_t *buf, size_t len, bool *out_val) {
	if (!hdr || !buf || strcmp(hdr->signature, "v") != 0)
		return false;
	struct tam_dbus_reader r;
	tam_dbus_reader_init(&r, buf, len, hdr->body_offset, hdr->endian);
	char vsig[16];
	if (!tam_dbus_read_signature(&r, vsig, sizeof(vsig)) ||
		strcmp(vsig, "b") != 0)
		return false;
	return tam_dbus_read_bool(&r, out_val);
}

bool tam_dbus_decode_prop_u32(const struct tam_dbus_header *hdr,
	const uint8_t *buf, size_t len, uint32_t *out_val) {
	if (!hdr || !buf || strcmp(hdr->signature, "v") != 0)
		return false;
	struct tam_dbus_reader r;
	tam_dbus_reader_init(&r, buf, len, hdr->body_offset, hdr->endian);
	char vsig[16];
	if (!tam_dbus_read_signature(&r, vsig, sizeof(vsig)) ||
		strcmp(vsig, "u") != 0)
		return false;
	return tam_dbus_read_u32(&r, out_val);
}

bool tam_dbus_decode_prop_seat(const struct tam_dbus_header *hdr,
	const uint8_t *buf, size_t len,
	char *seat_name, size_t seat_name_cap,
	char *seat_path, size_t seat_path_cap) {
	if (!hdr || !buf || strcmp(hdr->signature, "v") != 0)
		return false;
	struct tam_dbus_reader r;
	tam_dbus_reader_init(&r, buf, len, hdr->body_offset, hdr->endian);
	char vsig[16];
	if (!tam_dbus_read_signature(&r, vsig, sizeof(vsig)) ||
		strcmp(vsig, "(so)") != 0)
		return false;
	if (!r_align(&r, 8u))
		return false;
	if (!tam_dbus_read_string(&r, seat_name, seat_name_cap))
		return false;
	return tam_dbus_read_string(&r, seat_path, seat_path_cap);
}

bool tam_dbus_decode_properties_changed_active(
	const struct tam_dbus_header *hdr, const uint8_t *buf, size_t len,
	bool *out_found, bool *out_active) {
	if (out_found)
		*out_found = false;
	if (!hdr || !buf || strcmp(hdr->signature, "sa{sv}as") != 0)
		return false;
	struct tam_dbus_reader r;
	tam_dbus_reader_init(&r, buf, len, hdr->body_offset, hdr->endian);
	char iface[128];
	if (!tam_dbus_read_string(&r, iface, sizeof(iface)))
		return false;
	if (strcmp(iface, "org.freedesktop.login1.Session") != 0)
		return true;

	uint32_t dict_len = 0;
	if (!tam_dbus_read_u32(&r, &dict_len))
		return false;
	if (!r_align(&r, 8u) || dict_len > r.len - r.pos)
		return false;
	size_t dict_end = r.pos + dict_len;
	while (r.pos < dict_end) {
		if (!r_align(&r, 8u) || r.pos > dict_end)
			return false;
		char key[64];
		char vsig[64];
		if (!tam_dbus_read_string(&r, key, sizeof(key)))
			return false;
		if (!tam_dbus_read_signature(&r, vsig, sizeof(vsig)))
			return false;
		if (strcmp(key, "Active") == 0 && strcmp(vsig, "b") == 0) {
			bool val = false;
			if (!tam_dbus_read_bool(&r, &val))
				return false;
			if (out_found)
				*out_found = true;
			if (out_active)
				*out_active = val;
		} else {
			const char *vp = vsig;
			if (!tam_dbus_skip_value(&r, &vp, 0u) || *vp != '\0')
				return false;
		}
	}
	return r.pos == dict_end;
}
