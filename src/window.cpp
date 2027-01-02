#include <photinox/window.hpp>

#include <photinox/application.hpp>
#include <photinox/dispatcher.hpp>
#include <photinox/platform.hpp>

#include "native/library.hpp"
#include "native/script.hpp"
#include "native/window.hpp"

#include "event_subscription.internal.hpp"
#include "menu.internal.hpp"
#include "platform_paths.internal.hpp"
#include "script_exception.internal.hpp"

#include <eventpp/callbacklist.h>

#include <algorithm>
#include <cassert>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <deque>
#include <exception>
#include <filesystem>
#include <future>
#include <limits>
#include <memory>
#include <optional>
#include <ranges>
#include <stdexcept>
#include <string>
#include <system_error>
#include <unordered_map>
#include <utility>
#include <vector>

namespace photinox
{
    namespace
    {
        bool IsValidWindowState(WindowState state) noexcept
        {
            switch (state)
            {
                case WindowState::Normal:
                case WindowState::Minimized:
                case WindowState::Maximized:
                case WindowState::FullScreen:
                    return true;
                default:
                    return false;
            }
        }

        bool IsValidWindowEdge(WindowEdge edge) noexcept
        {
            switch (edge)
            {
                case WindowEdge::Top:
                case WindowEdge::Bottom:
                case WindowEdge::Left:
                case WindowEdge::Right:
                case WindowEdge::TopLeft:
                case WindowEdge::TopRight:
                case WindowEdge::BottomLeft:
                case WindowEdge::BottomRight:
                    return true;
                default:
                    return false;
            }
        }

        std::string NormalizeScheme(std::string_view scheme)
        {
            std::string result(scheme);

            std::ranges::transform(result, result.begin(), [](unsigned char value)
            {
                return static_cast<char>(std::tolower(value));
            });

            return result;
        }

        bool IsAsciiAlpha(unsigned char character) noexcept
        {
            return (character >= 'A' && character <= 'Z') || (character >= 'a' && character <= 'z');
        }

        bool IsAsciiDigit(unsigned char character) noexcept
        {
            return character >= '0' && character <= '9';
        }

        bool IsValidSchemeName(std::string_view value) noexcept
        {
            if (value.empty() || !IsAsciiAlpha(static_cast<unsigned char>(value.front())))
                return false;

            for (const char valueChar : value.substr(1))
            {
                const unsigned char character = static_cast<unsigned char>(valueChar);

                if (!IsAsciiAlpha(character) && !IsAsciiDigit(character) &&
                    character != '+' && character != '-' && character != '.')
                {
                    return false;
                }
            }

            return true;
        }

        bool IsReservedScheme(std::string_view scheme) noexcept
        {
            return scheme == "http" || scheme == "https" || scheme == "file";
        }

        bool TryGetUriScheme(std::string_view value, std::string& scheme)
        {
            if (value.find("://") == std::string_view::npos)
                return false;

            const std::size_t colonPosition = value.find(':');

            if (colonPosition == std::string_view::npos)
                return false;

            scheme = NormalizeScheme(value.substr(0, colonPosition));
            return IsValidSchemeName(scheme);
        }

        struct GetMonitorsState
        {
            std::vector<Monitor> monitors;
            std::exception_ptr exception;
        };

        bool GetMonitorCallback(const Monitor* monitor, void* state) noexcept
        {
            assert(monitor);
            assert(state);

            if (!monitor || !state)
                return false;

            auto& callbackState = *static_cast<GetMonitorsState*>(state);

            try
            {
                callbackState.monitors.push_back(*monitor);
                return true;
            }
            catch (...)
            {
                callbackState.exception = std::current_exception();
                return false;
            }
        }

        std::string_view TrimAsciiWhitespace(std::string_view value) noexcept
        {
            while (!value.empty() && std::isspace(static_cast<unsigned char>(value.front())))
                value.remove_prefix(1);

            while (!value.empty() && std::isspace(static_cast<unsigned char>(value.back())))
                value.remove_suffix(1);

            return value;
        }

        std::string NormalizeFileExtension(std::string_view extension)
        {
            extension = TrimAsciiWhitespace(extension);

            if constexpr (Platform::IsMacOS)
            {
                if (extension == "*")
                    return {};

                while (!extension.empty() && (extension.front() == '*' || extension.front() == '.'))
                    extension.remove_prefix(1);

                return std::string(extension);
            }
            else
            {
                if (extension == "*")
                    return "*";

                while (!extension.empty() && extension.front() == '*')
                    extension.remove_prefix(1);

                if (extension.empty())
                    return {};

                if (extension.front() == '.')
                    return "*" + std::string(extension);

                return "*." + std::string(extension);
            }
        }

        std::vector<std::string> CreateNativeFilters(std::span<const FileDialogFilter> filters)
        {
            std::vector<std::string> result;

            for (const FileDialogFilter& filter : filters)
            {
                if constexpr (Platform::IsMacOS)
                {
                    for (const std::string& extension : filter.extensions)
                    {
                        const std::string_view value = TrimAsciiWhitespace(extension);

                        if (value == "*")
                            return {};

                        std::string normalizedExtension = NormalizeFileExtension(value);

                        if (!normalizedExtension.empty())
                            result.push_back(std::move(normalizedExtension));
                    }
                }
                else
                {
                    const std::string_view name = TrimAsciiWhitespace(filter.name);

                    if (name.empty())
                        continue;

                    std::string extensions;

                    for (const std::string& extension : filter.extensions)
                    {
                        std::string normalizedExtension = NormalizeFileExtension(extension);

                        if (normalizedExtension.empty())
                            continue;

                        if (!extensions.empty())
                            extensions += ';';

                        extensions += normalizedExtension;
                    }

                    if (!extensions.empty())
                        result.push_back(std::string(name) + "|" + extensions);
                }
            }

            return result;
        }

        std::vector<native::Utf8String> GetStringPointers(const std::vector<std::string>& values)
        {
            std::vector<native::Utf8String> result;
            result.reserve(values.size());

            for (const std::string& value : values)
                result.push_back(value.c_str());

            return result;
        }

        constexpr std::string_view ScriptClosedMessage =
            "The script operation could not complete because the window was closed.";
        constexpr std::string_view ScriptNotAvailableMessage =
            "The script operation cannot run because the web view or engine call is not available right now.";
        constexpr std::string_view ScriptNotSupportedWindowsMessage =
            "The installed WebView2 Runtime does not provide ICoreWebView2_21 (ExecuteScriptWithResult).";
        constexpr std::string_view ScriptNotSupportedMessage =
            "The script operation is not supported by the web engine.";
        constexpr std::string_view ScriptInvalidArgumentMessage =
            "The script operation was rejected by the native layer.";
        constexpr std::string_view ScriptWrongThreadMessage =
            "The script operation must be called on the UI thread.";

        // Per-call state of one ExecuteScriptAsync operation. The creator owns it until
        // Photino_ExecuteScript accepts the operation (returns Ok); after that the native terminal
        // callback owns it and deletes it before returning. An immediate rejection never invokes
        // the callback, so the starting side keeps ownership and deletes it itself.
        struct ScriptOperationContext final
        {
            std::promise<std::string> promise;
        };

        void ResolveScriptOperation(ScriptOperationContext& context,
            native::ScriptStatus status,
            native::Utf8String resultJson,
            native::Utf8String exceptionJson,
            const bool immediate) noexcept
        {
            try
            {
                switch (status)
                {
                    case native::ScriptStatus::Ok:
                        // Native guarantees JSON text for Ok ("null" for null/undefined/cycles).
                        context.promise.set_value(resultJson ? std::string(resultJson) : std::string("null"));
                        break;
                    case native::ScriptStatus::JavaScriptException:
                        context.promise.set_exception(std::make_exception_ptr(detail::CreateScriptException(
                            exceptionJson ? std::string_view(exceptionJson) : std::string_view{})));
                        break;
                    case native::ScriptStatus::Closed:
                        context.promise.set_exception(std::make_exception_ptr(std::logic_error(std::string(ScriptClosedMessage))));
                        break;
                    case native::ScriptStatus::NotSupported:
                    {
                        // An immediate rejection has no diagnostic payload; the callback path carries
                        // the engine diagnostic (or falls back to the generic message when it is
                        // missing or unreadable).
                        const std::string message = detail::ReadScriptDiagnosticMessage(
                            exceptionJson ? std::string_view(exceptionJson) : std::string_view{},
                            immediate && Platform::IsWindows ? ScriptNotSupportedWindowsMessage : ScriptNotSupportedMessage);
                        context.promise.set_exception(std::make_exception_ptr(std::runtime_error(message)));
                        break;
                    }
                    case native::ScriptStatus::NotAvailable:
                        context.promise.set_exception(std::make_exception_ptr(std::runtime_error(std::string(ScriptNotAvailableMessage))));
                        break;
                    case native::ScriptStatus::InvalidArgument:
                        context.promise.set_exception(std::make_exception_ptr(std::invalid_argument(std::string(ScriptInvalidArgumentMessage))));
                        break;
                    case native::ScriptStatus::WrongThread:
                        context.promise.set_exception(std::make_exception_ptr(std::runtime_error(std::string(ScriptWrongThreadMessage))));
                        break;
                    default:
                        context.promise.set_exception(std::make_exception_ptr(std::runtime_error(
                            "Unknown script status: " + std::to_string(static_cast<int>(status)) + ".")));
                        break;
                }
            }
            catch (...)
            {
                // A duplicate completion must not escape the C ABI callback. If the value
                // construction failed before the promise was satisfied, report the failure instead
                // of leaving the future pending.
                try
                {
                    context.promise.set_exception(std::current_exception());
                }
                catch (...)
                {
                }
            }
        }

        // Releases a context that native will never pass to the terminal callback and faults its
        // future with the mapped status.
        void FailScriptOperation(ScriptOperationContext* context,
            native::ScriptStatus status,
            native::Utf8String exceptionJson = nullptr) noexcept
        {
            std::unique_ptr<ScriptOperationContext> owned(context);
            ResolveScriptOperation(*owned, status, nullptr, exceptionJson, true);
        }

        // Native terminal callback: resolves the promise and frees the per-call state. After this
        // callback returns native never touches state again.
        void OnScriptCompleted(native::ScriptStatus status,
            native::Utf8String resultJson,
            native::Utf8String exceptionJson,
            void* state) noexcept
        {
            assert(state);

            if (!state)
                return;

            std::unique_ptr<ScriptOperationContext> context(static_cast<ScriptOperationContext*>(state));
            ResolveScriptOperation(*context, status, resultJson, exceptionJson, false);
        }

    } // namespace

    class Window::Impl final
    {
    public:
        explicit Impl(Application& application, Window* parent)
            : application(application),
            parent(parent)
        {
        }

        Application& application;
        Window* parent;

        std::string title = "PhotinoX";
        std::string iconFile;
        std::string startString;
        std::string startUrl;
        std::string userDataFolder = detail::GetDefaultUserDataFolder();
        std::string userAgent = "PhotinoX WebView";
        std::string browserControlInitParameters;

        Point location;
        Size size;
        Size minSize;
        Size maxSize
        {
            .width = std::numeric_limits<int>::max(),
            .height = std::numeric_limits<int>::max()
        };

        WindowState windowState = WindowState::Normal;

        int linuxChromelessDragRegionHeight = 0;
        int linuxChromelessDragRegionLeftInset = 0;
        int linuxChromelessDragRegionTopInset = 0;
        int linuxChromelessDragRegionRightInset = 0;
        int linuxChromelessResizeBorderThickness = 8;

        bool resizable = true;
        bool topmost = false;
        bool centerOnInitialize = false;
        bool useOsDefaultLocation = true;
        bool useOsDefaultSize = true;
        bool useNativeWindowOwner = false;
        bool chromeless = false;
        bool transparent = false;

        void* nativeInstance = nullptr;

        int zoom = 100;
        bool contextMenuEnabled = true;
        bool zoomEnabled = true;
        bool statusBarEnabled = true;
        bool devToolsEnabled = true;

        bool grantBrowserPermissions = true;
        bool mediaAutoplayEnabled = true;
        bool fileSystemAccessEnabled = true;
        bool webSecurityEnabled = true;
        bool javascriptClipboardAccessEnabled = true;
        bool mediaStreamEnabled = true;
        bool smoothScrollingEnabled = true;
        bool ignoreCertificateErrorsEnabled = false;

        bool browserAcceleratorKeysEnabled = true;
        bool generalAutofillEnabled = true;
        bool passwordAutosaveEnabled = false;
        bool reputationCheckingRequired = true;

        std::unordered_map<std::string, CustomSchemeHandler> customSchemes;

        std::optional<Menu> menu;
        std::unordered_map<std::int32_t, std::string> menuCommandIds;

        using WindowHandlerList = eventpp::CallbackList<void()>;
        using ClosingHandlerList = eventpp::CallbackList<void(ClosingEventArgs&)>;

        using SizeChangedHandlerList = eventpp::CallbackList<void(const SizeChangedEventArgs&)>;
        using LocationChangedHandlerList = eventpp::CallbackList<void(const LocationChangedEventArgs&)>;
        using StateChangedHandlerList = eventpp::CallbackList<void(const StateChangedEventArgs&)>;

        using WebMessageReceivedHandlerList = eventpp::CallbackList<void(const WebMessageReceivedEventArgs&)>;
        using NavigationStartingHandlerList = eventpp::CallbackList<void(NavigationStartingEventArgs&)>;
        using NewWindowRequestedHandlerList = eventpp::CallbackList<void(const NewWindowRequestedEventArgs&)>;
        using ContentLoadingHandlerList = eventpp::CallbackList<void(const ContentLoadingEventArgs&)>;
        using ContentLoadedHandlerList = eventpp::CallbackList<void(const ContentLoadedEventArgs&)>;
        using WebViewAttachFailedHandlerList = eventpp::CallbackList<void(const WebViewAttachFailedEventArgs&)>;
        using ZoomChangedHandlerList = eventpp::CallbackList<void(const ZoomChangedEventArgs&)>;
        using ContentLoadFailedHandlerList = eventpp::CallbackList<void(const ContentLoadFailedEventArgs&)>;

        WindowHandlerList creatingHandlers;
        WindowHandlerList createdHandlers;
        ClosingHandlerList closingHandlers;
        WindowHandlerList closedHandlers;
        WindowHandlerList activatedHandlers;
        WindowHandlerList deactivatedHandlers;
        SizeChangedHandlerList sizeChangedHandlers;
        LocationChangedHandlerList locationChangedHandlers;
        WindowHandlerList maximizedHandlers;
        WindowHandlerList restoredHandlers;
        WindowHandlerList minimizedHandlers;
        WindowHandlerList fullScreenEnteredHandlers;
        WindowHandlerList fullScreenExitedHandlers;
        StateChangedHandlerList stateChangedHandlers;
        WebMessageReceivedHandlerList webMessageReceivedHandlers;
        NavigationStartingHandlerList navigationStartingHandlers;
        NewWindowRequestedHandlerList newWindowRequestedHandlers;
        ContentLoadingHandlerList contentLoadingHandlers;
        ContentLoadedHandlerList contentLoadedHandlers;
        ContentLoadedHandlerList initialContentLoadedHandlers;
        WebViewAttachFailedHandlerList webViewAttachFailedHandlers;
        ZoomChangedHandlerList zoomChangedHandlers;
        ContentLoadFailedHandlerList contentLoadFailedHandlers;

        EventSubscriptionRegistry eventSubscriptions;

        std::unordered_map<std::uint64_t, WindowHandlerList::Handle> creatingHandlerSubscriptions;
        std::unordered_map<std::uint64_t, WindowHandlerList::Handle> createdHandlerSubscriptions;
        std::unordered_map<std::uint64_t, ClosingHandlerList::Handle> closingHandlerSubscriptions;
        std::unordered_map<std::uint64_t, WindowHandlerList::Handle> closedHandlerSubscriptions;
        std::unordered_map<std::uint64_t, WindowHandlerList::Handle> activatedHandlerSubscriptions;
        std::unordered_map<std::uint64_t, WindowHandlerList::Handle> deactivatedHandlerSubscriptions;
        std::unordered_map<std::uint64_t, SizeChangedHandlerList::Handle> sizeChangedHandlerSubscriptions;
        std::unordered_map<std::uint64_t, LocationChangedHandlerList::Handle> locationChangedHandlerSubscriptions;
        std::unordered_map<std::uint64_t, WindowHandlerList::Handle> maximizedHandlerSubscriptions;
        std::unordered_map<std::uint64_t, WindowHandlerList::Handle> restoredHandlerSubscriptions;
        std::unordered_map<std::uint64_t, WindowHandlerList::Handle> minimizedHandlerSubscriptions;
        std::unordered_map<std::uint64_t, WindowHandlerList::Handle> fullScreenEnteredHandlerSubscriptions;
        std::unordered_map<std::uint64_t, WindowHandlerList::Handle> fullScreenExitedHandlerSubscriptions;
        std::unordered_map<std::uint64_t, StateChangedHandlerList::Handle> stateChangedHandlerSubscriptions;
        std::unordered_map<std::uint64_t, WebMessageReceivedHandlerList::Handle> webMessageReceivedHandlerSubscriptions;
        std::unordered_map<std::uint64_t, NavigationStartingHandlerList::Handle> navigationStartingHandlerSubscriptions;
        std::unordered_map<std::uint64_t, NewWindowRequestedHandlerList::Handle> newWindowRequestedHandlerSubscriptions;
        std::unordered_map<std::uint64_t, ContentLoadingHandlerList::Handle> contentLoadingHandlerSubscriptions;
        std::unordered_map<std::uint64_t, ContentLoadedHandlerList::Handle> contentLoadedHandlerSubscriptions;
        std::unordered_map<std::uint64_t, ContentLoadedHandlerList::Handle> initialContentLoadedHandlerSubscriptions;
        std::unordered_map<std::uint64_t, WebViewAttachFailedHandlerList::Handle> webViewAttachFailedHandlerSubscriptions;
        std::unordered_map<std::uint64_t, ZoomChangedHandlerList::Handle> zoomChangedHandlerSubscriptions;
        std::unordered_map<std::uint64_t, ContentLoadFailedHandlerList::Handle> contentLoadFailedHandlerSubscriptions;

        bool isCreating = false;
        // Set while the native window is being constructed: a menu assigned in that window, including
        // from a Created handler, is stored in the model and applied once after the constructor returns.
        bool isInitializing = false;
        bool isClosed = false;
        bool forceClose = false;
        bool registeredNatively = false;
        bool initialContentLoadedRaised = false;

        // Kept after the native window is gone: WebViewAttachErrorCode() reports it once the native
        // instance can no longer be asked.
        int webViewAttachErrorCode = 0;

        void ApplyMenu(const Menu& value)
        {
            std::vector<native::MenuItemInitParams> items;
            std::deque<std::string> strings;
            std::unordered_map<std::int32_t, std::string> commandIds;

            detail::SerializeMenu(value, items, strings, commandIds);

            if (!NativeLibrary().SetMenu(nativeInstance, items.empty() ? nullptr : items.data(), static_cast<int>(items.size())))
                throw std::runtime_error("The native layer rejected the window menu.");

            menu = value;
            menuCommandIds = std::move(commandIds);
        }

        void ClearMenu()
        {
            if (!NativeLibrary().SetMenu(nativeInstance, nullptr, 0))
                throw std::runtime_error("The native layer rejected the window menu.");

            menu.reset();
            menuCommandIds.clear();
        }

        native::WindowInitParams CreateInitParams(Window* window, bool showOnInitialize) noexcept
        {
            native::WindowInitParams params{};

            params.size = sizeof(native::WindowInitParams);
            params.abiVersion = native::WindowInitParams::NativeAbiVersion;

            params.parentInstance =
                parent && parent->impl_->nativeInstance
                ? parent->impl_->nativeInstance
                : nullptr;

            params.callbacks.createdHandler = CreatedCallback;
            params.callbacks.closingHandler = ClosingCallback;
            params.callbacks.closedHandler = ClosedCallback;
            params.callbacks.focusInHandler = FocusInCallback;
            params.callbacks.focusOutHandler = FocusOutCallback;
            params.callbacks.resizedHandler = ResizedCallback;
            params.callbacks.movedHandler = MovedCallback;
            params.callbacks.maximizedHandler = MaximizedCallback;
            params.callbacks.restoredHandler = RestoredCallback;
            params.callbacks.minimizedHandler = MinimizedCallback;
            params.callbacks.fullScreenChangedHandler = FullScreenChangedCallback;
            params.callbacks.stateChangedHandler = StateChangedCallback;
            params.callbacks.webMessageReceivedHandler = WebMessageReceivedCallback;
            params.callbacks.customSchemeHandler = CustomSchemeCallback;
            params.callbacks.navigationStartingHandler = NavigationStartingCallback;
            params.callbacks.newWindowRequestedHandler = NewWindowRequestedCallback;
            params.callbacks.contentLoadingHandler = ContentLoadingCallback;
            params.callbacks.contentLoadedHandler = ContentLoadedCallback;
            params.callbacks.webViewAttachFailedHandler = WebViewAttachFailedCallback;
            params.callbacks.zoomChangedHandler = ZoomChangedCallback;
            params.callbacks.contentLoadFailedHandler = ContentLoadFailedCallback;

            params.callbacks.callbackState = window;

            params.window.title = title.c_str();
            params.window.iconFile = iconFile.empty() ? nullptr : iconFile.c_str();
            params.window.chromeless = chromeless;
            params.window.transparent = transparent;
            params.window.useNativeWindowOwner = useNativeWindowOwner;
            params.window.showOnInitialize = showOnInitialize;

            params.linuxChromeless.dragRegionHeight = linuxChromelessDragRegionHeight;
            params.linuxChromeless.dragRegionLeftInset = linuxChromelessDragRegionLeftInset;
            params.linuxChromeless.dragRegionTopInset = linuxChromelessDragRegionTopInset;
            params.linuxChromeless.dragRegionRightInset = linuxChromelessDragRegionRightInset;
            params.linuxChromeless.resizeBorderThickness = linuxChromelessResizeBorderThickness;

            params.geometry.left = location.x;
            params.geometry.top = location.y;
            params.geometry.width = size.width;
            params.geometry.height = size.height;
            params.geometry.minWidth = minSize.width;
            params.geometry.minHeight = minSize.height;
            params.geometry.maxWidth = maxSize.width;
            params.geometry.maxHeight = maxSize.height;
            params.geometry.windowState = windowState;
            params.geometry.centerOnInitialize = centerOnInitialize;
            params.geometry.resizable = resizable;
            params.geometry.topmost = topmost;
            params.geometry.useOsDefaultLocation = useOsDefaultLocation;
            params.geometry.useOsDefaultSize = useOsDefaultSize;

            params.browser.startString = startString.empty() ? nullptr : startString.c_str();
            params.browser.startUrl = startUrl.empty() ? nullptr : startUrl.c_str();
            params.browser.userDataFolder = userDataFolder.empty() ? nullptr : userDataFolder.c_str();
            params.browser.userAgent = userAgent.empty() ? nullptr : userAgent.c_str();
            params.browser.controlInitParameters = browserControlInitParameters.empty() ? nullptr : browserControlInitParameters.c_str();

            params.browser.zoom = zoom;
            params.browser.zoomEnabled = zoomEnabled;
            params.browser.contextMenuEnabled = contextMenuEnabled;
            params.browser.statusBarEnabled = statusBarEnabled;
            params.browser.devToolsEnabled = devToolsEnabled;

            params.browser.grantBrowserPermissions = grantBrowserPermissions;
            params.browser.mediaAutoplayEnabled = mediaAutoplayEnabled;
            params.browser.fileSystemAccessEnabled = fileSystemAccessEnabled;
            params.browser.webSecurityEnabled = webSecurityEnabled;
            params.browser.javascriptClipboardAccessEnabled = javascriptClipboardAccessEnabled;
            params.browser.mediaStreamEnabled = mediaStreamEnabled;
            params.browser.smoothScrollingEnabled = smoothScrollingEnabled;
            params.browser.ignoreCertificateErrorsEnabled = ignoreCertificateErrorsEnabled;

            params.browser.browserAcceleratorKeysEnabled = browserAcceleratorKeysEnabled;
            params.browser.generalAutofillEnabled = generalAutofillEnabled;
            params.browser.passwordAutosaveEnabled = passwordAutosaveEnabled;
            params.browser.reputationCheckingRequired = reputationCheckingRequired;

            std::size_t customSchemeIndex = 0;
            for (const auto& [scheme, handler] : customSchemes)
            {
                assert(handler);
                assert(customSchemeIndex < native::MaxCustomSchemeNames);
                params.browser.customSchemeNames[customSchemeIndex++] = scheme.c_str();
            }

            return params;
        }

        void ValidateStartupParameters() const
        {
            // Every rule is collected before throwing: the caller gets the whole list instead of
            // the first problem, the same way the managed binding reports its parameter errors.
            std::vector<std::string> errors;

            if (TrimAsciiWhitespace(startString).empty() && TrimAsciiWhitespace(startUrl).empty())
            {
                errors.emplace_back(
                    "An initial URL or HTML string must be supplied in StartUrl or StartString for the browser control to navigate to.");
            }

            if (!IsValidWindowState(windowState))
                errors.emplace_back("Invalid WindowState value: " + std::to_string(static_cast<int>(windowState)) + ".");

            std::error_code iconError;
            const bool iconExists = std::filesystem::is_regular_file(iconFile, iconError);

            if (!TrimAsciiWhitespace(iconFile).empty() && !iconExists)
                errors.emplace_back("IconFile: " + iconFile + " cannot be found.");

            if (centerOnInitialize && useOsDefaultLocation)
                errors.emplace_back("CenterOnInitialize cannot be used with UseOsDefaultLocation.");

            if (size.width < 0)
                errors.emplace_back("Width cannot be negative. Width: " + std::to_string(size.width) + ".");

            if (size.height < 0)
                errors.emplace_back("Height cannot be negative. Height: " + std::to_string(size.height) + ".");

            if (minSize.width < 0)
                errors.emplace_back("MinWidth cannot be negative. MinWidth: " + std::to_string(minSize.width) + ".");

            if (minSize.height < 0)
                errors.emplace_back("MinHeight cannot be negative. MinHeight: " + std::to_string(minSize.height) + ".");

            if (maxSize.width < 0)
                errors.emplace_back("MaxWidth cannot be negative. MaxWidth: " + std::to_string(maxSize.width) + ".");

            if (maxSize.height < 0)
                errors.emplace_back("MaxHeight cannot be negative. MaxHeight: " + std::to_string(maxSize.height) + ".");

            if (minSize.width > maxSize.width)
            {
                errors.emplace_back("MinWidth cannot be greater than MaxWidth. MinWidth: " + std::to_string(minSize.width) +
                                    ", MaxWidth: " + std::to_string(maxSize.width) + ".");
            }

            if (minSize.height > maxSize.height)
            {
                errors.emplace_back("MinHeight cannot be greater than MaxHeight. MinHeight: " + std::to_string(minSize.height) +
                                    ", MaxHeight: " + std::to_string(maxSize.height) + ".");
            }
            // Platform policy: only Windows rejects these combinations; the Linux and macOS
            // backends have no such restriction.
#ifdef _WIN32
            if (chromeless && (useOsDefaultLocation || useOsDefaultSize))
            {
                errors.emplace_back("Chromeless cannot be used with UseOsDefaultLocation or UseOsDefaultSize on Windows. "
                                    "Size and location must be specified.");
            }

            if (transparent && !chromeless)
                errors.emplace_back("Transparent windows must be chromeless on Windows.");
#endif
            // Field sanity, not platform policy: checked on every platform, so a bad value meant
            // for Linux is caught by a Windows or macOS build as well.
            if (linuxChromelessDragRegionHeight < 0)
            {
                errors.emplace_back("DragRegionHeight cannot be negative. DragRegionHeight: " +
                                    std::to_string(linuxChromelessDragRegionHeight) + ".");
            }

            if (linuxChromelessDragRegionLeftInset < 0)
            {
                errors.emplace_back("DragRegionLeftInset cannot be negative. DragRegionLeftInset: " +
                                    std::to_string(linuxChromelessDragRegionLeftInset) + ".");
            }

            if (linuxChromelessDragRegionTopInset < 0)
            {
                errors.emplace_back("DragRegionTopInset cannot be negative. DragRegionTopInset: " +
                                    std::to_string(linuxChromelessDragRegionTopInset) + ".");
            }

            if (linuxChromelessDragRegionRightInset < 0)
            {
                errors.emplace_back("DragRegionRightInset cannot be negative. DragRegionRightInset: " +
                                    std::to_string(linuxChromelessDragRegionRightInset) + ".");
            }

            if (linuxChromelessResizeBorderThickness < 0)
            {
                errors.emplace_back("ResizeBorderThickness cannot be negative. ResizeBorderThickness: " +
                                    std::to_string(linuxChromelessResizeBorderThickness) + ".");
            }

            if (errors.empty())
                return;

            std::string message = "The window startup parameters are invalid:";

            for (const auto& error : errors)
                message += "\n- " + error;

            throw std::invalid_argument(message);
        }

        void ThrowIfClosed(std::string_view memberName) const
        {
            if (isClosed)
                throw std::logic_error(std::string(memberName) + " cannot be called after the window has been closed.");
        }

        void ThrowIfInitialized(std::string_view memberName) const
        {
            if (nativeInstance)
                throw std::logic_error(std::string(memberName) + " cannot be called after the window has been initialized.");
        }

        void ThrowIfNotInitialized(std::string_view memberName) const
        {
            if (!nativeInstance)
                throw std::logic_error(std::string(memberName) + " cannot be called before the window is initialized.");
        }

        void ThrowIfClosedOrInitialized(std::string_view memberName) const
        {
            ThrowIfClosed(memberName);
            ThrowIfInitialized(memberName);
        }

        void ThrowIfClosedOrNotInitialized(std::string_view memberName) const
        {
            ThrowIfClosed(memberName);
            ThrowIfNotInitialized(memberName);
        }

        [[nodiscard]] native::Library& NativeLibrary() const noexcept
        {
            return application.NativeLibrary();
        }

    private:

        template<typename TCallback>
        static void InvokeEvent(Application& application, TCallback&& callback) noexcept
        {
            try
            {
                std::forward<TCallback>(callback)();
            }
            catch (...)
            {
                application.OnUnhandledException(std::current_exception());
            }
        }

        template<typename TResult, typename TCallback>
        static TResult InvokeEventResult(Application& application, TResult fallback, TCallback&& callback) noexcept
        {
            try
            {
                return std::forward<TCallback>(callback)();
            }
            catch (...)
            {
                application.OnUnhandledException(std::current_exception());
                return fallback;
            }
        }

        template<typename TCallback>
        static bool InvokeCancelableEvent(Application& application, TCallback&& callback) noexcept
        {
            try
            {
                return std::forward<TCallback>(callback)();
            }
            catch (...)
            {
                application.OnUnhandledException(std::current_exception());
                return false;
            }
        }

        static void CreatedCallback(void* instance, bool registered, void* state) noexcept
        {
            assert(instance);

            auto& window = *static_cast<Window*>(state);
            auto& impl = *window.impl_;

            assert(!impl.nativeInstance);

            impl.nativeInstance = instance;
            impl.registeredNatively = registered;

            InvokeEvent(impl.application, [&impl, &window, registered]
            {
                impl.application.OnWindowCreated(window, registered);
                impl.createdHandlers();
            });

        }

        static bool ClosingCallback(void* state) noexcept
        {
            auto& window = *static_cast<Window*>(state);
            auto& impl = *window.impl_;

            if (impl.forceClose)
                return false;

            return InvokeCancelableEvent(impl.application, [&impl]
            {
                ClosingEventArgs args;
                impl.closingHandlers(args);
                return args.cancel;
            });
        }

        static void ClosedCallback(void* state) noexcept
        {
            auto& window = *static_cast<Window*>(state);
            auto& impl = *window.impl_;

            assert(impl.nativeInstance);

            impl.nativeInstance = nullptr;
            impl.isClosed = true;
            impl.forceClose = false;

            InvokeEvent(impl.application, [&impl]
            {
                impl.closedHandlers();
            });

            InvokeEvent(impl.application, [&impl, &window]
            {
                impl.application.OnWindowClosed(window);
            });
        }

        static void FocusInCallback(void* state) noexcept
        {
            auto& window = *static_cast<Window*>(state);
            auto& impl = *window.impl_;

            InvokeEvent(impl.application, [&impl]
            {
                impl.activatedHandlers();
            });
        }

        static void FocusOutCallback(void* state) noexcept
        {
            auto& window = *static_cast<Window*>(state);
            auto& impl = *window.impl_;

            InvokeEvent(impl.application, [&impl]
            {
                impl.deactivatedHandlers();
            });
        }

        static void ResizedCallback(int width, int height, void* state) noexcept
        {
            auto& window = *static_cast<Window*>(state);
            auto& impl = *window.impl_;

            const Size size
            {
                .width = width,
                .height = height
            };

            impl.size = size;

            InvokeEvent(impl.application, [&impl, size]
            {
                const SizeChangedEventArgs args
                {
                    .size = size
                };

                impl.sizeChangedHandlers(args);
            });
        }

        static void MovedCallback(int x, int y, void* state) noexcept
        {
            auto& window = *static_cast<Window*>(state);
            auto& impl = *window.impl_;

            const Point location
            {
                .x = x,
                .y = y
            };

            impl.location = location;

            InvokeEvent(impl.application, [&impl, location]
            {
                const LocationChangedEventArgs args
                {
                    .location = location
                };

                impl.locationChangedHandlers(args);
            });
        }

        static void MaximizedCallback(void* state) noexcept
        {
            auto& window = *static_cast<Window*>(state);
            auto& impl = *window.impl_;

            InvokeEvent(impl.application, [&impl]
            {
                impl.maximizedHandlers();
            });
        }

        static void RestoredCallback(void* state) noexcept
        {
            auto& window = *static_cast<Window*>(state);
            auto& impl = *window.impl_;

            InvokeEvent(impl.application, [&impl]
            {
                impl.restoredHandlers();
            });
        }

        static void MinimizedCallback(void* state) noexcept
        {
            auto& window = *static_cast<Window*>(state);
            auto& impl = *window.impl_;

            InvokeEvent(impl.application, [&impl]
            {
                impl.minimizedHandlers();
            });
        }

        static void FullScreenChangedCallback(bool fullScreen, void* state) noexcept
        {
            auto& window = *static_cast<Window*>(state);
            auto& impl = *window.impl_;

            InvokeEvent(impl.application, [&impl, fullScreen]
            {
                if (fullScreen)
                    impl.fullScreenEnteredHandlers();
                else
                    impl.fullScreenExitedHandlers();
            });
        }

        static void StateChangedCallback(WindowState oldState, WindowState newState, void* state) noexcept
        {
            auto& window = *static_cast<Window*>(state);
            auto& impl = *window.impl_;

            impl.windowState = newState;

            InvokeEvent(impl.application, [&impl, oldState, newState]
            {
                const StateChangedEventArgs args
                {
                    .oldState = oldState,
                    .newState = newState
                };

                impl.stateChangedHandlers(args);
            });
        }

        static void WebMessageReceivedCallback(native::Utf8String message, native::Utf8String uri, native::Utf8String origin, void* state) noexcept
        {
            auto& window = *static_cast<Window*>(state);
            auto& impl = *window.impl_;

            if (!message)
            {
                assert(false);
                return;
            }

            InvokeEvent(impl.application, [&impl, message, uri, origin]
            {
                const WebMessageReceivedEventArgs args
                {
                    .message = message,
                    .uri = uri ? uri : "",
                    // nullptr stays "unknown", the literal "null" stays a confirmed opaque origin.
                    .origin = origin ? std::optional<std::string>(origin) : std::nullopt
                };

                impl.webMessageReceivedHandlers(args);
            });
        }

        static void* CustomSchemeCallback(native::Utf8String url, int* numBytes, native::Utf8String* contentType, void* state) noexcept
        {
            assert(state);
            assert(numBytes);
            assert(contentType);

            if (!state || !numBytes || !contentType)
                return nullptr;

            *numBytes = 0;
            *contentType = nullptr;

            auto& window = *static_cast<Window*>(state);
            auto& impl = *window.impl_;

            return InvokeEventResult(impl.application, static_cast<void*>(nullptr), [&impl, url, numBytes, contentType]() -> void*
            {
                if (!url || *url == '\0')
                    return nullptr;

                const std::string_view urlView(url);
                const std::size_t colonPosition = urlView.find(':');
                if (colonPosition == std::string_view::npos)
                    return nullptr;

                const std::string scheme = NormalizeScheme(urlView.substr(0, colonPosition));
                if (IsReservedScheme(scheme))
                    return nullptr;

                const auto handlerIterator = impl.customSchemes.find(scheme);
                if (handlerIterator == impl.customSchemes.end())
                    return nullptr;

                CustomSchemeResponse response = handlerIterator->second(scheme, urlView);

                const std::size_t contentSize = response.content.size();
                if (contentSize == 0 || contentSize > static_cast<std::size_t>(std::numeric_limits<int>::max()))
                    return nullptr;

                auto& library = impl.NativeLibrary();

                const int contentLength = static_cast<int>(contentSize);
                void* responseBuffer = library.AllocateMemory(contentLength);

                if (!responseBuffer)
                    return nullptr;

                if (!response.contentType.empty())
                {
                    const std::size_t contentTypeSize = response.contentType.size();
                    if (contentTypeSize >= static_cast<std::size_t>(std::numeric_limits<int>::max()))
                    {
                        library.FreeMemory(responseBuffer);
                        return nullptr;
                    }

                    char* responseContentType = library.AllocateString(static_cast<int>(contentTypeSize + 1));

                    if (!responseContentType)
                    {
                        library.FreeMemory(responseBuffer);
                        return nullptr;
                    }

                    std::memcpy(responseContentType, response.contentType.data(), contentTypeSize);
                    responseContentType[contentTypeSize] = '\0';

                    *contentType = responseContentType;
                }

                std::memcpy(responseBuffer, response.content.data(), contentSize);

                *numBytes = contentLength;
                return responseBuffer;
            });
        }

        static bool NavigationStartingCallback(native::Utf8String uri, void* state) noexcept
        {
            auto& window = *static_cast<Window*>(state);
            auto& impl = *window.impl_;

            return InvokeCancelableEvent(impl.application, [&impl, uri]
            {
                NavigationStartingEventArgs args
                {
                    .uri = uri ? uri : ""
                };

                impl.navigationStartingHandlers(args);
                return args.cancel;
            });
        }

        static bool NewWindowRequestedCallback(native::Utf8String uri, void* state) noexcept
        {
            auto& window = *static_cast<Window*>(state);
            auto& impl = *window.impl_;

            return InvokeCancelableEvent(impl.application, [&impl, uri]
            {
                NewWindowRequestedEventArgs args
                {
                    .uri = uri ? uri : ""
                };

                impl.newWindowRequestedHandlers(args);
                return true; // PhotinoX suppresses browser-controlled popup windows by default.
            });
        }

        static void ContentLoadingCallback(native::Utf8String uri, void* state) noexcept
        {
            auto& window = *static_cast<Window*>(state);
            auto& impl = *window.impl_;

            InvokeEvent(impl.application, [&impl, uri]
            {
                const ContentLoadingEventArgs args
                {
                    .uri = uri ? uri : ""
                };

                impl.contentLoadingHandlers(args);
            });
        }

        static void ContentLoadedCallback(native::Utf8String uri, void* state) noexcept
        {
            auto& window = *static_cast<Window*>(state);
            auto& impl = *window.impl_;

            InvokeEvent(impl.application, [&impl, uri]
            {
                const ContentLoadedEventArgs args
                {
                    .uri = uri ? uri : ""
                };

                if (!impl.initialContentLoadedRaised)
                {
                    impl.initialContentLoadedRaised = true;

                    try
                    {
                        impl.initialContentLoadedHandlers(args);
                    }
                    catch (...)
                    {
                        impl.application.OnUnhandledException(std::current_exception());
                    }
                }

                impl.contentLoadedHandlers(args);
            });
        }

        static void WebViewAttachFailedCallback(int errorCode, void* state) noexcept
        {
            auto& window = *static_cast<Window*>(state);
            auto& impl = *window.impl_;

            impl.webViewAttachErrorCode = errorCode;

            InvokeEvent(impl.application, [&impl, errorCode]
            {
                const WebViewAttachFailedEventArgs args
                {
                    .errorCode = errorCode
                };

                impl.webViewAttachFailedHandlers(args);
            });
        }

        static void ZoomChangedCallback(int zoom, void* state) noexcept
        {
            auto& window = *static_cast<Window*>(state);
            auto& impl = *window.impl_;

            InvokeEvent(impl.application, [&impl, zoom]
            {
                const ZoomChangedEventArgs args
                {
                    .zoom = zoom
                };

                impl.zoomChangedHandlers(args);
            });
        }

        static void ContentLoadFailedCallback(native::Utf8String uri, native::Utf8String errorDomain, std::int64_t errorCode,
            native::Utf8String errorMessage, void* state) noexcept
        {
            auto& window = *static_cast<Window*>(state);
            auto& impl = *window.impl_;

            InvokeEvent(impl.application, [&impl, uri, errorDomain, errorCode, errorMessage]
            {
                const ContentLoadFailedEventArgs args
                {
                    .uri = uri ? uri : "",
                    .errorDomain = errorDomain ? errorDomain : "",
                    .errorCode = errorCode,
                    .errorMessage = errorMessage ? errorMessage : ""
                };

                impl.contentLoadFailedHandlers(args);
            });
        }

    }; // class Window::Impl

    Window::Window(Application& application, Window* parent)
        : impl_(std::make_unique<Impl>(application, parent))
    {
    }

    Window::~Window()
    {
        assert(!impl_->nativeInstance);
        assert(impl_->isClosed || !impl_->application.IsRunning());

        if (impl_->nativeInstance)
            std::terminate();
    }

    // Startup / initialization

    // Title

    std::string Window::Title() const
    {
        if (!impl_->nativeInstance)
            return impl_->title;

        return GetDispatcher().Invoke([this]
        {
            return impl_->NativeLibrary().WindowGetTitle(impl_->nativeInstance);
        });
    }

    Window& Window::SetTitle(std::string_view title)
    {
        impl_->ThrowIfClosed("SetTitle");

        if (!impl_->nativeInstance)
        {
            impl_->title = title;
            return *this;
        }

        impl_->title = GetDispatcher().Invoke([this, title = std::string(title)]
        {
            auto& library = impl_->NativeLibrary();

            library.WindowSetTitle(impl_->nativeInstance, title.c_str());
            return library.WindowGetTitle(impl_->nativeInstance);
        });

        return *this;
    }

    // IconFile

    std::string Window::IconFile() const
    {
        if (!impl_->nativeInstance)
            return impl_->iconFile;

        return GetDispatcher().Invoke([this]
        {
            return impl_->NativeLibrary().WindowGetIconFile(impl_->nativeInstance);
        });
    }

    Window& Window::SetIconFile(std::string_view iconFile)
    {
        impl_->ThrowIfClosed("SetIconFile");

        if (iconFile.empty())
        {
            if (impl_->nativeInstance)
                throw std::logic_error("SetIconFile cannot clear the icon after the window has been initialized.");

            impl_->iconFile.clear();
            return *this;
        }

        if (!impl_->nativeInstance)
        {
            impl_->iconFile = iconFile;
            return *this;
        }

        impl_->iconFile = GetDispatcher().Invoke([this, iconFile = std::string(iconFile)]
        {
            auto& library = impl_->NativeLibrary();

            library.WindowSetIconFile(impl_->nativeInstance, iconFile.c_str());
            return library.WindowGetIconFile(impl_->nativeInstance);
        });

        return *this;
    }

    // UseOsDefaultSize

    bool Window::UseOsDefaultSize() const noexcept
    {
        return impl_->useOsDefaultSize;
    }

    Window& Window::SetUseOsDefaultSize(bool useDefault)
    {
        impl_->ThrowIfClosedOrInitialized("SetUseOsDefaultSize");
        impl_->useOsDefaultSize = useDefault;
        return *this;
    }

    // UseOsDefaultLocation

    bool Window::UseOsDefaultLocation() const noexcept
    {
        return impl_->useOsDefaultLocation;
    }

    Window& Window::SetUseOsDefaultLocation(bool useDefault)
    {
        impl_->ThrowIfClosedOrInitialized("SetUseOsDefaultLocation");

        impl_->useOsDefaultLocation = useDefault;

        if (useDefault)
            impl_->centerOnInitialize = false;

        return *this;
    }

    // CenterOnInitialize

    bool Window::CenterOnInitialize() const noexcept
    {
        return impl_->centerOnInitialize;
    }

    Window& Window::SetCenterOnInitialize(bool center)
    {
        impl_->ThrowIfClosedOrInitialized("SetCenterOnInitialize");

        impl_->centerOnInitialize = center;

        if (center)
            impl_->useOsDefaultLocation = false;

        return *this;
    }

    // UseNativeWindowOwner

    bool Window::UseNativeWindowOwner() const noexcept
    {
        return impl_->useNativeWindowOwner;
    }

    Window& Window::SetUseNativeWindowOwner(bool useNativeWindowOwner)
    {
        impl_->ThrowIfClosedOrInitialized("SetUseNativeWindowOwner");
        impl_->useNativeWindowOwner = useNativeWindowOwner;
        return *this;
    }

    // Geometry

    // Size

    Size Window::GetSize() const
    {
        if (!impl_->nativeInstance)
            return impl_->size;

        return GetDispatcher().Invoke([this]
        {
            return impl_->NativeLibrary().WindowGetSize(impl_->nativeInstance);
        });
    }

    Window& Window::SetSize(Size size)
    {
        impl_->ThrowIfClosed("SetSize");

        if (!impl_->nativeInstance)
        {
            impl_->size = size;
            impl_->useOsDefaultSize = false;
            return *this;
        }

        GetDispatcher().Invoke([this, size]
        {
            impl_->NativeLibrary().WindowSetSize(impl_->nativeInstance, size);
        });

        return *this;
    }

    Window& Window::SetSize(int width, int height)
    {
        return SetSize(Size{ width, height });
    }

    // Width

    int Window::Width() const
    {
        return GetSize().width;
    }

    Window& Window::SetWidth(int width)
    {
        Size size = GetSize();

        if (size.width != width)
        {
            size.width = width;
            SetSize(size);
        }

        return *this;
    }

    // Height

    int Window::Height() const
    {
        return GetSize().height;
    }

    Window& Window::SetHeight(int height)
    {
        Size size = GetSize();

        if (size.height != height)
        {
            size.height = height;
            SetSize(size);
        }

        return *this;
    }

    // MinSize

    Size Window::MinSize() const noexcept
    {
        return impl_->minSize;
    }

    Window& Window::SetMinSize(Size size)
    {
        impl_->ThrowIfClosed("SetMinSize");

        if (impl_->minSize == size)
            return *this;

        if (impl_->nativeInstance)
        {
            GetDispatcher().Invoke([this, size]
            {
                impl_->NativeLibrary().WindowSetMinSize(impl_->nativeInstance, size);
            });
        }

        impl_->minSize = size;
        return *this;
    }

    Window& Window::SetMinSize(int width, int height)
    {
        return SetMinSize(Size{ width, height });
    }

    // MinWidth

    int Window::MinWidth() const noexcept
    {
        return impl_->minSize.width;
    }

    Window& Window::SetMinWidth(int width)
    {
        Size size = impl_->minSize;
        size.width = width;
        return SetMinSize(size);
    }

    // MinHeight

    int Window::MinHeight() const noexcept
    {
        return impl_->minSize.height;
    }

    Window& Window::SetMinHeight(int height)
    {
        Size size = impl_->minSize;
        size.height = height;
        return SetMinSize(size);
    }

    // MaxSize

    Size Window::MaxSize() const noexcept
    {
        return impl_->maxSize;
    }

    Window& Window::SetMaxSize(Size size)
    {
        impl_->ThrowIfClosed("SetMaxSize");

        if (impl_->maxSize == size)
            return *this;

        if (impl_->nativeInstance)
        {
            GetDispatcher().Invoke([this, size]
            {
                impl_->NativeLibrary().WindowSetMaxSize(impl_->nativeInstance, size);
            });
        }

        impl_->maxSize = size;
        return *this;
    }

    Window& Window::SetMaxSize(int width, int height)
    {
        return SetMaxSize(Size{ width, height });
    }

    // MaxWidth

    int Window::MaxWidth() const noexcept
    {
        return impl_->maxSize.width;
    }

    Window& Window::SetMaxWidth(int width)
    {
        Size size = impl_->maxSize;
        size.width = width;
        return SetMaxSize(size);
    }

    // MaxHeight

    int Window::MaxHeight() const noexcept
    {
        return impl_->maxSize.height;
    }

    Window& Window::SetMaxHeight(int height)
    {
        Size size = impl_->maxSize;
        size.height = height;
        return SetMaxSize(size);
    }

    // Location

    Point Window::Location() const
    {
        if (!impl_->nativeInstance)
            return impl_->location;

        return GetDispatcher().Invoke([this]
        {
            return impl_->NativeLibrary().WindowGetPosition(impl_->nativeInstance);
        });
    }

    Window& Window::SetLocation(Point location)
    {
        impl_->ThrowIfClosed("SetLocation");

        if (!impl_->nativeInstance)
        {
            impl_->location = location;
            impl_->useOsDefaultLocation = false;
            impl_->centerOnInitialize = false;
            return *this;
        }

        GetDispatcher().Invoke([this, location]
        {
            impl_->NativeLibrary().WindowSetPosition(impl_->nativeInstance, location);
        });

        return *this;
    }

    Window& Window::SetLocation(int left, int top)
    {
        return SetLocation(Point{ left, top });
    }

    // Left

    int Window::Left() const
    {
        return Location().x;
    }

    Window& Window::SetLeft(int left)
    {
        Point location = Location();

        if (location.x != left)
        {
            location.x = left;
            SetLocation(location);
        }

        return *this;
    }

    // Top

    int Window::Top() const
    {
        return Location().y;
    }

    Window& Window::SetTop(int top)
    {
        Point location = Location();

        if (location.y != top)
        {
            location.y = top;
            SetLocation(location);
        }

        return *this;
    }

    Window& Window::Center()
    {
        impl_->ThrowIfClosed("Center");

        if (!impl_->nativeInstance)
        {
            impl_->centerOnInitialize = true;
            impl_->useOsDefaultLocation = false;
            return *this;
        }

        const bool centered = GetDispatcher().Invoke([this]
        {
            return impl_->NativeLibrary().WindowCenter(impl_->nativeInstance);
        });

        if (!centered)
            throw std::runtime_error("Failed to center the window.");

        return *this;
    }

    // Window state

    // WindowState

    WindowState Window::GetWindowState() const
    {
        if (!impl_->nativeInstance)
            return impl_->windowState;

        return GetDispatcher().Invoke([this]
        {
            return impl_->NativeLibrary().WindowGetState(impl_->nativeInstance);
        });
    }

    Window& Window::SetWindowState(WindowState state)
    {
        impl_->ThrowIfClosed("SetWindowState");

        if (!IsValidWindowState(state))
            throw std::invalid_argument("state");

        if (!impl_->nativeInstance)
        {
            impl_->windowState = state;
            return *this;
        }

        GetDispatcher().Invoke([this, state]
        {
            impl_->NativeLibrary().WindowSetState(impl_->nativeInstance, state);
        });

        return *this;
    }

    // Maximized

    bool Window::Maximized() const
    {
        if (!impl_->nativeInstance)
            return impl_->windowState == WindowState::Maximized;

        return GetDispatcher().Invoke([this]
        {
            return impl_->NativeLibrary().WindowGetMaximized(impl_->nativeInstance);
        });
    }

    Window& Window::SetMaximized(bool maximized)
    {
        impl_->ThrowIfClosed("SetMaximized");

        if (maximized)
            return Maximize();

        if (!impl_->nativeInstance)
        {
            if (impl_->windowState == WindowState::Maximized)
                impl_->windowState = WindowState::Normal;

            return *this;
        }

        GetDispatcher().Invoke([this]
        {
            impl_->NativeLibrary().WindowSetMaximized(impl_->nativeInstance, false);
        });

        return *this;
    }

    // Minimized

    bool Window::Minimized() const
    {
        if (!impl_->nativeInstance)
            return impl_->windowState == WindowState::Minimized;

        return GetDispatcher().Invoke([this]
        {
            return impl_->NativeLibrary().WindowGetMinimized(impl_->nativeInstance);
        });
    }

    Window& Window::SetMinimized(bool minimized)
    {
        impl_->ThrowIfClosed("SetMinimized");

        if (minimized)
            return Minimize();

        if (!impl_->nativeInstance)
        {
            if (impl_->windowState == WindowState::Minimized)
                impl_->windowState = WindowState::Normal;

            return *this;
        }

        GetDispatcher().Invoke([this]
        {
            impl_->NativeLibrary().WindowSetMinimized(impl_->nativeInstance, false);
        });

        return *this;
    }

    // FullScreen

    bool Window::FullScreen() const
    {
        if (!impl_->nativeInstance)
            return impl_->windowState == WindowState::FullScreen;

        return GetDispatcher().Invoke([this]
        {
            return impl_->NativeLibrary().WindowGetFullScreen(impl_->nativeInstance);
        });
    }

    Window& Window::SetFullScreen(bool fullScreen)
    {
        impl_->ThrowIfClosed("SetFullScreen");

        if (!impl_->nativeInstance)
        {
            if (fullScreen)
                impl_->windowState = WindowState::FullScreen;
            else if (impl_->windowState == WindowState::FullScreen)
                impl_->windowState = WindowState::Normal;

            return *this;
        }

        GetDispatcher().Invoke([this, fullScreen]
        {
            impl_->NativeLibrary().WindowSetFullScreen(impl_->nativeInstance, fullScreen);
        });

        return *this;
    }

    // Resizable

    bool Window::Resizable() const
    {
        if (!impl_->nativeInstance)
            return impl_->resizable;

        return GetDispatcher().Invoke([this]
        {
            return impl_->NativeLibrary().WindowGetResizable(impl_->nativeInstance);
        });
    }

    Window& Window::SetResizable(bool resizable)
    {
        impl_->ThrowIfClosed("SetResizable");

        if (!impl_->nativeInstance)
        {
            impl_->resizable = resizable;
            return *this;
        }

        GetDispatcher().Invoke([this, resizable]
        {
            impl_->NativeLibrary().WindowSetResizable(impl_->nativeInstance, resizable);
        });

        return *this;
    }

    // Topmost

    bool Window::Topmost() const
    {
        if (!impl_->nativeInstance)
            return impl_->topmost;

        return GetDispatcher().Invoke([this]
        {
            return impl_->NativeLibrary().WindowGetTopmost(impl_->nativeInstance);
        });
    }

    Window& Window::SetTopmost(bool topmost)
    {
        impl_->ThrowIfClosed("SetTopmost");

        if (!impl_->nativeInstance)
        {
            impl_->topmost = topmost;
            return *this;
        }

        GetDispatcher().Invoke([this, topmost]
        {
            impl_->NativeLibrary().WindowSetTopmost(impl_->nativeInstance, topmost);
        });

        return *this;
    }

    bool Window::Activate()
    {
        impl_->ThrowIfClosedOrNotInitialized("Activate");

        return GetDispatcher().Invoke([this]
        {
            return impl_->NativeLibrary().WindowActivate(impl_->nativeInstance);
        });
    }

    Window& Window::BringToFront()
    {
        impl_->ThrowIfClosed("BringToFront");

        Show();

        if (GetWindowState() == WindowState::Minimized)
            Restore();

        if (!Activate())
            throw std::runtime_error("Failed to activate the window.");

        return *this;
    }

    Window& Window::Maximize()
    {
        impl_->ThrowIfClosed("Maximize");

        if (!impl_->nativeInstance)
        {
            impl_->windowState = WindowState::Maximized;
            return *this;
        }

        const bool maximized = GetDispatcher().Invoke([this]
        {
            return impl_->NativeLibrary().WindowMaximize(impl_->nativeInstance);
        });

        if (!maximized)
            throw std::runtime_error("Failed to maximize the window.");

        return *this;
    }

    Window& Window::Minimize()
    {
        impl_->ThrowIfClosed("Minimize");

        if (!impl_->nativeInstance)
        {
            impl_->windowState = WindowState::Minimized;
            return *this;
        }

        const bool minimized = GetDispatcher().Invoke([this]
        {
            return impl_->NativeLibrary().WindowMinimize(impl_->nativeInstance);
        });

        if (!minimized)
            throw std::runtime_error("Failed to minimize the window.");

        return *this;
    }

    Window& Window::Restore()
    {
        impl_->ThrowIfClosed("Restore");

        if (!impl_->nativeInstance)
        {
            impl_->windowState = WindowState::Normal;
            return *this;
        }

        const bool restored = GetDispatcher().Invoke([this]
        {
            return impl_->NativeLibrary().WindowRestore(impl_->nativeInstance);
        });

        if (!restored)
            throw std::runtime_error("Failed to restore the window.");

        return *this;
    }

    // Appearance

    // Chromeless

    bool Window::Chromeless() const noexcept
    {
        return impl_->chromeless;
    }

    Window& Window::SetChromeless(bool chromeless)
    {
        impl_->ThrowIfClosedOrInitialized("SetChromeless");
        impl_->chromeless = chromeless;
        return *this;
    }

    // Transparent

    bool Window::Transparent() const
    {
        if (!impl_->nativeInstance)
            return impl_->transparent;

        return GetDispatcher().Invoke([this]
        {
            return impl_->NativeLibrary().WindowGetTransparentEnabled(impl_->nativeInstance);
        });
    }

    Window& Window::SetTransparent(bool transparent)
    {
        impl_->ThrowIfClosed("SetTransparent");

        if (!impl_->nativeInstance)
        {
            impl_->transparent = transparent;
            return *this;
        }

#ifdef _WIN32
        if (transparent && !impl_->chromeless)
            throw std::runtime_error("Transparent windows must be chromeless on Windows.");

        if (transparent && !impl_->transparent)
            throw std::runtime_error("Transparency must be enabled before window initialization on Windows.");
#endif

        GetDispatcher().Invoke([this, transparent]
        {
            impl_->NativeLibrary().WindowSetTransparentEnabled(impl_->nativeInstance, transparent);
        });

        return *this;
    }

    // Browser

    // StartString

    std::string_view Window::StartString() const noexcept
    {
        return impl_->startString;
    }

    Window& Window::SetStartString(std::string_view content)
    {
        impl_->ThrowIfClosedOrInitialized("SetStartString");
        impl_->startString = content;
        return *this;
    }

    Window& Window::LoadString(std::string_view content)
    {
        impl_->ThrowIfClosed("LoadString");

        if (!impl_->nativeInstance)
        {
            impl_->startString = content;
            impl_->startUrl.clear();
            return *this;
        }

        GetDispatcher().Invoke([this, content = std::string(content)]
        {
            impl_->NativeLibrary().WindowNavigateToString(impl_->nativeInstance, content.c_str());
        });

        return *this;
    }

    // StartUrl

    std::string_view Window::StartUrl() const noexcept
    {
        return impl_->startUrl;
    }

    Window& Window::SetStartUrl(std::string_view url)
    {
        impl_->ThrowIfClosedOrInitialized("SetStartUrl");
        impl_->startUrl = url;
        return *this;
    }

    Window& Window::Load(std::string_view path)
    {
        impl_->ThrowIfClosed("Load");

        if (path.empty())
            throw std::invalid_argument("path");

        std::string resolvedUrl;
        std::string scheme;

        if (TryGetUriScheme(path, scheme) &&
            (scheme == "http" ||
             scheme == "https" ||
             scheme == "file" ||
             impl_->customSchemes.contains(scheme)))
        {
            resolvedUrl = path;
        }
        else
        {
            const std::filesystem::path contentPath = detail::PathFromUtf8(path);

            std::filesystem::path absolutePath = std::filesystem::absolute(contentPath);

            if (!std::filesystem::is_regular_file(absolutePath))
            {
                absolutePath = detail::GetExecutableDirectory() / contentPath;

                if (!std::filesystem::is_regular_file(absolutePath))
                {
                    throw std::filesystem::filesystem_error("Content file was not found.", absolutePath,
                        std::make_error_code(std::errc::no_such_file_or_directory));
                }
            }

            resolvedUrl = detail::PathToFileUrl(absolutePath);
        }

        if (!impl_->nativeInstance)
        {
            impl_->startUrl = std::move(resolvedUrl);
            impl_->startString.clear();
            return *this;
        }

        GetDispatcher().Invoke([this, resolvedUrl = std::move(resolvedUrl)]
        {
            impl_->NativeLibrary().WindowNavigateToUrl(impl_->nativeInstance, resolvedUrl.c_str());
        });

        return *this;
    }

    // History navigation and current URL

    bool Window::CanGoBack() const
    {
        if (!impl_->nativeInstance)
            return false;

        return GetDispatcher().Invoke([this]
        {
            return impl_->NativeLibrary().WindowCanGoBack(impl_->nativeInstance);
        });
    }

    bool Window::CanGoForward() const
    {
        if (!impl_->nativeInstance)
            return false;

        return GetDispatcher().Invoke([this]
        {
            return impl_->NativeLibrary().WindowCanGoForward(impl_->nativeInstance);
        });
    }

    void Window::GoBack()
    {
        impl_->ThrowIfClosed("GoBack");

        if (!impl_->nativeInstance)
            return;

        GetDispatcher().Invoke([this]
        {
            impl_->NativeLibrary().WindowGoBack(impl_->nativeInstance);
        });
    }

    void Window::GoForward()
    {
        impl_->ThrowIfClosed("GoForward");

        if (!impl_->nativeInstance)
            return;

        GetDispatcher().Invoke([this]
        {
            impl_->NativeLibrary().WindowGoForward(impl_->nativeInstance);
        });
    }

    bool Window::CanReload() const
    {
        if (!impl_->nativeInstance)
            return false;

        return GetDispatcher().Invoke([this]
        {
            return impl_->NativeLibrary().WindowCanReload(impl_->nativeInstance);
        });
    }

    void Window::Reload()
    {
        impl_->ThrowIfClosed("Reload");

        if (!impl_->nativeInstance)
            return;

        GetDispatcher().Invoke([this]
        {
            impl_->NativeLibrary().WindowReload(impl_->nativeInstance);
        });
    }

    std::string Window::CurrentUrl() const
    {
        if (!impl_->nativeInstance)
            return {};

        return GetDispatcher().Invoke([this]
        {
            return impl_->NativeLibrary().WindowGetCurrentUrl(impl_->nativeInstance);
        });
    }

    // ContextMenuEnabled

    bool Window::ContextMenuEnabled() const
    {
        if (!impl_->nativeInstance)
            return impl_->contextMenuEnabled;

        return GetDispatcher().Invoke([this]
        {
            return impl_->NativeLibrary().WindowGetContextMenuEnabled(impl_->nativeInstance);
        });
    }

    Window& Window::SetContextMenuEnabled(bool enabled)
    {
        impl_->ThrowIfClosed("SetContextMenuEnabled");

        if (!impl_->nativeInstance)
        {
            impl_->contextMenuEnabled = enabled;
            return *this;
        }

        GetDispatcher().Invoke([this, enabled]
        {
            impl_->NativeLibrary().WindowSetContextMenuEnabled(impl_->nativeInstance, enabled);
        });

        return *this;
    }

    // ZoomEnabled

    bool Window::ZoomEnabled() const
    {
        if (!impl_->nativeInstance)
            return impl_->zoomEnabled;

        return GetDispatcher().Invoke([this]
        {
            return impl_->NativeLibrary().WindowGetZoomEnabled(impl_->nativeInstance);
        });
    }

    Window& Window::SetZoomEnabled(bool enabled)
    {
        impl_->ThrowIfClosed("SetZoomEnabled");

        if (!impl_->nativeInstance)
        {
            impl_->zoomEnabled = enabled;
            return *this;
        }

        GetDispatcher().Invoke([this, enabled]
        {
            impl_->NativeLibrary().WindowSetZoomEnabled(impl_->nativeInstance, enabled);
        });

        return *this;
    }

    // StatusBarEnabled

    bool Window::StatusBarEnabled() const
    {
        if (!impl_->nativeInstance)
            return impl_->statusBarEnabled;

        return GetDispatcher().Invoke([this]
        {
            return impl_->NativeLibrary().WindowGetStatusBarEnabled(impl_->nativeInstance);
        });
    }

    Window& Window::SetStatusBarEnabled(bool enabled)
    {
        impl_->ThrowIfClosed("SetStatusBarEnabled");

        if (!impl_->nativeInstance)
        {
            impl_->statusBarEnabled = enabled;
            return *this;
        }

        GetDispatcher().Invoke([this, enabled]
        {
            impl_->NativeLibrary().WindowSetStatusBarEnabled(impl_->nativeInstance, enabled);
        });

        return *this;
    }

    // DevToolsEnabled

    bool Window::DevToolsEnabled() const
    {
        if (!impl_->nativeInstance)
            return impl_->devToolsEnabled;

        return GetDispatcher().Invoke([this]
        {
            return impl_->NativeLibrary().WindowGetDevToolsEnabled(impl_->nativeInstance);
        });
    }

    Window& Window::SetDevToolsEnabled(bool enabled)
    {
        impl_->ThrowIfClosed("SetDevToolsEnabled");

        if (!impl_->nativeInstance)
        {
            impl_->devToolsEnabled = enabled;
            return *this;
        }

        GetDispatcher().Invoke([this, enabled]
        {
            impl_->NativeLibrary().WindowSetDevToolsEnabled(impl_->nativeInstance, enabled);
        });

        return *this;
    }

    // BrowserAcceleratorKeysEnabled
    bool Window::BrowserAcceleratorKeysEnabled() const
    {
        if (!impl_->nativeInstance)
            return impl_->browserAcceleratorKeysEnabled;

        return GetDispatcher().Invoke([this]
        {
            return impl_->NativeLibrary().WindowGetBrowserAcceleratorKeysEnabled(impl_->nativeInstance);
        });
    }

    Window& Window::SetBrowserAcceleratorKeysEnabled(bool enabled)
    {
        impl_->ThrowIfClosed("SetBrowserAcceleratorKeysEnabled");

        if (!impl_->nativeInstance)
        {
            impl_->browserAcceleratorKeysEnabled = enabled;
            return *this;
        }

        GetDispatcher().Invoke([this, enabled]
        {
            impl_->NativeLibrary().WindowSetBrowserAcceleratorKeysEnabled(impl_->nativeInstance, enabled);
        });

        return *this;
    }

    // GeneralAutofillEnabled
    bool Window::GeneralAutofillEnabled() const
    {
        if (!impl_->nativeInstance)
            return impl_->generalAutofillEnabled;

        return GetDispatcher().Invoke([this]
        {
            return impl_->NativeLibrary().WindowGetGeneralAutofillEnabled(impl_->nativeInstance);
        });
    }

    Window& Window::SetGeneralAutofillEnabled(bool enabled)
    {
        impl_->ThrowIfClosed("SetGeneralAutofillEnabled");

        if (!impl_->nativeInstance)
        {
            impl_->generalAutofillEnabled = enabled;
            return *this;
        }

        GetDispatcher().Invoke([this, enabled]
        {
            impl_->NativeLibrary().WindowSetGeneralAutofillEnabled(impl_->nativeInstance, enabled);
        });

        return *this;
    }

    // PasswordAutosaveEnabled
    bool Window::PasswordAutosaveEnabled() const
    {
        if (!impl_->nativeInstance)
            return impl_->passwordAutosaveEnabled;

        return GetDispatcher().Invoke([this]
        {
            return impl_->NativeLibrary().WindowGetPasswordAutosaveEnabled(impl_->nativeInstance);
        });
    }

    Window& Window::SetPasswordAutosaveEnabled(bool enabled)
    {
        impl_->ThrowIfClosed("SetPasswordAutosaveEnabled");

        if (!impl_->nativeInstance)
        {
            impl_->passwordAutosaveEnabled = enabled;
            return *this;
        }

        GetDispatcher().Invoke([this, enabled]
        {
            impl_->NativeLibrary().WindowSetPasswordAutosaveEnabled(impl_->nativeInstance, enabled);
        });

        return *this;
    }

    // ReputationCheckingRequired
    bool Window::ReputationCheckingRequired() const
    {
        if (!impl_->nativeInstance)
            return impl_->reputationCheckingRequired;

        return GetDispatcher().Invoke([this]
        {
            return impl_->NativeLibrary().WindowGetReputationCheckingRequired(impl_->nativeInstance);
        });
    }

    Window& Window::SetReputationCheckingRequired(bool required)
    {
        impl_->ThrowIfClosed("SetReputationCheckingRequired");

        if (!impl_->nativeInstance)
        {
            impl_->reputationCheckingRequired = required;
            return *this;
        }

        GetDispatcher().Invoke([this, required]
        {
            impl_->NativeLibrary().WindowSetReputationCheckingRequired(impl_->nativeInstance, required);
        });

        return *this;
    }

    // Zoom

    int Window::Zoom() const
    {
        if (!impl_->nativeInstance)
            return impl_->zoom;

        return GetDispatcher().Invoke([this]
        {
            return impl_->NativeLibrary().WindowGetZoom(impl_->nativeInstance);
        });
    }

    Window& Window::SetZoom(int zoom)
    {
        impl_->ThrowIfClosed("SetZoom");

        zoom = std::clamp(zoom, 25, 500);

        if (!impl_->nativeInstance)
        {
            impl_->zoom = zoom;
            return *this;
        }

        GetDispatcher().Invoke([this, zoom]
        {
            impl_->NativeLibrary().WindowSetZoom(impl_->nativeInstance, zoom);
        });

        return *this;
    }

    // UserAgent

    std::string Window::UserAgent() const
    {
        if (!impl_->nativeInstance)
            return impl_->userAgent;

        return GetDispatcher().Invoke([this]
        {
            return impl_->NativeLibrary().WindowGetUserAgent(impl_->nativeInstance);
        });
    }

    Window& Window::SetUserAgent(std::string_view userAgent)
    {
        impl_->ThrowIfClosedOrInitialized("SetUserAgent");
        impl_->userAgent = userAgent;
        return *this;
    }

    // BrowserControlInitParameters

    std::string_view Window::BrowserControlInitParameters() const noexcept
    {
        return impl_->browserControlInitParameters;
    }

    Window& Window::SetBrowserControlInitParameters(std::string_view parameters)
    {
        impl_->ThrowIfClosedOrInitialized("SetBrowserControlInitParameters");
        impl_->browserControlInitParameters = parameters;
        return *this;
    }

    // GrantBrowserPermissions

    bool Window::GrantBrowserPermissions() const
    {
        if (!impl_->nativeInstance)
            return impl_->grantBrowserPermissions;

        return GetDispatcher().Invoke([this]
        {
            return impl_->NativeLibrary().WindowGetGrantBrowserPermissions(impl_->nativeInstance);
        });
    }

    Window& Window::SetGrantBrowserPermissions(bool grant)
    {
        impl_->ThrowIfClosedOrInitialized("SetGrantBrowserPermissions");
        impl_->grantBrowserPermissions = grant;
        return *this;
    }

    // MediaAutoplayEnabled

    bool Window::MediaAutoplayEnabled() const
    {
        if (!impl_->nativeInstance)
            return impl_->mediaAutoplayEnabled;

        return GetDispatcher().Invoke([this]
        {
            return impl_->NativeLibrary().WindowGetMediaAutoplayEnabled(impl_->nativeInstance);
        });
    }

    Window& Window::SetMediaAutoplayEnabled(bool enabled)
    {
        impl_->ThrowIfClosedOrInitialized("SetMediaAutoplayEnabled");
        impl_->mediaAutoplayEnabled = enabled;
        return *this;
    }

    // FileSystemAccessEnabled

    bool Window::FileSystemAccessEnabled() const
    {
        if (!impl_->nativeInstance)
            return impl_->fileSystemAccessEnabled;

        return GetDispatcher().Invoke([this]
        {
            return impl_->NativeLibrary().WindowGetFileSystemAccessEnabled(impl_->nativeInstance);
        });
    }

    Window& Window::SetFileSystemAccessEnabled(bool enabled)
    {
        impl_->ThrowIfClosedOrInitialized("SetFileSystemAccessEnabled");
        impl_->fileSystemAccessEnabled = enabled;
        return *this;
    }

    // WebSecurityEnabled

    bool Window::WebSecurityEnabled() const
    {
        if (!impl_->nativeInstance)
            return impl_->webSecurityEnabled;

        return GetDispatcher().Invoke([this]
        {
            return impl_->NativeLibrary().WindowGetWebSecurityEnabled(impl_->nativeInstance);
        });
    }

    Window& Window::SetWebSecurityEnabled(bool enabled)
    {
        impl_->ThrowIfClosedOrInitialized("SetWebSecurityEnabled");
        impl_->webSecurityEnabled = enabled;
        return *this;
    }

    bool Window::JavascriptClipboardAccessEnabled() const
    {
        if (!impl_->nativeInstance)
            return impl_->javascriptClipboardAccessEnabled;

        return GetDispatcher().Invoke([this]
        {
            return impl_->NativeLibrary().WindowGetJavascriptClipboardAccessEnabled(impl_->nativeInstance);
        });
    }

    Window& Window::SetJavascriptClipboardAccessEnabled(bool enabled)
    {
        impl_->ThrowIfClosedOrInitialized("SetJavascriptClipboardAccessEnabled");
        impl_->javascriptClipboardAccessEnabled = enabled;
        return *this;
    }

    // MediaStreamEnabled

    bool Window::MediaStreamEnabled() const
    {
        if (!impl_->nativeInstance)
            return impl_->mediaStreamEnabled;

        return GetDispatcher().Invoke([this]
        {
            return impl_->NativeLibrary().WindowGetMediaStreamEnabled(impl_->nativeInstance);
        });
    }

    Window& Window::SetMediaStreamEnabled(bool enabled)
    {
        impl_->ThrowIfClosedOrInitialized("SetMediaStreamEnabled");
        impl_->mediaStreamEnabled = enabled;
        return *this;
    }

    // IgnoreCertificateErrorsEnabled

    bool Window::IgnoreCertificateErrorsEnabled() const
    {
        if (!impl_->nativeInstance)
            return impl_->ignoreCertificateErrorsEnabled;

        return GetDispatcher().Invoke([this]
        {
            return impl_->NativeLibrary().WindowGetIgnoreCertificateErrorsEnabled(impl_->nativeInstance);
        });
    }

    Window& Window::SetIgnoreCertificateErrorsEnabled(bool enabled)
    {
        impl_->ThrowIfClosedOrInitialized("SetIgnoreCertificateErrorsEnabled");
        impl_->ignoreCertificateErrorsEnabled = enabled;
        return *this;
    }

    // SmoothScrollingEnabled

    bool Window::SmoothScrollingEnabled() const
    {
        if (!impl_->nativeInstance)
            return impl_->smoothScrollingEnabled;

        return GetDispatcher().Invoke([this]
        {
            return impl_->NativeLibrary().WindowGetSmoothScrollingEnabled(impl_->nativeInstance);
        });
    }

    Window& Window::SetSmoothScrollingEnabled(bool enabled)
    {
        impl_->ThrowIfClosedOrInitialized("SetSmoothScrollingEnabled");
        impl_->smoothScrollingEnabled = enabled;
        return *this;
    }

    // UserDataFolder

    std::string_view Window::UserDataFolder() const noexcept
    {
        return impl_->userDataFolder;
    }

    Window& Window::SetUserDataFolder(std::string_view userDataFolder)
    {
        impl_->ThrowIfClosedOrInitialized("SetUserDataFolder");
        impl_->userDataFolder = userDataFolder;
        return *this;
    }

    // ClearBrowserAutoFill

    Window& Window::ClearBrowserAutoFill()
    {
        impl_->ThrowIfClosedOrNotInitialized("ClearBrowserAutoFill");

        if constexpr (Platform::IsWindows)
        {
            GetDispatcher().Invoke([this]
            {
                impl_->NativeLibrary().WindowClearBrowserAutoFill(impl_->nativeInstance);
            });
            return *this;
        }
        else
        {
            throw std::runtime_error("ClearBrowserAutoFill is only supported on Windows.");
        }
    }

    // Menu

    const Menu* Window::GetMenu() const noexcept
    {
        return impl_->menu ? &*impl_->menu : nullptr;
    }

    Window& Window::SetMenu(const Menu& menu)
    {
        impl_->ThrowIfClosed("SetMenu");
        detail::ValidateMenu(menu);

        if (!impl_->nativeInstance || impl_->isInitializing)
        {
            impl_->menu = menu;
            return *this;
        }

        GetDispatcher().Invoke([this, menu]
        {
            impl_->ApplyMenu(menu);
        });

        return *this;
    }

    Window& Window::ClearMenu()
    {
        impl_->ThrowIfClosed("ClearMenu");

        if (!impl_->nativeInstance || impl_->isInitializing)
        {
            impl_->menu.reset();
            impl_->menuCommandIds.clear();
            return *this;
        }

        GetDispatcher().Invoke([this]
        {
            impl_->ClearMenu();
        });

        return *this;
    }

    Window& Window::SetMenuItemEnabled(std::string_view id, bool enabled)
    {
        impl_->ThrowIfClosed("SetMenuItemEnabled");
        const std::string itemId(id);

        if (!impl_->menu)
            throw std::logic_error("The window has no menu.");

        if (!impl_->nativeInstance || impl_->isInitializing)
        {
            MenuItem* item = impl_->menu->FindItemMutable(itemId);
            if (!item)
                throw std::invalid_argument("The menu has no item with the identifier '" + itemId + "'.");

            item->SetEnabled(enabled);
            return *this;
        }

        GetDispatcher().Invoke([this, itemId, enabled]
        {
            MenuItem* item = impl_->menu ? impl_->menu->FindItemMutable(itemId) : nullptr;
            if (!item)
                throw std::invalid_argument("The menu has no item with the identifier '" + itemId + "'.");

            detail::ThrowIfContainerRoleStateChange(*item);

            const auto commandId = detail::FindCommandId(impl_->menuCommandIds, itemId);
            if (!commandId)
                throw std::logic_error("The menu item '" + itemId + "' is not applied.");

            if (!impl_->NativeLibrary().SetMenuItemEnabled(impl_->nativeInstance, *commandId, enabled))
                throw std::runtime_error("The native layer rejected the enabled state of the menu item.");

            item->SetEnabled(enabled);
        });

        return *this;
    }

    Window& Window::SetMenuItemChecked(std::string_view id, bool checked)
    {
        impl_->ThrowIfClosed("SetMenuItemChecked");
        const std::string itemId(id);

        if (!impl_->menu)
            throw std::logic_error("The window has no menu.");

        if (!impl_->nativeInstance || impl_->isInitializing)
        {
            MenuItem* item = impl_->menu->FindItemMutable(itemId);
            if (!item)
                throw std::invalid_argument("The menu has no item with the identifier '" + itemId + "'.");

            item->SetChecked(checked);
            return *this;
        }

        GetDispatcher().Invoke([this, itemId, checked]
        {
            MenuItem* item = impl_->menu ? impl_->menu->FindItemMutable(itemId) : nullptr;
            if (!item)
                throw std::invalid_argument("The menu has no item with the identifier '" + itemId + "'.");

            detail::ThrowIfContainerRoleStateChange(*item);

            const auto commandId = detail::FindCommandId(impl_->menuCommandIds, itemId);
            if (!commandId)
                throw std::logic_error("The menu item '" + itemId + "' is not applied.");

            if (!impl_->NativeLibrary().SetMenuItemChecked(impl_->nativeInstance, *commandId, checked))
                throw std::runtime_error("The native layer rejected the checked state of the menu item.");

            item->SetChecked(checked);
        });

        return *this;
    }

    Window& Window::SetMenuItemText(std::string_view id, std::string_view text)
    {
        impl_->ThrowIfClosed("SetMenuItemText");
        if (text.empty())
            throw std::invalid_argument("A menu item requires a title.");

        const std::string itemId(id);
        const std::string value(text);

        if (!impl_->menu)
            throw std::logic_error("The window has no menu.");

        if (!impl_->nativeInstance || impl_->isInitializing)
        {
            MenuItem* item = impl_->menu->FindItemMutable(itemId);
            if (!item)
                throw std::invalid_argument("The menu has no item with the identifier '" + itemId + "'.");

            item->SetText(value);
            return *this;
        }

        GetDispatcher().Invoke([this, itemId, value]
        {
            MenuItem* item = impl_->menu ? impl_->menu->FindItemMutable(itemId) : nullptr;
            if (!item)
                throw std::invalid_argument("The menu has no item with the identifier '" + itemId + "'.");

            detail::ThrowIfContainerRoleStateChange(*item);

            const auto commandId = detail::FindCommandId(impl_->menuCommandIds, itemId);
            if (!commandId)
                throw std::logic_error("The menu item '" + itemId + "' is not applied.");

            if (!impl_->NativeLibrary().SetMenuItemText(impl_->nativeInstance, *commandId, value.c_str()))
                throw std::runtime_error("The native layer rejected the text of the menu item.");

            item->SetText(value);
        });

        return *this;
    }

    bool Window::TryGetMenuItemId(std::int32_t commandId, std::string& itemId) const
    {
        const auto iterator = impl_->menuCommandIds.find(commandId);

        if (iterator == impl_->menuCommandIds.end())
            return false;

        itemId = iterator->second;
        return true;
    }

    // SendWebMessage

    Window& Window::SendWebMessage(std::string_view message)
    {
        impl_->ThrowIfClosedOrNotInitialized("SendWebMessage");

        GetDispatcher().Invoke([this, message = std::string(message)]
        {
            impl_->NativeLibrary().WindowSendWebMessage(impl_->nativeInstance, message.c_str());
        });

        return *this;
    }

    // ExecuteScriptAsync

    std::future<std::string> Window::ExecuteScriptAsync(std::string_view script)
    {
        impl_->ThrowIfClosedOrNotInitialized("ExecuteScriptAsync");

        // The script is copied before dispatch: string_view does not extend the caller's
        // lifetime across the queued UI-thread call.
        auto context = std::make_unique<ScriptOperationContext>();
        std::future<std::string> future = context->promise.get_future();

        // Invoke() is synchronous: it runs the start inline on the dispatcher thread or blocks
        // until the queued start has run (or scheduling failed), so the Window stays alive for
        // the whole lifetime of the start callback. The terminal callback only uses the context,
        // never the Window.
        try
        {
            GetDispatcher().Invoke([this, script = std::string(script), state = context.get()]() noexcept
            {
                // The native instance is read on the UI thread at the moment of the call: a
                // window that closed while the work was queued has already cleared it, and
                // calling the destroyed native window would be a use-after-free.
                if (impl_->isClosed || !impl_->nativeInstance)
                {
                    FailScriptOperation(state, native::ScriptStatus::Closed);
                    return;
                }

                // The context is handed to native exactly once. When the call is accepted, the
                // terminal callback owns it and may already have run synchronously inside the
                // native call; this start must not touch state after an Ok result.
                const native::ScriptStatus status = impl_->NativeLibrary().WindowExecuteScript(
                    impl_->nativeInstance, script.c_str(), OnScriptCompleted, state);

                if (status == native::ScriptStatus::Ok)
                    return;

                // Immediate rejection: native invoked no callback and will never touch state.
                FailScriptOperation(state, status);
            });
        }
        catch (...)
        {
            // The dispatcher refused to schedule the start (for example before Run, while
            // shutting down, or after the window closed between the initial check and the
            // dispatch). The native call was never made, so the operation still owns its context
            // and faults the future instead of leaving it pending. Report a window that closed in
            // between as the close rather than as the scheduling failure.
            try
            {
                if (impl_->isClosed)
                    context->promise.set_exception(std::make_exception_ptr(std::logic_error(std::string(ScriptClosedMessage))));
                else
                    context->promise.set_exception(std::current_exception());
            }
            catch (...)
            {
            }

            return future;
        }

        // The dispatched start either handed the context to native - which owns it until the
        // terminal callback, possibly already invoked synchronously - or released it after an
        // immediate failure. The caller must not touch it after this point.
        (void)context.release();
        return future;
    }

    // WebViewAttachErrorCode

    int Window::WebViewAttachErrorCode() const
    {
        if (!impl_->nativeInstance)
            return impl_->webViewAttachErrorCode;

        return GetDispatcher().Invoke([this]
        {
            return impl_->NativeLibrary().WindowGetWebViewAttachErrorCode(impl_->nativeInstance);
        });
    }

    // Native window API

    void* Window::WindowHandle() const
    {
        impl_->ThrowIfClosedOrNotInitialized("WindowHandle");

        void* handle = GetDispatcher().Invoke([this]
        {
            return impl_->NativeLibrary().WindowGetHandle(impl_->nativeInstance);
        });

        if (!handle)
            throw std::runtime_error("Failed to get the native window handle.");

        return handle;
    }

    unsigned int Window::ScreenDpi() const
    {
        impl_->ThrowIfClosedOrNotInitialized("ScreenDpi");

        return GetDispatcher().Invoke([this]
        {
            return impl_->NativeLibrary().WindowGetScreenDpi(impl_->nativeInstance);
        });
    }

    std::vector<Monitor> Window::Monitors() const
    {
        impl_->ThrowIfClosedOrNotInitialized("Monitors");

        return GetDispatcher().Invoke([this]
        {
            GetMonitorsState state;

            const bool enumerated = impl_->NativeLibrary().WindowGetAllMonitors(impl_->nativeInstance, GetMonitorCallback, &state);

            if (state.exception)
                std::rethrow_exception(state.exception);

            if (!enumerated)
                throw std::runtime_error("Failed to enumerate native monitors.");

            return std::move(state.monitors);
        });
    }

    Monitor Window::MainMonitor() const
    {
        impl_->ThrowIfClosedOrNotInitialized("MainMonitor");

        return GetDispatcher().Invoke([this]
        {
            Monitor monitor{};

            if (!impl_->NativeLibrary().WindowGetMonitor(impl_->nativeInstance, monitor))
                throw std::runtime_error("Failed to get the native window monitor.");

            return monitor;
        });
    }

    Window& Window::BeginWindowDrag()
    {
        impl_->ThrowIfClosedOrNotInitialized("BeginWindowDrag");

        GetDispatcher().Invoke([this]
        {
            impl_->NativeLibrary().WindowBeginDrag(impl_->nativeInstance);
        });

        return *this;
    }

    Window& Window::BeginWindowResize(WindowEdge edge)
    {
        impl_->ThrowIfClosedOrNotInitialized("BeginWindowResize");

        if (!IsValidWindowEdge(edge))
            throw std::invalid_argument("Invalid window edge.");

        GetDispatcher().Invoke([this, edge]
        {
            impl_->NativeLibrary().WindowBeginResize(impl_->nativeInstance, edge);
        });

        return *this;
    }

    // Linux

    Window& Window::SetLinuxChromelessDragRegion(int height, int rightInset, int leftInset, int topInset)
    {
        impl_->ThrowIfClosed("SetLinuxChromelessDragRegion");

        if (height < 0)
            throw std::invalid_argument("Chromeless drag region height cannot be negative.");

        if (rightInset < 0)
            throw std::invalid_argument("Chromeless drag region right inset cannot be negative.");

        if (leftInset < 0)
            throw std::invalid_argument("Chromeless drag region left inset cannot be negative.");

        if (topInset < 0)
            throw std::invalid_argument("Chromeless drag region top inset cannot be negative.");

        if (!impl_->nativeInstance)
        {
            impl_->linuxChromelessDragRegionHeight = height;
            impl_->linuxChromelessDragRegionRightInset = rightInset;
            impl_->linuxChromelessDragRegionLeftInset = leftInset;
            impl_->linuxChromelessDragRegionTopInset = topInset;
            return *this;
        }

        if constexpr (Platform::IsLinux)
        {
            if (height == 0)
                return SetLinuxChromelessDragRegions({});

            const LayoutRegion region
            {
                .width = 0,
                .height = height,
                .margin =
                {
                    .left = leftInset,
                    .top = topInset,
                    .right = rightInset,
                    .bottom = 0
                },
                .horizontalAlignment = HorizontalAlignment::Stretch,
                .verticalAlignment = VerticalAlignment::Top
            };

            return SetLinuxChromelessDragRegions(std::span(&region, 1));
        }
        else
        {
            return *this;
        }
    }

    Window& Window::SetLinuxChromelessDragRegions(std::span<const LayoutRegion> dragRegions, std::span<const LayoutRegion> noDragRegions)
    {
        impl_->ThrowIfClosedOrNotInitialized("SetLinuxChromelessDragRegions");

        if constexpr (!Platform::IsLinux)
        {
            return *this;
        }
        else
        {
            if (dragRegions.size() > static_cast<std::size_t>(std::numeric_limits<int>::max()) ||
                noDragRegions.size() > static_cast<std::size_t>(std::numeric_limits<int>::max()))
            {
                throw std::invalid_argument("Too many chromeless layout regions.");
            }

            const bool applied = GetDispatcher().Invoke([this, dragRegions, noDragRegions]
            {
                return impl_->NativeLibrary().WindowSetChromelessDragRegions(impl_->nativeInstance,
                    dragRegions.empty() ? nullptr : dragRegions.data(), static_cast<int>(dragRegions.size()),
                    noDragRegions.empty() ? nullptr : noDragRegions.data(), static_cast<int>(noDragRegions.size()));
            });

            if (!applied)
                throw std::runtime_error("Failed to set Linux chromeless drag regions.");

            return *this;
        }
    }

    // LinuxChromelessResizeBorderThickness

    int Window::LinuxChromelessResizeBorderThickness() const noexcept
    {
        return impl_->linuxChromelessResizeBorderThickness;
    }

    Window& Window::SetLinuxChromelessResizeBorderThickness(int thickness)
    {
        impl_->ThrowIfClosed("SetLinuxChromelessResizeBorderThickness");

        if (thickness < 0)
            throw std::invalid_argument("Chromeless resize border thickness cannot be negative.");

        if (!impl_->nativeInstance)
        {
            impl_->linuxChromelessResizeBorderThickness = thickness;
            return *this;
        }

        if constexpr (!Platform::IsLinux)
        {
            return *this;
        }
        else
        {
            const bool applied = GetDispatcher().Invoke([this, thickness]
            {
                return impl_->NativeLibrary().WindowSetChromelessResizeBorderThickness(impl_->nativeInstance, thickness);
            });

            if (!applied)
                throw std::runtime_error("Failed to set Linux chromeless resize border thickness.");

            impl_->linuxChromelessResizeBorderThickness = thickness;
            return *this;
        }
    }

    // State and services

    bool Window::IsInitialized() const noexcept
    {
        return impl_->nativeInstance != nullptr;
    }

    bool Window::IsClosed() const noexcept
    {
        return impl_->isClosed;
    }

    bool Window::IsRegisteredNatively() const noexcept
    {
        return impl_->registeredNatively;
    }

    bool Window::IsVisible() const
    {
        if (!impl_->nativeInstance)
            return false;

        return GetDispatcher().Invoke([this]
        {
            return impl_->NativeLibrary().WindowGetVisible(impl_->nativeInstance);
        });
    }

    Application& Window::GetApplication() const noexcept
    {
        return impl_->application;
    }

    Dispatcher& Window::GetDispatcher() noexcept
    {
        return impl_->application.GetDispatcher();
    }

    const Dispatcher& Window::GetDispatcher() const noexcept
    {
        return impl_->application.GetDispatcher();
    }

    Window* Window::Parent() const noexcept
    {
        return impl_->parent;
    }

    // Lifecycle methods

    void Window::InternalClose()
    {
        if (!impl_->nativeInstance || impl_->isClosed)
            return;

        impl_->forceClose = true;
        Close();
    }

    void Window::Initialize()
    {
        InitializeCore(false);
    }

    void Window::InitializeCore(bool showOnInitialize)
    {
        impl_->ThrowIfClosed("Initialize");

        if (impl_->nativeInstance)
            return;

        if (impl_->isCreating)
            throw std::logic_error("The window is already being created.");

        if (!impl_->application.IsMainThread())
        {
            throw std::runtime_error(Platform::IsMacOS
                ? "A Photino window must be initialized on the main thread on macOS."
                : "A Photino window must be initialized on the main thread on Linux.");
        }

        if constexpr (Platform::IsWindows)
        {
            if (!impl_->NativeLibrary().EnsureWebView2RuntimeAvailable())
                throw std::runtime_error("Microsoft Edge WebView2 Runtime was not found.");
        }

        GetDispatcher().VerifyAccessToCreateWindow();

        impl_->application.EnsureApartment();

        impl_->isCreating = true;

        try
        {
            impl_->creatingHandlers();
        }
        catch (...)
        {
            impl_->isCreating = false;
            throw;
        }

        impl_->isCreating = false;

        impl_->ValidateStartupParameters();

        auto params = impl_->CreateInitParams(this, showOnInitialize);

        impl_->isInitializing = true;

        try
        {
            void* nativeInstance = impl_->NativeLibrary().WindowCreate(&params);

            // The window may be closed from a Created handler while the native constructor is still
            // running: the closed notification has already cleared the instance, so the pointer
            // returned here is dangling and must not be adopted.
            if (impl_->isClosed)
            {
                assert(!impl_->nativeInstance);
                impl_->isInitializing = false;
                return;
            }

            assert(impl_->nativeInstance == nativeInstance);

            if (!nativeInstance)
                throw std::runtime_error("Native window creation failed.");

            impl_->nativeInstance = nativeInstance;

            if (impl_->menu)
            {
                const Menu menu = *impl_->menu;
                impl_->ApplyMenu(menu);
            }
        }
        catch (...)
        {
            impl_->isInitializing = false;
            throw;
        }

        impl_->isInitializing = false;
    }

    void Window::Show()
    {
        impl_->ThrowIfClosed("Show");

        if (!impl_->nativeInstance)
        {
            InitializeCore(true);
            return;
        }

        const bool shown = GetDispatcher().Invoke([this]
        {
            return impl_->NativeLibrary().WindowShow(impl_->nativeInstance);
        });

        assert(shown);

        if (!shown)
            throw std::runtime_error("Failed to show the window.");
    }

    void Window::Hide()
    {
        impl_->ThrowIfClosed("Hide");

        if (!impl_->nativeInstance)
            return;

        const bool hidden = GetDispatcher().Invoke([this]
        {
            return impl_->NativeLibrary().WindowHide(impl_->nativeInstance);
        });

        assert(hidden);

        if (!hidden)
            throw std::runtime_error("Failed to hide the window.");
    }

    void Window::Close()
    {
        impl_->ThrowIfClosedOrNotInitialized("Close");

        GetDispatcher().Invoke([this]
        {
            impl_->NativeLibrary().WindowClose(impl_->nativeInstance);
        });
    }

    // Dialogs

    std::vector<std::string> Window::ShowOpenFile(
        std::string_view title,
        std::string_view defaultPath,
        bool multiSelect,
        std::span<const FileDialogFilter> filters)
    {
        impl_->ThrowIfClosedOrNotInitialized("ShowOpenFile");

        std::string titleValue(title);
        std::string defaultPathValue(defaultPath);
        auto nativeFilters = CreateNativeFilters(filters);
        auto filterPointers = GetStringPointers(nativeFilters);

        if (filterPointers.size() > static_cast<std::size_t>(std::numeric_limits<int>::max()))
            throw std::invalid_argument("Too many file dialog filters.");

        return GetDispatcher().Invoke([this, &titleValue, &defaultPathValue, multiSelect, &filterPointers]
        {
            return impl_->NativeLibrary().WindowShowOpenFile(
                impl_->nativeInstance,
                titleValue.c_str(),
                defaultPathValue.empty() ? nullptr : defaultPathValue.c_str(),
                multiSelect,
                filterPointers.empty() ? nullptr : filterPointers.data(),
                static_cast<int>(filterPointers.size()));
        });
    }

    std::vector<std::string> Window::ShowOpenFolder(
        std::string_view title,
        std::string_view defaultPath,
        bool multiSelect)
    {
        impl_->ThrowIfClosedOrNotInitialized("ShowOpenFolder");

        std::string titleValue(title);
        std::string defaultPathValue(defaultPath);

        return GetDispatcher().Invoke([this, &titleValue, &defaultPathValue, multiSelect]
        {
            return impl_->NativeLibrary().WindowShowOpenFolder(
                impl_->nativeInstance,
                titleValue.c_str(),
                defaultPathValue.empty() ? nullptr : defaultPathValue.c_str(),
                multiSelect);
        });
    }

    std::string Window::ShowSaveFile(
        std::string_view title,
        std::string_view defaultPath,
        std::span<const FileDialogFilter> filters,
        std::string_view defaultFileName)
    {
        impl_->ThrowIfClosedOrNotInitialized("ShowSaveFile");

        std::string titleValue(title);
        std::string defaultPathValue(defaultPath);
        std::string defaultFileNameValue(defaultFileName);
        auto nativeFilters = CreateNativeFilters(filters);
        auto filterPointers = GetStringPointers(nativeFilters);

        if (filterPointers.size() > static_cast<std::size_t>(std::numeric_limits<int>::max()))
            throw std::invalid_argument("Too many file dialog filters.");

        return GetDispatcher().Invoke([this, &titleValue, &defaultPathValue, &filterPointers, &defaultFileNameValue]
        {
            return impl_->NativeLibrary().WindowShowSaveFile(
                impl_->nativeInstance,
                titleValue.c_str(),
                defaultPathValue.empty() ? nullptr : defaultPathValue.c_str(),
                filterPointers.empty() ? nullptr : filterPointers.data(),
                static_cast<int>(filterPointers.size()),
                defaultFileNameValue.empty() ? nullptr : defaultFileNameValue.c_str());
        });
    }

    DialogResult Window::ShowMessage(
        std::string_view title,
        std::string_view text,
        DialogButtons buttons,
        DialogIcon icon)
    {
        impl_->ThrowIfClosedOrNotInitialized("ShowMessage");

        std::string titleValue(title);
        std::string textValue(text);

        return GetDispatcher().Invoke([this, &titleValue, &textValue, buttons, icon]
        {
            return impl_->NativeLibrary().WindowShowMessage(
                impl_->nativeInstance,
                titleValue.c_str(),
                textValue.c_str(),
                buttons,
                icon);
        });
    }

    // Event handlers

    // Creating Handlers

    Window& Window::RegisterCreatingHandler(WindowHandler handler)
    {
        impl_->ThrowIfClosed("RegisterCreatingHandler");
        RegisterEventHandler(impl_->creatingHandlers, std::move(handler));
        return *this;
    }

    EventToken Window::SubscribeCreatingHandler(WindowHandler handler)
    {
        impl_->ThrowIfClosed("SubscribeCreatingHandler");
        return impl_->eventSubscriptions.Subscribe(impl_->creatingHandlers, impl_->creatingHandlerSubscriptions, std::move(handler));
    }

    bool Window::UnsubscribeCreatingHandler(EventToken token)
    {
        return impl_->eventSubscriptions.Unsubscribe(impl_->creatingHandlers, impl_->creatingHandlerSubscriptions, token);
    }

    // Created Handlers

    Window& Window::RegisterCreatedHandler(WindowHandler handler)
    {
        impl_->ThrowIfClosed("RegisterCreatedHandler");
        RegisterEventHandler(impl_->createdHandlers, std::move(handler));
        return *this;
    }

    EventToken Window::SubscribeCreatedHandler(WindowHandler handler)
    {
        impl_->ThrowIfClosed("SubscribeCreatedHandler");
        return impl_->eventSubscriptions.Subscribe(impl_->createdHandlers, impl_->createdHandlerSubscriptions, std::move(handler));
    }

    bool Window::UnsubscribeCreatedHandler(EventToken token)
    {
        return impl_->eventSubscriptions.Unsubscribe(impl_->createdHandlers, impl_->createdHandlerSubscriptions, token);
    }

    // Closing Handlers

    Window& Window::RegisterClosingHandler(ClosingHandler handler)
    {
        impl_->ThrowIfClosed("RegisterClosingHandler");
        RegisterEventHandler(impl_->closingHandlers, std::move(handler));
        return *this;
    }

    EventToken Window::SubscribeClosingHandler(ClosingHandler handler)
    {
        impl_->ThrowIfClosed("SubscribeClosingHandler");
        return impl_->eventSubscriptions.Subscribe(impl_->closingHandlers, impl_->closingHandlerSubscriptions, std::move(handler));
    }

    bool Window::UnsubscribeClosingHandler(EventToken token)
    {
        return impl_->eventSubscriptions.Unsubscribe(impl_->closingHandlers, impl_->closingHandlerSubscriptions, token);
    }

    // Closed Handlers

    Window& Window::RegisterClosedHandler(WindowHandler handler)
    {
        impl_->ThrowIfClosed("RegisterClosedHandler");
        RegisterEventHandler(impl_->closedHandlers, std::move(handler));
        return *this;
    }

    EventToken Window::SubscribeClosedHandler(WindowHandler handler)
    {
        impl_->ThrowIfClosed("SubscribeClosedHandler");
        return impl_->eventSubscriptions.Subscribe(impl_->closedHandlers, impl_->closedHandlerSubscriptions, std::move(handler));
    }

    bool Window::UnsubscribeClosedHandler(EventToken token)
    {
        return impl_->eventSubscriptions.Unsubscribe(impl_->closedHandlers, impl_->closedHandlerSubscriptions, token);
    }

    // Activated Handlers

    Window& Window::RegisterActivatedHandler(WindowHandler handler)
    {
        impl_->ThrowIfClosed("RegisterActivatedHandler");
        RegisterEventHandler(impl_->activatedHandlers, std::move(handler));
        return *this;
    }

    EventToken Window::SubscribeActivatedHandler(WindowHandler handler)
    {
        impl_->ThrowIfClosed("SubscribeActivatedHandler");
        return impl_->eventSubscriptions.Subscribe(impl_->activatedHandlers, impl_->activatedHandlerSubscriptions, std::move(handler));
    }

    bool Window::UnsubscribeActivatedHandler(EventToken token)
    {
        return impl_->eventSubscriptions.Unsubscribe(impl_->activatedHandlers, impl_->activatedHandlerSubscriptions, token);
    }

    // Deactivated Handlers

    Window& Window::RegisterDeactivatedHandler(WindowHandler handler)
    {
        impl_->ThrowIfClosed("RegisterDeactivatedHandler");
        RegisterEventHandler(impl_->deactivatedHandlers, std::move(handler));
        return *this;
    }

    EventToken Window::SubscribeDeactivatedHandler(WindowHandler handler)
    {
        impl_->ThrowIfClosed("SubscribeDeactivatedHandler");
        return impl_->eventSubscriptions.Subscribe(impl_->deactivatedHandlers, impl_->deactivatedHandlerSubscriptions, std::move(handler));
    }

    bool Window::UnsubscribeDeactivatedHandler(EventToken token)
    {
        return impl_->eventSubscriptions.Unsubscribe(impl_->deactivatedHandlers, impl_->deactivatedHandlerSubscriptions, token);
    }

    // SizeChanged Handlers

    Window& Window::RegisterSizeChangedHandler(SizeChangedHandler handler)
    {
        impl_->ThrowIfClosed("RegisterSizeChangedHandler");
        RegisterEventHandler(impl_->sizeChangedHandlers, std::move(handler));
        return *this;
    }

    EventToken Window::SubscribeSizeChangedHandler(SizeChangedHandler handler)
    {
        impl_->ThrowIfClosed("SubscribeSizeChangedHandler");
        return impl_->eventSubscriptions.Subscribe(impl_->sizeChangedHandlers, impl_->sizeChangedHandlerSubscriptions, std::move(handler));
    }

    bool Window::UnsubscribeSizeChangedHandler(EventToken token)
    {
        return impl_->eventSubscriptions.Unsubscribe(impl_->sizeChangedHandlers, impl_->sizeChangedHandlerSubscriptions, token);
    }

    // LocationChanged Handlers

    Window& Window::RegisterLocationChangedHandler(LocationChangedHandler handler)
    {
        impl_->ThrowIfClosed("RegisterLocationChangedHandler");
        RegisterEventHandler(impl_->locationChangedHandlers, std::move(handler));
        return *this;
    }

    EventToken Window::SubscribeLocationChangedHandler(LocationChangedHandler handler)
    {
        impl_->ThrowIfClosed("SubscribeLocationChangedHandler");
        return impl_->eventSubscriptions.Subscribe(impl_->locationChangedHandlers, impl_->locationChangedHandlerSubscriptions, std::move(handler));
    }

    bool Window::UnsubscribeLocationChangedHandler(EventToken token)
    {
        return impl_->eventSubscriptions.Unsubscribe(impl_->locationChangedHandlers, impl_->locationChangedHandlerSubscriptions, token);
    }

    // Maximized Handlers

    Window& Window::RegisterMaximizedHandler(WindowHandler handler)
    {
        impl_->ThrowIfClosed("RegisterMaximizedHandler");
        RegisterEventHandler(impl_->maximizedHandlers, std::move(handler));
        return *this;
    }

    EventToken Window::SubscribeMaximizedHandler(WindowHandler handler)
    {
        impl_->ThrowIfClosed("SubscribeMaximizedHandler");
        return impl_->eventSubscriptions.Subscribe(impl_->maximizedHandlers, impl_->maximizedHandlerSubscriptions, std::move(handler));
    }

    bool Window::UnsubscribeMaximizedHandler(EventToken token)
    {
        return impl_->eventSubscriptions.Unsubscribe(impl_->maximizedHandlers, impl_->maximizedHandlerSubscriptions, token);
    }

    // Restored Handlers

    Window& Window::RegisterRestoredHandler(WindowHandler handler)
    {
        impl_->ThrowIfClosed("RegisterRestoredHandler");
        RegisterEventHandler(impl_->restoredHandlers, std::move(handler));
        return *this;
    }

    EventToken Window::SubscribeRestoredHandler(WindowHandler handler)
    {
        impl_->ThrowIfClosed("SubscribeRestoredHandler");
        return impl_->eventSubscriptions.Subscribe(impl_->restoredHandlers, impl_->restoredHandlerSubscriptions, std::move(handler));
    }

    bool Window::UnsubscribeRestoredHandler(EventToken token)
    {
        return impl_->eventSubscriptions.Unsubscribe(impl_->restoredHandlers, impl_->restoredHandlerSubscriptions, token);
    }

    // Minimized Handlers

    Window& Window::RegisterMinimizedHandler(WindowHandler handler)
    {
        impl_->ThrowIfClosed("RegisterMinimizedHandler");
        RegisterEventHandler(impl_->minimizedHandlers, std::move(handler));
        return *this;
    }

    EventToken Window::SubscribeMinimizedHandler(WindowHandler handler)
    {
        impl_->ThrowIfClosed("SubscribeMinimizedHandler");
        return impl_->eventSubscriptions.Subscribe(impl_->minimizedHandlers, impl_->minimizedHandlerSubscriptions, std::move(handler));
    }

    bool Window::UnsubscribeMinimizedHandler(EventToken token)
    {
        return impl_->eventSubscriptions.Unsubscribe(impl_->minimizedHandlers, impl_->minimizedHandlerSubscriptions, token);
    }

    // FullScreenEntered Handlers

    Window& Window::RegisterFullScreenEnteredHandler(WindowHandler handler)
    {
        impl_->ThrowIfClosed("RegisterFullScreenEnteredHandler");
        RegisterEventHandler(impl_->fullScreenEnteredHandlers, std::move(handler));
        return *this;
    }

    EventToken Window::SubscribeFullScreenEnteredHandler(WindowHandler handler)
    {
        impl_->ThrowIfClosed("SubscribeFullScreenEnteredHandler");
        return impl_->eventSubscriptions.Subscribe(impl_->fullScreenEnteredHandlers, impl_->fullScreenEnteredHandlerSubscriptions, std::move(handler));
    }

    bool Window::UnsubscribeFullScreenEnteredHandler(EventToken token)
    {
        return impl_->eventSubscriptions.Unsubscribe(impl_->fullScreenEnteredHandlers, impl_->fullScreenEnteredHandlerSubscriptions, token);
    }

    // FullScreenExited Handlers

    Window& Window::RegisterFullScreenExitedHandler(WindowHandler handler)
    {
        impl_->ThrowIfClosed("RegisterFullScreenExitedHandler");
        RegisterEventHandler(impl_->fullScreenExitedHandlers, std::move(handler));
        return *this;
    }

    EventToken Window::SubscribeFullScreenExitedHandler(WindowHandler handler)
    {
        impl_->ThrowIfClosed("SubscribeFullScreenExitedHandler");
        return impl_->eventSubscriptions.Subscribe(impl_->fullScreenExitedHandlers, impl_->fullScreenExitedHandlerSubscriptions, std::move(handler));
    }

    bool Window::UnsubscribeFullScreenExitedHandler(EventToken token)
    {
        return impl_->eventSubscriptions.Unsubscribe(impl_->fullScreenExitedHandlers, impl_->fullScreenExitedHandlerSubscriptions, token);
    }

    // StateChanged Handlers

    Window& Window::RegisterStateChangedHandler(StateChangedHandler handler)
    {
        impl_->ThrowIfClosed("RegisterStateChangedHandler");
        RegisterEventHandler(impl_->stateChangedHandlers, std::move(handler));
        return *this;
    }

    EventToken Window::SubscribeStateChangedHandler(StateChangedHandler handler)
    {
        impl_->ThrowIfClosed("SubscribeStateChangedHandler");
        return impl_->eventSubscriptions.Subscribe(impl_->stateChangedHandlers, impl_->stateChangedHandlerSubscriptions, std::move(handler));
    }

    bool Window::UnsubscribeStateChangedHandler(EventToken token)
    {
        return impl_->eventSubscriptions.Unsubscribe(impl_->stateChangedHandlers, impl_->stateChangedHandlerSubscriptions, token);
    }

    // WebMessageReceived Handlers

    Window& Window::RegisterWebMessageReceivedHandler(WebMessageReceivedHandler handler)
    {
        impl_->ThrowIfClosed("RegisterWebMessageReceivedHandler");
        RegisterEventHandler(impl_->webMessageReceivedHandlers, std::move(handler));
        return *this;
    }

    EventToken Window::SubscribeWebMessageReceivedHandler(WebMessageReceivedHandler handler)
    {
        impl_->ThrowIfClosed("SubscribeWebMessageReceivedHandler");
        return impl_->eventSubscriptions.Subscribe(impl_->webMessageReceivedHandlers, impl_->webMessageReceivedHandlerSubscriptions, std::move(handler));
    }

    bool Window::UnsubscribeWebMessageReceivedHandler(EventToken token)
    {
        return impl_->eventSubscriptions.Unsubscribe(impl_->webMessageReceivedHandlers, impl_->webMessageReceivedHandlerSubscriptions, token);
    }

    // NavigationStarting Handlers

    Window& Window::RegisterNavigationStartingHandler(NavigationStartingHandler handler)
    {
        impl_->ThrowIfClosed("RegisterNavigationStartingHandler");
        RegisterEventHandler(impl_->navigationStartingHandlers, std::move(handler));
        return *this;
    }

    EventToken Window::SubscribeNavigationStartingHandler(NavigationStartingHandler handler)
    {
        impl_->ThrowIfClosed("SubscribeNavigationStartingHandler");
        return impl_->eventSubscriptions.Subscribe(impl_->navigationStartingHandlers, impl_->navigationStartingHandlerSubscriptions, std::move(handler));
    }

    bool Window::UnsubscribeNavigationStartingHandler(EventToken token)
    {
        return impl_->eventSubscriptions.Unsubscribe(impl_->navigationStartingHandlers, impl_->navigationStartingHandlerSubscriptions, token);
    }

    // NewWindowRequested Handlers

    Window& Window::RegisterNewWindowRequestedHandler(NewWindowRequestedHandler handler)
    {
        impl_->ThrowIfClosed("RegisterNewWindowRequestedHandler");
        RegisterEventHandler(impl_->newWindowRequestedHandlers, std::move(handler));
        return *this;
    }

    EventToken Window::SubscribeNewWindowRequestedHandler(NewWindowRequestedHandler handler)
    {
        impl_->ThrowIfClosed("SubscribeNewWindowRequestedHandler");
        return impl_->eventSubscriptions.Subscribe(impl_->newWindowRequestedHandlers, impl_->newWindowRequestedHandlerSubscriptions, std::move(handler));
    }

    bool Window::UnsubscribeNewWindowRequestedHandler(EventToken token)
    {
        return impl_->eventSubscriptions.Unsubscribe(impl_->newWindowRequestedHandlers, impl_->newWindowRequestedHandlerSubscriptions, token);
    }

    // ContentLoading Handlers

    Window& Window::RegisterContentLoadingHandler(ContentLoadingHandler handler)
    {
        impl_->ThrowIfClosed("RegisterContentLoadingHandler");
        RegisterEventHandler(impl_->contentLoadingHandlers, std::move(handler));
        return *this;
    }

    EventToken Window::SubscribeContentLoadingHandler(ContentLoadingHandler handler)
    {
        impl_->ThrowIfClosed("SubscribeContentLoadingHandler");
        return impl_->eventSubscriptions.Subscribe(impl_->contentLoadingHandlers, impl_->contentLoadingHandlerSubscriptions, std::move(handler));
    }

    bool Window::UnsubscribeContentLoadingHandler(EventToken token)
    {
        return impl_->eventSubscriptions.Unsubscribe(impl_->contentLoadingHandlers, impl_->contentLoadingHandlerSubscriptions, token);
    }

    // ContentLoaded Handlers

    Window& Window::RegisterContentLoadedHandler(ContentLoadedHandler handler)
    {
        impl_->ThrowIfClosed("RegisterContentLoadedHandler");
        RegisterEventHandler(impl_->contentLoadedHandlers, std::move(handler));
        return *this;
    }

    EventToken Window::SubscribeContentLoadedHandler(ContentLoadedHandler handler)
    {
        impl_->ThrowIfClosed("SubscribeContentLoadedHandler");
        return impl_->eventSubscriptions.Subscribe(impl_->contentLoadedHandlers, impl_->contentLoadedHandlerSubscriptions, std::move(handler));
    }

    bool Window::UnsubscribeContentLoadedHandler(EventToken token)
    {
        return impl_->eventSubscriptions.Unsubscribe(impl_->contentLoadedHandlers, impl_->contentLoadedHandlerSubscriptions, token);
    }

    // InitialContentLoaded Handlers

    Window& Window::RegisterInitialContentLoadedHandler(ContentLoadedHandler handler)
    {
        impl_->ThrowIfClosed("RegisterInitialContentLoadedHandler");
        RegisterEventHandler(impl_->initialContentLoadedHandlers, std::move(handler));
        return *this;
    }

    EventToken Window::SubscribeInitialContentLoadedHandler(ContentLoadedHandler handler)
    {
        impl_->ThrowIfClosed("SubscribeInitialContentLoadedHandler");
        return impl_->eventSubscriptions.Subscribe(impl_->initialContentLoadedHandlers, impl_->initialContentLoadedHandlerSubscriptions, std::move(handler));
    }

    bool Window::UnsubscribeInitialContentLoadedHandler(EventToken token)
    {
        return impl_->eventSubscriptions.Unsubscribe(impl_->initialContentLoadedHandlers, impl_->initialContentLoadedHandlerSubscriptions, token);
    }

    // WebViewAttachFailed Handlers

    Window& Window::RegisterWebViewAttachFailedHandler(WebViewAttachFailedHandler handler)
    {
        impl_->ThrowIfClosed("RegisterWebViewAttachFailedHandler");
        RegisterEventHandler(impl_->webViewAttachFailedHandlers, std::move(handler));
        return *this;
    }

    EventToken Window::SubscribeWebViewAttachFailedHandler(WebViewAttachFailedHandler handler)
    {
        impl_->ThrowIfClosed("SubscribeWebViewAttachFailedHandler");
        return impl_->eventSubscriptions.Subscribe(impl_->webViewAttachFailedHandlers, impl_->webViewAttachFailedHandlerSubscriptions, std::move(handler));
    }

    bool Window::UnsubscribeWebViewAttachFailedHandler(EventToken token)
    {
        return impl_->eventSubscriptions.Unsubscribe(impl_->webViewAttachFailedHandlers, impl_->webViewAttachFailedHandlerSubscriptions, token);
    }

    // ZoomChanged Handlers

    Window& Window::RegisterZoomChangedHandler(ZoomChangedHandler handler)
    {
        impl_->ThrowIfClosed("RegisterZoomChangedHandler");
        RegisterEventHandler(impl_->zoomChangedHandlers, std::move(handler));
        return *this;
    }

    EventToken Window::SubscribeZoomChangedHandler(ZoomChangedHandler handler)
    {
        impl_->ThrowIfClosed("SubscribeZoomChangedHandler");
        return impl_->eventSubscriptions.Subscribe(impl_->zoomChangedHandlers, impl_->zoomChangedHandlerSubscriptions, std::move(handler));
    }

    bool Window::UnsubscribeZoomChangedHandler(EventToken token)
    {
        return impl_->eventSubscriptions.Unsubscribe(impl_->zoomChangedHandlers, impl_->zoomChangedHandlerSubscriptions, token);
    }

    // ContentLoadFailed Handlers

    Window& Window::RegisterContentLoadFailedHandler(ContentLoadFailedHandler handler)
    {
        impl_->ThrowIfClosed("RegisterContentLoadFailedHandler");
        RegisterEventHandler(impl_->contentLoadFailedHandlers, std::move(handler));
        return *this;
    }

    EventToken Window::SubscribeContentLoadFailedHandler(ContentLoadFailedHandler handler)
    {
        impl_->ThrowIfClosed("SubscribeContentLoadFailedHandler");
        return impl_->eventSubscriptions.Subscribe(impl_->contentLoadFailedHandlers, impl_->contentLoadFailedHandlerSubscriptions, std::move(handler));
    }

    bool Window::UnsubscribeContentLoadFailedHandler(EventToken token)
    {
        return impl_->eventSubscriptions.Unsubscribe(impl_->contentLoadFailedHandlers, impl_->contentLoadFailedHandlerSubscriptions, token);
    }

    // Custom schemes

    Window& Window::RegisterCustomSchemeHandler(std::string_view scheme, CustomSchemeHandler handler)
    {
        impl_->ThrowIfClosed("RegisterCustomSchemeHandler");

        if (!handler)
            throw std::invalid_argument("A custom scheme handler must be provided.");

        std::string normalizedScheme = NormalizeScheme(scheme);

        if (normalizedScheme.empty())
            throw std::invalid_argument("A custom scheme name must be provided.");

        if (IsReservedScheme(normalizedScheme))
            throw std::invalid_argument("HTTP, HTTPS, and file schemes cannot be registered as custom schemes.");

        if (!IsValidSchemeName(normalizedScheme))
            throw std::invalid_argument("Invalid custom scheme name.");

        if (!impl_->nativeInstance)
        {
            if (!impl_->customSchemes.contains(normalizedScheme) && impl_->customSchemes.size() >= native::MaxCustomSchemeNames)
                throw std::runtime_error("No more than 16 custom schemes can be registered before window initialization.");

            impl_->customSchemes.insert_or_assign(std::move(normalizedScheme), std::move(handler));
            return *this;
        }

        GetDispatcher().Invoke([this, normalizedScheme = std::move(normalizedScheme), handler = std::move(handler)]() mutable
        {
            auto iterator = impl_->customSchemes.find(normalizedScheme);

            if (iterator != impl_->customSchemes.end())
            {
                iterator->second = std::move(handler);
                return;
            }

            auto [insertedIterator, inserted] = impl_->customSchemes.emplace(normalizedScheme, std::move(handler));
            assert(inserted);

            if (!impl_->NativeLibrary().WindowAddCustomSchemeName(impl_->nativeInstance, insertedIterator->first.c_str()))
            {
                impl_->customSchemes.erase(insertedIterator);
                throw std::runtime_error("Failed to register the custom scheme with the native WebView.");
            }
        });

        return *this;
    }
}