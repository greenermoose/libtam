/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef TAM_WIRE_INTERNAL_H
#define TAM_WIRE_INTERNAL_H

#include "tam_wire.h"

#include <stdarg.h>

#define TAM_WIRE_BUF_CAP 16384u
#define TAM_WIRE_EINTR_LIMIT 64u

#ifdef TAM_WIRE_MAP_MAX_TEST
#define TAM_WIRE_MAP_LIMIT ((uint32_t)(TAM_WIRE_MAP_MAX_TEST))
#else
#define TAM_WIRE_MAP_LIMIT TAM_WIRE_MAP_MAX
#endif

enum tam_wire_slot_state {
	TAM_WIRE_SLOT_FREE = 0,
	TAM_WIRE_SLOT_LIVE = 1,
	TAM_WIRE_SLOT_ZOMBIE = 2
};

struct tam_wire_map_slot {
	union {
		struct tam_wire_object obj;
		/* Only while free. Index links survive array growth. */
		struct { uint32_t prev_free, next_free; };
	};
	uint8_t state;
};

struct tam_wire_id_array {
	struct tam_wire_map_slot *slots;
	uint32_t count;
	uint32_t cap;
	uint32_t free_head; /* 1-based slot index, 0 = empty */
};

struct tam_wire_map {
	enum tam_wire_role role;
	struct tam_wire_id_array client_side;
	struct tam_wire_id_array server_side;
};

struct tam_wire {
	int fd;
	enum tam_wire_role role;
	struct tam_wire_io_ops ops;
	void *ops_ctx;
	bool has_custom_ops;

	struct tam_wire_map map;

	uint8_t in[TAM_WIRE_BUF_CAP];
	size_t in_off;
	size_t in_len;
	int in_fds[TAM_WIRE_FDS_IN];
	size_t in_nfds;

	uint8_t out[TAM_WIRE_BUF_CAP];
	size_t out_off, out_len; /* First unsent byte and unsent byte count. */
	int out_fds[TAM_WIRE_FDS_OUT];
	size_t out_nfds;

	/* Scratch buffer for marshaling one message (keeps stack < 4 KiB). */
	uint8_t scratch[TAM_WIRE_MSG_MAX];

	bool failed;
	bool hung_up; /* client: writing failed, but there may be more to read */
	struct tam_wire_error last_err;
};

/* Error helper (defined in tam_wire_conn.c). */
void tam_wire_set_err(struct tam_wire_error *err, enum tam_wire_result code,
                      int sys_errno, uint32_t object_id, const char *fmt, ...);

/* Parsed signature descriptor (OS-free, tam_wire_msg.c). */
struct tam_wire_sig_arg {
	char type;
	bool nullable;
};

struct tam_wire_sig_info {
	uint32_t since;
	size_t nargs;
	struct tam_wire_sig_arg args[TAM_WIRE_MAX_ARGS];
};

int tam_wire_sig_parse(const char *sig, struct tam_wire_sig_info *out,
                       struct tam_wire_error *err);

/* Pure OS-free marshal into caller-supplied buffer.
 * Writes total message byte length into *out_len and copies fd values (not
 * dup'd) into out_fds / *out_nfds. */
int tam_wire_msg_marshal(uint32_t object_id, uint16_t opcode,
                         const struct tam_wire_message *msg,
                         const union tam_wire_arg *args, size_t nargs,
                         uint8_t *buf, size_t cap, size_t *out_len,
                         int *out_fds, size_t fds_cap, size_t *out_nfds,
                         struct tam_wire_error *err);

/* Pure OS-free demarshal of payload (after 8-byte header).
 * Consumes fds from fd_queue[*fd_pos .. fd_count) by advancing *fd_pos.
 * Validates sizes, alignment, string NUL termination, nullability, object
 * interface types, and new_id range/slot rules. Does NOT mutate the map. */
int tam_wire_msg_demarshal(const struct tam_wire_map *map,
                           const struct tam_wire_object *target,
                           uint16_t opcode,
                           const struct tam_wire_message *msg,
                           const uint8_t *payload, size_t payload_len,
                           const int *fd_queue, size_t fd_count,
                           size_t *fd_pos,
                           struct tam_wire_closure *out,
                           struct tam_wire_error *err);

/* Object map (OS-free, tam_wire_map.c). */
void tam_wire_map_init(struct tam_wire_map *m, enum tam_wire_role role);
void tam_wire_map_fini(struct tam_wire_map *m);
uint32_t tam_wire_map_alloc(struct tam_wire_map *m,
                            const struct tam_wire_interface *iface,
                            uint32_t version, void *data,
                            struct tam_wire_error *err);
int tam_wire_map_insert_at(struct tam_wire_map *m, uint32_t id,
                           const struct tam_wire_interface *iface,
                           uint32_t version, void *data,
                           struct tam_wire_error *err);
int tam_wire_map_validate_peer_new_id(const struct tam_wire_map *m,
                                      uint32_t id,
                                      struct tam_wire_error *err);
const struct tam_wire_object *tam_wire_map_get(const struct tam_wire_map *m,
                                               uint32_t id);
struct tam_wire_object *tam_wire_map_get_mut(struct tam_wire_map *m,
                                             uint32_t id);
bool tam_wire_map_is_zombie(const struct tam_wire_map *m, uint32_t id);
/* Returns true if the caller (server) should queue wl_display.delete_id(id). */
bool tam_wire_map_remove(struct tam_wire_map *m, uint32_t id);
void tam_wire_map_ack_delete(struct tam_wire_map *m, uint32_t id);

#endif /* TAM_WIRE_INTERNAL_H */
