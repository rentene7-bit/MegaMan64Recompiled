#ifndef MM64R_TEST_TALLY_HPP
#define MM64R_TEST_TALLY_HPP

#include <iostream>
#include <string>

inline int& test_checks() {
    static int count = 0;
    return count;
}

inline int& test_fails() {
    static int count = 0;
    return count;
}

inline void test_tally(bool ok, const std::string& message) {
    test_checks() += 1;
    if (!ok) {
        test_fails() += 1;
        std::cerr << "FAIL " << message << "\n";
    }
}

#endif
