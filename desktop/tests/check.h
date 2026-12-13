// A test is a main() that prints one line per check and returns report().
#pragma once

#include <iostream>
#include <sstream>
#include <string>

namespace check {

inline int failures = 0;

template <class T>
std::string show(const T& value) {
    std::ostringstream out;
    out << std::boolalpha << value;
    return out.str();
}

template <class A, class B>
void eq(const std::string& label, const A& expected, const B& actual) {
    const std::string want = show(expected), got = show(actual);
    if (want == got) {
        std::cout << "ok   " << label << " = " << got << "\n";
    } else {
        std::cout << "FAIL " << label << ": expected <" << want << "> but was <" << got << ">\n";
        failures++;
    }
}

inline void fail(const std::string& message) {
    std::cout << "FAIL " << message << "\n";
    failures++;
}

inline int report() {
    std::cout << (failures == 0 ? "ALL CHECKS PASSED" : std::to_string(failures) + " CHECK(S) FAILED") << "\n";
    return failures == 0 ? 0 : 1;
}

}  // namespace check
