#include <photinox/menu.hpp>

#include "menu.internal.hpp"
#include "native/library.hpp"

#include <array>
#include <stdexcept>
#include <unordered_set>

namespace
{
    constexpr std::int32_t MaxKnownRole = static_cast<std::int32_t>(photinox::MenuItemRole::HelpMenu);
    constexpr std::size_t RoleCount = static_cast<std::size_t>(MaxKnownRole) + 1;

    class RoleMetadataCache final
    {
    public:
        RoleMetadataCache()
        {
            std::array<std::int32_t, RoleCount> roles{};
            std::array<std::uint32_t, RoleCount> flags{};

            for (std::int32_t role = 0; role <= MaxKnownRole; ++role)
                roles[static_cast<std::size_t>(role)] = role;

            if (!photinox::native::Library::Instance().GetMenuItemRoleFlags(
                    roles.data(), static_cast<int>(roles.size()), flags.data()))
                throw std::runtime_error("Failed to query menu role metadata from the native library.");

            flags_ = flags;
        }

        [[nodiscard]] std::uint32_t Flags(const std::int32_t role) const noexcept
        {
            return flags_[static_cast<std::size_t>(role)];
        }

    private:
        std::array<std::uint32_t, RoleCount> flags_{};
    };

    const RoleMetadataCache& GetRoleMetadataCache()
    {
        static const RoleMetadataCache cache;
        return cache;
    }

    bool HasRoleFlag(const std::int32_t role, const photinox::native::MenuItemRoleFlags flag)
    {
        if (role < 0)
            return false;

        std::uint32_t flags = 0;

        if (role <= MaxKnownRole)
        {
            flags = GetRoleMetadataCache().Flags(role);
        }
        else if (!photinox::native::Library::Instance().GetMenuItemRoleFlags(&role, 1, &flags))
        {
            return false;
        }

        return (flags & static_cast<std::uint32_t>(flag)) != 0;
    }
}

namespace photinox
{
    bool IsRoleKnown(const MenuItemRole role)
    {
        return HasRoleFlag(static_cast<std::int32_t>(role), native::MenuItemRoleFlags::Known);
    }

    bool IsRoleSupported(const MenuItemRole role)
    {
        return HasRoleFlag(static_cast<std::int32_t>(role), native::MenuItemRoleFlags::Supported);
    }

    bool IsRoleContainer(const MenuItemRole role)
    {
        return HasRoleFlag(static_cast<std::int32_t>(role), native::MenuItemRoleFlags::Container);
    }

    bool IsRoleFramework(const MenuItemRole role)
    {
        return HasRoleFlag(static_cast<std::int32_t>(role), native::MenuItemRoleFlags::Framework);
    }

    void Menu::Validate() const
    {
        detail::ValidateMenu(*this);
    }

    const MenuItem* Menu::FindItem(const std::string& id) const noexcept
    {
        return FindItem(items_, id);
    }

    const MenuItem* Menu::FindItem(const std::vector<MenuItem>& items, const std::string& id) noexcept
    {
        if (id.empty())
            return nullptr;

        for (const MenuItem& item : items)
        {
            if (item.Id() == id)
                return &item;

            if (const MenuItem* nested = FindItem(item.items_, id))
                return nested;
        }

        return nullptr;
    }

    MenuItem* Menu::FindItemMutable(const std::string& id) noexcept
    {
        return FindItemMutable(items_, id);
    }

    MenuItem* Menu::FindItemMutable(std::vector<MenuItem>& items, const std::string& id) noexcept
    {
        if (id.empty())
            return nullptr;

        for (MenuItem& item : items)
        {
            if (item.Id() == id)
                return &item;

            if (MenuItem* nested = FindItemMutable(item.items_, id))
                return nested;
        }

        return nullptr;
    }

    MenuItem::MenuItem(std::string id, std::string text, MenuItemType type, MenuItemRole role, std::optional<MenuShortcut> shortcut)
        : id_(std::move(id)), text_(std::move(text)), type_(type), role_(role), shortcut_(std::move(shortcut))
    {
    }

    MenuItem MenuItem::Command(std::string id, std::string text, MenuItemRole role, std::optional<MenuShortcut> shortcut)
    {
        if (id.empty())
            throw std::invalid_argument("Every menu item except a separator requires an identifier.");

        if (text.empty())
            throw std::invalid_argument("Every menu item except a separator requires a title.");

        return MenuItem(std::move(id), std::move(text), MenuItemType::Command, role, std::move(shortcut));
    }

    MenuItem MenuItem::Submenu(std::string id, std::string text, MenuItemRole role)
    {
        if (id.empty())
            throw std::invalid_argument("Every menu item except a separator requires an identifier.");

        if (text.empty())
            throw std::invalid_argument("Every menu item except a separator requires a title.");

        return MenuItem(std::move(id), std::move(text), MenuItemType::Submenu, role, std::nullopt);
    }

    MenuItem MenuItem::Separator()
    {
        return MenuItem({}, {}, MenuItemType::Separator, MenuItemRole::None, std::nullopt);
    }

    MenuItem& MenuItem::AddItem(MenuItem item)
    {
        if (type_ != MenuItemType::Submenu)
            throw std::logic_error("Only a submenu can contain items.");

        items_.push_back(std::move(item));
        return *this;
    }

    MenuItem& MenuItem::AddCommand(std::string id, std::string text, MenuItemRole role, std::optional<MenuShortcut> shortcut)
    {
        return AddItem(MenuItem::Command(std::move(id), std::move(text), role, std::move(shortcut)));
    }

    MenuItem& MenuItem::AddSubmenu(MenuItem submenu)
    {
        if (submenu.Type() != MenuItemType::Submenu)
            throw std::invalid_argument("Only a submenu can be added as a submenu.");

        return AddItem(std::move(submenu));
    }

    MenuItem& MenuItem::AddSeparator()
    {
        return AddItem(MenuItem::Separator());
    }

    MenuItem& MenuItem::AddRange(std::span<const MenuItem> items)
    {
        for (const MenuItem& item : items)
            AddItem(item);

        return *this;
    }

    Menu& Menu::AddItem(MenuItem item)
    {
        items_.push_back(std::move(item));
        generation_ = 0;
        return *this;
    }

    Menu& Menu::AddCommand(std::string id, std::string text, MenuItemRole role, std::optional<MenuShortcut> shortcut)
    {
        items_.push_back(MenuItem::Command(std::move(id), std::move(text), role, std::move(shortcut)));
        generation_ = 0;
        return *this;
    }

    Menu& Menu::AddSubmenu(MenuItem submenu)
    {
        if (submenu.Type() != MenuItemType::Submenu)
            throw std::invalid_argument("Only a submenu can be added as a submenu.");

        items_.push_back(std::move(submenu));
        generation_ = 0;
        return *this;
    }

    Menu& Menu::AddSeparator()
    {
        items_.push_back(MenuItem::Separator());
        generation_ = 0;
        return *this;
    }

    Menu& Menu::AddRange(std::span<const MenuItem> items)
    {
        for (const MenuItem& item : items)
            AddItem(item);

        return *this;
    }
} // namespace photinox
