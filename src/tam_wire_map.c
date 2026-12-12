/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Wayland wire object-id map (OS-free).
 *
 * Matches libwayland's wl_map layout and limits:
 * - Two flat doubling arrays per connection: client_side (ids 1..) and
 *   server_side (ids 0xff000000..).
 * - Cap of TAM_WIRE_MAP_MAX (0x00f00000, same as WL_MAP_MAX_OBJECTS) per side.
 * - Own-side freed ids are recycled via an O(1) intrusive free list.
 * - Peer-side new_ids must equal current count (append) or a freed slot. */
#include "tam_wire_internal.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#define TAM_WIRE_MAP_INIT_CAP 32u

static int array_ensure(struct tam_wire_id_array *arr, uint32_t needed_idx,
                        uint32_t object_id, struct tam_wire_error *err)
{
	if (needed_idx > TAM_WIRE_MAP_LIMIT) {
		tam_wire_set_err(err, TAM_WIRE_LIMIT, ENOSPC, object_id,
		                 "object id %u exceeds map limit (%u)",
		                 object_id, TAM_WIRE_MAP_LIMIT);
		return -1;
	}
	if (needed_idx < arr->cap)
		return 0;

	uint32_t limit_cap = TAM_WIRE_MAP_LIMIT + 1u;
	uint32_t new_cap = arr->cap > 0u ? arr->cap : TAM_WIRE_MAP_INIT_CAP;
	while (new_cap <= needed_idx) {
		if (new_cap > limit_cap / 2u) {
			new_cap = limit_cap;
			break;
		}
		new_cap *= 2u;
	}
	if (new_cap <= needed_idx) {
		tam_wire_set_err(err, TAM_WIRE_LIMIT, ENOSPC, object_id,
		                 "object id %u exceeds map capacity", object_id);
		return -1;
	}

	size_t bytes = (size_t)new_cap * sizeof(*arr->slots);
	struct tam_wire_map_slot *p = realloc(arr->slots, bytes);
	if (p == NULL) {
		tam_wire_set_err(err, TAM_WIRE_NOMEM, ENOMEM, object_id,
		                 "out of memory growing object map to %u slots",
		                 new_cap);
		return -1;
	}
	memset(p + arr->cap, 0, (size_t)(new_cap - arr->cap) * sizeof(*p));
	arr->slots = p;
	arr->cap = new_cap;
	return 0;
}

void tam_wire_map_init(struct tam_wire_map *m, enum tam_wire_role role)
{
	memset(m, 0, sizeof(*m));
	m->role = role;
	/* Slot 0 in client_side is unused (id 0 means NULL in Wayland). */
	m->client_side.count = 1u;
}

void tam_wire_map_fini(struct tam_wire_map *m)
{
	free(m->client_side.slots);
	free(m->server_side.slots);
	memset(m, 0, sizeof(*m));
}

/* Only own-side slots enter this list. Explicit insertion can reclaim
 * any recycled id, so the list must support unlinking a middle slot. */
static void recycle(struct tam_wire_id_array *arr, uint32_t idx)
{
	struct tam_wire_map_slot *slot = &arr->slots[idx];
	*slot = (struct tam_wire_map_slot){ .next_free = arr->free_head };
	if (arr->free_head)
		arr->slots[arr->free_head - 1u].prev_free = idx + 1u;
	arr->free_head = idx + 1u;
}

static void unlink_free(struct tam_wire_id_array *arr, uint32_t idx)
{
	struct tam_wire_map_slot *slot = &arr->slots[idx];
	if (slot->prev_free)
		arr->slots[slot->prev_free - 1u].next_free = slot->next_free;
	else
		arr->free_head = slot->next_free;
	if (slot->next_free)
		arr->slots[slot->next_free - 1u].prev_free = slot->prev_free;
}

uint32_t tam_wire_map_alloc(struct tam_wire_map *m,
                            const struct tam_wire_interface *iface,
                            uint32_t version, void *data,
                            struct tam_wire_error *err)
{
	if (m == NULL || iface == NULL) {
		tam_wire_set_err(err, TAM_WIRE_INVALID, EINVAL, 0,
		                 "invalid arguments to object_new");
		return 0;
	}

	struct tam_wire_id_array *arr;
	uint32_t base;
	if (m->role == TAM_WIRE_CLIENT) {
		arr = &m->client_side;
		base = 0u;
	} else {
		arr = &m->server_side;
		base = TAM_WIRE_SERVER_ID_MIN;
	}

	uint32_t idx;
	if (arr->free_head != 0u) {
		idx = arr->free_head - 1u;
		unlink_free(arr, idx);
	} else {
		idx = arr->count;
		if (array_ensure(arr, idx, base + idx, err) < 0)
			return 0;
		arr->count++;
	}

	uint32_t id = base + idx;
	struct tam_wire_map_slot *slot = &arr->slots[idx];
	slot->state = TAM_WIRE_SLOT_LIVE;
	slot->obj.id = id;
	slot->obj.version = version;
	slot->obj.iface = iface;
	slot->obj.data = data;
	slot->obj.zombie = false;
	return id;
}

int tam_wire_map_validate_peer_new_id(const struct tam_wire_map *m,
                                      uint32_t id,
                                      struct tam_wire_error *err)
{
	if (m == NULL) {
		tam_wire_set_err(err, TAM_WIRE_INVALID, EINVAL, id,
		                 "null map");
		return -1;
	}

	const struct tam_wire_id_array *arr;
	uint32_t idx;
	if (m->role == TAM_WIRE_SERVER) {
		if (id < 2u || id >= TAM_WIRE_SERVER_ID_MIN) {
			tam_wire_set_err(err, TAM_WIRE_PROTOCOL, EINVAL, id,
			                 "client new_id %u out of client range", id);
			return -1;
		}
		arr = &m->client_side;
		idx = id;
	} else {
		if (id < TAM_WIRE_SERVER_ID_MIN) {
			tam_wire_set_err(err, TAM_WIRE_PROTOCOL, EINVAL, id,
			                 "server new_id %u out of server range", id);
			return -1;
		}
		arr = &m->server_side;
		idx = id - TAM_WIRE_SERVER_ID_MIN;
	}

	if (idx > TAM_WIRE_MAP_LIMIT) {
		tam_wire_set_err(err, TAM_WIRE_LIMIT, ENOSPC, id,
		                 "new_id %u exceeds map limit (%u)",
		                 id, TAM_WIRE_MAP_LIMIT);
		return -1;
	}
	if (idx > arr->count) {
		tam_wire_set_err(err, TAM_WIRE_PROTOCOL, EINVAL, id,
		                 "invalid new_id %u (expected <= %u)",
		                 id,
		                 m->role == TAM_WIRE_SERVER
		                     ? arr->count
		                     : TAM_WIRE_SERVER_ID_MIN + arr->count);
		return -1;
	}
	if (idx < arr->count && arr->slots != NULL &&
	    arr->slots[idx].state != TAM_WIRE_SLOT_FREE) {
		tam_wire_set_err(err, TAM_WIRE_PROTOCOL, EINVAL, id,
		                 "new_id %u is already in use", id);
		return -1;
	}
	return 0;
}

int tam_wire_map_insert_at(struct tam_wire_map *m, uint32_t id,
                           const struct tam_wire_interface *iface,
                           uint32_t version, void *data,
                           struct tam_wire_error *err)
{
	if (m == NULL || iface == NULL || id == 0u) {
		tam_wire_set_err(err, TAM_WIRE_INVALID, EINVAL, id,
		                 "invalid arguments to object_add");
		return -1;
	}

	struct tam_wire_id_array *arr;
	uint32_t idx;
	if (id < TAM_WIRE_SERVER_ID_MIN) {
		arr = &m->client_side;
		idx = id;
	} else {
		arr = &m->server_side;
		idx = id - TAM_WIRE_SERVER_ID_MIN;
	}

	if (idx > TAM_WIRE_MAP_LIMIT) {
		tam_wire_set_err(err, TAM_WIRE_LIMIT, ENOSPC, id,
		                 "object id %u exceeds map limit (%u)",
		                 id, TAM_WIRE_MAP_LIMIT);
		return -1;
	}
	if (idx > arr->count) {
		tam_wire_set_err(err, TAM_WIRE_PROTOCOL, EINVAL, id,
		                 "invalid object id %u (gap past count %u)",
		                 id, arr->count);
		return -1;
	}
	if (idx < arr->count && arr->slots != NULL &&
	    arr->slots[idx].state != TAM_WIRE_SLOT_FREE) {
		tam_wire_set_err(err, TAM_WIRE_PROTOCOL, EINVAL, id,
		                 "object id %u is already occupied", id);
		return -1;
	}
	if (array_ensure(arr, idx, id, err) < 0)
		return -1;
	if (idx == arr->count)
		arr->count++;
	else if (arr == (m->role == TAM_WIRE_CLIENT ? &m->client_side : &m->server_side))
		unlink_free(arr, idx);

	struct tam_wire_map_slot *slot = &arr->slots[idx];
	slot->state = TAM_WIRE_SLOT_LIVE;
	slot->obj.id = id;
	slot->obj.version = version;
	slot->obj.iface = iface;
	slot->obj.data = data;
	slot->obj.zombie = false;
	return 0;
}

static struct tam_wire_map_slot *lookup_slot(struct tam_wire_map *m,
                                             uint32_t id)
{
	if (m == NULL || id == 0u)
		return NULL;
	struct tam_wire_id_array *arr;
	uint32_t idx;
	if (id < TAM_WIRE_SERVER_ID_MIN) {
		arr = &m->client_side;
		idx = id;
	} else {
		arr = &m->server_side;
		idx = id - TAM_WIRE_SERVER_ID_MIN;
	}
	if (idx >= arr->count || arr->slots == NULL)
		return NULL;
	return &arr->slots[idx];
}

const struct tam_wire_object *tam_wire_map_get(const struct tam_wire_map *m,
                                               uint32_t id)
{
	struct tam_wire_map_slot *slot = lookup_slot((struct tam_wire_map *)m, id);
	if (slot == NULL || slot->state != TAM_WIRE_SLOT_LIVE)
		return NULL;
	return &slot->obj;
}

struct tam_wire_object *tam_wire_map_get_mut(struct tam_wire_map *m,
                                             uint32_t id)
{
	struct tam_wire_map_slot *slot = lookup_slot(m, id);
	if (slot == NULL || slot->state != TAM_WIRE_SLOT_LIVE)
		return NULL;
	return &slot->obj;
}

bool tam_wire_map_is_zombie(const struct tam_wire_map *m, uint32_t id)
{
	struct tam_wire_map_slot *slot = lookup_slot((struct tam_wire_map *)m, id);
	return slot != NULL && slot->state == TAM_WIRE_SLOT_ZOMBIE;
}

bool tam_wire_map_remove(struct tam_wire_map *m, uint32_t id)
{
	if (m == NULL || id <= 1u)
		return false;

	if (id < TAM_WIRE_SERVER_ID_MIN) {
		if (id >= m->client_side.count || m->client_side.slots == NULL)
			return false;
		struct tam_wire_map_slot *slot = &m->client_side.slots[id];
		if (slot->state != TAM_WIRE_SLOT_LIVE)
			return false;
		if (m->role == TAM_WIRE_CLIENT) {
			/* Client keeps slot as zombie until server's delete_id. */
			slot->state = TAM_WIRE_SLOT_ZOMBIE;
			slot->obj.zombie = true;
			slot->obj.data = NULL;
			return false;
		}
		/* Server frees peer client id and asks caller to send delete_id. */
		memset(slot, 0, sizeof(*slot));
		return true;
	}

	uint32_t idx = id - TAM_WIRE_SERVER_ID_MIN;
	if (idx >= m->server_side.count || m->server_side.slots == NULL)
		return false;
	struct tam_wire_map_slot *slot = &m->server_side.slots[idx];
	if (slot->state != TAM_WIRE_SLOT_LIVE)
		return false;
	if (m->role == TAM_WIRE_SERVER)
		recycle(&m->server_side, idx);
	else
		memset(slot, 0, sizeof(*slot));
	return false;
}

void tam_wire_map_ack_delete(struct tam_wire_map *m, uint32_t id)
{
	if (m == NULL || m->role != TAM_WIRE_CLIENT ||
	    id < 2u || id >= TAM_WIRE_SERVER_ID_MIN)
		return;
	if (id >= m->client_side.count || m->client_side.slots == NULL)
		return;
	struct tam_wire_map_slot *slot = &m->client_side.slots[id];
	if (slot->state != TAM_WIRE_SLOT_ZOMBIE &&
	    slot->state != TAM_WIRE_SLOT_LIVE)
		return;
	recycle(&m->client_side, id);
}
