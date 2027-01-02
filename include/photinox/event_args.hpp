#pragma once

#include <photinox/enums.hpp>
#include <photinox/geometry.hpp>

#include <any>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace photinox
{
    class Window;

    struct ShutdownRequestedEventArgs
    {
        ShutdownRequestReason reason;
        bool cancel = false;
    };

    struct ExitEventArgs
    {
        int applicationExitCode;
    };

    struct NotificationActivatedEventArgs
    {
        int notificationId;
        std::any state;
    };

    struct NotificationActionActivatedEventArgs
    {
        int notificationId;
        int actionIndex;
        std::any state;
    };

    struct NotificationInputActivatedEventArgs
    {
        int notificationId;
        std::string response;
        std::any state;
    };

    struct NotificationDismissedEventArgs
    {
        int notificationId;
        NotificationDismissalReason reason;
        std::any state;
    };

    struct NotificationFailedEventArgs
    {
        int notificationId;
        std::any state;
    };

    struct WindowCollectionChangedEventArgs
    {
        NotifyCollectionChangedAction action;
        std::span<Window* const> newItems;
        std::span<Window* const> oldItems;
    };

    struct ClosingEventArgs
    {
        bool cancel = false;
    };

    struct SizeChangedEventArgs
    {
        Size size;
    };

    struct LocationChangedEventArgs
    {
        Point location;
    };

    struct ZoomChangedEventArgs
    {
        // Current browser zoom in percent (25..500), rounded like Window::Zoom().
        int zoom;
    };

    struct StateChangedEventArgs
    {
        WindowState oldState;
        WindowState newState;
    };

    struct WebMessageReceivedEventArgs
    {
        // String payload sent from JavaScript. The web message channel supports string payloads only:
        // non-string JavaScript values are not delivered on any platform. An empty string is valid.
        std::string message;
        // URL of the document or frame that sent the web message, as reported by the WebView engine
        // on every platform. A frame without a URL of its own reports its frame-local value, such as
        // about:blank or about:srcdoc. This is a document URL, not a validated security origin.
        std::string uri;
        // Serialized security origin of the sending document reported by the WebView engine
        // ("scheme://host[:port]" with the scheme's default port omitted), "null" for a confirmed
        // opaque origin (sandboxed iframe, data: document), or std::nullopt when a trustworthy origin
        // is not available (currently always on Windows). Never derived from uri.
        std::optional<std::string> origin;
    };

    struct NavigationStartingEventArgs
    {
        std::string uri;
        bool cancel = false;
    };

    struct NewWindowRequestedEventArgs
    {
        std::string uri;
    };

    struct ContentLoadingEventArgs
    {
        std::string uri;
    };

    struct ContentLoadedEventArgs
    {
        std::string uri;
    };

    struct ContentLoadFailedEventArgs
    {
        // The URI associated with the failed navigation, typically the final URI after redirects, when available.
        std::string uri;
        // Backend error domain, for example "CoreWebView2.WebErrorStatus" on Windows, an NSError domain on macOS,
        // or a GLib GError domain on Linux. Only meaningful together with errorCode.
        std::string errorDomain;
        // Backend-specific error code within errorDomain. Treat it as opaque unless the domain is known.
        std::int64_t errorCode = 0;
        // Error message reported by the backend when it provides one; empty otherwise. Not localized by PhotinoX.
        std::string errorMessage;
    };

    struct WebViewAttachFailedEventArgs
    {
        int errorCode;
    };

    struct MenuItemInvokedEventArgs
    {
        // Identifier of the command item; the window is nullptr for the application menu.
        std::string itemId;
        Window* window = nullptr;
    };

    struct CustomSchemeResponse
    {
        std::vector<std::byte> content;
        std::string contentType;
    };
}