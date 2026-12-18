/*
    Project: Haiku ChromeOS EC Port
    --------------------------------

    File: MockCrosEcLpcTransport.h

    Purpose:

        Expose deterministic matrix input for the real driver's poll thread.

    Responsibilities:

        - reset the mock EC between driver lifetimes
        - update a small, valid matrix under the mock transport lock

    This file intentionally does NOT contain:

        - a duplicate transport class declaration or port access
*/

#ifndef HAIKU_CROS_EC_MOCK_TRANSPORT_H
#define HAIKU_CROS_EC_MOCK_TRANSPORT_H

#include "HaikuTestKernel.h"

namespace HaikuTest {

void ResetTransport();
void SetMatrix(uint8 first_column, uint8 second_column = 0);

} /* namespace HaikuTest */

#endif /* HAIKU_CROS_EC_MOCK_TRANSPORT_H */

/* end of MockCrosEcLpcTransport.h */
