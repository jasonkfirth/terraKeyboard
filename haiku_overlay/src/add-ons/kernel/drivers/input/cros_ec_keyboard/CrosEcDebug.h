/*
    Project: Haiku ChromeOS EC Port
    --------------------------------

    File: CrosEcDebug.h

    Purpose:

        Keep kernel driver diagnostics and optional EC protocol tracing in
        one place.

    Responsibilities:

        - provide a consistent driver prefix for kernel log messages
        - keep per-command protocol tracing disabled in normal builds
        - retain compiler format checking when tracing is disabled

    This file intentionally does NOT contain:

        - transport state
        - event queue handling
        - runtime logging configuration
*/

#ifndef HAIKU_CROS_EC_DEBUG_H
#define HAIKU_CROS_EC_DEBUG_H

#include <KernelExport.h>

/*
    An empty MKBP FIFO is expected during polling. Enable this only for
    protocol diagnosis; otherwise every idle poll can add a syslog line.
    Disabled trace arguments are never evaluated.
*/
#ifndef HAIKU_CROS_EC_TRACE_PROTOCOL
#	define HAIKU_CROS_EC_TRACE_PROTOCOL 0
#endif

#define CROS_EC_LOG(...) \
	do { \
		dprintf("cros_ec_keyboard: " __VA_ARGS__); \
	} while (0)

#define CROS_EC_TRACE(...) \
	do { \
		if (HAIKU_CROS_EC_TRACE_PROTOCOL) \
			CROS_EC_LOG(__VA_ARGS__); \
	} while (0)

#endif /* HAIKU_CROS_EC_DEBUG_H */

/* end of CrosEcDebug.h */
