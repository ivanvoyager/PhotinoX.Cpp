#include <photinox/menu.hpp>

#include "menu.internal.hpp"

#include <stdexcept>
#include <unordered_set>

namespace photinox
{
    void Menu::Validate() const
    {
        detail::ValidateMenu(*this);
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

    Menu& Menu::AddItem(MenuItem item)
    {
        items_.push_back(std::move(item));
        return *this;
    }

    Menu& Menu::AddCommand(std::string id, std::string text, MenuItemRole role, std::optional<MenuShortcut> shortcut)
    {
        items_.push_back(MenuItem::Command(std::move(id), std::move(text), role, std::move(shortcut)));
        return *this;
    }

    Menu& Menu::AddSubmenu(MenuItem submenu)
    {
        if (submenu.Type() != MenuItemType::Submenu)
            throw std::invalid_argument("Only a submenu can be added as a submenu.");

        items_.push_back(std::move(submenu));
        return *this;
    }

    Menu& Menu::AddSeparator()
    {
        items_.push_back(MenuItem::Separator());
        return *this;
    }
} // namespace photinox
