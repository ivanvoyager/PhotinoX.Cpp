#pragma once

#include <photinox/enums.hpp>
#include <photinox/geometry.hpp>

#include <any>
#include <cstddef>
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

    struct StateChangedEventArgs
    {
        WindowState oldState;
        WindowState newState;
    };

    struct WebMessageReceivedEventArgs
    {
        std::string message;
        std::string uri;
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

    struct WebViewAttachFailedEventArgs
    {
        int errorCode;
    };

    struct ZoomChangedEventArgs
    {
        // Current browser zoom in percent (25..500), rounded like Window::Zoom().
        int zoom;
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