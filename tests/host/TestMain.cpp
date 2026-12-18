/*
    Project: Haiku ChromeOS EC Port
    --------------------------------

    File: TestMain.cpp

    Purpose:

        Provide the entry point for the host-side ChromeOS EC test suite.

    Responsibilities:

        - invoke the local test registry
        - forward command-line filtering to the test framework

    This file intentionally does NOT contain:

        - test logic
        - production code
        - platform-specific setup
*/

#include "TestFramework.h"

int
main(int argc, char** argv)
{
	return CrosEcTest::RunAllTests(argc, argv);
}

/* end of TestMain.cpp */
