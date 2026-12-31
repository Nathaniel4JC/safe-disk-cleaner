// SPDX-License-Identifier: MIT
#pragma once

namespace version {

extern const char* const kName;
// CMakeLists.txt reads the version from version.cpp.
extern const char* const kVersion;
extern const char* const kAuthor;
extern const char* const kWebsite;

const char* description();

} // namespace version
