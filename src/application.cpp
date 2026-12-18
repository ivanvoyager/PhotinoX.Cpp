#include <photinox/application.hpp>

#include <photinox/platform.hpp>
#include <photinox/window.hpp>
#include "native/library.hpp"

#include "apartment.internal.hpp"
#include "event_subscription.internal.hpp"
#include "menu.internal.hpp"
#include "platform_paths.internal.hpp"

#include <eventpp/callbacklist.h>

#include <algorithm>
#include <atomic>
#include <cassert>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <exception>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

namespace photinox
{
    namespace
    {
        std::atomic_bool g_applicationCreated = false;

        bool IsValidShutdownMode(ShutdownMode shutdownMode) noexcept
        {
            switch (shutdownMode)
            {
                case ShutdownMode::OnLastWindowClose:
                case ShutdownMode::OnMainWindowClose:
                case ShutdownMode::OnExplicitShutdown:
                    return true;
                default:
                    return false;
            }
        }

        std::string CopyString(const char* value)
        {
            return value ? value : "";
        }

#ifndef NDEBUG
        void LogUnknownMenuCommand(std::int32_t commandId, const void* window) noexcept
        {
            std::fprintf(stderr,
                         "PhotinoX: menu command %d does not belong to the menu applied to window %p or to the application.\n",
                         static_cast<int>(commandId), window);
        }
#endif

        void ValidateRuntimeInfo(const native::RuntimeInfo& info)
        {
            if (info.size != sizeof(native::RuntimeInfo) || info.abiVersion != native::RuntimeInfo::NativeAbiVersion)
            {
                throw std::runtime_error(
                    "Unsupported PhotinoX native runtime info ABI. Expected size " + std::to_string(sizeof(native::RuntimeInfo)) +
                    ", ABI version " + std::to_string(native::RuntimeInfo::NativeAbiVersion) +
                    "; got size " + std::to_string(info.size) +
                    ", ABI version " + std::to_string(info.abiVersion) +
                    ".");
            }
        }

        PlatformRuntimeInfo CreatePlatformRuntimeInfo(const native::RuntimeInfo& info)
        {
#ifdef _WIN32
            return WindowsRuntimeInfo
            {
                .webView2RuntimeVersion = CopyString(info.windows.webView2RuntimeVersion)
            };
#elif defined(__linux__)
            return LinuxRuntimeInfo
            {
                .glibcVersion = CopyString(info.linux.glibcVersion),
                .gtkVersion = CopyString(info.linux.gtkVersion),
                .webKitGtkApiTarget = CopyString(info.linux.webKitGtkApiTarget),
                .webKitGtkRuntimeVersion = CopyString(info.linux.webKitGtkRuntimeVersion)
            };
#elif defined(__APPLE__)
            return MacOSRuntimeInfo
            {
                .webKitVersion = CopyString(info.macOS.webKitVersion)
            };
#else
#error Unsupported platform
#endif
        }

    } // namespace

    class Application::Impl final
    {
    public:
        native::Library& library = native::Library::Instance();

        std::unique_ptr<Dispatcher> dispatcher;
        std::unique_ptr<WindowCollection> windows;

        std::unique_ptr<internal::ThreadApartment> apartment;

        // The managed binding defaults both of these to the entry assembly name; the executable
        // name is the C++ equivalent, so both layers send the same kind of value to native.
        std::string name = detail::GetExecutableName();
        std::string iconPath;
        std::string notificationRegistrationId = name;

        std::atomic<Window*> mainWindow = nullptr;

        ShutdownMode shutdownMode = ShutdownMode::OnLastWindowClose;

        using StartupHandlerList = eventpp::CallbackList<void()>;
        using ShutdownRequestedHandlerList = eventpp::CallbackList<void(ShutdownRequestedEventArgs&)>;
        using ExitHandlerList = eventpp::CallbackList<void(ExitEventArgs&)>;
        using MenuItemInvokedHandlerList = eventpp::CallbackList<void(const MenuItemInvokedEventArgs&)>;

        using NotificationActivatedHandlerList = eventpp::CallbackList<void(const NotificationActivatedEventArgs&)>;
        using NotificationActionActivatedHandlerList = eventpp::CallbackList<void(const NotificationActionActivatedEventArgs&)>;
        using NotificationInputActivatedHandlerList = eventpp::CallbackList<void(const NotificationInputActivatedEventArgs&)>;
        using NotificationDismissedHandlerList = eventpp::CallbackList<void(const NotificationDismissedEventArgs&)>;
        using NotificationFailedHandlerList = eventpp::CallbackList<void(const NotificationFailedEventArgs&)>;

        StartupHandlerList startupHandlers;
        ShutdownRequestedHandlerList shutdownRequestedHandlers;
        ExitHandlerList exitHandlers;

        MenuItemInvokedHandlerList menuItemInvokedHandlers;

        NotificationActivatedHandlerList notificationActivatedHandlers;
        NotificationActionActivatedHandlerList notificationActionActivatedHandlers;
        NotificationInputActivatedHandlerList notificationInputActivatedHandlers;
        NotificationDismissedHandlerList notificationDismissedHandlers;
        NotificationFailedHandlerList notificationFailedHandlers;

        EventSubscriptionRegistry eventSubscriptions;

        std::unordered_map<std::uint64_t, StartupHandlerList::Handle> startupHandlerSubscriptions;
        std::unordered_map<std::uint64_t, ShutdownRequestedHandlerList::Handle> shutdownRequestedHandlerSubscriptions;
        std::unordered_map<std::uint64_t, ExitHandlerList::Handle> exitHandlerSubscriptions;

        std::unordered_map<std::uint64_t, MenuItemInvokedHandlerList::Handle> menuItemInvokedHandlerSubscriptions;

        std::unordered_map<std::uint64_t, NotificationActivatedHandlerList::Handle> notificationActivatedHandlerSubscriptions;
        std::unordered_map<std::uint64_t, NotificationActionActivatedHandlerList::Handle> notificationActionActivatedHandlerSubscriptions;
        std::unordered_map<std::uint64_t, NotificationInputActivatedHandlerList::Handle> notificationInputActivatedHandlerSubscriptions;
        std::unordered_map<std::uint64_t, NotificationDismissedHandlerList::Handle> notificationDismissedHandlerSubscriptions;
        std::unordered_map<std::uint64_t, NotificationFailedHandlerList::Handle> notificationFailedHandlerSubscriptions;

        std::exception_ptr callbackException;
        std::atomic_bool isRunning = false;
        std::atomic_bool notificationsEnabled = false;

        struct NotificationState final
        {
            int id;
            std::any value;
        };

        std::unordered_map<int, std::unique_ptr<NotificationState>> notificationStates;
        int nextNotificationId = 0;

        std::optional<Menu> mainMenu;
        std::unordered_map<std::int32_t, std::string> mainMenuCommandIds;

        void SetCallbackException(std::exception_ptr exception) noexcept
        {
            if (!callbackException)
                callbackException = std::move(exception);
        }

        void ApplyMainMenu(const Menu& value)
        {
            std::vector<native::MenuItemInitParams> items;
            std::deque<std::string> strings;
            std::unordered_map<std::int32_t, std::string> commandIds;

            detail::SerializeMenu(value, items, strings, commandIds);

            if (!library.SetMenu(nullptr, items.empty() ? nullptr : items.data(), static_cast<int>(items.size())))
                throw std::runtime_error("The native layer rejected the application menu.");

            mainMenu = value;
            mainMenuCommandIds = std::move(commandIds);
        }

        void ClearMainMenu()
        {
            if (!library.SetMenu(nullptr, nullptr, 0))
                throw std::runtime_error("The native layer rejected the application menu.");

            mainMenu.reset();
            mainMenuCommandIds.clear();
        }

        native::ApplicationInitParams CreateInitParams(Application* application) noexcept
        {
            native::ApplicationInitParams params{};

            params.size = sizeof(native::ApplicationInitParams);
            params.abiVersion = native::ApplicationInitParams::NativeAbiVersion;

            params.callbacks.startupHandler = StartupCallback;
            params.callbacks.shutdownRequestedHandler = ShutdownRequestedCallback;
            params.callbacks.exitHandler = ExitCallback;
            params.callbacks.windowCollectionChangedHandler = WindowCollectionChangedCallback;
            params.callbacks.callbackState = application;

            params.options.applicationName = name.empty() ? nullptr : name.c_str();
            params.options.applicationIconPath = iconPath.empty() ? nullptr : iconPath.c_str();
            params.options.notificationRegistrationId =
                notificationRegistrationId.empty() ? nullptr : notificationRegistrationId.c_str();
            params.options.notificationsEnabled = notificationsEnabled.load(std::memory_order_acquire);

            params.notificationCallbacks.notificationActivatedHandler = NotificationActivatedCallback;
            params.notificationCallbacks.notificationActionActivatedHandler = NotificationActionActivatedCallback;
            params.notificationCallbacks.notificationInputActivatedHandler = NotificationInputActivatedCallback;
            params.notificationCallbacks.notificationDismissedHandler = NotificationDismissedCallback;
            params.notificationCallbacks.notificationFailedHandler = NotificationFailedCallback;

            return params;
        }

        int NewNotificationId() noexcept
        {
            if (nextNotificationId == INT_MAX)
                nextNotificationId = 1;
            else
                ++nextNotificationId;

            return nextNotificationId;
        }

        std::any RemoveNotificationState(int notificationId, void* expectedState) noexcept
        {
            if (!expectedState)
                return {};

            const auto iterator = notificationStates.find(notificationId);

            if (iterator == notificationStates.end())
                return {};

            auto* trackedState = iterator->second.get();

            assert(trackedState == expectedState);

            if (trackedState != expectedState)
            {
                notificationStates.erase(iterator);
                return {};
            }

            std::any value = std::move(trackedState->value);
            notificationStates.erase(iterator);
            return value;
        }

        void ClearNotificationStates() noexcept
        {
            notificationStates.clear();
        }

        // commandId names the invoked item, windowState is the Window pointer registered for the
        // window that reported the command (nullptr for the main menu), state is the Application
        // passed when subscribing.
        static void MenuItemInvokedCallback(std::int32_t commandId, void* windowState, void* state) noexcept
        {
            auto* application = static_cast<Application*>(state);

            if (!application)
                return;

            try
            {
                application->OnMenuItemInvoked(windowState, commandId);
            }
            catch (...)
            {
                application->OnUnhandledException(std::current_exception());
            }
        }

    private:

        static void StartupCallback(void* state) noexcept
        {
            auto& application = *static_cast<Application*>(state);
            auto& impl = *application.impl_;

            assert(impl.notificationStates.empty());

            try
            {
                impl.startupHandlers();
            }
            catch (...)
            {
                impl.SetCallbackException(std::current_exception());
                impl.library.ApplicationShutdown(-1, true);
            }
        }

        static bool ShutdownRequestedCallback(ShutdownRequestReason reason, void* state) noexcept
        {
            auto& application = *static_cast<Application*>(state);
            auto& impl = *application.impl_;

            try
            {
                ShutdownRequestedEventArgs args
                {
                    .reason = reason
                };

                impl.shutdownRequestedHandlers(args);
                return args.cancel;
            }
            catch (...)
            {
                impl.SetCallbackException(std::current_exception());
                return false;
            }
        }

        static int ExitCallback(int exitCode, void* state) noexcept
        {
            auto& application = *static_cast<Application*>(state);
            auto& impl = *application.impl_;

            try
            {
                ExitEventArgs args
                {
                    .applicationExitCode = exitCode
                };

                impl.exitHandlers(args);
                return args.applicationExitCode;
            }
            catch (...)
            {
                impl.SetCallbackException(std::current_exception());
                return exitCode;
            }
        }

        static void WindowCollectionChangedCallback(NotifyCollectionChangedAction action, void* const* newItems, int newItemsCount,
                                                    void* const* oldItems, int oldItemsCount, void* state) noexcept
        {
            auto& application = *static_cast<Application*>(state);
            auto& impl = *application.impl_;

            try
            {
                switch (action)
                {
                    case NotifyCollectionChangedAction::Add:
                    {
                        std::vector<Window*> windows;
                        windows.reserve(static_cast<std::size_t>(newItemsCount));

                        for (int i = 0; i < newItemsCount; ++i)
                        {
                            auto* window = static_cast<Window*>(newItems[i]);
                            assert(window);

                            if (window)
                                windows.push_back(window);
                        }

                        impl.windows->AddRange(windows);
                        break;
                    }

                    case NotifyCollectionChangedAction::Remove:
                    {
                        std::vector<Window*> windows;
                        windows.reserve(static_cast<std::size_t>(oldItemsCount));

                        for (int i = 0; i < oldItemsCount; ++i)
                        {
                            auto* window = static_cast<Window*>(oldItems[i]);
                            assert(window);

                            if (window)
                                windows.push_back(window);
                        }

                        impl.windows->RemoveRange(windows);
                        break;
                    }

                    default:
                        assert(false);
                        break;
                }
            }
            catch (...)
            {
                impl.SetCallbackException(std::current_exception());
                impl.library.ApplicationShutdown(-1, true);
            }
        }

        static void NotificationActivatedCallback(int notificationId, void* notificationState, void* state) noexcept
        {
            auto& application = *static_cast<Application*>(state);
            auto& impl = *application.impl_;

            try
            {

                NotificationActivatedEventArgs args
                {
                    .notificationId = notificationId,
                    .state = impl.RemoveNotificationState(notificationId, notificationState)
                };

                impl.notificationActivatedHandlers(args);
            }
            catch (...)
            {
                application.OnUnhandledException(std::current_exception());
            }
        }

        static void NotificationActionActivatedCallback(int notificationId, int actionIndex, void* notificationState, void* state) noexcept
        {
            auto& application = *static_cast<Application*>(state);
            auto& impl = *application.impl_;

            try
            {
                NotificationActionActivatedEventArgs args
                {
                    .notificationId = notificationId,
                    .actionIndex = actionIndex,
                    .state = impl.RemoveNotificationState(notificationId, notificationState)
                };

                impl.notificationActionActivatedHandlers(args);
            }
            catch (...)
            {
                application.OnUnhandledException(std::current_exception());
            }
        }

        static void NotificationInputActivatedCallback(int notificationId, const char* response, void* notificationState, void* state) noexcept
        {
            auto& application = *static_cast<Application*>(state);
            auto& impl = *application.impl_;

            try
            {
                NotificationInputActivatedEventArgs args
                {
                    .notificationId = notificationId,
                    .response = response ? response : "",
                    .state = impl.RemoveNotificationState(notificationId, notificationState)
                };

                impl.notificationInputActivatedHandlers(args);
            }
            catch (...)
            {
                application.OnUnhandledException(std::current_exception());
            }
        }

        static void NotificationDismissedCallback(int notificationId, NotificationDismissalReason reason, void* notificationState, void* state) noexcept
        {
            auto& application = *static_cast<Application*>(state);
            auto& impl = *application.impl_;

            try
            {
                NotificationDismissedEventArgs args
                {
                    .notificationId = notificationId,
                    .reason = reason,
                    .state = impl.RemoveNotificationState(notificationId, notificationState)
                };

                impl.notificationDismissedHandlers(args);
            }
            catch (...)
            {
                application.OnUnhandledException(std::current_exception());
            }
        }

        static void NotificationFailedCallback(int notificationId, void* notificationState, void* state) noexcept
        {
            auto& application = *static_cast<Application*>(state);
            auto& impl = *application.impl_;

            try
            {
                NotificationFailedEventArgs args
                {
                    .notificationId = notificationId,
                    .state = impl.RemoveNotificationState(notificationId, notificationState)
                };

                impl.notificationFailedHandlers(args);
            }
            catch (...)
            {
                application.OnUnhandledException(std::current_exception());
            }
        }

    }; // class Application::Impl

    Application::Application()
    {
        if (g_applicationCreated.exchange(true, std::memory_order_acq_rel))
            throw std::logic_error("Only one Application instance can be created.");

        try
        {
            impl_ = std::make_unique<Impl>();
            impl_->dispatcher.reset(new Dispatcher(impl_->library));
            impl_->windows.reset(new WindowCollection(*this));
        }
        catch (...)
        {
            g_applicationCreated.store(false, std::memory_order_release);
            throw;
        }
    }

    Application::~Application()
    {
        assert(!IsRunning());

        if (IsRunning())
            std::terminate();

        impl_.reset();
        g_applicationCreated.store(false, std::memory_order_release);
    }

    // Startup / configuration

    // Name

    std::string_view Application::Name() const noexcept
    {
        return impl_->name;
    }

    Application& Application::SetName(std::string_view name)
    {
        ThrowIfRunning("SetName");

        impl_->name = name;
        return *this;
    }

    // IconPath

    std::string_view Application::IconPath() const noexcept
    {
        return impl_->iconPath;
    }

    Application& Application::SetIconPath(std::string_view iconPath)
    {
        ThrowIfRunning("SetIconPath");

        impl_->iconPath = iconPath;
        return *this;
    }

    // NotificationsEnabled

    bool Application::NotificationsEnabled() const
    {
        if (!IsRunning())
            return impl_->notificationsEnabled.load(std::memory_order_acquire);

        return GetDispatcher().Invoke([this]
        {
            return impl_->library.ApplicationGetNotificationsEnabled();
        });
    }

    Application& Application::SetNotificationsEnabled(bool enabled)
    {
        impl_->notificationsEnabled.store(enabled, std::memory_order_release);

        if (!IsRunning())
            return *this;

        GetDispatcher().Invoke([this, enabled]
        {
            impl_->library.ApplicationSetNotificationsEnabled(enabled);
        });
        return *this;
    }

    // NotificationRegistrationId

    std::string_view Application::NotificationRegistrationId() const noexcept
    {
        return impl_->notificationRegistrationId;
    }

    Application& Application::SetNotificationRegistrationId(std::string_view registrationId)
    {
        ThrowIfRunning("SetNotificationRegistrationId");

        impl_->notificationRegistrationId = registrationId;
        return *this;
    }

    // ShutdownMode

    ShutdownMode Application::GetShutdownMode() const noexcept
    {
        return impl_->shutdownMode;
    }

    Application& Application::SetShutdownMode(ShutdownMode shutdownMode)
    {
        if (!IsValidShutdownMode(shutdownMode))
            throw std::invalid_argument("shutdownMode");

        ThrowIfShuttingDown("shutdown mode");

        impl_->shutdownMode = shutdownMode;
        return *this;
    }

    // Runtime info

    std::string_view Application::NativeVersion() const noexcept
    {
        const char* version = impl_->library.GetVersion();
        return version ? std::string_view(version) : std::string_view();
    }

    RuntimeInfo Application::GetRuntimeInfo() const
    {
        const native::RuntimeInfo nativeInfo = impl_->library.GetRuntimeInfo();

        ValidateRuntimeInfo(nativeInfo);

        return
        {
            .nativeVersion = CopyString(nativeInfo.nativeVersion),
            .webViewEngine = CopyString(nativeInfo.webViewEngine),
            .webViewRuntimeVersion = CopyString(nativeInfo.webViewRuntimeVersion),
            .platform = CreatePlatformRuntimeInfo(nativeInfo)
        };
    }

    // Menu

    // MainMenu

    const Menu* Application::MainMenu() const noexcept
    {
        return impl_->mainMenu ? &*impl_->mainMenu : nullptr;
    }

    Application& Application::SetMainMenu(const Menu& menu)
    {
        ThrowIfShuttingDown("the main menu");
        detail::ValidateMenu(menu);

        if (!IsRunning())
        {
            impl_->mainMenu = menu;
            return *this;
        }

        GetDispatcher().Invoke([this, menu]
        {
            impl_->ApplyMainMenu(menu);
        });

        return *this;
    }

    Application& Application::ClearMainMenu()
    {
        ThrowIfShuttingDown("the main menu");

        if (!IsRunning())
        {
            impl_->mainMenu.reset();
            impl_->mainMenuCommandIds.clear();
            return *this;
        }

        GetDispatcher().Invoke([this]
        {
            impl_->ClearMainMenu();
        });

        return *this;
    }

    Application& Application::SetMenuItemEnabled(std::string_view id, bool enabled)
    {
        ThrowIfShuttingDown("the main menu");
        const std::string itemId(id);

        if (!impl_->mainMenu)
            throw std::logic_error("The application has no menu.");

        if (!IsRunning())
        {
            MenuItem* item = impl_->mainMenu->FindItemMutable(itemId);
            if (!item)
                throw std::invalid_argument("The menu has no item with the identifier '" + itemId + "'.");

            item->SetEnabled(enabled);
            return *this;
        }

        GetDispatcher().Invoke([this, itemId, enabled]
        {
            MenuItem* item = impl_->mainMenu ? impl_->mainMenu->FindItemMutable(itemId) : nullptr;
            if (!item)
                throw std::invalid_argument("The menu has no item with the identifier '" + itemId + "'.");

            detail::ThrowIfContainerRoleStateChange(*item);

            const auto commandId = detail::FindCommandId(impl_->mainMenuCommandIds, itemId);
            if (!commandId)
                throw std::logic_error("The menu item '" + itemId + "' is not applied.");

            if (!impl_->library.SetMenuItemEnabled(nullptr, *commandId, enabled))
                throw std::runtime_error("The native layer rejected the enabled state of the menu item.");

            item->SetEnabled(enabled);
        });

        return *this;
    }

    Application& Application::SetMenuItemChecked(std::string_view id, bool checked)
    {
        ThrowIfShuttingDown("the main menu");
        const std::string itemId(id);

        if (!impl_->mainMenu)
            throw std::logic_error("The application has no menu.");

        if (!IsRunning())
        {
            MenuItem* item = impl_->mainMenu->FindItemMutable(itemId);
            if (!item)
                throw std::invalid_argument("The menu has no item with the identifier '" + itemId + "'.");

            item->SetChecked(checked);
            return *this;
        }

        GetDispatcher().Invoke([this, itemId, checked]
        {
            MenuItem* item = impl_->mainMenu ? impl_->mainMenu->FindItemMutable(itemId) : nullptr;
            if (!item)
                throw std::invalid_argument("The menu has no item with the identifier '" + itemId + "'.");

            detail::ThrowIfContainerRoleStateChange(*item);

            const auto commandId = detail::FindCommandId(impl_->mainMenuCommandIds, itemId);
            if (!commandId)
                throw std::logic_error("The menu item '" + itemId + "' is not applied.");

            if (!impl_->library.SetMenuItemChecked(nullptr, *commandId, checked))
                throw std::runtime_error("The native layer rejected the checked state of the menu item.");

            item->SetChecked(checked);
        });

        return *this;
    }

    Application& Application::SetMenuItemText(std::string_view id, std::string_view text)
    {
        ThrowIfShuttingDown("the main menu");
        if (text.empty())
            throw std::invalid_argument("A menu item requires a title.");

        const std::string itemId(id);
        const std::string value(text);

        if (!impl_->mainMenu)
            throw std::logic_error("The application has no menu.");

        if (!IsRunning())
        {
            MenuItem* item = impl_->mainMenu->FindItemMutable(itemId);
            if (!item)
                throw std::invalid_argument("The menu has no item with the identifier '" + itemId + "'.");

            item->SetText(value);
            return *this;
        }

        GetDispatcher().Invoke([this, itemId, value]
        {
            MenuItem* item = impl_->mainMenu ? impl_->mainMenu->FindItemMutable(itemId) : nullptr;
            if (!item)
                throw std::invalid_argument("The menu has no item with the identifier '" + itemId + "'.");

            detail::ThrowIfContainerRoleStateChange(*item);

            const auto commandId = detail::FindCommandId(impl_->mainMenuCommandIds, itemId);
            if (!commandId)
                throw std::logic_error("The menu item '" + itemId + "' is not applied.");

            if (!impl_->library.SetMenuItemText(nullptr, *commandId, value.c_str()))
                throw std::runtime_error("The native layer rejected the text of the menu item.");

            item->SetText(value);
        });

        return *this;
    }

    // WebView2 runtime

    void Application::SetWebView2RuntimePath(std::string_view path)
    {
        if constexpr (Platform::IsWindows)
        {
            const std::string pathValue(path);
            if (!native::Library::Instance().SetWebView2RuntimePath(pathValue.empty() ? nullptr : pathValue.c_str()))
                throw std::runtime_error("Failed to set the WebView2 runtime path.");
        }
    }

    void Application::SetWebView2RuntimeInstallAllowed(bool allowed)
    {
        native::Library::Instance().SetWebView2RuntimeInstallAllowed(allowed);
    }

    bool Application::IsWebView2RuntimeAvailable()
    {
        return native::Library::Instance().IsWebView2RuntimeAvailable();
    }

    // Runtime state

    bool Application::IsRunning() const noexcept
    {
        return impl_->isRunning.load(std::memory_order_acquire);
    }

    bool Application::IsShuttingDown() const noexcept
    {
        return IsRunning() && impl_->library.ApplicationIsShuttingDown();
    }

    Dispatcher& Application::GetDispatcher() noexcept
    {
        return *impl_->dispatcher;
    }

    const Dispatcher& Application::GetDispatcher() const noexcept
    {
        return *impl_->dispatcher;
    }

    // MainWindow

    Window* Application::MainWindow() const noexcept
    {
        return impl_->mainWindow.load(std::memory_order_acquire);
    }

    Application& Application::SetMainWindow(Window* mainWindow)
    {
        if (IsRunning())
            GetDispatcher().VerifyAccess();

        ThrowIfShuttingDown("the main window");

        impl_->mainWindow.store(mainWindow, std::memory_order_release);
        return *this;
    }

    // Windows

    WindowCollection& Application::Windows() noexcept
    {
        return *impl_->windows;
    }

    const WindowCollection& Application::Windows() const noexcept
    {
        return *impl_->windows;
    }

    // Internals

    void Application::ThrowIfRunning(std::string_view memberName) const
    {
        if (IsRunning())
            throw std::logic_error(std::string(memberName) + " cannot be used after the application has started.");
    }

    void Application::ThrowIfShuttingDown(std::string_view memberName) const
    {
        if (IsShuttingDown())
            throw std::logic_error("Cannot change " + std::string(memberName) + " while the application is shutting down.");
    }

    bool Application::IsMainThread() const noexcept
    {
        // Windows has no process-main-thread requirement: Run() can use an STA thread.
        if constexpr (Platform::IsWindows)
            return true;
        else
            return impl_->library.ApplicationIsMainThread();
    }

    void Application::EnsureApartment()
    {
        if (!impl_->apartment)
            impl_->apartment = std::make_unique<internal::ThreadApartment>(std::this_thread::get_id());

        impl_->apartment->Initialize();
    }

    native::Library& Application::NativeLibrary() const noexcept
    {
        return impl_->library;
    }

    bool Application::ShouldStartMainLoop() const noexcept
    {
        switch (impl_->shutdownMode)
        {
        case ShutdownMode::OnExplicitShutdown:
            return true;

        case ShutdownMode::OnMainWindowClose:
            return false;

        default:
            return !impl_->windows->Empty();
        }
    }

    void Application::CloseWindows()
    {
        const auto windows = impl_->windows->Snapshot();

        for (auto iterator = windows.rbegin(); iterator != windows.rend(); ++iterator)
        {
            Window* window = *iterator;

            if (window)
                window->InternalClose();
        }
    }

    // Run / shutdown

    int Application::Run(Window* mainWindow)
    {
        if (impl_->isRunning.exchange(true, std::memory_order_acq_rel))
            throw std::logic_error("The application is already running.");

        impl_->callbackException = nullptr;

        try
        {
            if (!IsMainThread())
            {
                throw std::runtime_error(Platform::IsMacOS
                    ? "Application::Run must be called on the main thread on macOS."
                    : "Application::Run must be called on the main thread on Linux.");
            }

            // The loop must run on the thread that hosts the windows: the apartment is taken on that
            // thread and cannot be moved afterwards, so the check comes before the apartment.
            GetDispatcher().VerifyAccessToCreateWindow();

            EnsureApartment();

            impl_->library.SetMenuItemInvokedCallback(&Application::Impl::MenuItemInvokedCallback, this);

            if (impl_->mainMenu)
            {
                const Menu mainMenu = *impl_->mainMenu;
                impl_->ApplyMainMenu(mainMenu);
            }

            if (mainWindow)
            {
                // Startup bookkeeping, not a public mutation: the thread is already verified above,
                // and a shutdown in progress can only be the previous run's leftover state, which
                // the native run resets. The public setter's checks do not apply here.
                Window* previousMainWindow = impl_->mainWindow.exchange(mainWindow, std::memory_order_acq_rel);

                try
                {
                    mainWindow->Show();
                }
                catch (...)
                {
                    impl_->mainWindow.store(previousMainWindow, std::memory_order_release);
                    throw;
                }

                // The main window may be closed while it is being created, for example from a
                // Created handler. The implicit shutdown then happens before the native loop
                // exists, so the loop is not started when the shutdown mode says there is nothing
                // to run; with OnExplicitShutdown the application keeps running without windows.
                if (mainWindow->IsClosed() && !ShouldStartMainLoop())
                {
                    impl_->mainWindow.store(nullptr, std::memory_order_release);
                    impl_->isRunning.store(false, std::memory_order_release);
                    return 0;
                }
            }

            auto params = impl_->CreateInitParams(this);
            const int exitCode = impl_->library.ApplicationRun(&params);

            impl_->library.SetMenuItemInvokedCallback(nullptr, nullptr);
            impl_->ClearNotificationStates();

            assert(impl_->windows->Empty());

            if (impl_->callbackException)
                std::rethrow_exception(impl_->callbackException);

            impl_->mainWindow.store(nullptr, std::memory_order_release);
            impl_->isRunning.store(false, std::memory_order_release);

            return exitCode;
        }
        catch (...)
        {
            impl_->ClearNotificationStates();
            impl_->library.SetMenuItemInvokedCallback(nullptr, nullptr);
            impl_->mainWindow.store(nullptr, std::memory_order_release);
            impl_->isRunning.store(false, std::memory_order_release);
            throw;
        }
    }

    void Application::Shutdown(int exitCode, bool force) const noexcept
    {
        impl_->library.ApplicationShutdown(exitCode, force);
    }

    // Native callbacks

    void Application::OnWindowCreated(Window& window, bool registered)
    {
        assert(GetDispatcher().CheckAccess());

        if (registered)
        {
            assert(impl_->windows->Contains(window));
            return;
        }

        assert(!impl_->windows->Contains(window));

        impl_->windows->Add(window);
    }

    void Application::OnWindowClosed(Window& window)
    {
        assert(GetDispatcher().CheckAccess());

        // The snapshot owns an entry only while the native layer has not registered the window:
        // the native collection callback is delivered only inside a running loop, so windows
        // created or closed outside it are removed here.
        if (!window.IsRegisteredNatively())
            impl_->windows->Remove(window);

        assert(!impl_->windows->Contains(window));

        Window* mainWindow = impl_->mainWindow.load(std::memory_order_acquire);
        const bool isMainWindow = mainWindow == &window;

        if (isMainWindow)
            impl_->mainWindow.store(nullptr, std::memory_order_release);

        // Nothing to shut down when the loop never started.
        if (!IsRunning())
            return;

        if (impl_->shutdownMode == ShutdownMode::OnExplicitShutdown)
            return;

        if (impl_->shutdownMode == ShutdownMode::OnMainWindowClose && isMainWindow)
        {
            Shutdown(0, true);
            return;
        }

        if (impl_->shutdownMode == ShutdownMode::OnLastWindowClose && impl_->windows->Empty())
            Shutdown(0, true);
    }

    void Application::OnUnhandledException(std::exception_ptr exception) const noexcept
    {
        impl_->dispatcher->OnUnhandledException(std::move(exception));
    }

    // Notifications

    /*  Contract:
    > 0  request accepted/tracked; callbacks may follow
      0  not shown by policy/state; no callback
     -1  invalid request / ABI / precondition failure; no callback
     -2  native notification backend initialization failure; no callback
     -3  native notification show failure; no callback
    */
    int Application::ShowNotification(std::string_view title, std::string_view body, std::string_view iconPath, std::any state)
    {
        if (title.empty())
            throw std::invalid_argument("title");

        if (body.empty())
            throw std::invalid_argument("body");

        if (!IsRunning() || IsShuttingDown())
            throw std::logic_error("The application is not running.");

        return GetDispatcher().Invoke(
            [this, title = std::string(title), body = std::string(body),
             iconPath = std::string(iconPath), state = std::move(state)]() mutable
            {
                // Checked before anything is allocated, so a disabled notification costs nothing.
                if (!impl_->library.ApplicationGetNotificationsEnabled())
                    return 0;

                const int notificationId = impl_->NewNotificationId();
                Impl::NotificationState* callbackState = nullptr;

                if (state.has_value())
                {
                    auto notificationState = std::make_unique<Impl::NotificationState>(
                        Impl::NotificationState
                        {
                            .id = notificationId,
                            .value = std::move(state)
                        });

                    callbackState = notificationState.get();

                    const auto [_, inserted] = impl_->notificationStates.emplace(notificationId, std::move(notificationState));
                    assert(inserted);

                    if (!inserted)
                        return -1;
                }

                native::NotificationShowParams params{};
                params.size = sizeof(native::NotificationShowParams);
                params.abiVersion = native::NotificationShowParams::NativeAbiVersion;
                params.notificationId = notificationId;
                params.title = title.c_str();
                params.body = body.c_str();
                params.iconPath = iconPath.empty() ? nullptr : iconPath.c_str();
                params.callbackState = callbackState;

                const int result = impl_->library.ApplicationShowNotification(&params);

                if (result <= 0 && callbackState)
                    impl_->notificationStates.erase(notificationId);

                return result;
            });
    }

    // Event handlers

    // Startup Handlers

    Application& Application::RegisterStartupHandler(StartupHandler handler)
    {
        RegisterEventHandler(impl_->startupHandlers, std::move(handler));
        return *this;
    }

    EventToken Application::SubscribeStartupHandler(StartupHandler handler)
    {
        return impl_->eventSubscriptions.Subscribe(impl_->startupHandlers, impl_->startupHandlerSubscriptions, std::move(handler));
    }

    bool Application::UnsubscribeStartupHandler(EventToken token)
    {
        return impl_->eventSubscriptions.Unsubscribe(impl_->startupHandlers, impl_->startupHandlerSubscriptions, token);
    }

    // Shutdown Requested Handlers

    Application& Application::RegisterShutdownRequestedHandler(ShutdownRequestedHandler handler)
    {
        RegisterEventHandler(impl_->shutdownRequestedHandlers, std::move(handler));
        return *this;
    }

    EventToken Application::SubscribeShutdownRequestedHandler(ShutdownRequestedHandler handler)
    {
        return impl_->eventSubscriptions.Subscribe(impl_->shutdownRequestedHandlers, impl_->shutdownRequestedHandlerSubscriptions, std::move(handler));
    }

    bool Application::UnsubscribeShutdownRequestedHandler(EventToken token)
    {
        return impl_->eventSubscriptions.Unsubscribe(impl_->shutdownRequestedHandlers, impl_->shutdownRequestedHandlerSubscriptions, token);
    }

    // Exit Handlers

    Application& Application::RegisterExitHandler(ExitHandler handler)
    {
        RegisterEventHandler(impl_->exitHandlers, std::move(handler));
        return *this;
    }

    EventToken Application::SubscribeExitHandler(ExitHandler handler)
    {
        return impl_->eventSubscriptions.Subscribe(impl_->exitHandlers, impl_->exitHandlerSubscriptions, std::move(handler));
    }

    bool Application::UnsubscribeExitHandler(EventToken token)
    {
        return impl_->eventSubscriptions.Unsubscribe(impl_->exitHandlers, impl_->exitHandlerSubscriptions, token);
    }

    // Notification Activated Handlers

    Application& Application::RegisterNotificationActivatedHandler(NotificationActivatedHandler handler)
    {
        RegisterEventHandler(impl_->notificationActivatedHandlers, std::move(handler));
        return *this;
    }

    EventToken Application::SubscribeNotificationActivatedHandler(NotificationActivatedHandler handler)
    {
        return impl_->eventSubscriptions.Subscribe(impl_->notificationActivatedHandlers, impl_->notificationActivatedHandlerSubscriptions, std::move(handler));
    }

    bool Application::UnsubscribeNotificationActivatedHandler(EventToken token)
    {
        return impl_->eventSubscriptions.Unsubscribe(impl_->notificationActivatedHandlers, impl_->notificationActivatedHandlerSubscriptions, token);
    }

    // Notification Action Activated Handlers

    Application& Application::RegisterNotificationActionActivatedHandler(NotificationActionActivatedHandler handler)
    {
        RegisterEventHandler(impl_->notificationActionActivatedHandlers, std::move(handler));
        return *this;
    }

    EventToken Application::SubscribeNotificationActionActivatedHandler(NotificationActionActivatedHandler handler)
    {
        return impl_->eventSubscriptions.Subscribe(impl_->notificationActionActivatedHandlers, impl_->notificationActionActivatedHandlerSubscriptions, std::move(handler));
    }

    bool Application::UnsubscribeNotificationActionActivatedHandler(EventToken token)
    {
        return impl_->eventSubscriptions.Unsubscribe(impl_->notificationActionActivatedHandlers, impl_->notificationActionActivatedHandlerSubscriptions, token);
    }

    // Notification Input Activated Handlers

    Application& Application::RegisterNotificationInputActivatedHandler(NotificationInputActivatedHandler handler)
    {
        RegisterEventHandler(impl_->notificationInputActivatedHandlers, std::move(handler));
        return *this;
    }

    EventToken Application::SubscribeNotificationInputActivatedHandler(NotificationInputActivatedHandler handler)
    {
        return impl_->eventSubscriptions.Subscribe(impl_->notificationInputActivatedHandlers, impl_->notificationInputActivatedHandlerSubscriptions, std::move(handler));
    }

    bool Application::UnsubscribeNotificationInputActivatedHandler(EventToken token)
    {
        return impl_->eventSubscriptions.Unsubscribe(impl_->notificationInputActivatedHandlers, impl_->notificationInputActivatedHandlerSubscriptions, token);
    }

    // Notification Dismissed Handlers

    Application& Application::RegisterNotificationDismissedHandler(NotificationDismissedHandler handler)
    {
        RegisterEventHandler(impl_->notificationDismissedHandlers, std::move(handler));
        return *this;
    }

    EventToken Application::SubscribeNotificationDismissedHandler(NotificationDismissedHandler handler)
    {
        return impl_->eventSubscriptions.Subscribe(impl_->notificationDismissedHandlers, impl_->notificationDismissedHandlerSubscriptions, std::move(handler));
    }

    bool Application::UnsubscribeNotificationDismissedHandler(EventToken token)
    {
        return impl_->eventSubscriptions.Unsubscribe(impl_->notificationDismissedHandlers, impl_->notificationDismissedHandlerSubscriptions, token);
    }

    // Notification Failed Handlers

    Application& Application::RegisterNotificationFailedHandler(NotificationFailedHandler handler)
    {
        RegisterEventHandler(impl_->notificationFailedHandlers, std::move(handler));
        return *this;
    }

    EventToken Application::SubscribeNotificationFailedHandler(NotificationFailedHandler handler)
    {
        return impl_->eventSubscriptions.Subscribe(impl_->notificationFailedHandlers, impl_->notificationFailedHandlerSubscriptions, std::move(handler));
    }

    bool Application::UnsubscribeNotificationFailedHandler(EventToken token)
    {
        return impl_->eventSubscriptions.Unsubscribe(impl_->notificationFailedHandlers, impl_->notificationFailedHandlerSubscriptions, token);
    }

    // Menu Item Invoked Handlers

    Application& Application::RegisterMenuItemInvokedHandler(MenuItemInvokedHandler handler)
    {
        RegisterEventHandler(impl_->menuItemInvokedHandlers, std::move(handler));
        return *this;
    }

    EventToken Application::SubscribeMenuItemInvokedHandler(MenuItemInvokedHandler handler)
    {
        return impl_->eventSubscriptions.Subscribe(impl_->menuItemInvokedHandlers, impl_->menuItemInvokedHandlerSubscriptions, std::move(handler));
    }

    bool Application::UnsubscribeMenuItemInvokedHandler(EventToken token)
    {
        return impl_->eventSubscriptions.Unsubscribe(impl_->menuItemInvokedHandlers, impl_->menuItemInvokedHandlerSubscriptions, token);
    }

    void Application::OnMenuItemInvoked(void* windowState, std::int32_t commandId)
    {
        MenuItemInvokedEventArgs args;

        // The native layer reports the window for every command raised from it, including the
        // application menu it installed because the window has no menu of its own, so the window
        // map is tried first and the application map is the fallback.
        if (windowState)
        {
            args.window = static_cast<Window*>(windowState);

            if (!args.window->TryGetMenuItemId(commandId, args.itemId))
            {
                const auto iterator = impl_->mainMenuCommandIds.find(commandId);

                if (iterator == impl_->mainMenuCommandIds.end())
                {
#ifndef NDEBUG
                    LogUnknownMenuCommand(commandId, windowState);
#endif
                    return;
                }

                args.itemId = iterator->second;
            }
        }
        else
        {
            const auto iterator = impl_->mainMenuCommandIds.find(commandId);

            if (iterator == impl_->mainMenuCommandIds.end())
            {
#ifndef NDEBUG
                LogUnknownMenuCommand(commandId, windowState);
#endif
                return;
            }

            args.itemId = iterator->second;
        }

        impl_->menuItemInvokedHandlers(args);
    }
}