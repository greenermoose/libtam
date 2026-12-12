# Wayland object and queue ownership

The codec validates messages. The connection owns descriptors, bounded
byte queues and object lifetimes. The two ID spaces in `tam_wire_map.c`
use flat arrays. A validated ID directly indexes a slot. Only a local
free slot contains two one-based indices in place of the live object.
They survive reallocation. Zero terminates the list. Automatic allocation
takes its head and explicit insertion can remove a middle entry in
constant time. Client deletion waits for acknowledgement before recycling.

The output queue has one contiguous unsent span. A successful short send
advances its offset and retires sent ancillary descriptors once. A blocked
send preserves the remaining bytes. Only an append that would cross the
end moves the span back to zero. A drained queue resets the offset.
The array stays bounded at 16 KiB and needs no additional allocation or
second scatter/gather segment. The server cannot retry an implicit
`delete_id` after removal. Failure to queue that message ends the
connection so peers cannot silently diverge.
