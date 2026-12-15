#pragma once

#include "callbacks.hpp"

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace photinox::native
{
    enum class MenuItemType : std::int32_t
    {
        Command = 0,
        Separator = 1,
        Submenu = 2,
    };

    enum class MenuItemRoleFlags : std::uint32_t
    {
        None = 0,
        Known = 1u << 0,
        Supported = 1u << 1,
        Container = 1u << 2,
        Framework = 1u << 3,
    };

    struct MenuItemInitParams final
    {
        static constexpr std::int32_t NativeAbiVersion = 1;

        std::int32_t Size = 0;
        std::int32_t AbiVersion = 0;
        std::int32_t CommandId = 0;
        std::int32_t ParentIndex = -1;
        const char* Id = nullptr;
        const char* Text = nullptr;
        const char* ShortcutKey = nullptr;
        std::int32_t ShortcutModifiers = 0;
        MenuItemType Type = MenuItemType::Command;
        std::int32_t Role = 0;
        bool Enabled = true;
        bool Checked = false;
    };

    static_assert(sizeof(MenuItemInitParams) == 56, "MenuItemInitParams layout changed in the native ABI.");

    // Same order as the native contract: command id, then the window that reported it (nullptr
    // for the main menu), then the subscription state. The state is what
    // Library::SetMenuItemInvokedCallback passes to the export and gets back as the
    // last argument of every invocation.
    using MenuItemInvokedCallback = void (*)(std::int32_t commandId, void* windowState, void* state);
} // namespace photinox::native
