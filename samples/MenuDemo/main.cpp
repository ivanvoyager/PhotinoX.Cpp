#include <photinox/photinox.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <exception>
#include <iostream>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

using namespace photinox;
using Json = nlohmann::json;

namespace
{
    constexpr std::string_view NewWindowId = "new-window";
    constexpr std::string_view NewWindowOwnMenuId = "new-window-own-menu";
    constexpr std::string_view CloseChildId = "close-child-window";
    constexpr std::string_view DetailsPanelId = "details-panel";
    constexpr std::string_view SayHelloId = "say-hello";
    constexpr std::string_view DemoInfoId = "demo-info";
    constexpr std::string_view OwnSayHelloId = "own-say-hello";

    std::string RoleText(std::string text, MenuItemRole role)
    {
        if (IsRoleSupported(role))
            return text;

        text += " (Unsupported)";
        return text;
    }

    class MenuDemoController final
    {
    public:
        MenuDemoController(Application& application, Window& mainWindow)
            : application_(application)
            , mainWindow_(mainWindow)
        {
        }

        void Initialize()
        {
            application_.SetMainMenu(BuildApplicationMenu());
            application_.RegisterMenuItemInvokedHandler(
                [this](const MenuItemInvokedEventArgs& args)
                {
                    OnMenuItemInvoked(args);
                });

            ConfigureWindow(mainWindow_, 1, true, false, "PhotinoX Menu Demo — Main");
        }

    private:
        struct ChildWindow final
        {
            ChildWindow(Application& application, Window* parent, int windowId, bool ownMenu)
                : window(application, parent)
                , id(windowId)
                , hasOwnMenu(ownMenu)
            {
            }

            Window window;
            int id;
            bool hasOwnMenu;
        };

        static Menu BuildApplicationMenu()
        {
            constexpr auto primary = MenuShortcutModifiers::Primary;
            constexpr auto shift = MenuShortcutModifiers::Shift;

            MenuItem file = MenuItem::Submenu("file", "File");
            file.AddItem(MenuItem::Command(
                std::string(NewWindowId),
                "New Window",
                MenuItemRole::None,
                MenuShortcut{"N", primary}));
            file.AddItem(MenuItem::Command(
                std::string(NewWindowOwnMenuId),
                "New Window with Own Menu",
                MenuItemRole::None,
                MenuShortcut{"N", primary | shift}));
            file.AddItem(MenuItem::Separator());
            file.AddItem(MenuItem::Command(
                std::string(SayHelloId),
                "Say hello",
                MenuItemRole::None,
                MenuShortcut{"H", primary | shift}));
            file.AddItem(MenuItem::Separator());
            file.AddItem(MenuItem::Command("quit", "Quit", MenuItemRole::Quit));

            MenuItem edit = MenuItem::Submenu("edit", "Edit");
            edit.AddItem(MenuItem::Command("edit-undo", RoleText("Undo", MenuItemRole::Undo), MenuItemRole::Undo));
            edit.AddItem(MenuItem::Command("edit-redo", RoleText("Redo", MenuItemRole::Redo), MenuItemRole::Redo));
            edit.AddItem(MenuItem::Separator());
            edit.AddItem(MenuItem::Command("edit-cut", RoleText("Cut", MenuItemRole::Cut), MenuItemRole::Cut));
            edit.AddItem(MenuItem::Command("edit-copy", RoleText("Copy", MenuItemRole::Copy), MenuItemRole::Copy));
            edit.AddItem(MenuItem::Command("edit-paste", RoleText("Paste", MenuItemRole::Paste), MenuItemRole::Paste));
            edit.AddItem(MenuItem::Command("edit-delete", RoleText("Delete", MenuItemRole::Delete), MenuItemRole::Delete));
            edit.AddItem(MenuItem::Command("edit-select-all", RoleText("Select All", MenuItemRole::SelectAll), MenuItemRole::SelectAll));

            MenuItem view = MenuItem::Submenu("view", "View");
            view.AddItem(MenuItem::Command("reload", "Reload", MenuItemRole::Reload));
            view.AddItem(MenuItem::Command("dev-tools", RoleText("Open DevTools", MenuItemRole::OpenDevTools), MenuItemRole::OpenDevTools));
            view.AddItem(MenuItem::Separator());
            view.AddItem(MenuItem::Command("zoom-in", "Zoom In", MenuItemRole::ZoomIn));
            view.AddItem(MenuItem::Command("zoom-out", "Zoom Out", MenuItemRole::ZoomOut));
            view.AddItem(MenuItem::Command("reset-zoom", "Reset Zoom", MenuItemRole::ResetZoom));
            view.AddItem(MenuItem::Separator());
            view.AddItem(MenuItem::Command("toggle-fullscreen", "Toggle Full Screen", MenuItemRole::ToggleFullScreen));
            view.AddItem(MenuItem::Separator());

            MenuItem details = MenuItem::Command(std::string(DetailsPanelId), "Details Panel");
            details.SetChecked(true);
            view.AddItem(std::move(details));

            MenuItem window = MenuItem::Submenu("window-menu", "Window", MenuItemRole::WindowMenu);
            MenuItem closeChild = MenuItem::Command(std::string(CloseChildId), "Close Child Window");
            closeChild.SetEnabled(false);
            window.AddItem(std::move(closeChild));
            window.AddItem(MenuItem::Separator());
            window.AddItem(MenuItem::Command("window-minimize", "Minimize Window", MenuItemRole::MinimizeWindow));
            window.AddItem(MenuItem::Command("window-maximize", "Maximize Window", MenuItemRole::MaximizeWindow));
            window.AddItem(MenuItem::Command("window-close", "Close Window", MenuItemRole::CloseWindow));

            MenuItem help = MenuItem::Submenu("help-menu", "Help", MenuItemRole::HelpMenu);
            help.AddItem(MenuItem::Command("about", "About PhotinoX Menu Demo", MenuItemRole::About));
            help.AddItem(MenuItem::Command(std::string(DemoInfoId), "Demo Info"));

            Menu menu;
            menu.AddSubmenu(std::move(file));
            menu.AddSubmenu(std::move(edit));
            menu.AddSubmenu(std::move(view));
            menu.AddSubmenu(std::move(window));
            menu.AddSubmenu(std::move(help));
            return menu;
        }

        static Menu BuildOwnMenu()
        {
            MenuItem section = MenuItem::Submenu("this-window", "This Window", MenuItemRole::WindowMenu);
            section.AddItem(MenuItem::Command(std::string(OwnSayHelloId), "Say Hello (own menu)"));
            section.AddItem(MenuItem::Separator());
            section.AddItem(MenuItem::Command("own-close", "Close Window", MenuItemRole::CloseWindow));
            section.AddItem(MenuItem::Command("own-reset-zoom", "Reset Zoom", MenuItemRole::ResetZoom));

            Menu menu;
            menu.AddSubmenu(std::move(section));
            return menu;
        }

        void ConfigureWindow(Window& window, int windowId, bool isMain, bool hasOwnMenu, std::string title)
        {
            window
                .SetTitle(title)
                .SetSize(isMain ? 980 : 800, isMain ? 720 : 620)
                .Center()
                .Load("wwwroot/index.html")
                .RegisterContentLoadedHandler(
                    [this, &window, windowId, isMain, hasOwnMenu, title](const ContentLoadedEventArgs&)
                    {
                        readyWindows_.insert(&window);
                        SendInit(window, windowId, isMain, hasOwnMenu, title);
                    })
                .RegisterWebMessageReceivedHandler(
                    [this, &window](const WebMessageReceivedEventArgs& args)
                    {
                        HandleWebMessage(window, args.message);
                    });

            if (!isMain)
            {
                window.RegisterClosedHandler(
                    [this, windowId, &window]
                    {
                        readyWindows_.erase(&window);
                        OnChildClosed(windowId);
                    });
            }
        }

        void CreateChildWindow(bool ownMenu)
        {
            PruneClosedChildren();

            const int windowId = nextWindowId_++;
            const std::string title = "PhotinoX Menu Demo — Child #" + std::to_string(windowId);

            auto child = std::make_unique<ChildWindow>(application_, &mainWindow_, windowId, ownMenu);

            if (ownMenu)
                child->window.SetMenu(BuildOwnMenu());

            ConfigureWindow(child->window, windowId, false, ownMenu, title);
            children_.push_back(std::move(child));

            UpdateMenuState();
            children_.back()->window.Show();
            BroadcastState();
            BroadcastLog("Child window #" + std::to_string(windowId) + " opened (" + (ownMenu ? "own" : "shared") + " menu).");
        }

        void OnChildClosed(int windowId)
        {
            if (application_.IsShuttingDown())
                return;

            UpdateMenuState();
            BroadcastState();
            BroadcastLog("Child window #" + std::to_string(windowId) + " closed.");
        }

        void OnMenuItemInvoked(const MenuItemInvokedEventArgs& args)
        {
            const std::string sourceLabel = args.window
                ? "window '" + args.window->Title() + "'"
                : "application menu";

            BroadcastLog("Menu '" + args.itemId + "' invoked from " + sourceLabel + ".");

            if (args.itemId == NewWindowId)
                CreateChildWindow(false);
            else if (args.itemId == NewWindowOwnMenuId)
                CreateChildWindow(true);
            else if (args.itemId == CloseChildId)
                CloseChildWindow(args.window);
            else if (args.itemId == DetailsPanelId)
                ToggleDetailsPanel();
            else if (args.itemId == SayHelloId)
                BroadcastLog("Say hello!");
            else if (args.itemId == DemoInfoId)
                BroadcastLog("Application menus are shared by every window without its own menu; a window menu overrides it.");
            else if (args.itemId == OwnSayHelloId)
                BroadcastLog("Say hello from a window-specific menu.");
            else
                BroadcastLog("No demo action for '" + args.itemId + "'.");
        }

        void HandleWebMessage(Window& sourceWindow, std::string_view message)
        {
            if (message == "new-window")
                CreateChildWindow(false);
            else if (message == "new-window-own-menu")
                CreateChildWindow(true);
            else if (message == "close-child")
                CloseChildWindow(&sourceWindow);
            else if (message == "toggle-details")
                ToggleDetailsPanel();
            else if (message == "toggle-hello-enabled")
                ToggleHelloEnabled();
            else if (message == "rename-hello")
                ToggleHelloText();
            else if (message == "say-hello")
                BroadcastLog("Say hello!");
            else
                BroadcastLog("Unknown web command '" + std::string(message) + "'.");
        }

        void CloseChildWindow(Window* sourceWindow)
        {
            ChildWindow* target = nullptr;

            if (sourceWindow)
            {
                for (auto& child : children_)
                {
                    if (&child->window == sourceWindow && !child->window.IsClosed())
                    {
                        target = child.get();
                        break;
                    }
                }
            }

            if (!target)
            {
                for (auto& child : children_)
                {
                    if (!child->window.IsClosed())
                        target = child.get();
                }
            }

            if (target)
                target->window.Close();
            else
                BroadcastLog("No child windows to close.");
        }

        void ToggleDetailsPanel()
        {
            detailsVisible_ = !detailsVisible_;
            SetMenuChecked(DetailsPanelId, detailsVisible_);
            BroadcastState();
            BroadcastLog(detailsVisible_ ? "Details panel shown." : "Details panel hidden.");
        }

        void ToggleHelloEnabled()
        {
            helloEnabled_ = !helloEnabled_;
            SetMenuEnabled(SayHelloId, helloEnabled_);
            BroadcastState();
            BroadcastLog(helloEnabled_ ? "Say hello enabled." : "Say hello disabled.");
        }

        void ToggleHelloText()
        {
            helloText_ = helloText_ == "Say hello" ? "Say hello (renamed)" : "Say hello";
            SetMenuText(SayHelloId, helloText_);
            BroadcastState();
            BroadcastLog("Say hello text changed to '" + helloText_ + "'.");
        }

        void UpdateMenuState()
        {
            SetMenuEnabled(CloseChildId, ActiveChildCount() > 0);
        }

        void SetMenuEnabled(std::string_view id, bool enabled)
        {
            const std::string itemId(id);

            if (application_.MainMenu() && application_.MainMenu()->FindItem(itemId))
                application_.SetMenuItemEnabled(id, enabled);
        }

        void SetMenuChecked(std::string_view id, bool checked)
        {
            const std::string itemId(id);

            if (application_.MainMenu() && application_.MainMenu()->FindItem(itemId))
                application_.SetMenuItemChecked(id, checked);
        }

        void SetMenuText(std::string_view id, std::string_view text)
        {
            const std::string itemId(id);

            if (application_.MainMenu() && application_.MainMenu()->FindItem(itemId))
                application_.SetMenuItemText(id, text);
        }

        std::size_t ActiveChildCount() const
        {
            return static_cast<std::size_t>(std::count_if(
                children_.begin(),
                children_.end(),
                [](const std::unique_ptr<ChildWindow>& child)
                {
                    return !child->window.IsClosed();
                }));
        }

        void PruneClosedChildren()
        {
            children_.erase(
                std::remove_if(
                    children_.begin(),
                    children_.end(),
                    [](const std::unique_ptr<ChildWindow>& child)
                    {
                        return child->window.IsClosed();
                    }),
                children_.end());
        }

        Json BuildStateJson() const
        {
            const std::size_t activeChildren = ActiveChildCount();

            return Json{
                { "type", "state" },
                { "detailsVisible", detailsVisible_ },
                { "helloEnabled", helloEnabled_ },
                { "helloText", helloText_ },
                { "closeChildEnabled", activeChildren > 0 },
                { "windowCount", activeChildren + 1 },
                { "childCount", activeChildren }
            };
        }

        void SendInit(Window& window, int windowId, bool isMain, bool hasOwnMenu, std::string_view title)
        {
            SendJson(
                window,
                Json{
                    { "type", "init" },
                    { "windowId", windowId },
                    { "isMain", isMain },
                    { "hasOwnMenu", hasOwnMenu },
                    { "title", title }
                });

            SendJson(window, BuildStateJson());
        }

        void BroadcastState()
        {
            const Json state = BuildStateJson();

            if (!mainWindow_.IsClosed())
                SendJson(mainWindow_, state);

            for (auto& child : children_)
            {
                if (!child->window.IsClosed())
                    SendJson(child->window, state);
            }
        }

        void BroadcastLog(const std::string& message)
        {
            std::cout << "[menu-demo] " << message << '\n';

            const Json payload{
                { "type", "log" },
                { "message", message }
            };

            if (!mainWindow_.IsClosed())
                SendJson(mainWindow_, payload);

            for (auto& child : children_)
            {
                if (!child->window.IsClosed())
                    SendJson(child->window, payload);
            }
        }

        void SendJson(Window& window, const Json& payload)
        {
            if (window.IsClosed() || !window.IsInitialized() || !readyWindows_.contains(&window))
                return;

            try
            {
                window.SendWebMessage(payload.dump());
            }
            catch (const std::exception& exception)
            {
                std::cerr << "[menu-demo] failed to send a message: " << exception.what() << '\n';
            }
        }

        Application& application_;
        Window& mainWindow_;
        std::vector<std::unique_ptr<ChildWindow>> children_;
        std::unordered_set<const Window*> readyWindows_;
        int nextWindowId_ = 2;
        bool detailsVisible_ = true;
        bool helloEnabled_ = true;
        std::string helloText_ = "Say hello";
    };
}

int main()
{
    try
    {
        Application application;
        Window mainWindow(application);

        application
            .SetName("PhotinoX Menu Demo")
            .SetShutdownMode(ShutdownMode::OnMainWindowClose);

        MenuDemoController demo(application, mainWindow);
        demo.Initialize();

        return application.Run(&mainWindow);
    }
    catch (const std::exception& exception)
    {
        std::cerr << exception.what() << '\n';
        return 1;
    }
}
