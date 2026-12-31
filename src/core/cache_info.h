// SPDX-License-Identifier: MIT
#pragma once

#include <map>
#include <set>
#include <string>
#include <vector>

#include "core/model.h"

namespace core {

struct KnownCache
{
    std::string label;
    std::string description;
    Risk risk = Risk::Caution;
    std::vector<std::string> processes;
};

// Plain-language descriptions of well-known folders inside ~/.cache.
const std::map<std::string, KnownCache>& knownCaches();
// Never offered from ~/.cache: thumbnails have their own smarter category.
const std::set<std::string>& skipInUserCache();
std::string unknownCacheDescription(const std::string& name);

} // namespace core
