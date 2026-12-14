#pragma once

#include "native/menu.hpp"

#include <photinox/menu.hpp>

#include <deque>
#include <string>
#include <unordered_map>
#include <vector>

namespace photinox::detail
{
    // Throws when the tree is invalid, so a setter never leaves the previous menu half-replaced.
    void ValidateMenu(const Menu& menu);

    // Validates the tree and fills the flat native array. Identifiers are copied into Strings,
    // whose elements keep stable addresses, and CommandIds maps the assigned identifiers back
    // to the item identifiers reported by MenuItemInvoked.
    void SerializeMenu(const Menu& menu,
                       std::vector<native::MenuItemInitParams>& items,
                       std::deque<std::string>& strings,
                       std::unordered_map<std::int32_t, std::string>& commandIds);
} // namespace photinox::detail
