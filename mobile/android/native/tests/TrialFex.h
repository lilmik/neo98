// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// Only the Android benchmark worker reads these totals, between guest runs.
// A sample includes processors retired by an earlier Windows process.
namespace X86 {
struct TrialFex {
    unsigned long long compiles = 0, compileNs = 0, clears = 0;
    unsigned long long faults = 0, emulations = 0, drops = 0;
};
TrialFex ReadAndroidFexTrial();
}
