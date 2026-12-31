[![PhotinoX Logo](https://raw.githubusercontent.com/ivanvoyager/PhotinoX/refs/heads/master/assets/photinox-logo.png)](https://github.com/ivanvoyager/PhotinoX)

# PhotinoX.Cpp

[![Ask DeepWiki](https://img.shields.io/badge/Ask-DeepWiki-blue)](https://deepwiki.com/ivanvoyager/PhotinoX.Cpp)
[![Build](https://github.com/ivanvoyager/PhotinoX.Cpp/actions/workflows/build.yml/badge.svg)](https://github.com/ivanvoyager/PhotinoX.Cpp/actions/workflows/build.yml)
[![License](https://img.shields.io/github/license/ivanvoyager/PhotinoX.Cpp?label=license)](https://github.com/ivanvoyager/PhotinoX.Cpp/blob/main/LICENSE)

**PhotinoX.Cpp** is a modern C++ application framework for building lightweight, native, multi-window desktop applications with Web UI technologies and operating-system WebView controls.

It is built on [PhotinoX.Native](https://github.com/ivanvoyager/PhotinoX.Native), which provides the native application runtime, operating-system windows, platform WebView integration, message loop, dispatcher, notifications, and cross-platform C ABI.

PhotinoX.Cpp follows the application model established by [PhotinoX](https://github.com/ivanvoyager/PhotinoX) while providing an idiomatic modern C++ API based on RAII, explicit ownership, strong typing, deterministic lifetime, native exception semantics, and CMake.

- **Windows:** Microsoft Edge WebView2
- **macOS:** WKWebView
- **Linux:** WebKitGTK 4.1

## What is PhotinoX.Cpp?

PhotinoX.Cpp provides the high-level application framework layer between modern C++ application code and the cross-platform runtime, windowing, dispatch, and WebView services of PhotinoX.Native.

The framework allows a C++ desktop application to use HTML, CSS, and JavaScript for its user interface without bundling Electron, Node.js, or an application-specific Chromium runtime.

The native browser engine is provided by the operating system. This keeps deployment size and runtime overhead significantly lower than frameworks that ship a complete browser runtime with each application.

For the layer model, ownership and lifetime contracts, threading rules, native boundary and menu resolution, see [ARCHITECTURE.md](https://github.com/ivanvoyager/PhotinoX.Cpp/blob/main/ARCHITECTURE.md).

## PhotinoX ecosystem

PhotinoX.Native provides a language-independent native foundation for idiomatic application frameworks targeting different development environments.

```text
PhotinoX.Native
├── PhotinoX
│   └── PhotinoX.App
│       └── PhotinoX.Blazor
└── PhotinoX.Cpp
```

The responsibilities of the primary layers are:

- [**PhotinoX.Native**](https://github.com/ivanvoyager/PhotinoX.Native) provides the native cross-platform application runtime, C ABI, platform windows, WebView integration, dispatcher, notifications, and operating-system-specific implementation.
- [**PhotinoX**](https://github.com/ivanvoyager/PhotinoX) provides the primary .NET application framework and serves as the reference implementation for shared PhotinoX application semantics.
- [**PhotinoX.Cpp**](https://github.com/ivanvoyager/PhotinoX.Cpp) provides an idiomatic modern C++ application framework over the same native runtime.
- [**PhotinoX.App**](https://github.com/ivanvoyager/PhotinoX.App) adds dependency injection, configuration, logging, environment services, and application composition for .NET.
- [**PhotinoX.Blazor**](https://github.com/ivanvoyager/PhotinoX.Blazor) builds on PhotinoX.App and adds Blazor hosting and integration for .NET applications.

PhotinoX and PhotinoX.Cpp share the same fundamental application semantics, including application lifetime, dispatcher behavior, window tracking, shutdown behavior, notifications, callback ownership, and exception boundaries. Each framework expresses those concepts using the conventions and capabilities of its language.

## Why PhotinoX.Cpp?

Most C++ WebView libraries center their API around a WebView and leave application lifetime, message-loop ownership, dispatch, window tracking, shutdown behavior, and callback failure handling to the application.

PhotinoX.Cpp is application-first rather than WebView-first. It provides an explicit desktop application model in which windows, dispatch, lifecycle, notifications, and shutdown behavior are coordinated by the framework, while the operating-system WebView remains the UI renderer.

- **Application model:** explicit lifetime, native message-loop ownership, main-window tracking, and configurable shutdown behavior.
- **Multi-window architecture:** observable window collection, stable snapshots, typed collection events, and dispatcher-thread mutations.
- **Threading:** centralized dispatcher with synchronous, result-returning, asynchronous, and failure-aware operations.
- **Lifetime and safety:** RAII, deterministic ownership, removable subscriptions, shutdown-safe callback cleanup, and exception-safe ABI boundaries.
- **Native integration:** operating-system windows, dialogs, menus, notifications, and runtime diagnostics.
- **Cross-language runtime:** shared PhotinoX.Native application semantics across the .NET and C++ frameworks.

PhotinoX.Cpp combines the convenience and consistency of high-level desktop frameworks with the performance, control, deterministic lifetime, and native integration expected from modern C++.

## Features

### Application lifetime

`Application` is the explicit owner of the native desktop lifetime.

It provides:

- `Run(...)`, `Shutdown(...)`, `IsRunning()`, `IsShuttingDown()`
- configurable `ShutdownMode`
- startup, shutdown-requested, and exit events
- main-window tracking and observable application window collection
- native notifications and application menus

```cpp
#include <photinox/photinox.hpp>

using namespace photinox;

int main()
{
    Application application;
    Window window(application);

    window
        .SetTitle("PhotinoX.Cpp")
        .LoadString(R"(
            <!DOCTYPE html>
            <html>
                <head>
                    <meta charset="utf-8">
                    <title>PhotinoX.Cpp</title>
                </head>
                <body>
                    <h1>PhotinoX.Cpp</h1>
                    <p>Native desktop applications with modern C++ and Web UI.</p>
                </body>
            </html>
        )");

    application.SetShutdownMode(ShutdownMode::OnMainWindowClose);

    return application.Run(&window);
}
```

Only one `Application` instance may exist at a time because PhotinoX.Native provides a process-wide application runtime that owns the native message loop, dispatcher, and platform application state.

On Windows, the application thread must provide a single-threaded apartment: windows, WebView2, and the file dialogs all require it. `Application` takes the apartment once and holds it for its own lifetime, so the thread that starts the application also owns every window it creates. `Run(...)` and window creation throw `std::logic_error` when the hosting thread is already initialized as MTA, and throw `std::runtime_error` when called from a thread other than the bound dispatcher thread. `Application` must be destroyed on the thread that ran it. On macOS and Linux, the message loop and initial window creation must happen on the process main thread; `Run(...)` and the first `Show()`/`Initialize()` throw `std::runtime_error` before native initialization when called from another thread. See [ARCHITECTURE.md](https://github.com/ivanvoyager/PhotinoX.Cpp/blob/main/ARCHITECTURE.md#threading-and-dispatching) for the thread and lifetime contracts.

### Dispatcher

`Dispatcher` centralizes access to the native application thread. It provides thread checks (`CheckAccess()`, `VerifyAccess()`), synchronous `Invoke(...)` and `TryInvoke(...)` overloads (with and without a result), `BeginInvoke(...)`, future-returning `InvokeAsync(...)` and `PostAsync(...)`, `Stats()`, and dispatcher-level unhandled exception events.

```cpp
const int result = application.GetDispatcher().Invoke([]
{
    return 42;
});
```

Synchronous operations are canceled cleanly during shutdown: `TryInvoke(...)` returns `false` and `Invoke(...)` throws `std::runtime_error` instead of blocking. `InvokeAsync(...)` and `PostAsync(...)` return `std::future` values; scheduling failures and callbacks dropped during shutdown fault the future instead of leaving it pending. Cancellation is not supported because `std::future` has no cancellation model and a queued entry cannot be withdrawn from the native dispatch queue.

Callback exceptions from queued synchronous calls are rethrown on the calling thread. Exceptions from `BeginInvoke(...)` callbacks are forwarded to the dispatcher unhandled-exception handlers, while future-returning operations capture callback exceptions in the returned future. `Stats()` reports pending, accepted, rejected, and shutdown-discarded operations. Dispatcher semantics, pre-run behavior, telemetry, and cross-thread rules are described in [ARCHITECTURE.md](https://github.com/ivanvoyager/PhotinoX.Cpp/blob/main/ARCHITECTURE.md#dispatcher-semantics).

### Window

`Window` provides a dispatcher-aware, multi-window desktop API with explicit lifecycle management, geometry and state control, appearance and visibility settings, WebView configuration and navigation, messaging, custom schemes, native dialogs, monitor information, platform handle access, and typed removable event subscriptions.

`RegisterWebViewAttachFailedHandler(...)` reports attach failure, and `WebViewAttachErrorCode()` keeps the reported code after the native window is gone. Only the Windows backend reports this: attaching is asynchronous and no content event follows a failure; macOS and Linux create the WebView synchronously and abort the process on failure.

`SendWebMessage(...)` and `RegisterWebMessageReceivedHandler(...)` use a string-only web message channel: JavaScript sends strings with `window.external.sendMessage(message)` and receives host messages as strings in `window.external.receiveMessage(callback)`. Non-string JavaScript values are not delivered on any platform; serialize structured data (for example to JSON) before sending it.

`ExecuteScriptAsync(std::string_view script)` executes JavaScript in the web view and returns `std::future<std::string>` carrying the engine's JSON result text without deserializing it: `null` and `undefined` are reported as `"null"`, and a cyclic object is reported as `"null"` as well. The call is marshalled to the dispatcher thread and may be called from any thread; parallel calls are accepted independently and may complete in a different order; execution ordering is determined by the underlying web engine. A JavaScript exception faults the future with `ScriptException` (`what()` carries the engine message; `Name()`, `LineNumber()`, `ColumnNumber()` and `DetailJson()` are optional diagnostic fields), an unsupported result type faults it with `std::runtime_error` (WebView2 serializes a DOM node, a function or a promise as `"{}"`), and closing the window while a script is pending faults it with `std::logic_error`. Calling the method before the window is initialized or after it has been closed throws `std::logic_error` synchronously. `std::future` has no cancellation model; `wait()`/`get()` must not be called on the dispatcher thread while an operation is pending because the completion is delivered on that same thread. Native lifetime and status mapping are described in [ARCHITECTURE.md](https://github.com/ivanvoyager/PhotinoX.Cpp/blob/main/ARCHITECTURE.md#script-execution).

`RegisterZoomChangedHandler(...)` reports browser zoom changes (percent 25..500, rounded like `Zoom()`) from user input, the page and `SetZoom(...)`; the startup zoom is not reported. `ZoomEnabled()`/`SetZoomEnabled(...)` gate user zoom: Windows reloads the page to apply the setting from the next top-level navigation, macOS gates trackpad pinch (which changes `pageZoom`), and Linux stores the value only because WebKitGTK has no built-in user zoom. On Linux, keyboard and menu zoom comes from the `ZoomIn`, `ZoomOut` and `ResetZoom` menu roles, which have no default shortcut and need an explicit `MenuShortcut`. `Zoom()`/`SetZoom(...)` work regardless of `ZoomEnabled`.

`RegisterContentLoadFailedHandler(...)` reports top-level navigations that failed and left the WebView without the requested document; cancelled and superseded navigations are not reported and internal error pages on Windows and Linux raise neither `ContentLoading` nor `ContentLoaded`. `ContentLoadFailedEventArgs` carries `uri`, `errorDomain`, `errorCode` (`std::int64_t`) and `errorMessage` (empty when the backend provides none); the domain and code are backend-specific and only meaningful together. A failed attempt never raises `ContentLoaded`, so one attempt reports either `ContentLoaded` or `ContentLoadFailed`.

`CanGoBack()`, `CanGoForward()`, `GoBack()`, `GoForward()` and `CurrentUrl()` expose the WebView's navigation history and current URL; `CanReload()` and `Reload()` expose reloading the current document under the same platform rules as the native `CanReloadWebView()`/`ReloadWebView()` (no-op when `CanReload()` is false); mouse Back/Forward side buttons navigate the same history on Windows, macOS and Linux. Lifecycle and synchronization details are described in [ARCHITECTURE.md](https://github.com/ivanvoyager/PhotinoX.Cpp/blob/main/ARCHITECTURE.md#navigation-custom-schemes-and-dialogs).

```cpp
Window window(application);

window
    .SetTitle("Settings")
    .LoadString("<html><body>Settings</body></html>")
    .RegisterClosingHandler([](ClosingEventArgs& args)
    {
        args.cancel = false;
    });

window.Show();
```

Window objects use deterministic C++ lifetime rules. Destroying a window while its native instance is still active is treated as a lifetime contract violation. Startup validation, initialization phases, cached and native state, navigation and custom schemes, dialogs, events and platform behavior are described in [ARCHITECTURE.md](https://github.com/ivanvoyager/PhotinoX.Cpp/blob/main/ARCHITECTURE.md#window-model).

### Observable window collection

`Application::Windows()` returns a `WindowCollection`, not a non-owning view into an internal container.

The collection provides:

- `Size()`
- `Empty()`
- `Contains(...)`
- stable snapshot enumeration
- collection-changed notifications
- removable collection event subscriptions
- thread-safe snapshot access

```cpp
application.Windows().RegisterCollectionChangedHandler(
    [](const WindowCollectionChangedEventArgs& args)
    {
        if (args.action == NotifyCollectionChangedAction::Add)
        {
            for (Window* window : args.newItems)
            {
                // A window was added to the application.
            }
        }
    });
```

A stable copy can be requested explicitly:

```cpp
const auto windows = application.Windows().Snapshot();

for (Window* window : windows)
{
    if (window)
    {
        // Use the current window snapshot.
    }
}
```

Collection mutations occur on the application dispatcher thread. Read operations use synchronized snapshots, and collection-changed events are raised on the dispatcher thread; the item spans in the event arguments are valid only during the callback. See [ARCHITECTURE.md](https://github.com/ivanvoyager/PhotinoX.Cpp/blob/main/ARCHITECTURE.md#window-collection) for the synchronization and tracking rules.

### Event subscriptions

PhotinoX.Cpp supports two event registration models.

Permanent fluent registration:

```cpp
application.RegisterStartupHandler([]
{
    // Called before the native application message loop starts.
});
```

Removable token-based subscriptions:

```cpp
const EventToken token = application.SubscribeStartupHandler([]
{
    // Removable startup handler.
});

application.UnsubscribeStartupHandler(token);
```

`EventToken` is a lightweight implementation-independent value type. Native event callback handles remain private and are not exposed through the public API. The same subscription infrastructure is shared by application lifecycle events, notification events, dispatcher unhandled-exception events, window collection events, and window events. Token ownership, subscription lifetime, and handler failure rules are described in [ARCHITECTURE.md](https://github.com/ivanvoyager/PhotinoX.Cpp/blob/main/ARCHITECTURE.md#event-subscriptions).

### Native notifications

Notifications are owned by `Application`, not by individual windows.

```cpp
const int notificationId = application.ShowNotification(
    "PhotinoX.Cpp",
    "The application has started.",
    {},
    std::string("startup-notification"));
```

`ShowNotification(...)` returns:

- a positive notification correlation identifier when accepted;
- 0 when not shown because of policy or application state;
- -1 for an invalid or untracked request;
- -2 when notification backend initialization fails;
- -3 when native notification display fails synchronously.

Notification events include:

- activation;
- action activation;
- input activation;
- dismissal;
- asynchronous failure.

Optional user state is stored using `std::any` and returned through the terminal notification event.

```cpp
application.RegisterNotificationActivatedHandler(
    [](const NotificationActivatedEventArgs& args)
    {
        if (const auto* value = std::any_cast<std::string>(&args.state))
        {
            // Use the associated notification state.
        }
    });
```

Notification state is released when a terminal callback is received, when the request is rejected, or when the application finishes running. Notification lifetime, status codes, state tracking, and event ordering are described in [ARCHITECTURE.md](https://github.com/ivanvoyager/PhotinoX.Cpp/blob/main/ARCHITECTURE.md#notifications).

### Native menus

Menus are a plain value model: build a tree and hand it to the application or to a window. `SetMainMenu` applies to every window without a menu of its own, `SetMenu` overrides it for a single window.

```cpp
const MenuShortcut helloShortcut{
    "H",
    MenuShortcutModifiers::Primary | MenuShortcutModifiers::Shift};

MenuItem file = MenuItem::Submenu("file", "File");
file
    .AddCommand("hello", "Hello", MenuItemRole::None, helloShortcut)
    .AddSeparator()
    .AddCommand("quit", "Quit", MenuItemRole::Quit);

Menu menu;
menu.AddSubmenu(std::move(file));

application.RegisterMenuItemInvokedHandler([](const MenuItemInvokedEventArgs& args)
{
    std::cout << args.itemId
              << (args.window ? " reported by a window" : " reported without a window")
              << '\n';
});

application.SetMainMenu(menu);
```

On macOS, AppKit always presents an application menu bar and installs a default application menu when no custom menu is configured; on Windows and Linux a window has no menu bar unless a menu is assigned. An empty `Menu` clears the host's own model and falls back to the application menu or the platform default; a non-empty application menu cannot be suppressed per window.

Assigning a menu validates the C++ tree first and throws `std::invalid_argument` before the current model changes; native validation of role values and shortcut syntax runs when the menu is applied and reports `std::runtime_error`. Roles such as `Cut` or `Quit` are executed by the platform and do not raise `MenuItemInvoked`. Menus are supported on Windows, macOS and Linux. After a menu is applied, change `Enabled`, `Checked`, and `Text` by identifier with `Application::SetMenuItemEnabled/Checked/Text` or `Window::SetMenuItemEnabled/Checked/Text`; before application these calls update only the model. On macOS a shortcut may collide with the standard application menu: Command+H is Hide and Command+Q is Quit, and AppKit clears the duplicate on the custom item, so avoid these combinations — the example above uses Shift for that reason. See [ARCHITECTURE.md](https://github.com/ivanvoyager/PhotinoX.Cpp/blob/main/ARCHITECTURE.md#menus) for tree validation, command identifiers, role and shortcut rules, role capability helpers, item lookup, runtime state, and fallback resolution.

### Exception model

PhotinoX.Cpp prevents C++ exceptions from crossing the native C ABI boundary. Exceptions from synchronous lifecycle callbacks (`Startup`, `ShutdownRequested`, `Exit`) are retained and rethrown by `Application::Run(...)` after the application completes or shuts down. Exceptions from asynchronous callbacks and `BeginInvoke(...)` are forwarded through the dispatcher unhandled-exception handlers, while `InvokeAsync(...)`/`PostAsync(...)` and `Window::ExecuteScriptAsync(...)` capture failures in the returned future. See [ARCHITECTURE.md](https://github.com/ivanvoyager/PhotinoX.Cpp/blob/main/ARCHITECTURE.md#exception-boundaries) for the complete propagation and validation rules.

## Modern C++ design

PhotinoX.Cpp follows modern C++ conventions instead of reproducing the .NET surface mechanically.

The API uses:

- RAII and deterministic destruction;
- deleted copy and move operations for native lifetime objects;
- `std::unique_ptr` for implementation ownership;
- `std::string_view` for synchronous non-owning string inputs and configuration access;
- `std::span` for temporary contiguous callback payloads;
- `std::vector` for stable collection snapshots;
- `std::any` for optional user-defined notification state;
- `std::future` for asynchronous dispatch results;
- `std::exception_ptr` for deferred and asynchronous exception propagation;
- `std::atomic` for cross-thread lifecycle state;
- typed `enum class` values;
- explicit `[[nodiscard]]` contracts;
- `noexcept` where operations are guaranteed not to throw;
- internal PImpl-based implementation isolation;
- CMake FetchContent integration.

Shared behavior is aligned with PhotinoX, but language-specific API design is intentionally preserved.

Examples:

- .NET events map to explicit C++ register, subscribe, and unsubscribe methods.
- .NET `object` notification state maps to `std::any`.
- managed observable window collections map to synchronized snapshots and typed collection events.
- asynchronous exception events carry `std::exception_ptr`; asynchronous dispatch uses `std::future`.
- native handles and eventpp implementation details remain private.

## Installation

Add PhotinoX.Cpp to your CMake project using `FetchContent`:

```cmake
cmake_minimum_required(VERSION 3.25)

project(
    MyApplication
    LANGUAGES CXX
)

include(FetchContent)

FetchContent_Declare(
    PhotinoXCpp
    GIT_REPOSITORY https://github.com/ivanvoyager/PhotinoX.Cpp.git
    GIT_TAG v5.11.0
)

FetchContent_MakeAvailable(PhotinoXCpp)

add_executable(MyApplication main.cpp)

target_link_libraries(
    MyApplication
    PRIVATE
        PhotinoX::Cpp
)

target_compile_features(
    MyApplication
    PRIVATE
        cxx_std_20
)

photinox_copy_native_runtime(MyApplication)
```

PhotinoX.Cpp automatically downloads the required PhotinoX.Native runtime for the target platform. Call `photinox_copy_native_runtime(<target>)` to copy the runtime to the application output directory.

## Quick start

```cpp
#include <photinox/photinox.hpp>

#include <iostream>

using namespace photinox;

int main()
{
    Application application;
    Window window(application);

    application
        .SetName("My PhotinoX Application")
        .SetShutdownMode(ShutdownMode::OnMainWindowClose)
        .RegisterStartupHandler([]
        {
            std::cout << "Application started.\n";
        })
        .RegisterExitHandler([](ExitEventArgs& args)
        {
            std::cout << "Application exiting with code "
                      << args.applicationExitCode
                      << ".\n";
        });

    application.GetDispatcher().RegisterUnhandledExceptionHandler(
        [](std::exception_ptr exception)
        {
            try
            {
                if (exception)
                    std::rethrow_exception(exception);
            }
            catch (const std::exception& error)
            {
                std::cerr << "Unhandled dispatcher exception: "
                          << error.what()
                          << '\n';
            }
        });

    window
        .SetTitle("My PhotinoX Application")
        .LoadString(R"(
            <!DOCTYPE html>
            <html>
                <head>
                    <meta charset="utf-8">
                    <title>My PhotinoX Application</title>
                </head>
                <body>
                    <h1>Hello from PhotinoX.Cpp</h1>
                </body>
            </html>
        )");

    return application.Run(&window);
}
```

## Platform architecture

PhotinoX.Cpp uses the same PhotinoX.Native ABI on all supported desktop platforms.

| Platform | Native window system | WebView                 |
| -------- | -------------------- | ----------------------- |
| Windows  | Win32                | Microsoft Edge WebView2 |
| macOS    | Cocoa                | WKWebView               |
| Linux    | GTK 3                | WebKitGTK 4.1           |

PhotinoX.Native owns the native application runtime and platform-specific implementation. PhotinoX.Cpp provides the C++ application framework while keeping platform-specific implementation details isolated behind explicit native interoperability APIs. See [ARCHITECTURE.md](https://github.com/ivanvoyager/PhotinoX.Cpp/blob/main/ARCHITECTURE.md#native-boundary) for the ABI mirror, library loading and memory ownership contracts.

## Supported platforms

| Operating system | Architecture | Native runtime        |
| ---------------- | ------------ | --------------------- |
| Windows          | x64          | PhotinoX.Native.dll   |
| Windows          | ARM64        | PhotinoX.Native.dll   |
| Linux            | x64          | PhotinoX.Native.so    |
| Linux            | arm64        | PhotinoX.Native.so    |
| macOS            | x64          | PhotinoX.Native.dylib |
| macOS            | arm64        | PhotinoX.Native.dylib |

The native runtime is resolved from the PhotinoX.Native package and copied next to the application executable by `photinox_copy_native_runtime(<target>)`.

## Requirements

### Common

- CMake 3.25 or later
- C++20-compatible compiler
- PhotinoX.Native package for the target platform

### Windows

- Visual Studio 2022 or later with C++ desktop tools
- Microsoft Edge WebView2 Runtime

### Linux

- GCC or Clang with C++20 support
- GTK 3 runtime
- WebKitGTK 4.1 runtime
- libnotify runtime
- a desktop notification service for native notifications

For Ubuntu-based environments:

```bash
sudo apt-get update
sudo apt-get install \
    libgtk-3-0 \
    libwebkit2gtk-4.1-0 \
    libnotify4
```

### macOS

- Xcode with a C++20-compatible Apple Clang toolchain
- WKWebView provided by the system WebKit framework

## Building from source

### Configure

```bash
cmake -S . -B build/release \
    -DCMAKE_BUILD_TYPE=Release \
    -DPHOTINOX_BUILD_SAMPLES=ON
```

### Build

```bash
cmake --build build/release --config Release
```

## Samples

- [HelloWorld](https://github.com/ivanvoyager/PhotinoX.Cpp/tree/main/samples/HelloWorld) demonstrates application lifetime, window events, WebView messaging, and window collection access.
- [ChromelessDragResizeDemo](https://github.com/ivanvoyager/PhotinoX.Cpp/tree/main/samples/ChromelessDragResizeDemo) demonstrates a custom title bar with native window dragging and resizing.
- [ChromelessMenuDemo](https://github.com/ivanvoyager/PhotinoX.Cpp/tree/main/samples/ChromelessMenuDemo) demonstrates a native window menu on a chromeless window with a custom title bar.
- [CustomSchemes](https://github.com/ivanvoyager/PhotinoX.Cpp/tree/main/samples/CustomSchemes) serves local HTML, CSS, JavaScript, and JSON through a custom URI scheme.
- [DialogsDemo](https://github.com/ivanvoyager/PhotinoX.Cpp/tree/main/samples/DialogsDemo) demonstrates native file, folder, save, and message dialogs.
- [ExecuteScriptDemo](https://github.com/ivanvoyager/PhotinoX.Cpp/tree/main/samples/ExecuteScriptDemo) is an interactive playground for `Window::ExecuteScriptAsync` with background, parallel and abandoned-wait calls.
- [ExecuteScriptSmoke](https://github.com/ivanvoyager/PhotinoX.Cpp/tree/main/samples/ExecuteScriptSmoke) checks `Window::ExecuteScriptAsync` result types, JavaScript exceptions, parallel calls, lifetime and status behavior.
- [MenuDemo](https://github.com/ivanvoyager/PhotinoX.Cpp/tree/main/samples/MenuDemo) demonstrates application menus, per-window overrides, roles, runtime state, and capability checks.
- [NavigationHistorySmoke](https://github.com/ivanvoyager/PhotinoX.Cpp/tree/main/samples/NavigationHistorySmoke) demonstrates the navigation history API, current URL reporting, SPA history changes, and mouse Back/Forward side buttons.
- [NavigationPolicyDemo](https://github.com/ivanvoyager/PhotinoX.Cpp/tree/main/samples/NavigationPolicyDemo) demonstrates navigation interception and external browser handling.
- [NotificationDiagnostics](https://github.com/ivanvoyager/PhotinoX.Cpp/tree/main/samples/NotificationDiagnostics) exercises native notifications, notification events, and application shutdown handling.
- [RuntimeDiagnostics](https://github.com/ivanvoyager/PhotinoX.Cpp/tree/main/samples/RuntimeDiagnostics) displays native runtime, WebView engine, and platform-specific runtime information.
- [SplashScreen](https://github.com/ivanvoyager/PhotinoX.Cpp/tree/main/samples/SplashScreen) demonstrates hidden window initialization and a chromeless splash-screen workflow.
- [TransparencyDemo](https://github.com/ivanvoyager/PhotinoX.Cpp/tree/main/samples/TransparencyDemo) demonstrates startup and runtime window transparency.
- [WindowDiagnostics](https://github.com/ivanvoyager/PhotinoX.Cpp/tree/main/samples/WindowDiagnostics) exercises window lifecycle, state, geometry, child windows, and typed events.

## Relationship to Photino

Photino originally demonstrated that lightweight desktop applications could host Web UI through operating-system WebViews without bundling Electron, while presenting Photino.Native as a foundation for language wrappers targeting C++, Rust, Go, Java, Objective-C, and other environments.

PhotinoX continues that architectural direction as an independently maintained ecosystem:

- PhotinoX.Native evolves the native application runtime and ABI.
- PhotinoX provides the managed reference implementation.
- PhotinoX.Cpp provides the modern C++ framework layer.
- Future language frameworks can target the same application-oriented native ABI.

PhotinoX.Cpp builds on the evolving PhotinoX.Native runtime and follows the shared application semantics established by PhotinoX, while expressing them through an idiomatic modern C++ API.

## Project status

PhotinoX.Cpp provides the complete application and window framework layer over PhotinoX.Native. Future updates will maintain compatibility and semantic alignment with PhotinoX and PhotinoX.Native as the shared platform evolves.

## Contributing

Issues and PRs are welcome. Keep PRs focused, minimal, and consistent with the rest of PhotinoX.Cpp.

## License

PhotinoX.Cpp is licensed under Apache-2.0.
