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
    constexpr std::string_view SetZoom75Id = "set-zoom-75";
    constexpr std::string_view SetZoom150Id = "set-zoom-150";
    constexpr std::string_view ZoomEnabledId = "zoom-enabled";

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

        Menu BuildApplicationMenu()
        {
            constexpr auto primary = MenuShortcutModifiers::Primary;
            constexpr auto shift = MenuShortcutModifiers::Shift;

            MenuItem file = MenuItem::Submenu("file", "File");
            file
                .AddCommand(
                    std::string(NewWindowId),
                    "New Window",
                    MenuItemRole::None,
                    MenuShortcut{"N", primary})
                .AddCommand(
                    std::string(NewWindowOwnMenuId),
                    "New Window with Own Menu",
                    MenuItemRole::None,
                    MenuShortcut{"N", primary | shift})
                .AddSeparator()
                .AddCommand(
                    std::string(SayHelloId),
                    "Say hello",
                    MenuItemRole::None,
                    MenuShortcut{"H", primary | shift})
                .AddSeparator()
                .AddCommand("quit", "Quit", MenuItemRole::Quit);

            MenuItem edit = MenuItem::Submenu("edit", "Edit");
            edit
                .AddCommand("edit-undo", RoleText("Undo", MenuItemRole::Undo), MenuItemRole::Undo)
                .AddCommand("edit-redo", RoleText("Redo", MenuItemRole::Redo), MenuItemRole::Redo)
                .AddSeparator()
                .AddCommand("edit-cut", RoleText("Cut", MenuItemRole::Cut), MenuItemRole::Cut)
                .AddCommand("edit-copy", RoleText("Copy", MenuItemRole::Copy), MenuItemRole::Copy)
                .AddCommand("edit-paste", RoleText("Paste", MenuItemRole::Paste), MenuItemRole::Paste)
                .AddCommand("edit-delete", RoleText("Delete", MenuItemRole::Delete), MenuItemRole::Delete)
                .AddCommand("edit-select-all", RoleText("Select All", MenuItemRole::SelectAll), MenuItemRole::SelectAll);

            MenuItem view = MenuItem::Submenu("view", "View");
            view
                .AddCommand("reload", "Reload", MenuItemRole::Reload)
                .AddCommand("dev-tools", RoleText("Open DevTools", MenuItemRole::OpenDevTools), MenuItemRole::OpenDevTools)
                .AddSeparator()
                .AddCommand("zoom-in", "Zoom In", MenuItemRole::ZoomIn, MenuShortcut{"=", primary})
                .AddCommand("zoom-out", "Zoom Out", MenuItemRole::ZoomOut, MenuShortcut{"-", primary})
                .AddCommand("reset-zoom", "Reset Zoom", MenuItemRole::ResetZoom, MenuShortcut{"0", primary})
                .AddSeparator()
                .AddCommand(std::string(SetZoom75Id), "Set Zoom 75%")
                .AddCommand(std::string(SetZoom150Id), "Set Zoom 150%")
                .AddItem(MenuItem::Command(std::string(ZoomEnabledId), "Zoom Enabled").SetChecked(zoomEnabled_))
                .AddSeparator()
                .AddCommand("toggle-fullscreen", "Toggle Full Screen", MenuItemRole::ToggleFullScreen)
                .AddSeparator()
                .AddItem(MenuItem::Command(std::string(DetailsPanelId), "Details Panel").SetChecked(true));

            MenuItem window = MenuItem::Submenu("window-menu", "Window", MenuItemRole::WindowMenu);
            window
                .AddItem(MenuItem::Command(std::string(CloseChildId), "Close Child Window").SetEnabled(false))
                .AddSeparator()
                .AddCommand("window-minimize", "Minimize Window", MenuItemRole::MinimizeWindow)
                .AddCommand("window-maximize", "Maximize Window", MenuItemRole::MaximizeWindow)
                .AddCommand("window-close", "Close Window", MenuItemRole::CloseWindow);

            MenuItem help = MenuItem::Submenu("help-menu", "Help", MenuItemRole::HelpMenu);
            help
                .AddCommand("about", "About PhotinoX Menu Demo", MenuItemRole::About)
                .AddCommand(std::string(DemoInfoId), "Demo Info");

            return Menu()
                .AddSubmenu(std::move(file))
                .AddSubmenu(std::move(edit))
                .AddSubmenu(std::move(view))
                .AddSubmenu(std::move(window))
                .AddSubmenu(std::move(help));
        }

        static Menu BuildOwnMenu()
        {
            constexpr auto primary = MenuShortcutModifiers::Primary;

            MenuItem section = MenuItem::Submenu("this-window", "This Window", MenuItemRole::WindowMenu);
            section
                .AddCommand(std::string(OwnSayHelloId), "Say Hello (own menu)")
                .AddSeparator()
                .AddCommand("own-close", "Close Window", MenuItemRole::CloseWindow)
                .AddCommand("own-reset-zoom", "Reset Zoom", MenuItemRole::ResetZoom, MenuShortcut{"0", primary});

            return Menu().AddSubmenu(std::move(section));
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
                    })
                .RegisterZoomChangedHandler(
                    [this, &window](const ZoomChangedEventArgs& args)
                    {
                        zoom_ = args.zoom;
                        BroadcastLog("ZoomChanged: " + std::to_string(args.zoom) + "% on '" + window.Title() + "'.");
                        BroadcastState();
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
            else if (args.itemId == SetZoom75Id)
                SetZoomOnWindow(args.window, 75);
            else if (args.itemId == SetZoom150Id)
                SetZoomOnWindow(args.window, 150);
            else if (args.itemId == ZoomEnabledId)
                ToggleZoomEnabled();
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

        void SetZoomOnWindow(Window* sourceWindow, int zoom)
        {
            Window* target = sourceWindow ? sourceWindow : &mainWindow_;
            if (target->IsClosed())
                return;

            target->SetZoom(zoom);
            BroadcastLog("Requested zoom " + std::to_string(zoom) + "% on '" + target->Title() + "'.");
        }

        void ToggleZoomEnabled()
        {
            zoomEnabled_ = !zoomEnabled_;
            SetMenuChecked(ZoomEnabledId, zoomEnabled_);
            BroadcastState();
            BroadcastLog(zoomEnabled_ ? "User zoom enabled." : "User zoom disabled.");

            if (!mainWindow_.IsClosed())
                mainWindow_.SetZoomEnabled(zoomEnabled_);

            for (auto& child : children_)
            {
                if (!child->window.IsClosed())
                    child->window.SetZoomEnabled(zoomEnabled_);
            }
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
                { "zoom", zoom_ },
                { "zoomEnabled", zoomEnabled_ },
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
        bool zoomEnabled_ = true;
        int zoom_ = 100;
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
