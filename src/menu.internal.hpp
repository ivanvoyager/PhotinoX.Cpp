#pragma once

#include "native/menu.hpp"

#include <photinox/menu.hpp>

#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace photinox::detail
{
    // Access to the generation bookkeeping of a menu tree, which stays private to the model.
    class MenuAccess final
    {
    public:
        MenuAccess() = delete;

        [[nodiscard]] static std::int32_t Generation(const Menu& menu) noexcept;
        static void SetGeneration(const Menu& menu, std::int32_t generation);
    };

    // Throws when the tree is invalid, so a setter never leaves the previous menu half-replaced.
    void ValidateMenu(const Menu& menu);

    // Container roles are part of the menu structure; their state cannot change after application.
    void ThrowIfContainerRoleStateChange(const MenuItem& item);

    // Validates the tree and fills the flat native array. Identifiers are copied into Strings,
    // whose elements keep stable addresses, and CommandIds maps the assigned identifiers back
    // to the item identifiers reported by MenuItemInvoked.
    void SerializeMenu(const Menu& menu,
                       std::vector<native::MenuItemInitParams>& items,
                       std::deque<std::string>& strings,
                       std::unordered_map<std::int32_t, std::string>& commandIds);

    // Finds the command identifier assigned to the item with this identifier in the applied tree.
    [[nodiscard]] std::optional<std::int32_t> FindCommandId(
        const std::unordered_map<std::int32_t, std::string>& commandIds,
        std::string_view itemId) noexcept;
} // namespace photinox::detail
