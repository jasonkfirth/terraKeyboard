/*
    Project: Haiku ChromeOS EC Port
    --------------------------------

    File: arch/x86/arch_cpuasm.h

    Purpose:

        Replace x86 port instructions with the LPC simulator's byte functions.

    Responsibilities:

        - route production transport reads and writes through test state
        - retain the transport's 16-bit port address and byte data types

    This file intentionally does NOT contain:

        - real kernel services
        - Haiku binary compatibility
*/

#ifndef HAIKU_CROS_EC_TEST_ARCH_CPUASM_H
#define HAIKU_CROS_EC_TEST_ARCH_CPUASM_H

#ifndef HAIKU_CROS_EC_TRANSPORT_TEST
#	error Transport test stubs must not be used in a driver build.
#endif

#include <stdint.h>

uint8_t in8(uint16_t address);
void out8(uint8_t value, uint16_t address);

#endif /* HAIKU_CROS_EC_TEST_ARCH_CPUASM_H */

/* end of arch/x86/arch_cpuasm.h */
