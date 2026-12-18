/*
    Project: Haiku ChromeOS EC Port
    --------------------------------

    File: TestFramework.h

    Purpose:

        Provide a tiny self-contained test framework for host-side validation
        of the portable ChromeOS EC code.

    Responsibilities:

        - register test cases without external dependencies
        - provide assertion helpers with readable failure messages
        - run all tests or a selected subset from the command line

    This file intentionally does NOT contain:

        - platform-specific driver tests
        - mocking of Haiku kernel APIs
        - benchmark code
*/

#ifndef HAIKU_CROS_EC_TEST_FRAMEWORK_H
#define HAIKU_CROS_EC_TEST_FRAMEWORK_H

#include <cstring>
#include <exception>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace CrosEcTest {

/* ------------------------------------------------------------------------- */
/* Failure reporting                                                         */
/* ------------------------------------------------------------------------- */

class Failure : public std::exception {
public:
	explicit Failure(const std::string& message)
		:
		fMessage(message)
	{
	}

	const char* what() const noexcept override
	{
		return fMessage.c_str();
	}

private:
	std::string fMessage;
};

/* ------------------------------------------------------------------------- */
/* Test registry                                                             */
/* ------------------------------------------------------------------------- */

struct TestCase {
	const char* name;
	void (*function)();
};


inline std::vector<TestCase>&
Registry()
{
	static std::vector<TestCase> registry;
	return registry;
}


class Registrar {
public:
	Registrar(const char* name, void (*function)())
	{
		TestCase test_case;
		test_case.name = name;
		test_case.function = function;
		Registry().push_back(test_case);
	}
};

/* ------------------------------------------------------------------------- */
/* Assertion helpers                                                         */
/* ------------------------------------------------------------------------- */

template<typename Type>
inline std::string
ToString(const Type& value)
{
	std::ostringstream stream;
	stream << value;
	return stream.str();
}


template<typename LeftType, typename RightType>
inline void
AssertEqual(const LeftType& left, const RightType& right, const char* left_text,
	const char* right_text, const char* file, int line)
{
	if (!(left == right)) {
		std::ostringstream stream;
		stream << file << ":" << line << ": expected " << left_text
			<< " == " << right_text << ", got " << ToString(left)
			<< " and " << ToString(right);
		throw Failure(stream.str());
	}
}


template<typename LeftType, typename RightType>
inline void
AssertNotEqual(const LeftType& left, const RightType& right,
	const char* left_text, const char* right_text, const char* file, int line)
{
	if (!(left != right)) {
		std::ostringstream stream;
		stream << file << ":" << line << ": expected " << left_text
			<< " != " << right_text << ", both were " << ToString(left);
		throw Failure(stream.str());
	}
}


inline void
AssertTrue(bool condition, const char* expression, const char* file, int line)
{
	if (!condition) {
		std::ostringstream stream;
		stream << file << ":" << line << ": assertion failed: "
			<< expression;
		throw Failure(stream.str());
	}
}

/* ------------------------------------------------------------------------- */
/* Test runner                                                               */
/* ------------------------------------------------------------------------- */

inline bool
ArgumentEquals(int argc, char** argv, int index, const char* value)
{
	if (argv == nullptr || value == nullptr)
		return false;

	if (index < 0 || index >= argc)
		return false;

	if (argv[index] == nullptr)
		return false;

	return std::strcmp(argv[index], value) == 0;
}


inline bool
ShouldRunTest(const char* name, int argc, char** argv)
{
	if (argc <= 1)
		return true;

	for (int index = 1; index < argc; index++) {
		if (ArgumentEquals(argc, argv, index, "--list"))
			return false;

		if (ArgumentEquals(argc, argv, index, name))
			return true;
	}

	return false;
}


inline int
RunAllTests(int argc, char** argv)
{
	if (ArgumentEquals(argc, argv, 1, "--list")) {
		for (size_t index = 0; index < Registry().size(); index++)
			std::cout << Registry()[index].name << std::endl;
		return 0;
	}

	int passed = 0;
	int failed = 0;

	for (size_t index = 0; index < Registry().size(); index++) {
		const TestCase& test_case = Registry()[index];
		if (!ShouldRunTest(test_case.name, argc, argv))
			continue;

		try {
			test_case.function();
			std::cout << "[PASS] " << test_case.name << std::endl;
			passed++;
		} catch (const std::exception& exception) {
			std::cout << "[FAIL] " << test_case.name << std::endl;
			std::cout << "       " << exception.what() << std::endl;
			failed++;
		}
	}

	std::cout << "[SUMMARY] passed=" << passed
		<< " failed=" << failed << std::endl;
	return failed == 0 ? 0 : 1;
}

} /* namespace CrosEcTest */

#define TEST_CASE(name) \
	static void name(); \
	static ::CrosEcTest::Registrar sRegistrar_##name(#name, &name); \
	static void name()

#define TEST_ASSERT(expression) \
	::CrosEcTest::AssertTrue((expression), #expression, __FILE__, __LINE__)

#define TEST_ASSERT_EQ(left, right) \
	::CrosEcTest::AssertEqual((left), (right), #left, #right, __FILE__, __LINE__)

#define TEST_ASSERT_NE(left, right) \
	::CrosEcTest::AssertNotEqual((left), (right), #left, #right, __FILE__, __LINE__)

#endif /* HAIKU_CROS_EC_TEST_FRAMEWORK_H */

/* end of TestFramework.h */
