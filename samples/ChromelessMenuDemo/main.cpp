#include <photinox/photinox.hpp>

#include <nlohmann/json.hpp>

#include <exception>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>

using namespace photinox;
using Json = nlohmann::json;

namespace
{
    constexpr std::string_view ShowStatusId = "show-status";
    constexpr std::string_view SayHelloId = "say-hello";

    std::optional<WindowEdge> ParseWindowEdge(std::string_view value) noexcept
    {
        if (value == "Top")
            return WindowEdge::Top;

        if (value == "Bottom")
            return WindowEdge::Bottom;

        if (value == "Left")
            return WindowEdge::Left;

        if (value == "Right")
            return WindowEdge::Right;

        if (value == "TopLeft")
            return WindowEdge::TopLeft;

        if (value == "TopRight")
            return WindowEdge::TopRight;

        if (value == "BottomLeft")
            return WindowEdge::BottomLeft;

        if (value == "BottomRight")
            return WindowEdge::BottomRight;

        return std::nullopt;
    }

    class ChromelessMenuController final
    {
    public:
        ChromelessMenuController(Application& application, Window& window)
            : application_(application)
            , window_(window)
        {
        }

        void Initialize()
        {
            window_.SetMenu(BuildMenu());
            application_.RegisterMenuItemInvokedHandler(
                [this](const MenuItemInvokedEventArgs& args)
                {
                    OnMenuItemInvoked(args);
                });

            window_
                .RegisterContentLoadedHandler(
                    [this](const ContentLoadedEventArgs&)
                    {
                        clientReady_ = true;
                        SendState();
                    })
                .RegisterWebMessageReceivedHandler(
                    [this](const WebMessageReceivedEventArgs& args)
                    {
                        HandleWebMessage(args.message);
                    });
        }

    private:
        static Menu BuildMenu()
        {
            MenuItem file = MenuItem::Submenu("file", "File");
            file.AddItem(MenuItem::Command(
                std::string(SayHelloId),
                "Say Hello",
                MenuItemRole::None,
                MenuShortcut{"H", MenuShortcutModifiers::Primary | MenuShortcutModifiers::Shift}));
            file.AddItem(MenuItem::Separator());
            file.AddItem(MenuItem::Command("quit", "Quit", MenuItemRole::Quit));

            MenuItem view = MenuItem::Submenu("view", "View");
            view.AddItem(MenuItem::Command("reload", "Reload", MenuItemRole::Reload));
            view.AddItem(MenuItem::Command("dev-tools", "Open DevTools", MenuItemRole::OpenDevTools));
            view.AddItem(MenuItem::Separator());
            view.AddItem(MenuItem::Command("zoom-in", "Zoom In", MenuItemRole::ZoomIn));
            view.AddItem(MenuItem::Command("zoom-out", "Zoom Out", MenuItemRole::ZoomOut));
            view.AddItem(MenuItem::Command("reset-zoom", "Reset Zoom", MenuItemRole::ResetZoom));
            view.AddItem(MenuItem::Separator());

            MenuItem showStatus = MenuItem::Command(std::string(ShowStatusId), "Show Status");
            showStatus.SetChecked(true);
            view.AddItem(std::move(showStatus));

            MenuItem help = MenuItem::Submenu("help-menu", "Help", MenuItemRole::HelpMenu);
            help.AddItem(MenuItem::Command("about", "About PhotinoX Chromeless Menu Demo", MenuItemRole::About));

            Menu menu;
            menu.AddSubmenu(std::move(file));
            menu.AddSubmenu(std::move(view));
            menu.AddSubmenu(std::move(help));
            return menu;
        }

        void OnMenuItemInvoked(const MenuItemInvokedEventArgs& args)
        {
            const std::string sourceLabel = args.window
                ? "window '" + args.window->Title() + "'"
                : "application menu";

            Log("Menu '" + args.itemId + "' invoked from " + sourceLabel + ".");

            if (args.itemId == ShowStatusId)
                ToggleShowStatus();
            else if (args.itemId == SayHelloId)
                Log("Say hello!");
        }

        void HandleWebMessage(std::string_view message)
        {
            if (message == "begindrag")
            {
                window_.BeginWindowDrag();
                return;
            }

            constexpr std::string_view resizePrefix = "beginresize-";

            if (message.substr(0, resizePrefix.size()) == resizePrefix)
            {
                const auto edge = ParseWindowEdge(message.substr(resizePrefix.size()));

                if (edge)
                    window_.BeginWindowResize(*edge);

                return;
            }

            if (message == "minimize")
            {
                window_.Minimize();
                return;
            }

            if (message == "maximize")
            {
                if (window_.GetWindowState() == WindowState::Maximized)
                    window_.Restore();
                else
                    window_.Maximize();

                return;
            }

            if (message == "close")
            {
                window_.Close();
                return;
            }

            if (message == "toggle-status")
            {
                ToggleShowStatus();
                return;
            }

            if (message == "say-hello")
            {
                Log("Say hello!");
                return;
            }

            Log("Unknown web command '" + std::string(message) + "'.");
        }

        void ToggleShowStatus()
        {
            showStatus_ = !showStatus_;

            if (window_.GetMenu() && window_.GetMenu()->FindItem(std::string(ShowStatusId)))
                window_.SetMenuItemChecked(ShowStatusId, showStatus_);

            SendState();
            Log(showStatus_ ? "Status panel shown." : "Status panel hidden.");
        }

        void SendState()
        {
            Send(Json{
                { "type", "state" },
                { "showStatus", showStatus_ }
            });
        }

        void Log(const std::string& message)
        {
            std::cout << "[chromeless-menu-demo] " << message << '\n';

            Send(Json{
                { "type", "log" },
                { "message", message }
            });
        }

        void Send(const Json& payload)
        {
            if (window_.IsClosed() || !window_.IsInitialized() || !clientReady_)
                return;

            try
            {
                window_.SendWebMessage(payload.dump());
            }
            catch (const std::exception& exception)
            {
                std::cerr << "[chromeless-menu-demo] failed to send a message: " << exception.what() << '\n';
            }
        }

        Application& application_;
        Window& window_;
        bool showStatus_ = true;
        bool clientReady_ = false;
    };
}

int main()
{
    try
    {
        Application application;
        Window window(application);

        application
            .SetName("PhotinoX Chromeless Menu Demo")
            .SetShutdownMode(ShutdownMode::OnMainWindowClose);

        window
            .SetTitle("PhotinoX Chromeless Menu Demo")
            .SetChromeless(true)
            .SetLinuxChromelessDragRegion(36, 110)
            .SetSize(660, 500)
            .SetMinSize(380, 300)
            .Center()
            .Load("wwwroot/index.html");

        ChromelessMenuController controller(application, window);
        controller.Initialize();

        return application.Run(&window);
    }
    catch (const std::exception& exception)
    {
        std::cerr << exception.what() << '\n';
        return 1;
    }
}
