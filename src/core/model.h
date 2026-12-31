// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "base/json.h"

namespace core {

enum class Risk {
    Safe,
    Caution,
    Review,
};

const char* riskLabel(Risk risk);
const char* riskMeaning(Risk risk);
int riskRank(Risk risk);

struct Explanation
{
    std::string what;
    std::string why;
    std::string safe;
    std::string how;
    std::string tip;
};

struct Choice
{
    std::string label;
    std::string value;
    uint64_t size = 0;
};

enum class ActionKind {
    None,
    // An operation for the privileged helper (JSON object in `op`).
    Root,
    // Delete files or folders inside `base` as the user.
    UserDelete,
    // Uninstall personal Flatpak runtimes as the user.
    FlatpakUser,
};

struct Action
{
    ActionKind kind = ActionKind::None;
    cutefish::base::json::Value op;
    // root action: field whose list is merged between selected items
    // ("packages", "paths", "refs"), or empty.
    std::string merge;
    std::string base;
    std::vector<std::string> paths;
    std::vector<std::string> refs;
};

struct Item
{
    std::string id;
    std::string title;
    std::string subtitle;
    uint64_t size = 0;
    Risk risk = Risk::Safe;
    bool selectedByDefault = false;
    Action action;
    std::string note;
    bool blocked = false;
    std::vector<Choice> choices;
    int defaultChoice = 0;

    uint64_t chosenSize(int choice) const
    {
        if (choices.empty())
            return size;
        if (choice < 0 || size_t(choice) >= choices.size())
            choice = defaultChoice;
        return choices[size_t(choice)].size;
    }
};

// A "stop it from growing" option that takes effect immediately when applied.
struct Setting
{
    std::string id;
    std::string title;
    std::string subtitle;
    std::vector<std::pair<std::string, std::string>> choices; // (label, value)
    std::string current;
    std::string op;
    std::string param;
};

struct Category
{
    std::string id;
    std::string title;
    std::string icon;
    Risk risk = Risk::Safe;
    Explanation explanation;
    std::vector<Item> items;
    bool available = true;
    std::string unavailableReason;
    std::vector<std::string> warnings;
    std::vector<std::string> info;
    std::vector<Setting> settings;
    bool needsAdmin = false;
    bool sizeIsEstimate = false;
    int hiddenSmall = 0;
    std::string error;

    uint64_t total() const
    {
        uint64_t sum = 0;
        for (const Item& item : items)
            sum += item.chosenSize(item.defaultChoice);
        return sum;
    }
};

} // namespace core
