/*
    Project: Haiku ChromeOS EC Port
    --------------------------------

    File: CrosEcKeyStream.h

    Purpose:

        Keep a bounded keyboard stream consistent when a reader falls behind.

    Responsibilities:

        - preserve ordered key transitions during normal operation
        - reconcile delivered keys with hardware state after queue overflow
        - let a failed user copy retry the same event

    This file intentionally does NOT contain:

        - locks, operating system calls, or keymap policy
*/

#ifndef HAIKU_CROS_EC_KEY_STREAM_H
#define HAIKU_CROS_EC_KEY_STREAM_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace CrosEc {

struct KeyPacket {
	int64_t timestamp;
	uint32_t keycode;
	bool pressed;
};

/*
    The caller holds its stream lock across Peek(), delivery, and Consume().
    Each reader owns a separate stream. A debugger must never consume the
    desktop reader's releases and leave a modifier pressed in input_server.

    Raw Haiku keycodes index a 256-bit state table. Zero is reserved. On
    overflow, reconcile releases before presses, including keys the reader
    saw before the overflow. Merely discarding old transitions can lose the
    only release of a key indefinitely.
*/
template<size_t Capacity>
class KeyStream {
public:
	static_assert(Capacity > 0, "A keyboard stream needs queue storage");
	/* Kernel static storage is trivial; every owner calls Clear() at init. */
	// cppcheck-suppress uninitMemberVar
	KeyStream() = default;

	void Clear()
	{
		memset(fCurrent, 0, sizeof(fCurrent));
		memset(fDelivered, 0, sizeof(fDelivered));
		fRead = 0;
		fCount = 0;
		fRecovering = false;
		fTimestamp = 0;
		fOverflows = 0;
	}

	void Update(uint32_t keycode, bool pressed, int64_t timestamp)
	{
		if (keycode == 0 || keycode >= kKeyCount
			|| fCurrent[keycode] == pressed) {
			return;
		}
		fCurrent[keycode] = pressed;
		fTimestamp = timestamp;
		if (fRecovering)
			return;
		if (fCount == Capacity) {
			fCount = 0;
			fRead = 0;
			fRecovering = true;
			if (fOverflows != UINT64_MAX)
				fOverflows++;
			return;
		}
		KeyPacket& packet = fQueue[(fRead + fCount) % Capacity];
		packet.timestamp = timestamp;
		packet.keycode = keycode;
		packet.pressed = pressed;
		fCount++;
	}

	bool Peek(KeyPacket& packet)
	{
		if (fRecovering) {
			for (unsigned int phase = 0; phase < 2; phase++) {
				bool pressed = phase != 0;
				for (uint32_t key = 1; key < kKeyCount; key++) {
					if (fCurrent[key] != fDelivered[key]
						&& fCurrent[key] == pressed) {
						packet.timestamp = fTimestamp;
						packet.keycode = key;
						packet.pressed = pressed;
						return true;
					}
				}
			}
			fRecovering = false;
		}
		if (fCount == 0)
			return false;
		packet = fQueue[fRead];
		return true;
	}

	void Consume(const KeyPacket& packet)
	{
		if (packet.keycode == 0 || packet.keycode >= kKeyCount)
			return;
		fDelivered[packet.keycode] = packet.pressed;
		if (!fRecovering && fCount != 0) {
			fRead = (fRead + 1) % Capacity;
			fCount--;
		}
	}

	void ReleaseAll(int64_t timestamp)
	{
		for (uint32_t key = 1; key < kKeyCount; key++)
			Update(key, false, timestamp);
	}

	void ResetReader()
	{
		memset(fDelivered, 0, sizeof(fDelivered));
		fRead = 0;
		fCount = 0;
		fRecovering = true;
	}

	uint64_t Overflows() const { return fOverflows; }

private:
	static const uint32_t kKeyCount = 256;
	KeyPacket fQueue[Capacity];
	bool fCurrent[kKeyCount];
	bool fDelivered[kKeyCount];
	size_t fRead;
	size_t fCount;
	bool fRecovering;
	int64_t fTimestamp;
	uint64_t fOverflows;
};

} /* namespace CrosEc */

#endif /* HAIKU_CROS_EC_KEY_STREAM_H */

/* end of CrosEcKeyStream.h */
