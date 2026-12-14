#pragma once

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace photinox
{
    enum class MenuItemType : int
    {
        Command = 0,
        Separator = 1,
        Submenu = 2,
    };

    // Roles are executed by the platform and do not raise MenuItemInvoked.
    // Container roles mark a top-level submenu as the application, window or help menu.
    // OpenDevTools opens the platform developer tools and never closes them: WebView2 has no API
    // for that, so the role does not promise a toggle. It is created disabled on macOS.
    enum class MenuItemRole : int
    {
        None = 0,

        About = 1,
        Quit = 2,
        Hide = 3,
        HideOthers = 4,
        ShowAll = 5,
        BringAllToFront = 6,

        Undo = 7,
        Redo = 8,
        Cut = 9,
        Copy = 10,
        Paste = 11,
        Delete = 12,
        SelectAll = 13,
        MinimizeWindow = 14,
        CloseWindow = 15,
        ToggleFullScreen = 16,

        Reload = 17,
        OpenDevTools = 18,
        ZoomIn = 19,
        ZoomOut = 20,
        ResetZoom = 21,

        AppMenu = 100,
        WindowMenu = 101,
        HelpMenu = 102,
    };

    // Primary is Command on macOS and Control on Windows and Linux.
    enum class MenuShortcutModifiers : int
    {
        None = 0,
        Control = 1 << 0,
        Alt = 1 << 1,
        Shift = 1 << 2,
        Meta = 1 << 3,
        Primary = 1 << 4,
    };

    constexpr MenuShortcutModifiers operator|(MenuShortcutModifiers left, MenuShortcutModifiers right) noexcept
    {
        return static_cast<MenuShortcutModifiers>(static_cast<int>(left) | static_cast<int>(right));
    }

    constexpr bool HasModifier(MenuShortcutModifiers value, MenuShortcutModifiers flag) noexcept
    {
        return (static_cast<int>(value) & static_cast<int>(flag)) != 0;
    }

    // On macOS a shortcut may collide with the standard application menu: Command+H is Hide and
    // Command+Q is Quit, and AppKit clears the duplicate on the custom item.
    struct MenuShortcut final
    {
        std::string Key;
        MenuShortcutModifiers Modifiers = MenuShortcutModifiers::None;
    };

    // One node of a menu tree. Identifiers are unique within a tree and are reported by
    // Application::MenuItemInvoked for command items.
    class MenuItem final
    {
    public:
        static MenuItem Command(std::string id, std::string text, MenuItemRole role = MenuItemRole::None, std::optional<MenuShortcut> shortcut = std::nullopt);
        static MenuItem Submenu(std::string id, std::string text, MenuItemRole role = MenuItemRole::None);
        static MenuItem Separator();

        [[nodiscard]] const std::string& Id() const noexcept { return id_; }
        [[nodiscard]] const std::string& Text() const noexcept { return text_; }
        [[nodiscard]] MenuItemType Type() const noexcept { return type_; }
        [[nodiscard]] MenuItemRole Role() const noexcept { return role_; }

        [[nodiscard]] bool Enabled() const noexcept { return enabled_; }
        MenuItem& SetEnabled(bool enabled) noexcept
        {
            enabled_ = enabled;
            return *this;
        }

        [[nodiscard]] bool Checked() const noexcept { return checked_; }
        MenuItem& SetChecked(bool checked) noexcept
        {
            checked_ = checked;
            return *this;
        }

        [[nodiscard]] const std::optional<MenuShortcut>& Shortcut() const noexcept { return shortcut_; }
        MenuItem& SetShortcut(std::optional<MenuShortcut> shortcut)
        {
            shortcut_ = std::move(shortcut);
            return *this;
        }

        [[nodiscard]] const std::vector<MenuItem>& Items() const noexcept { return items_; }
        MenuItem& AddItem(MenuItem item);

    private:
        MenuItem(std::string id, std::string text, MenuItemType type, MenuItemRole role, std::optional<MenuShortcut> shortcut);

        std::string id_;
        std::string text_;
        MenuItemType type_ = MenuItemType::Command;
        MenuItemRole role_ = MenuItemRole::None;
        bool enabled_ = true;
        bool checked_ = false;
        std::optional<MenuShortcut> shortcut_;
        std::vector<MenuItem> items_;
    };

    // Top-level menu tree. The same tree can be assigned to the application and to a window.
    class Menu final
    {
    public:
        Menu& AddItem(MenuItem item);
        Menu& AddCommand(std::string id, std::string text, MenuItemRole role = MenuItemRole::None, std::optional<MenuShortcut> shortcut = std::nullopt);
        Menu& AddSubmenu(MenuItem submenu);
        Menu& AddSeparator();

        [[nodiscard]] const std::vector<MenuItem>& Items() const noexcept { return items_; }

        // Throws std::invalid_argument when the tree is structurally invalid, without touching
        // native state, so a tree can be checked before it is assigned. SetMainMenu and SetMenu
        // validate the same way before applying it.
        void Validate() const;

    private:
        std::vector<MenuItem> items_;
    };
} // namespace photinox
