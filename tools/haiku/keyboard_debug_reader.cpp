/*
    Project: Haiku ChromeOS EC Port
    --------------------------------

    File: keyboard_debug_reader.cpp

    Purpose:

        Read raw Haiku keyboard packets from a keyboard driver through the
        debugger-reader ioctl.

    Responsibilities:

        - open a selected `/dev/input/keyboard/...` device
        - request the driver's debug-reader mode
        - print a bounded number of raw key packets
        - leave the controller hardware untouched

    This file intentionally does NOT contain:

        - PS/2 port I/O
        - keyboard reset or LED commands
        - input_server event injection
*/

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <keyboard_mouse_driver.h>

namespace {

static const char* kDefaultKeyboardDevice = "/dev/input/keyboard/at/0";
static const int kDefaultCount = 12;


static void
PrintUsage(const char* program)
{
	printf("Usage: %s [--device PATH] [--count COUNT]\n", program);
	printf("\n");
	printf("Default device: %s\n", kDefaultKeyboardDevice);
	printf("The tool uses KB_SET_DEBUG_READER and KB_READ only.\n");
}


static bool
ParseInteger(const char* text, int minimum, int maximum, int* value)
{
	char* end = NULL;
	long parsed = strtol(text, &end, 0);

	if (text[0] == '\0' || end == NULL || *end != '\0')
		return false;
	if (parsed < minimum || parsed > maximum)
		return false;

	*value = static_cast<int>(parsed);
	return true;
}


static int
Run(const char* devicePath, int count)
{
	int fd = open(devicePath, O_RDONLY);
	if (fd < 0) {
		fprintf(stderr, "open %s failed: %s\n", devicePath, strerror(errno));
		return 1;
	}

	if (ioctl(fd, KB_SET_DEBUG_READER, NULL, 0) != 0) {
		fprintf(stderr, "KB_SET_DEBUG_READER failed: %s\n", strerror(errno));
		close(fd);
		return 1;
	}

	printf("device=%s\n", devicePath);
	printf("debug-reader=yes\n");
	printf("waiting-for-key-packets=%d\n", count);
	fflush(stdout);

	for (int index = 0; index < count; index++) {
		raw_key_info packet;
		memset(&packet, 0, sizeof(packet));

		if (ioctl(fd, KB_READ, &packet, sizeof(packet)) != 0) {
			fprintf(stderr, "KB_READ failed: %s\n", strerror(errno));
			close(fd);
			return 1;
		}

		printf("packet=%d timestamp=%lld keycode=%lu state=%s\n", index + 1,
			static_cast<long long>(packet.timestamp),
			static_cast<unsigned long>(packet.keycode),
			packet.is_keydown ? "down" : "up");
		fflush(stdout);
	}

	close(fd);
	return 0;
}

} /* namespace */


int
main(int argc, char** argv)
{
	const char* devicePath = kDefaultKeyboardDevice;
	int count = kDefaultCount;

	for (int index = 1; index < argc; index++) {
		if (strcmp(argv[index], "--help") == 0
			|| strcmp(argv[index], "-h") == 0) {
			PrintUsage(argv[0]);
			return 0;
		}

		if (strcmp(argv[index], "--device") == 0) {
			if (index + 1 >= argc) {
				fprintf(stderr, "--device requires a path\n");
				return 1;
			}

			devicePath = argv[++index];
			continue;
		}

		if (strcmp(argv[index], "--count") == 0) {
			if (index + 1 >= argc
				|| !ParseInteger(argv[index + 1], 1, 1000, &count)) {
				fprintf(stderr, "--count requires a value from 1 to 1000\n");
				return 1;
			}

			index++;
			continue;
		}

		fprintf(stderr, "unknown option: %s\n", argv[index]);
		PrintUsage(argv[0]);
		return 1;
	}

	return Run(devicePath, count);
}

/* end of keyboard_debug_reader.cpp */
