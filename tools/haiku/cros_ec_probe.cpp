/*
    Project: Haiku ChromeOS EC Port
    --------------------------------

    File: cros_ec_probe.cpp

    Purpose:

        Provide a small Haiku userland diagnostic tool for the ChromeOS EC
        keyboard driver.

    Responsibilities:

        - open the staged ChromeOS EC kernel device
        - print the driver's EC matrix and button/switch capability state
        - optionally read a safe slice of the EC memory map
        - optionally run one explicit EC host command
        - optionally wait for raw MKBP events and decode known bitmap controls

    This file intentionally does NOT contain:

        - kernel driver installation
        - input_server integration
        - EC transport implementation
*/

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "../../src/common/CrosEcMkbpInput.h"
#include "../../src/common/CrosEcProtocol.h"
#include "../../src/haiku/shared/CrosEcDeviceInterface.h"

using namespace HaikuCrosEc;

namespace {

static void
PrintUsage(const char* program)
{
	printf("Usage: %s [--device PATH] [--events N] [--memmap OFFSET SIZE]\n",
		program);
	printf("       %s [--device PATH] [--command CMD VERSION OUT_HEX IN_SIZE]\n",
		program);
	printf("       %s [--device PATH] [--watch]\n", program);
	printf("\n");
	printf("Default: print device info and wait for one raw event.\n");
}


static void
PrintKnownBits(uint8_t event_type, uint32_t supported, uint32_t current)
{
	size_t count = 0;
	const CrosEc::MkbpControlDescriptor* controls =
		CrosEc::KnownMkbpControls(count);

	for (size_t index = 0; index < count; index++) {
		const CrosEc::MkbpControlDescriptor& control = controls[index];
		if (control.event_type != event_type)
			continue;

		uint32_t bit = static_cast<uint32_t>(1U) << control.bit_index;
		if ((supported & bit) == 0)
			continue;

		printf("    %-18s %s\n", control.name,
			(current & bit) != 0 ? "on" : "off");
	}
}


static void
PrintHexPayload(const uint8_t* payload, size_t size)
{
	for (size_t index = 0; index < size; index++)
		printf("%s%02x", index == 0 ? "" : " ", payload[index]);
}


static void
PrintDeviceInfo(const DeviceInfo& info)
{
	printf("ChromeOS EC device info\n");
	printf("  matrix: rows=%u cols=%u\n", info.rows, info.cols);
	printf("  feature_flags=0x%08x\n", info.feature_flags);
	printf("  mkbp_fifo=%s version=%u\n",
		info.has_mkbp_event_fifo != 0 ? "yes" : "no",
		info.mkbp_event_version);
	printf("  supported_buttons=0x%08x current_buttons=0x%08x\n",
		info.supported_buttons, info.current_buttons);
	PrintKnownBits(CrosEc::kMkbpEventButton, info.supported_buttons,
		info.current_buttons);
	printf("  supported_switches=0x%08x current_switches=0x%08x\n",
		info.supported_switches, info.current_switches);
	PrintKnownBits(CrosEc::kMkbpEventSwitch, info.supported_switches,
		info.current_switches);
}


static void
PrintRawEvent(const RawEvent& event)
{
	printf("event type=%u size=%u time=%llu payload=",
		event.event_type, event.payload_size,
		static_cast<unsigned long long>(event.timestamp_us));
	PrintHexPayload(event.payload, event.payload_size);
	printf("\n");

	if (event.event_type == CrosEc::kMkbpEventButton
		|| event.event_type == CrosEc::kMkbpEventSwitch
		|| event.event_type == CrosEc::kMkbpEventHostEvent
		|| event.event_type == CrosEc::kMkbpEventSysrq) {
		uint32_t value = 0;
		if (CrosEc::ReadLittleEndian32(event.payload, event.payload_size,
				value)) {
			printf("  decoded_u32=0x%08x\n", value);
		}
	}
}


static int
ParsePositiveInteger(const char* text, uint32_t& value)
{
	char* end = NULL;
	errno = 0;
	unsigned long long parsed = strtoull(text, &end, 10);
	if (errno != 0 || end == text || *end != '\0' || parsed > UINT32_MAX)
		return 1;

	value = static_cast<uint32_t>(parsed);
	return 0;
}


static int
ParseUnsignedInteger(const char* text, uint32_t& value)
{
	char* end = NULL;
	errno = 0;
	unsigned long long parsed = strtoull(text, &end, 0);
	if (errno != 0 || end == text || *end != '\0' || parsed > UINT32_MAX)
		return 1;

	value = static_cast<uint32_t>(parsed);
	return 0;
}


static int
HexNibble(char value)
{
	if (value >= '0' && value <= '9')
		return value - '0';

	if (value >= 'a' && value <= 'f')
		return value - 'a' + 10;

	if (value >= 'A' && value <= 'F')
		return value - 'A' + 10;

	return -1;
}


static int
ParseHexBytes(const char* text, uint8_t* data, size_t capacity,
	uint32_t& size)
{
	size = 0;

	if (strcmp(text, "-") == 0)
		return 0;

	while (*text != '\0') {
		if (*text == ':' || *text == ',' || *text == '_' || *text == '-') {
			text++;
			continue;
		}

		if (text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) {
			text += 2;
			continue;
		}

		int high = HexNibble(text[0]);
		int low = HexNibble(text[1]);
		if (high < 0 || low < 0)
			return 1;

		if (size >= capacity)
			return 1;

		data[size] = static_cast<uint8_t>((high << 4) | low);
		size++;
		text += 2;
	}

	return 0;
}

} /* anonymous namespace */


int
main(int argc, char** argv)
{
	const char* device_path = kKeyboardDevicePath;
	uint32_t event_count = 1;
	bool event_count_set = false;
	bool memmap_requested = false;
	uint32_t memmap_offset = 0;
	uint32_t memmap_size = 0;
	bool command_requested = false;
	uint32_t command = 0;
	uint32_t command_version = 0;
	uint32_t command_in_size = 0;
	uint8_t command_out_data[256];
	uint32_t command_out_size = 0;
	bool watch = false;

	for (int index = 1; index < argc; index++) {
		if (strcmp(argv[index], "--help") == 0) {
			PrintUsage(argv[0]);
			return 0;
		}

		if (strcmp(argv[index], "--watch") == 0) {
			watch = true;
			continue;
		}

		if (strcmp(argv[index], "--device") == 0) {
			if (index + 1 >= argc) {
				fprintf(stderr, "--device requires a path\n");
				return 1;
			}

			device_path = argv[index + 1];
			index++;
			continue;
		}

		if (strcmp(argv[index], "--command") == 0) {
			if (index + 4 >= argc) {
				fprintf(stderr, "--command requires cmd, version, "
					"out hex, and input size\n");
				return 1;
			}

			if (ParseUnsignedInteger(argv[index + 1], command) != 0
				|| ParseUnsignedInteger(argv[index + 2],
					command_version) != 0
				|| ParseHexBytes(argv[index + 3], command_out_data,
					sizeof(command_out_data), command_out_size) != 0
				|| ParseUnsignedInteger(argv[index + 4],
					command_in_size) != 0) {
				fprintf(stderr, "invalid command arguments\n");
				return 1;
			}

			if (command > UINT16_MAX || command_version > UINT8_MAX
				|| command_in_size > sizeof(command_out_data)) {
				fprintf(stderr, "command arguments out of range\n");
				return 1;
			}

			if (command == CrosEc::kCmdHello) {
				fprintf(stderr, "EC_CMD_HELLO is disabled for this "
					"bring-up tool\n");
				return 1;
			}

			command_requested = true;
			index += 4;
			continue;
		}

		if (strcmp(argv[index], "--events") == 0) {
			if (index + 1 >= argc) {
				fprintf(stderr, "--events requires a count\n");
				return 1;
			}

			if (ParsePositiveInteger(argv[index + 1], event_count) != 0) {
				fprintf(stderr, "invalid event count: %s\n",
					argv[index + 1]);
				return 1;
			}
			event_count_set = true;
			index++;
			continue;
		}

		if (strcmp(argv[index], "--memmap") == 0) {
			if (index + 2 >= argc) {
				fprintf(stderr, "--memmap requires offset and size\n");
				return 1;
			}

			if (ParseUnsignedInteger(argv[index + 1], memmap_offset) != 0
				|| ParseUnsignedInteger(argv[index + 2], memmap_size) != 0) {
				fprintf(stderr, "invalid memmap range: %s %s\n",
					argv[index + 1], argv[index + 2]);
				return 1;
			}

			if (memmap_offset > CrosEc::kEcMemmapBytes
				|| memmap_size > CrosEc::kEcMemmapBytes - memmap_offset) {
				fprintf(stderr, "memmap range must stay within the "
					"0x00..0xfe EC window\n");
				return 1;
			}

			memmap_requested = true;
			index += 2;
			continue;
		}

		fprintf(stderr, "unknown argument: %s\n", argv[index]);
		PrintUsage(argv[0]);
		return 1;
	}

	if (memmap_requested && !event_count_set && !watch)
		event_count = 0;

	if (command_requested && !event_count_set && !watch)
		event_count = 0;

	int fd = open(device_path, O_RDONLY);
	if (fd < 0) {
		fprintf(stderr, "failed to open %s: %s\n", device_path,
			strerror(errno));
		return 1;
	}

	DeviceInfo info;
	memset(&info, 0, sizeof(info));
	if (ioctl(fd, kIoctlGetDeviceInfo, &info, sizeof(info)) != 0) {
		fprintf(stderr, "kIoctlGetDeviceInfo failed: %s\n",
			strerror(errno));
		close(fd);
		return 1;
	}

	PrintDeviceInfo(info);

	if (memmap_requested) {
		ReadMemmapRequest request;
		memset(&request, 0, sizeof(request));
		request.offset = memmap_offset;
		request.size = memmap_size;

		if (ioctl(fd, kIoctlReadMemmap, &request, sizeof(request)) != 0) {
			fprintf(stderr, "kIoctlReadMemmap failed: %s\n",
				strerror(errno));
			close(fd);
			return 1;
		}

		printf("memmap offset=0x%02x size=%u data=", request.offset,
			request.size);
		PrintHexPayload(request.data, request.size);
		printf("\n");
	}

	if (command_requested) {
		RunCommandRequest request;
		memset(&request, 0, sizeof(request));
		request.command = static_cast<uint16_t>(command);
		request.version = static_cast<uint8_t>(command_version);
		request.out_size = command_out_size;
		request.in_size = command_in_size;
		if (command_out_size > 0) {
			memcpy(request.data, command_out_data, command_out_size);
		}

		if (ioctl(fd, kIoctlRunCommand, &request, sizeof(request)) != 0) {
			fprintf(stderr, "kIoctlRunCommand failed: %s\n",
				strerror(errno));
			close(fd);
			return 1;
		}

		printf("command=0x%04x version=%u result=%u size=%u data=",
			request.command, request.version, request.result,
			request.in_size);
		PrintHexPayload(request.data, request.in_size);
		printf("\n");
	}

	uint32_t received = 0;
	while (watch || received < event_count) {
		WaitForEventRequest request;
		memset(&request, 0, sizeof(request));
		request.timeout_ms = 5000;

		if (ioctl(fd, kIoctlWaitForEvent, &request, sizeof(request)) != 0) {
			fprintf(stderr, "wait for event failed: %s\n", strerror(errno));
			if (!watch)
				break;

			continue;
		}

		PrintRawEvent(request.event);
		received++;
	}

	close(fd);
	return 0;
}

/* end of cros_ec_probe.cpp */
