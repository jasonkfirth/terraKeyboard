/*
    Project: Haiku ChromeOS EC Port
    --------------------------------

    File: CrosEcLpcTransport.h

    Purpose:

        Declare the low-level LPC transport used by the staged Haiku
        ChromeOS EC keyboard driver.

    Responsibilities:

        - probe for the ChromeOS EC LPC memmap
        - handle the Microchip MEC EMI access window used by some Chromebooks
        - expose safe EC memory-map reads for bring-up diagnostics
        - send host command protocol version 3 packets over LPC
        - expose a small EC input command surface to the driver

    This file intentionally does NOT contain:

        - Haiku keyboard device hooks
        - matrix-to-keycode mapping policy
        - interrupt routing
*/

#ifndef HAIKU_CROS_EC_LPC_TRANSPORT_H
#define HAIKU_CROS_EC_LPC_TRANSPORT_H

#ifdef CROS_EC_DRIVER_TEST
#include "HaikuTestKernel.h"
#else
#include <Drivers.h>
#endif

#include <stddef.h>
#include <stdint.h>

class CrosEcLpcTransport {
public:
	/*
	    Keep this constructor trivial so static kernel-driver storage does not
	    require C++ runtime initialization.  Call Reset() before reusing
	    automatic or long-lived instances.
	*/
	// cppcheck-suppress uninitMemberVar
	CrosEcLpcTransport() = default;

	void Reset();
	status_t Probe();
	status_t ReadMemmap(uint8_t offset, void* data, size_t data_size);

	/*
	    Packet results and lengths are published only after header and
	    checksum validation. B_BUFFER_OVERFLOW then reports the required
	    payload length without copying a partial response. A direct LPC
	    host-result error has no packet and leaves actual_in_size at zero.
	    Invalid packets and transport failures leave the input buffer alone.
	*/
	status_t Command(uint16_t command, uint8_t version,
		const void* out_data, size_t out_data_size,
		void* in_data, size_t in_data_capacity, size_t& actual_in_size,
		uint16_t& result);

	status_t QueryMatrixInfo(uint8_t& rows, uint8_t& cols);
	status_t ReadCurrentMatrix(uint8_t* matrix, size_t matrix_capacity,
		size_t& actual_size);
	status_t ReadLegacyMatrix(uint8_t* matrix, size_t matrix_capacity,
		size_t& actual_size);
	status_t QueryMkbpEventMask(uint8_t event_type, uint32_t& mask);
	status_t ReadCurrentMkbpEventState(uint8_t event_type, uint32_t& state);
	status_t QueryCommandVersionMask(uint16_t command, uint32_t& version_mask);
	status_t DetectMkbpEventVersion(uint8_t& version);
	/*
	    Versions 0, 1/2, and 3 require payload capacity for 13, 16, and 18
	    bytes respectively. Reject smaller buffers before dequeuing an event.
	    Actual payloads may be shorter, including a type-only event. Outputs
	    stay empty on failure; B_WOULD_BLOCK normally means the FIFO is empty.
	*/
	status_t ReadNextMkbpEvent(uint8_t version, uint8_t& event_type,
		bool& has_more_events, uint8_t* payload, size_t payload_capacity,
		size_t& payload_size);

private:
	status_t _ProbeLocked();
	status_t _EnsureProbedLocked();
	status_t _CommandProtocol3(uint16_t command, uint8_t version,
		const void* out_data, size_t out_data_size,
		void* in_data, size_t in_data_capacity, size_t& actual_in_size,
		uint16_t& result);
	status_t _QueryMkbpUint32(uint8_t info_type, uint8_t event_type,
		uint32_t& value);
	status_t _WaitForReady(bigtime_t timeout_us);
	status_t _ReadBytes(uint16_t address, uint8_t* buffer, size_t size) const;
	status_t _WriteBytes(uint16_t address, const uint8_t* buffer,
		size_t size) const;
	status_t _ReadDirectBytes(uint16_t address, uint8_t* buffer,
		size_t size) const;
	status_t _WriteDirectBytes(uint16_t address, const uint8_t* buffer,
		size_t size) const;
	status_t _ReadMecBytes(uint16_t address, uint8_t* buffer,
		size_t size) const;
	status_t _WriteMecBytes(uint16_t address, const uint8_t* buffer,
		size_t size) const;
	void _SetMecOffset(uint16_t offset, uint8_t access_type) const;

private:
	/* Protected by the shared transport mutex, including during Reset(). */
	bool fUseMecEmi;
	bool fProbed;
};

#endif /* HAIKU_CROS_EC_LPC_TRANSPORT_H */

/* end of CrosEcLpcTransport.h */
