#include "gui/core/runtime/rf_mode_utils.h"

extern "C" {
#include "bdssim.h"
}

#include <cassert>
#include <cmath>
#include <iostream>

static bool near(double actual, double expected)
{
    return std::fabs(actual - expected) < 0.5;
}

int main()
{
    const double requested = 25.0e6;
    assert(near(clamp_fs_to_mode_minimum_hz(requested, SIG_MODE_GPS), requested));
    assert(near(clamp_fs_to_mode_minimum_hz(requested, SIG_MODE_BDS), requested));
    assert(near(clamp_fs_to_mode_minimum_hz(requested, SIG_MODE_MIXED), requested));

    assert(near(clamp_fs_to_mode_minimum_hz(1.0e6, SIG_MODE_GPS), 2.6e6));
    assert(near(clamp_fs_to_mode_minimum_hz(1.0e6, SIG_MODE_BDS), 5.2e6));
    assert(near(clamp_fs_to_mode_minimum_hz(1.0e6, SIG_MODE_MIXED), 20.8e6));

    std::cout << "rf_mode_utils_test: PASS\n";
    return 0;
}
