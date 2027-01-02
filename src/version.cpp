// SPDX-License-Identifier: MIT
#include "version.h"

namespace version {

// CMakeLists.txt reads the version from this file.
// 2.0.0: native remake with the Cutefish Toolkit.
// 2.0.1: fixes finding the installed root helper.
const char* const kVersion = "2.0.1";

const char* const kName = "Safe Disk Cleaner";
const char* const kAuthor = "cyb3rl00m";
const char* const kWebsite = "https://github.com/Nathaniel4JC/safe-disk-cleaner";

const char* description()
{
    return "See where disk space is wasted and learn what is safe to delete";
}

} // namespace version
