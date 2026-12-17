#include "menu.internal.hpp"

#include <atomic>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <unordered_set>

namespace photinox::detail
{
    namespace
    {
        bool IsBlank(const std::string& value) noexcept
        {
            for (const char character : value)
            {
                if (!std::isspace(static_cast<unsigned char>(character)))
                    return false;
            }

            return true;
        }

        constexpr std::int32_t MaxCommandsPerMenu = 4095;
        constexpr std::int32_t GenerationCount = 15;

        std::atomic<std::int32_t> g_nextGeneration{0};

        // Hands out the next tree generation in the cyclic range 1..15. One counter for the whole
        // process keeps the command identifiers of different trees apart under one application.
        std::int32_t NextGeneration() noexcept
        {
            std::int32_t current = g_nextGeneration.load(std::memory_order_relaxed);
            for (;;)
            {
                const std::int32_t next = current >= GenerationCount ? 1 : current + 1;
                if (g_nextGeneration.compare_exchange_weak(current, next, std::memory_order_relaxed))
                    return next;
            }
        }

        // The whole tree is validated before a single native field is filled, so an invalid menu
        // never reaches the platform. Null targets mean validation only: the tree is walked with
        // the same checks, but no strings are copied and no native items are produced.
        class Serializer final
        {
        public:
            Serializer(std::vector<native::MenuItemInitParams>* items,
                       std::deque<std::string>* strings,
                       std::unordered_map<std::int32_t, std::string>* commandIds,
                       std::int32_t generation) noexcept
                : items_(items), strings_(strings), commandIds_(commandIds), generation_(generation)
            {
            }

            void AddItems(const std::vector<MenuItem>& items, std::int32_t parentIndex)
            {
                for (const MenuItem& item : items)
                {
                    const std::int32_t nodeIndex = nodeCount_++;

                    if (item.Type() == MenuItemType::Separator)
                    {
                        if (item.Role() != MenuItemRole::None)
                            throw std::invalid_argument("A separator cannot have a role.");

                        if (item.Shortcut())
                            throw std::invalid_argument("A separator cannot have a shortcut.");

                        Emit(item, parentIndex, 0);
                        continue;
                    }

                    if (IsBlank(item.Id()))
                        throw std::invalid_argument("Every menu item except a separator requires an identifier.");

                    if (!identifiers_.insert(item.Id()).second)
                        throw std::invalid_argument("The menu item identifier '" + item.Id() + "' is used more than once.");

                    if (IsBlank(item.Text()))
                        throw std::invalid_argument("The menu item '" + item.Id() + "' requires a title.");

                    if (photinox::IsRoleContainer(item.Role()))
                    {
                        if (item.Type() != MenuItemType::Submenu || parentIndex != -1)
                            throw std::invalid_argument("The container role of '" + item.Id() + "' requires a top-level submenu.");
                    }
                    else if (item.Type() == MenuItemType::Submenu)
                    {
                        if (item.Shortcut())
                            throw std::invalid_argument("The submenu '" + item.Id() + "' cannot have a shortcut.");
                    }
                    else if (item.Shortcut() && IsBlank(item.Shortcut()->Key))
                    {
                        throw std::invalid_argument("The shortcut of '" + item.Id() + "' requires a key.");
                    }

                    if (commandIdCount_ >= MaxCommandsPerMenu)
                        throw std::invalid_argument("The menu contains too many items.");

                    const auto index = ++commandIdCount_;
                    const auto commandId = (generation_ << 12) | index;
                    if (commandIds_)
                        commandIds_->emplace(commandId, item.Id());

                    Emit(item, parentIndex, commandId);

                    if (!item.Items().empty())
                        AddItems(item.Items(), nodeIndex);
                }
            }

        private:
            void Emit(const MenuItem& item, std::int32_t parentIndex, std::int32_t commandId)
            {
                if (items_)
                    items_->push_back(Create(item, parentIndex, commandId));
            }

            [[nodiscard]] native::MenuItemInitParams Create(const MenuItem& item, std::int32_t parentIndex, std::int32_t commandId)
            {
                const bool separator = item.Type() == MenuItemType::Separator;
                const std::optional<MenuShortcut>& shortcut = item.Shortcut();

                native::MenuItemInitParams parameters;
                parameters.Size = static_cast<std::int32_t>(sizeof(native::MenuItemInitParams));
                parameters.AbiVersion = native::MenuItemInitParams::NativeAbiVersion;
                parameters.CommandId = commandId;
                parameters.ParentIndex = parentIndex;
                parameters.Id = separator ? nullptr : Copy(item.Id());
                parameters.Text = separator ? nullptr : Copy(item.Text());
                parameters.ShortcutKey = shortcut ? Copy(shortcut->Key) : nullptr;
                parameters.ShortcutModifiers = shortcut ? static_cast<std::int32_t>(shortcut->Modifiers) : 0;
                parameters.Type = static_cast<native::MenuItemType>(item.Type());
                parameters.Role = static_cast<std::int32_t>(item.Role());
                parameters.Enabled = item.Enabled();
                parameters.Checked = item.Checked();
                return parameters;
            }

            // The deque keeps every copied string in place, so the pointers stay valid while the
            // flat array is handed to the native layer.
            [[nodiscard]] const char* Copy(const std::string& value)
            {
                strings_->push_back(value);
                return strings_->back().c_str();
            }

            std::vector<native::MenuItemInitParams>* items_;
            std::deque<std::string>* strings_;
            std::unordered_map<std::int32_t, std::string>* commandIds_;
            std::unordered_set<std::string> identifiers_;
            std::int32_t generation_;
            std::int32_t commandIdCount_ = 0;
            std::int32_t nodeCount_ = 0;
        };
    } // namespace

    std::int32_t MenuAccess::Generation(const Menu& menu) noexcept
    {
        return menu.generation_;
    }

    void MenuAccess::SetGeneration(const Menu& menu, std::int32_t generation)
    {
        if (generation < 1 || generation > GenerationCount)
            throw std::invalid_argument("Generation must be in 1..15.");

        if (menu.generation_ != 0)
            throw std::logic_error("Generation is assigned once, at the first application.");

        menu.generation_ = generation;
    }

    void ValidateMenu(const Menu& menu)
    {
        Serializer serializer(nullptr, nullptr, nullptr, 0);
        serializer.AddItems(menu.Items(), -1);
    }

    void ThrowIfContainerRoleStateChange(const MenuItem& item)
    {
        if (IsRoleContainer(item.Role()))
            throw std::logic_error("The state of the container role '" + item.Id() + "' cannot be changed.");
    }

    void SerializeMenu(const Menu& menu,
                       std::vector<native::MenuItemInitParams>& items,
                       std::deque<std::string>& strings,
                       std::unordered_map<std::int32_t, std::string>& commandIds)
    {
        std::int32_t generation = MenuAccess::Generation(menu);
        if (generation == 0)
        {
            generation = NextGeneration();
            MenuAccess::SetGeneration(menu, generation);
        }

        Serializer serializer(&items, &strings, &commandIds, generation);
        serializer.AddItems(menu.Items(), -1);
    }

    std::optional<std::int32_t> FindCommandId(const std::unordered_map<std::int32_t, std::string>& commandIds,
                                              std::string_view itemId) noexcept
    {
        for (const auto& [commandId, id] : commandIds)
        {
            if (id == itemId)
                return commandId;
        }

        return std::nullopt;
    }
} // namespace photinox::detail
