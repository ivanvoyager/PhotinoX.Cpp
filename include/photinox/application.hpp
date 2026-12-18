#pragma once

#include <photinox/callbacks.hpp>
#include <photinox/dispatcher.hpp>
#include <photinox/event_token.hpp>
#include <photinox/menu.hpp>
#include <photinox/runtime_info.hpp>
#include <photinox/window_collection.hpp>

#include <any>
#include <cstdint>
#include <exception>
#include <memory>
#include <string_view>

namespace photinox::native
{
    class Library;
}

namespace photinox
{
    class Window;

    class Application final
    {
    public:
        Application();
        ~Application();

        Application(const Application&) = delete;
        Application& operator=(const Application&) = delete;

        Application(Application&&) = delete;
        Application& operator=(Application&&) = delete;

        // Startup / configuration

        [[nodiscard]] std::string_view Name() const noexcept;
        Application& SetName(std::string_view name);

        [[nodiscard]] std::string_view IconPath() const noexcept;
        Application& SetIconPath(std::string_view iconPath);

        [[nodiscard]] bool NotificationsEnabled() const;
        Application& SetNotificationsEnabled(bool enabled);

        [[nodiscard]] std::string_view NotificationRegistrationId() const noexcept;
        Application& SetNotificationRegistrationId(std::string_view registrationId);

        [[nodiscard]] ShutdownMode GetShutdownMode() const noexcept;
        Application& SetShutdownMode(ShutdownMode shutdownMode);

        // Runtime info

        [[nodiscard]] std::string_view NativeVersion() const noexcept;
        [[nodiscard]] RuntimeInfo GetRuntimeInfo() const;

        // Menu

        // The application menu is applied to every window that has no menu of its own. The
        // returned pointer stays valid until the next SetMainMenu or ClearMainMenu call.
        [[nodiscard]] const Menu* MainMenu() const noexcept;
        Application& SetMainMenu(const Menu& menu);
        Application& ClearMainMenu();

        // Runtime state of an applied item, addressed by its identifier. Before Run the model is
        // updated only; after Run the native menu is updated first and the model follows.
        Application& SetMenuItemEnabled(std::string_view id, bool enabled);
        Application& SetMenuItemChecked(std::string_view id, bool checked);
        Application& SetMenuItemText(std::string_view id, std::string_view text);

        // WebView2 runtime

        static void SetWebView2RuntimePath(std::string_view path);
        static void SetWebView2RuntimeInstallAllowed(bool allowed);
        [[nodiscard]] static bool IsWebView2RuntimeAvailable();

        // Runtime state

        [[nodiscard]] bool IsRunning() const noexcept;
        [[nodiscard]] bool IsShuttingDown() const noexcept;

        [[nodiscard]] Dispatcher& GetDispatcher() noexcept;
        [[nodiscard]] const Dispatcher& GetDispatcher() const noexcept;

        [[nodiscard]] Window* MainWindow() const noexcept;
        Application& SetMainWindow(Window* mainWindow);

        [[nodiscard]] WindowCollection& Windows() noexcept;
        [[nodiscard]] const WindowCollection& Windows() const noexcept;

        // Run / shutdown

        // Runs the message loop until shutdown and returns the exit code. The calling thread hosts
        // the windows: on macOS and Linux it must be the process main thread; on Windows it must own
        // a single-threaded apartment. The thread is verified before any window is created, and the
        // apartment is taken for the application lifetime.
        [[nodiscard]] int Run(Window* mainWindow = nullptr);

        void Shutdown(int exitCode = 0, bool force = false) const noexcept;

        // Notifications

        [[nodiscard]] int ShowNotification(std::string_view title, std::string_view body, std::string_view iconPath = {}, std::any state = {});

        // Event handlers

        Application& RegisterStartupHandler(StartupHandler handler);
        [[nodiscard]] EventToken SubscribeStartupHandler(StartupHandler handler);
        bool UnsubscribeStartupHandler(EventToken token);

        Application& RegisterShutdownRequestedHandler(ShutdownRequestedHandler handler);
        [[nodiscard]] EventToken SubscribeShutdownRequestedHandler(ShutdownRequestedHandler handler);
        bool UnsubscribeShutdownRequestedHandler(EventToken token);

        Application& RegisterExitHandler(ExitHandler handler);
        [[nodiscard]] EventToken SubscribeExitHandler(ExitHandler handler);
        bool UnsubscribeExitHandler(EventToken token);

        Application& RegisterMenuItemInvokedHandler(MenuItemInvokedHandler handler);
        [[nodiscard]] EventToken SubscribeMenuItemInvokedHandler(MenuItemInvokedHandler handler);
        bool UnsubscribeMenuItemInvokedHandler(EventToken token);

        Application& RegisterNotificationActivatedHandler(NotificationActivatedHandler handler);
        [[nodiscard]] EventToken SubscribeNotificationActivatedHandler(NotificationActivatedHandler handler);
        bool UnsubscribeNotificationActivatedHandler(EventToken token);

        Application& RegisterNotificationActionActivatedHandler(NotificationActionActivatedHandler handler);
        [[nodiscard]] EventToken SubscribeNotificationActionActivatedHandler(NotificationActionActivatedHandler handler);
        bool UnsubscribeNotificationActionActivatedHandler(EventToken token);

        Application& RegisterNotificationInputActivatedHandler(NotificationInputActivatedHandler handler);
        [[nodiscard]] EventToken SubscribeNotificationInputActivatedHandler(NotificationInputActivatedHandler handler);
        bool UnsubscribeNotificationInputActivatedHandler(EventToken token);

        Application& RegisterNotificationDismissedHandler(NotificationDismissedHandler handler);
        [[nodiscard]] EventToken SubscribeNotificationDismissedHandler(NotificationDismissedHandler handler);
        bool UnsubscribeNotificationDismissedHandler(EventToken token);

        Application& RegisterNotificationFailedHandler(NotificationFailedHandler handler);
        [[nodiscard]] EventToken SubscribeNotificationFailedHandler(NotificationFailedHandler handler);
        bool UnsubscribeNotificationFailedHandler(EventToken token);

    private:
        friend class Window;
        friend class WindowCollection;

        class Impl;
        std::unique_ptr<Impl> impl_;

        // Internals

        [[nodiscard]] native::Library& NativeLibrary() const noexcept;

        // Verifies the platform thread requirement for Run and initial window creation.
        [[nodiscard]] bool IsMainThread() const noexcept;

        // Takes the thread apartment that hosts the windows, once per application.
        void EnsureApartment();

        void ThrowIfRunning(std::string_view memberName) const;
        void ThrowIfShuttingDown(std::string_view memberName) const;

        [[nodiscard]] bool ShouldStartMainLoop() const noexcept;

        void CloseWindows();

        // Native callbacks

        void OnWindowCreated(Window& window, bool registered);
        void OnWindowClosed(Window& window);

        void OnMenuItemInvoked(void* windowState, std::int32_t commandId);

        void OnUnhandledException(std::exception_ptr exception) const noexcept;
    };
}