/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Wayland wire signature parsing, marshaling, and demarshaling (OS-free).
 *
 * Also defines the built-in core interfaces (wl_display, wl_callback,
 * wl_registry) until the XML protocol scanner slice regenerates them. */
#include "tam_wire_internal.h"

#include <errno.h>
#include <string.h>

/* --- Built-in core interfaces (wayland.xml) --- */

static const struct tam_wire_interface *const display_sync_types[] = {
	&tam_wire_callback_interface
};

static const struct tam_wire_interface *const display_get_registry_types[] = {
	&tam_wire_registry_interface
};

static const struct tam_wire_message display_methods[] = {
	{ "sync", "n", display_sync_types },
	{ "get_registry", "n", display_get_registry_types },
};

static const struct tam_wire_message display_events[] = {
	{ "error", "ous", NULL },
	{ "delete_id", "u", NULL },
};

const struct tam_wire_interface tam_wire_display_interface = {
	.name = "wl_display",
	.version = 1,
	.method_count = 2,
	.event_count = 2,
	.methods = display_methods,
	.events = display_events,
};

static const struct tam_wire_message callback_events[] = {
	{ "done", "u", NULL },
};

const struct tam_wire_interface tam_wire_callback_interface = {
	.name = "wl_callback",
	.version = 1,
	.method_count = 0,
	.event_count = 1,
	.methods = NULL,
	.events = callback_events,
};

static const struct tam_wire_message registry_methods[] = {
	{ "bind", "usun", NULL },
};

static const struct tam_wire_message registry_events[] = {
	{ "global", "usu", NULL },
	{ "global_remove", "u", NULL },
};

const struct tam_wire_interface tam_wire_registry_interface = {
	.name = "wl_registry",
	.version = 1,
	.method_count = 1,
	.event_count = 2,
	.methods = registry_methods,
	.events = registry_events,
};

/* --- Signature parser --- */

int tam_wire_sig_parse(const char *sig, struct tam_wire_sig_info *out,
                       struct tam_wire_error *err)
{
	if (sig == NULL || out == NULL) {
		tam_wire_set_err(err, TAM_WIRE_INVALID, EINVAL, 0,
		                 "null signature");
		return -1;
	}
	memset(out, 0, sizeof(*out));

	const char *p = sig;
	uint32_t since = 0;
	while (*p >= '0' && *p <= '9') {
		uint32_t d = (uint32_t)(*p - '0');
		if (since > (UINT32_MAX - d) / 10u) {
			tam_wire_set_err(err, TAM_WIRE_INVALID, EINVAL, 0,
			                 "since-version overflow in signature");
			return -1;
		}
		since = since * 10u + d;
		p++;
	}
	out->since = since;

	while (*p != '\0') {
		bool nullable = false;
		if (*p == '?') {
			nullable = true;
			p++;
			if (*p == '\0') {
				tam_wire_set_err(err, TAM_WIRE_INVALID, EINVAL, 0,
				                 "trailing '?' in signature");
				return -1;
			}
		}
		char t = *p++;
		switch (t) {
		case 'i':
		case 'u':
		case 'f':
		case 'a':
		case 'h':
			if (nullable) {
				tam_wire_set_err(err, TAM_WIRE_INVALID, EINVAL, 0,
				                 "type '%c' cannot be nullable", t);
				return -1;
			}
			break;
		case 's':
		case 'o':
		case 'n':
			break;
		default:
			tam_wire_set_err(err, TAM_WIRE_INVALID, EINVAL, 0,
			                 "unknown signature char '%c'", t);
			return -1;
		}
		if (out->nargs >= TAM_WIRE_MAX_ARGS) {
			tam_wire_set_err(err, TAM_WIRE_INVALID, EINVAL, 0,
			                 "signature exceeds %u arguments",
			                 TAM_WIRE_MAX_ARGS);
			return -1;
		}
		out->args[out->nargs].type = t;
		out->args[out->nargs].nullable = nullable;
		out->nargs++;
	}
	return 0;
}

/* --- Helpers --- */

static int put_u32(uint8_t *buf, size_t cap, size_t *pos, uint32_t v,
                   uint32_t obj_id, struct tam_wire_error *err)
{
	if (cap - *pos < 4u) {
		tam_wire_set_err(err, TAM_WIRE_LIMIT, EMSGSIZE, obj_id,
		                 "message exceeds %zu bytes", cap);
		return -1;
	}
	memcpy(buf + *pos, &v, 4u);
	*pos += 4u;
	return 0;
}

static int get_u32(const uint8_t *buf, size_t len, size_t *pos, uint32_t *out,
                   uint32_t obj_id, struct tam_wire_error *err)
{
	if (len - *pos < 4u) {
		tam_wire_set_err(err, TAM_WIRE_PROTOCOL, EINVAL, obj_id,
		                 "truncated message payload");
		return -1;
	}
	memcpy(out, buf + *pos, 4u);
	*pos += 4u;
	return 0;
}

static bool iface_matches(const struct tam_wire_interface *actual,
                          const struct tam_wire_interface *expected)
{
	if (expected == NULL)
		return true;
	if (actual == NULL)
		return false;
	if (actual == expected)
		return true;
	if (actual->name != NULL && expected->name != NULL)
		return strcmp(actual->name, expected->name) == 0;
	return false;
}

/* --- Marshal --- */

int tam_wire_msg_marshal(uint32_t object_id, uint16_t opcode,
                         const struct tam_wire_message *msg,
                         const union tam_wire_arg *args, size_t nargs,
                         uint8_t *buf, size_t cap, size_t *out_len,
                         int *out_fds, size_t fds_cap, size_t *out_nfds,
                         struct tam_wire_error *err)
{
	if (msg == NULL || buf == NULL || out_len == NULL || out_nfds == NULL) {
		tam_wire_set_err(err, TAM_WIRE_INVALID, EINVAL, object_id,
		                 "invalid arguments to marshal");
		return -1;
	}
	if (cap > TAM_WIRE_MSG_MAX)
		cap = TAM_WIRE_MSG_MAX;
	if (cap < 8u) {
		tam_wire_set_err(err, TAM_WIRE_INVALID, EINVAL, object_id,
		                 "marshal buffer too small");
		return -1;
	}

	struct tam_wire_sig_info si;
	if (tam_wire_sig_parse(msg->signature, &si, err) < 0)
		return -1;
	if (nargs != si.nargs) {
		tam_wire_set_err(err, TAM_WIRE_INVALID, EINVAL, object_id,
		                 "arg count mismatch for %s: got %zu, expected %zu",
		                 msg->name ? msg->name : "?", nargs, si.nargs);
		return -1;
	}
	if (nargs > 0u && args == NULL) {
		tam_wire_set_err(err, TAM_WIRE_INVALID, EINVAL, object_id,
		                 "null args for %s", msg->name ? msg->name : "?");
		return -1;
	}

	size_t pos = 8u; /* leave room for 8-byte header */
	size_t nfds = 0u;

	for (size_t i = 0; i < si.nargs; i++) {
		char t = si.args[i].type;
		bool nullable = si.args[i].nullable;

		switch (t) {
		case 'i':
			if (put_u32(buf, cap, &pos, (uint32_t)args[i].i,
			            object_id, err) < 0)
				return -1;
			break;
		case 'u':
			if (put_u32(buf, cap, &pos, args[i].u,
			            object_id, err) < 0)
				return -1;
			break;
		case 'f':
			if (put_u32(buf, cap, &pos, (uint32_t)args[i].f,
			            object_id, err) < 0)
				return -1;
			break;
		case 'o':
			if (args[i].o == 0u && !nullable) {
				tam_wire_set_err(err, TAM_WIRE_INVALID, EINVAL,
				                 object_id,
				                 "null object for non-nullable arg %zu",
				                 i);
				return -1;
			}
			if (put_u32(buf, cap, &pos, args[i].o,
			            object_id, err) < 0)
				return -1;
			break;
		case 'n':
			if (args[i].n == 0u && !nullable) {
				tam_wire_set_err(err, TAM_WIRE_INVALID, EINVAL,
				                 object_id,
				                 "zero new_id for non-nullable arg %zu",
				                 i);
				return -1;
			}
			if (put_u32(buf, cap, &pos, args[i].n,
			            object_id, err) < 0)
				return -1;
			break;
		case 's': {
			const char *s = args[i].s;
			if (s == NULL) {
				if (!nullable) {
					tam_wire_set_err(err, TAM_WIRE_INVALID,
					                 EINVAL, object_id,
					                 "null string for non-nullable arg %zu",
					                 i);
					return -1;
				}
				if (put_u32(buf, cap, &pos, 0u,
				            object_id, err) < 0)
					return -1;
				break;
			}
			size_t slen = strlen(s) + 1u; /* includes NUL */
			if (slen > cap) {
				tam_wire_set_err(err, TAM_WIRE_LIMIT, EMSGSIZE,
				                 object_id,
				                 "string too long (%zu bytes)", slen);
				return -1;
			}
			size_t padded = (slen + 3u) & ~(size_t)3u;
			if (put_u32(buf, cap, &pos, (uint32_t)slen,
			            object_id, err) < 0)
				return -1;
			if (cap - pos < padded) {
				tam_wire_set_err(err, TAM_WIRE_LIMIT, EMSGSIZE,
				                 object_id,
				                 "message exceeds %zu bytes", cap);
				return -1;
			}
			memcpy(buf + pos, s, slen);
			if (padded > slen)
				memset(buf + pos + slen, 0, padded - slen);
			pos += padded;
			break;
		}
		case 'a': {
			size_t alen = args[i].a.len;
			if (alen > 0u && args[i].a.data == NULL) {
				tam_wire_set_err(err, TAM_WIRE_INVALID, EINVAL,
				                 object_id,
				                 "null array data with len %zu", alen);
				return -1;
			}
			if (alen > cap) {
				tam_wire_set_err(err, TAM_WIRE_LIMIT, EMSGSIZE,
				                 object_id,
				                 "array too long (%zu bytes)", alen);
				return -1;
			}
			size_t padded = (alen + 3u) & ~(size_t)3u;
			if (put_u32(buf, cap, &pos, (uint32_t)alen,
			            object_id, err) < 0)
				return -1;
			if (cap - pos < padded) {
				tam_wire_set_err(err, TAM_WIRE_LIMIT, EMSGSIZE,
				                 object_id,
				                 "message exceeds %zu bytes", cap);
				return -1;
			}
			if (alen > 0u)
				memcpy(buf + pos, args[i].a.data, alen);
			if (padded > alen)
				memset(buf + pos + alen, 0, padded - alen);
			pos += padded;
			break;
		}
		case 'h':
			if (args[i].h < 0) {
				tam_wire_set_err(err, TAM_WIRE_INVALID, EBADF,
				                 object_id,
				                 "negative fd in arg %zu", i);
				return -1;
			}
			if (out_fds == NULL || nfds >= fds_cap) {
				tam_wire_set_err(err, TAM_WIRE_LIMIT, EMFILE,
				                 object_id,
				                 "too many fds in message");
				return -1;
			}
			out_fds[nfds++] = args[i].h;
			break;
		default:
			return -1;
		}
	}

	uint32_t header[2];
	header[0] = object_id;
	header[1] = ((uint32_t)pos << 16) | (uint32_t)opcode;
	memcpy(buf, header, 8u);

	*out_len = pos;
	*out_nfds = nfds;
	return 0;
}

/* --- Demarshal --- */

int tam_wire_msg_demarshal(const struct tam_wire_map *map,
                           const struct tam_wire_object *target,
                           uint16_t opcode,
                           const struct tam_wire_message *msg,
                           const uint8_t *payload, size_t payload_len,
                           const int *fd_queue, size_t fd_count,
                           size_t *fd_pos,
                           struct tam_wire_closure *out,
                           struct tam_wire_error *err)
{
	if (map == NULL || target == NULL || msg == NULL ||
	    fd_pos == NULL || out == NULL) {
		tam_wire_set_err(err, TAM_WIRE_INVALID, EINVAL, 0,
		                 "invalid arguments to demarshal");
		return -1;
	}

	struct tam_wire_sig_info si;
	if (tam_wire_sig_parse(msg->signature, &si, err) < 0)
		return -1;

	if (si.since > 0u && target->version < si.since) {
		tam_wire_set_err(err, TAM_WIRE_PROTOCOL, EINVAL, target->id,
		                 "%s.%s requires version %u (object is v%u)",
		                 target->iface->name ? target->iface->name : "?",
		                 msg->name ? msg->name : "?",
		                 si.since, target->version);
		return -1;
	}

	memset(out, 0, sizeof(*out));
	out->object_id = target->id;
	out->opcode = opcode;
	out->nargs = (uint16_t)si.nargs;
	out->object = target;
	out->message = msg;

	size_t pos = 0u;
	size_t fpos = *fd_pos;

	for (size_t i = 0; i < si.nargs; i++) {
		char t = si.args[i].type;
		bool nullable = si.args[i].nullable;
		out->arg_types[i] = t;

		switch (t) {
		case 'i': {
			uint32_t v;
			if (get_u32(payload, payload_len, &pos, &v,
			            target->id, err) < 0)
				goto fail;
			out->args[i].i = (int32_t)v;
			break;
		}
		case 'u': {
			uint32_t v;
			if (get_u32(payload, payload_len, &pos, &v,
			            target->id, err) < 0)
				goto fail;
			out->args[i].u = v;
			break;
		}
		case 'f': {
			uint32_t v;
			if (get_u32(payload, payload_len, &pos, &v,
			            target->id, err) < 0)
				goto fail;
			out->args[i].f = (int32_t)v;
			break;
		}
		case 's': {
			uint32_t slen;
			if (get_u32(payload, payload_len, &pos, &slen,
			            target->id, err) < 0)
				goto fail;
			if (slen == 0u) {
				if (!nullable) {
					tam_wire_set_err(err, TAM_WIRE_PROTOCOL,
					                 EINVAL, target->id,
					                 "null string for non-nullable arg %zu",
					                 i);
					goto fail;
				}
				out->args[i].s = NULL;
				break;
			}
			size_t padded = ((size_t)slen + 3u) & ~(size_t)3u;
			if (padded > payload_len - pos) {
				tam_wire_set_err(err, TAM_WIRE_PROTOCOL, EINVAL,
				                 target->id,
				                 "string length %u exceeds payload",
				                 slen);
				goto fail;
			}
			const char *s = (const char *)(payload + pos);
			if (s[slen - 1u] != '\0' ||
			    memchr(s, '\0', slen) != s + slen - 1u) {
				tam_wire_set_err(err, TAM_WIRE_PROTOCOL, EINVAL,
				                 target->id,
				                 "malformed string in arg %zu", i);
				goto fail;
			}
			out->args[i].s = s;
			pos += padded;
			break;
		}
		case 'a': {
			uint32_t alen;
			if (get_u32(payload, payload_len, &pos, &alen,
			            target->id, err) < 0)
				goto fail;
			size_t padded = ((size_t)alen + 3u) & ~(size_t)3u;
			if (padded > payload_len - pos) {
				tam_wire_set_err(err, TAM_WIRE_PROTOCOL, EINVAL,
				                 target->id,
				                 "array length %u exceeds payload",
				                 alen);
				goto fail;
			}
			out->args[i].a.data = (alen > 0u) ? (payload + pos) : NULL;
			out->args[i].a.len = alen;
			pos += padded;
			break;
		}
		case 'o': {
			uint32_t oid;
			if (get_u32(payload, payload_len, &pos, &oid,
			            target->id, err) < 0)
				goto fail;
			if (oid == 0u) {
				if (!nullable) {
					tam_wire_set_err(err, TAM_WIRE_PROTOCOL,
					                 EINVAL, target->id,
					                 "null object for non-nullable arg %zu",
					                 i);
					goto fail;
				}
				out->args[i].o = 0u;
				break;
			}
			const struct tam_wire_object *ref = tam_wire_map_get(map, oid);
			if (ref == NULL) {
				/* In client role, a referenced id may be a zombie
				 * (event crossed a destroy); allow zombie on client
				 * side, reject on server side. */
				if (map->role == TAM_WIRE_SERVER ||
				    !tam_wire_map_is_zombie(map, oid)) {
					tam_wire_set_err(err, TAM_WIRE_PROTOCOL,
					                 EINVAL, oid,
					                 "unknown object %u in arg %zu",
					                 oid, i);
					goto fail;
				}
			} else if (msg->types != NULL && msg->types[i] != NULL) {
				if (!iface_matches(ref->iface, msg->types[i])) {
					tam_wire_set_err(err, TAM_WIRE_PROTOCOL,
					                 EINVAL, oid,
					                 "object %u has interface %s, expected %s",
					                 oid,
					                 ref->iface->name ? ref->iface->name : "?",
					                 msg->types[i]->name ? msg->types[i]->name : "?");
					goto fail;
				}
			}
			out->args[i].o = oid;
			break;
		}
		case 'n': {
			uint32_t nid;
			if (get_u32(payload, payload_len, &pos, &nid,
			            target->id, err) < 0)
				goto fail;
			if (nid == 0u) {
				if (!nullable) {
					tam_wire_set_err(err, TAM_WIRE_PROTOCOL,
					                 EINVAL, target->id,
					                 "zero new_id for non-nullable arg %zu",
					                 i);
					goto fail;
				}
				out->args[i].n = 0u;
				break;
			}
			if (tam_wire_map_validate_peer_new_id(map, nid, err) < 0)
				goto fail;
			out->args[i].n = nid;
			break;
		}
		case 'h':
			if (fpos >= fd_count) {
				tam_wire_set_err(err, TAM_WIRE_PROTOCOL, EINVAL,
				                 target->id,
				                 "missing fd for arg %zu", i);
				goto fail;
			}
			out->args[i].h = fd_queue[fpos++];
			break;
		default:
			goto fail;
		}
	}

	if (pos != payload_len) {
		tam_wire_set_err(err, TAM_WIRE_PROTOCOL, EINVAL, target->id,
		                 "trailing bytes in message (%zu unused)",
		                 payload_len - pos);
		goto fail;
	}

	*fd_pos = fpos;
	return 0;

fail:
	/* Advance *fd_pos past any fds already consumed by this malformed
	 * message so the caller can close them and not leak them into the
	 * next message. */
	*fd_pos = fpos;
	return -1;
}
