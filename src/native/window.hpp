#pragma once

#include "strings.hpp"

#include <photinox/enums.hpp>
#include <photinox/geometry.hpp>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace photinox::native
{
    using GetAllMonitorsCallback = bool (*)(const Monitor* monitor, void* state);

    using CreatedCallback = void (*)(void* instance, bool registered, void* state);
    using ClosingCallback = bool (*)(void* state);
    using ClosedCallback = void (*)(void* state);
    using FocusInCallback = void (*)(void* state);
    using FocusOutCallback = void (*)(void* state);
    using ResizedCallback = void (*)(int width, int height, void* state);
    using MovedCallback = void (*)(int x, int y, void* state);
    using MaximizedCallback = void (*)(void* state);
    using RestoredCallback = void (*)(void* state);
    using MinimizedCallback = void (*)(void* state);
    using FullScreenChangedCallback = void (*)(bool fullScreen, void* state);
    using StateChangedCallback = void (*)(WindowState oldState, WindowState newState, void* state);
    // origin is the sender's security origin: "scheme://host[:port]", "null" for a confirmed opaque
    // origin, or nullptr when the engine cannot report one. Added in ABI 14.
    using WebMessageReceivedCallback = void (*)(Utf8String message, Utf8String uri, Utf8String origin, void* state);
    using CustomSchemeCallback = void* (*)(Utf8String url, int* numBytes, Utf8String* contentType, void* state);
    using NavigationStartingCallback = bool (*)(Utf8String uri, void* state);
    using NewWindowRequestedCallback = bool (*)(Utf8String uri, void* state);
    using ContentLoadingCallback = void (*)(Utf8String uri, void* state);
    using ContentLoadedCallback = void (*)(Utf8String uri, void* state);
    using WebViewAttachFailedCallback = void (*)(int errorCode, void* state);
    using ZoomChangedCallback = void (*)(int zoom, void* state);
    // A navigation failed to load (cancelled navigations are not reported). All strings are UTF-8
    // and valid only during the callback; uri and errorMessage may be nullptr. Added in ABI 12.
    using ContentLoadFailedCallback = void (*)(Utf8String uri, Utf8String errorDomain, std::int64_t errorCode, Utf8String errorMessage, void* state);

    struct WindowInitCallbacks
    {
        CreatedCallback createdHandler;
        ClosingCallback closingHandler;
        ClosedCallback closedHandler;
        FocusInCallback focusInHandler;
        FocusOutCallback focusOutHandler;
        ResizedCallback resizedHandler;
        MovedCallback movedHandler;
        MaximizedCallback maximizedHandler;
        RestoredCallback restoredHandler;
        MinimizedCallback minimizedHandler;
        FullScreenChangedCallback fullScreenChangedHandler;
        StateChangedCallback stateChangedHandler;
        WebMessageReceivedCallback webMessageReceivedHandler;
        CustomSchemeCallback customSchemeHandler;
        NavigationStartingCallback navigationStartingHandler;
        NewWindowRequestedCallback newWindowRequestedHandler;
        ContentLoadingCallback contentLoadingHandler;
        ContentLoadedCallback contentLoadedHandler;
        WebViewAttachFailedCallback webViewAttachFailedHandler;
        ZoomChangedCallback zoomChangedHandler;
        ContentLoadFailedCallback contentLoadFailedHandler;

        // Passed to every handler above as its last argument.
        void* callbackState;
    };

    static_assert(std::is_standard_layout_v<WindowInitCallbacks>);
    static_assert(sizeof(WindowInitCallbacks) == 176);

    struct WindowInitOptions
    {
        Utf8String title;
        Utf8String iconFile;

        bool chromeless;
        bool transparent;
        bool useNativeWindowOwner;
        bool showOnInitialize;
    };

    static_assert(std::is_standard_layout_v<WindowInitOptions>);
    static_assert(sizeof(WindowInitOptions) == 24);

    struct WindowInitLinuxChromelessOptions
    {
        int dragRegionHeight;
        int dragRegionLeftInset;
        int dragRegionTopInset;
        int dragRegionRightInset;
        int resizeBorderThickness;
    };

    static_assert(std::is_standard_layout_v<WindowInitLinuxChromelessOptions>);
    static_assert(sizeof(WindowInitLinuxChromelessOptions) == 20);

    struct WindowInitGeometry
    {
        int left;
        int top;
        int width;
        int height;
        int minWidth;
        int minHeight;
        int maxWidth;
        int maxHeight;

        WindowState windowState;

        bool centerOnInitialize;
        bool resizable;
        bool topmost;
        bool useOsDefaultLocation;
        bool useOsDefaultSize;
    };

    static_assert(std::is_standard_layout_v<WindowInitGeometry>);
    static_assert(sizeof(WindowInitGeometry) == 44);

    inline constexpr int MaxCustomSchemeNames = 16;

    struct WindowInitBrowserOptions
    {
        Utf8String startString;
        Utf8String startUrl;

        Utf8String userDataFolder;
        Utf8String userAgent;
        Utf8String controlInitParameters;
        Utf8String customSchemeNames[MaxCustomSchemeNames];

        int zoom;
        bool zoomEnabled;
        bool contextMenuEnabled;
        bool statusBarEnabled;
        bool devToolsEnabled;

        bool grantBrowserPermissions;
        bool mediaAutoplayEnabled;
        bool fileSystemAccessEnabled;
        bool webSecurityEnabled;
        bool javascriptClipboardAccessEnabled;
        bool mediaStreamEnabled;
        bool smoothScrollingEnabled;
        bool ignoreCertificateErrorsEnabled;

        bool browserAcceleratorKeysEnabled;
        bool generalAutofillEnabled;
        bool passwordAutosaveEnabled;
        bool reputationCheckingRequired;
    };

    static_assert(std::is_standard_layout_v<WindowInitBrowserOptions>);
    static_assert(sizeof(WindowInitBrowserOptions) == 192);

    struct WindowInitParams
    {
        static constexpr int NativeAbiVersion = 14;

        int size;
        int abiVersion;

        void* parentInstance;

        WindowInitCallbacks callbacks;
        WindowInitOptions window;
        WindowInitLinuxChromelessOptions linuxChromeless;
        WindowInitGeometry geometry;
        WindowInitBrowserOptions browser;
    };

    static_assert(std::is_standard_layout_v<WindowInitParams>);

    static_assert(offsetof(WindowInitParams, callbacks) == 16);
    static_assert(offsetof(WindowInitParams, window) == 192);
    static_assert(offsetof(WindowInitParams, linuxChromeless) == 216);
    static_assert(offsetof(WindowInitParams, geometry) == 236);
    static_assert(offsetof(WindowInitParams, browser) == 280);

    static_assert(sizeof(WindowInitParams) == 472);
}