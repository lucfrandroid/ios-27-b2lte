/*
 * The IP packets between the Galaxy S10's processor and its modem. Included by s10_cp_ipc.h.
 *
 * Facts from LOS (s10_cp_start.h), link_rx_pktproc.c and .h, link_device_memory_sbd.c, checked against this phone's own
 * kernel (pktproc_pio_rx, setup_pktproc, sbd_pio_tx, vnet_xmit; read as data, nothing copied) and its device tree
 * (mif_pdata/iodevs: rmnet* and multipdp have no link header).
 *
 *   up      the ring of channel 10, as raw IP packets; a packet's size word holds its length and, above, its connection's
 *           channel. Samsung's kernel puts its urgent packets there and the others on channel 11's; on the S20 only the first
 *           was seen to reach the network (Jesvi, live-modem.c, MIT)
 *   down    the packet engine, version 1: a ring of descriptors {address, 12 bytes, length at 16, channel at 18}. The modem moves
 *           "fore", we move "rear", and nothing else is given back. Some may come by the rings of channels 10 and 11, as in
 *           Samsung's kernel: these are taken too
 */
#ifndef HAKIOS_S10_CP_NET_H
#define HAKIOS_S10_CP_NET_H

#define CH_URGENT       10u             /* also the channel of connection 1: a connection's is 9 + its number */
#define CP_PACKET       2048u           /* MAX_PKTPROC_SKB_SIZE */
#define CP_NET_MUX      1u              /* what cell.c calls its connection */

typedef void (*cp_packet_to)(uint8_t mux, const uint8_t *packet, size_t length);

/* n bytes out of the shared memory: aligned words, as each read of it is slow and one that is not aligned faults */
static void
cp_take(uint8_t *to, const uint8_t *from, uint32_t n)
{
	uint32_t i = 0;

	for (; i < n && ((uintptr_t)(from + i) & 7) != 0; i++) {
		to[i] = *(const volatile uint8_t *)(from + i);
	}
	for (; n - i >= 8; i += 8) {
		const uint64_t word = *(const volatile uint64_t *)(const void *)(from + i);

		memcpy(to + i, &word, 8);
	}
	for (; i < n; i++) {
		to[i] = *(const volatile uint8_t *)(from + i);
	}
}

static void
cp_packet_in(struct cp_link *l, const uint8_t *from, uint32_t n, uint32_t ch, cp_packet_to receive)
{
	if (receive == NULL || n < 20 || n > CP_PACKET || ch != CH_URGENT - 1 + CP_DATA_CID) {
		l->net.dropped++;
		return;
	}
	cp_take(l->packet, from, n);
	l->net.in++;
	receive(CP_NET_MUX, l->packet, n);
}

/* What has come, given to receive; NULL: dropped, and only the descriptors are read. From one thread at a time. How many */
static unsigned
cp_packets_in(struct cp_link *l, cp_packet_to receive)
{
	const unsigned urgent = cp_channel_id(CH_URGENT), other = cp_channel_id(CH_PACKETS);
	const struct cp_ring *r = &l->ring[urgent][CP_DOWN];
	const uint32_t fore = *(const volatile uint32_t *)(const void *)(l->spare + 12);
	uint32_t in, out, count = cp_channels[urgent].ring[CP_DOWN].count;
	unsigned n = 0;

	__sync_synchronize();
	for (; fore < PKT_COUNT && l->net.rear != fore; l->net.rear = (l->net.rear + 1) % PKT_COUNT, n++) {
		const uint8_t *d = l->spare + PKT_RING + l->net.rear * PKT_ONE;
		const uint32_t at = *(const volatile uint32_t *)(const void *)d & ~PKT_AT_CP, length = cp_half(d + 16);
		const bool good = at >= PKT_DATA && at <= ZERO_COPY - CP_PACKET;

		cp_packet_in(l, l->spare + at, length, *(const volatile uint8_t *)(d + 18), good ? receive : NULL);
	}
	if (n != 0) {
		__sync_synchronize();
		cp_set_word(l->spare + 16, l->net.rear);
	}

	in = cp_half(l->ipc + r->wp);
	out = cp_half(l->ipc + r->rp);
	__sync_synchronize();
	for (; in < count && out < count && out != in; n++) {
		const uint32_t size = *(const volatile uint32_t *)(const void *)(l->ipc + r->sizes + out * 4);

		cp_packet_in(l, l->ipc + r->data + out * CP_PACKET, size & 0xFFFF, size >> 16, receive);
		out = (out + 1) % count;
		__sync_synchronize();
		cp_set_half(l->ipc + r->rp, out);
	}

	/* the last ring: "rp" says up to where its buffers in the spare memory are free, not what we have read */
	r = &l->ring[other][CP_DOWN];
	count = cp_channels[other].ring[CP_DOWN].count;
	in = cp_half(l->ipc + r->wp);
	__sync_synchronize();
	for (; in < count && l->net.ring != in; n++) {
		const uint32_t size = *(const volatile uint32_t *)(const void *)(l->ipc + r->sizes + l->net.ring * 4);

		cp_packet_in(l, l->spare + ZERO_COPY + l->net.ring * ZERO_COPY_ONE, size & 0xFFFF, size >> 16, receive);
		__sync_synchronize();
		cp_set_half(l->ipc + r->rp, l->net.ring);
		l->net.ring = (l->net.ring + 1) % count;
	}
	return n;
}

/* One IP packet to the modem, without waiting. From one thread at a time. False: it does not fit, or there is no room */
static bool
cp_packet_out(struct cp_link *l, const uint8_t *packet, size_t n)
{
	const unsigned id = cp_channel_id(CH_URGENT);
	const struct cp_ring *r = &l->ring[id][CP_UP];
	const uint32_t count = cp_channels[id].ring[CP_UP].count, in = cp_half(l->ipc + r->wp), out = cp_half(l->ipc + r->rp);

	if (n == 0 || n > cp_channels[id].ring[CP_UP].bytes || in >= count || out >= count || (in + 1) % count == out) {
		l->net.full++;
		return false;
	}
	cp_copy(l->ipc + r->data + in * cp_channels[id].ring[CP_UP].bytes, packet, (uint32_t)n);
	cp_set_word(l->ipc + r->sizes + in * 4, (uint32_t)n | (CH_URGENT - 1 + CP_DATA_CID) << 16);
	__sync_synchronize();
	cp_set_half(l->ipc + r->wp, (in + 1) % count);
	l->net.out++;
	cp_tell(CP_DATA_THERE);
	return true;
}

#endif /* HAKIOS_S10_CP_NET_H */
