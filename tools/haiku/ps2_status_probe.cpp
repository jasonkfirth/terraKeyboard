/*
    Project: Haiku ChromeOS EC Port
    --------------------------------

    File: ps2_status_probe.cpp

    Purpose:

        Provide a small Haiku userland diagnostic tool for the legacy
        i8042/PS/2 controller status register.

    Responsibilities:

        - open Haiku's /dev/misc/poke diagnostic driver
        - read the PS/2 controller status port through the poke read ioctl
        - print decoded status bits in a form useful during remote bring-up
        - optionally read one already-pending output byte when requested
        - optionally read the controller command byte without modifying it
        - optionally sample the status register more than once

    This file intentionally does NOT contain:

        - keyboard reset commands
        - command byte writes
        - interrupt enabling or event delivery
*/

#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

namespace {

static const char* kDefaultPokeDevice = "/dev/misc/poke";

static const uint16_t kPs2DataPort = 0x60;
static const uint16_t kPs2StatusPort = 0x64;

static const uint8_t kPs2StatusOutputBufferFull = 0x01;
static const uint8_t kPs2StatusInputBufferFull = 0x02;
static const uint8_t kPs2StatusSystemFlag = 0x04;
static const uint8_t kPs2StatusCommandData = 0x08;
static const uint8_t kPs2StatusAuxData = 0x20;
static const uint8_t kPs2StatusTimeout = 0x40;
static const uint8_t kPs2StatusParity = 0x80;

static const uint8_t kPs2ControllerReadCommandByte = 0x20;

static const uint8_t kPs2CommandByteKeyboardInterrupt = 0x01;
static const uint8_t kPs2CommandByteAuxInterrupt = 0x02;
static const uint8_t kPs2CommandByteSystemFlag = 0x04;
static const uint8_t kPs2CommandByteKeyboardDisabled = 0x10;
static const uint8_t kPs2CommandByteAuxDisabled = 0x20;
static const uint8_t kPs2CommandByteTranslateScancodes = 0x40;

/*
    The poke driver is a Haiku diagnostic driver.  Its public header is a
    private Haiku header, so this tool repeats only the tiny ABI fragment it
    needs instead of requiring private headers to be installed on the target.

    The signature is the numeric value of the poke header's multi-character
    constant 'wltp'.  Keeping it numeric avoids relying on implementation
    defined multi-character constants in this standalone tool.
*/
static const uint32_t kPokeSignature = 0x776c7470U;
static const uint32_t kPokePortRead = 10000;
static const uint32_t kPokePortWrite = 10001;

struct PortIoArgs {
	uint32_t signature;
	uint16_t port;
	uint8_t size;
	uint32_t value;
};

static_assert(sizeof(PortIoArgs) == 12,
	"poke port I/O ABI layout changed");
static_assert(offsetof(PortIoArgs, value) == 8,
	"poke port I/O value offset changed");

struct Options {
	const char* pokeDevice;
	int samples;
	int delayUsec;
	bool readDataIfReady;
	bool readCommandByte;
};


static void
PrintUsage(const char* program)
{
	printf("Usage: %s [--poke PATH] [--samples COUNT] [--delay-us USEC]\n",
		program);
	printf("       %s [--read-data-if-ready]\n", program);
	printf("       %s [--read-command-byte]\n", program);
	printf("\n");
	printf("Default: read PS/2 status port 0x64 once through /dev/misc/poke.\n");
	printf("The data port is read only when --read-data-if-ready is explicit.\n");
	printf("The control port is written only when --read-command-byte is explicit.\n");
	printf("This tool never writes the PS/2 command byte.\n");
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


static bool
ParseOptions(int argc, char** argv, Options* options)
{
	options->pokeDevice = kDefaultPokeDevice;
	options->samples = 1;
	options->delayUsec = 100000;
	options->readDataIfReady = false;
	options->readCommandByte = false;

	for (int index = 1; index < argc; index++) {
		if (strcmp(argv[index], "--help") == 0
			|| strcmp(argv[index], "-h") == 0) {
			PrintUsage(argv[0]);
			exit(0);
		}

		if (strcmp(argv[index], "--poke") == 0) {
			if (index + 1 >= argc) {
				fprintf(stderr, "--poke requires a path\n");
				return false;
			}
			options->pokeDevice = argv[++index];
			continue;
		}

		if (strcmp(argv[index], "--samples") == 0) {
			if (index + 1 >= argc
				|| !ParseInteger(argv[index + 1], 1, 1000,
					&options->samples)) {
				fprintf(stderr, "--samples requires a count from 1 to 1000\n");
				return false;
			}
			index++;
			continue;
		}

		if (strcmp(argv[index], "--delay-us") == 0) {
			if (index + 1 >= argc
				|| !ParseInteger(argv[index + 1], 0, 5000000,
					&options->delayUsec)) {
				fprintf(stderr, "--delay-us requires a value from 0 to 5000000\n");
				return false;
			}
			index++;
			continue;
		}

		if (strcmp(argv[index], "--read-data-if-ready") == 0) {
			options->readDataIfReady = true;
			continue;
		}

		if (strcmp(argv[index], "--read-command-byte") == 0) {
			options->readCommandByte = true;
			continue;
		}

		fprintf(stderr, "unknown option: %s\n", argv[index]);
		return false;
	}

	if (options->readDataIfReady && options->samples != 1) {
		fprintf(stderr, "--read-data-if-ready is limited to one sample\n");
		return false;
	}

	if (options->readCommandByte && options->samples != 1) {
		fprintf(stderr, "--read-command-byte is limited to one sample\n");
		return false;
	}

	int activeDataActions = 0;
	if (options->readDataIfReady)
		activeDataActions++;
	if (options->readCommandByte)
		activeDataActions++;

	if (activeDataActions > 1) {
		fprintf(stderr, "--read-data-if-ready and --read-command-byte must be "
			"run separately\n");
		return false;
	}

	return true;
}


static bool
ReadPort8(int fd, uint16_t port, uint8_t* value)
{
	PortIoArgs args = {};
	args.signature = kPokeSignature;
	args.port = port;
	args.size = 1;
	args.value = 0;

	if (ioctl(fd, kPokePortRead, &args, sizeof(args)) < 0) {
		fprintf(stderr, "poke read port 0x%04x failed: %s\n", port,
			strerror(errno));
		return false;
	}

	if (args.value > 0xff) {
		fprintf(stderr, "poke read port 0x%04x returned out-of-range value "
			"0x%08x\n", port, args.value);
		return false;
	}

	*value = static_cast<uint8_t>(args.value);
	return true;
}


static bool
WritePort8(int fd, uint16_t port, uint8_t value)
{
	PortIoArgs args = {};
	args.signature = kPokeSignature;
	args.port = port;
	args.size = 1;
	args.value = value;

	if (ioctl(fd, kPokePortWrite, &args, sizeof(args)) < 0) {
		fprintf(stderr, "poke write port 0x%04x failed: %s\n", port,
			strerror(errno));
		return false;
	}

	return true;
}


static bool
WaitForStatusClear(int fd, uint8_t mask, const char* name, int timeoutUsec)
{
	const int kPollDelayUsec = 100;
	int elapsedUsec = 0;

	while (elapsedUsec <= timeoutUsec) {
		uint8_t status = 0;

		if (!ReadPort8(fd, kPs2StatusPort, &status))
			return false;

		if ((status & mask) == 0)
			return true;

		usleep(kPollDelayUsec);
		elapsedUsec += kPollDelayUsec;
	}

	fprintf(stderr, "timeout waiting for %s to clear\n", name);
	return false;
}


static bool
WaitForStatusSet(int fd, uint8_t mask, const char* name, int timeoutUsec)
{
	const int kPollDelayUsec = 100;
	int elapsedUsec = 0;

	while (elapsedUsec <= timeoutUsec) {
		uint8_t status = 0;

		if (!ReadPort8(fd, kPs2StatusPort, &status))
			return false;

		if ((status & mask) != 0)
			return true;

		usleep(kPollDelayUsec);
		elapsedUsec += kPollDelayUsec;
	}

	fprintf(stderr, "timeout waiting for %s to set\n", name);
	return false;
}


static void
PrintFlag(const char* name, bool set)
{
	printf("  %-12s %s\n", name, set ? "set" : "clear");
}


static void
PrintDecodedStatus(const char* label, uint8_t status)
{
	if (label != NULL)
		printf("%s-status=0x%02x\n", label, status);
	else
		printf("status=0x%02x\n", status);

	PrintFlag("obf", (status & kPs2StatusOutputBufferFull) != 0);
	PrintFlag("ibf", (status & kPs2StatusInputBufferFull) != 0);
	PrintFlag("system", (status & kPs2StatusSystemFlag) != 0);
	PrintFlag("cmd/data", (status & kPs2StatusCommandData) != 0);
	PrintFlag("aux", (status & kPs2StatusAuxData) != 0);
	PrintFlag("timeout", (status & kPs2StatusTimeout) != 0);
	PrintFlag("parity", (status & kPs2StatusParity) != 0);

	if ((status & kPs2StatusOutputBufferFull) != 0) {
		printf("  data-port    ready, but left unread by this probe\n");
		printf("  source       %s\n",
			(status & kPs2StatusAuxData) != 0 ? "aux" : "keyboard");
	}
}


static void
PrintDecodedCommandByte(uint8_t commandByte)
{
	printf("command-byte=0x%02x\n", commandByte);
	PrintFlag("kbd-irq", (commandByte & kPs2CommandByteKeyboardInterrupt) != 0);
	PrintFlag("aux-irq", (commandByte & kPs2CommandByteAuxInterrupt) != 0);
	PrintFlag("system", (commandByte & kPs2CommandByteSystemFlag) != 0);
	PrintFlag("kbd-disabled",
		(commandByte & kPs2CommandByteKeyboardDisabled) != 0);
	PrintFlag("aux-disabled", (commandByte & kPs2CommandByteAuxDisabled) != 0);
	PrintFlag("translation",
		(commandByte & kPs2CommandByteTranslateScancodes) != 0);
}


static bool
ReadOnePendingDataByte(int fd, uint8_t beforeStatus)
{
	if ((beforeStatus & kPs2StatusOutputBufferFull) == 0) {
		printf("data-port-read=skipped output-buffer-empty\n");
		return true;
	}

	uint8_t data = 0;
	if (!ReadPort8(fd, kPs2DataPort, &data))
		return false;

	printf("data=0x%02x\n", data);
	printf("data-source=%s\n",
		(beforeStatus & kPs2StatusAuxData) != 0 ? "aux" : "keyboard");
	printf("data-had-error=%s\n",
		(beforeStatus & (kPs2StatusTimeout | kPs2StatusParity)) != 0
			? "yes" : "no");

	return true;
}


static bool
ReadCommandByte(int fd)
{
	uint8_t beforeStatus = 0;
	uint8_t commandByteStatus = 0;
	uint8_t commandByte = 0;
	uint8_t afterStatus = 0;

	if (!ReadPort8(fd, kPs2StatusPort, &beforeStatus))
		return false;

	PrintDecodedStatus("before", beforeStatus);

	if ((beforeStatus & kPs2StatusOutputBufferFull) != 0) {
		fprintf(stderr, "refusing command-byte read while output buffer is "
			"full; inspect or clear the pending byte first\n");
		return false;
	}

	if (!WaitForStatusClear(fd, kPs2StatusInputBufferFull, "input-buffer-full",
			500000)) {
		return false;
	}

	if (!WritePort8(fd, kPs2StatusPort, kPs2ControllerReadCommandByte))
		return false;

	if (!WaitForStatusSet(fd, kPs2StatusOutputBufferFull,
			"output-buffer-full", 500000)) {
		return false;
	}

	if (!ReadPort8(fd, kPs2StatusPort, &commandByteStatus))
		return false;

	if ((commandByteStatus & kPs2StatusAuxData) != 0) {
		fprintf(stderr, "refusing to consume command-byte response because "
			"status marks it as aux data: 0x%02x\n", commandByteStatus);
		return false;
	}

	if (!ReadPort8(fd, kPs2DataPort, &commandByte))
		return false;

	PrintDecodedStatus("response", commandByteStatus);
	PrintDecodedCommandByte(commandByte);

	if (!ReadPort8(fd, kPs2StatusPort, &afterStatus))
		return false;

	PrintDecodedStatus("after", afterStatus);
	return true;
}


static int
Run(const Options& options)
{
	int fd = open(options.pokeDevice, options.readCommandByte ? O_RDWR : O_RDONLY);
	if (fd < 0) {
		fprintf(stderr, "open %s failed: %s\n", options.pokeDevice,
			strerror(errno));
		return 1;
	}

	printf("poke=%s\n", options.pokeDevice);
	printf("ps2-status-port=0x%02x\n", kPs2StatusPort);
	printf("ps2-data-port=0x%02x %s\n", kPs2DataPort,
		options.readDataIfReady ? "read-if-ready" : "left-unread");
	printf("ps2-command-byte=%s\n",
		options.readCommandByte ? "read-only-requested" : "left-unread");

	if (options.readCommandByte) {
		int result = ReadCommandByte(fd) ? 0 : 1;
		close(fd);
		return result;
	}

	for (int sample = 0; sample < options.samples; sample++) {
		uint8_t status = 0;

		if (options.samples > 1)
			printf("sample=%d\n", sample + 1);

		if (!ReadPort8(fd, kPs2StatusPort, &status)) {
			close(fd);
			return 1;
		}

		PrintDecodedStatus(options.readDataIfReady ? "before" : NULL, status);

		if (options.readDataIfReady) {
			uint8_t afterStatus = 0;

			if (!ReadOnePendingDataByte(fd, status)) {
				close(fd);
				return 1;
			}

			if (!ReadPort8(fd, kPs2StatusPort, &afterStatus)) {
				close(fd);
				return 1;
			}

			PrintDecodedStatus("after", afterStatus);
		}

		if (sample + 1 < options.samples && options.delayUsec > 0)
			usleep(options.delayUsec);
	}

	close(fd);
	return 0;
}

} // namespace


int
main(int argc, char** argv)
{
	Options options;

	if (!ParseOptions(argc, argv, &options)) {
		PrintUsage(argv[0]);
		return 1;
	}

	return Run(options);
}

/* end of ps2_status_probe.cpp */
