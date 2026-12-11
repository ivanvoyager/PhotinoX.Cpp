#pragma once

#include <photinox/callbacks.hpp>
#include <photinox/dispatcher.hpp>
#include <photinox/event_token.hpp>
#include <photinox/runtime_info.hpp>
#include <photinox/window_collection.hpp>

#include <any>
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

        [[nodiscard]] std::string_view NativeVersion() const noexcept;
        [[nodiscard]] RuntimeInfo GetRuntimeInfo() const;

        static void SetWebView2RuntimePath(std::string_view path);
        static void SetWebView2RuntimeInstallAllowed(bool allowed);
        [[nodiscard]] static bool IsWebView2RuntimeAvailable();

        [[nodiscard]] bool IsRunning() const noexcept;
        [[nodiscard]] bool IsShuttingDown() const noexcept;

        [[nodiscard]] Dispatcher& GetDispatcher() noexcept;
        [[nodiscard]] const Dispatcher& GetDispatcher() const noexcept;

        [[nodiscard]] Window* MainWindow() const noexcept;
        Application& SetMainWindow(Window* mainWindow);

        [[nodiscard]] WindowCollection& Windows() noexcept;
        [[nodiscard]] const WindowCollection& Windows() const noexcept;

        // Runs the message loop until shutdown and returns the exit code. The calling thread hosts
        // the windows: on Windows it must own a single-threaded apartment, the thread is verified
        // before any window is created, and the apartment is taken for the application lifetime.
        [[nodiscard]] int Run(Window* mainWindow = nullptr);

        void Shutdown(int exitCode = 0, bool force = false) const noexcept;

        [[nodiscard]] int ShowNotification(std::string_view title, std::string_view body, std::string_view iconPath = {}, std::any state = {});

        Application& RegisterStartupHandler(StartupHandler handler);
        [[nodiscard]] EventToken SubscribeStartupHandler(StartupHandler handler);
        bool UnsubscribeStartupHandler(EventToken token);

        Application& RegisterShutdownRequestedHandler(ShutdownRequestedHandler handler);
        [[nodiscard]] EventToken SubscribeShutdownRequestedHandler(ShutdownRequestedHandler handler);
        bool UnsubscribeShutdownRequestedHandler(EventToken token);

        Application& RegisterExitHandler(ExitHandler handler);
        [[nodiscard]] EventToken SubscribeExitHandler(ExitHandler handler);
        bool UnsubscribeExitHandler(EventToken token);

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

        [[nodiscard]] native::Library& NativeLibrary() const noexcept;

        // Takes the thread apartment that hosts the windows, once per application.
        void EnsureApartment();

        void ThrowIfRunning(std::string_view memberName) const;
        void ThrowIfShuttingDown(std::string_view memberName) const;

        [[nodiscard]] bool ShouldStartMainLoop() const noexcept;

        void CloseWindows();
        void OnWindowCreated(Window& window, bool registered);
        void OnWindowClosed(Window& window);

        void OnUnhandledException(std::exception_ptr exception) const noexcept;
    };
}