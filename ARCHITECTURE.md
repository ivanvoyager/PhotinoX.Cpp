# PhotinoX.Cpp architecture

This document describes the architecture, lifetime contracts, threading model and native boundary of PhotinoX.Cpp for contributors and advanced users. For the overview, modern C++ design summary, installation instructions and samples see the [README](README.md).

## Goals

- Provide an application-first C++20 framework over OS-native WebViews without bundling a browser runtime.
- Express the shared PhotinoX application model — explicit application lifetime, message-loop ownership, centralized dispatch, window tracking, shutdown behavior, notifications and menus — using idiomatic C++ rather than mechanically reproducing the .NET API.
- Keep ownership deterministic: RAII, deleted copy and move for native lifetime objects, PImpl implementation isolation and explicit error reporting.
- Isolate `PhotinoX.Native` behind a small C ABI mirror so platform windowing, WebView, menu and notification details stay out of application code.
- Prevent C++ exceptions from crossing the native C ABI boundary while preserving structured propagation for synchronous lifecycle operations and isolating asynchronous callback failures.

## Layers

```text
Modern C++ application
    ↓
PhotinoX.Cpp
    ├── Application / Dispatcher
    ├── Window / WindowCollection
    ├── Menu value model
    ├── Typed event arguments and EventToken subscriptions
    └── Application-owned native notifications
    ↓
PhotinoX.Native
    ├── Application lifetime and native message loop
    ├── Cross-thread dispatch queue
    ├── Native windows, menus and notifications
    └── Platform-independent C ABI
    ↓
OS-native WebView
    ├── Windows: WebView2
    ├── macOS: WKWebView
    └── Linux: WebKitGTK 4.1
```

`Application` owns the native desktop lifetime, the dispatcher and the window collection. `Window` is constructed with an `Application` reference and coordinates its native window through the application dispatcher. `WindowCollection` exposes a synchronized view of the windows tracked by the application. `Menu` is a plain value tree applied to a host. Event registrations are stored in `eventpp::CallbackList` instances kept private by PImpl; callers only see handlers and `EventToken` values.

PhotinoX.Cpp shares the application semantics of the managed PhotinoX framework. Language-specific choices remain intentional: there is no `SynchronizationContext` or `await`; callbacks are invoked on the dispatcher thread, asynchronous dispatch uses `std::future`, notification user state uses `std::any`, unhandled async exceptions use `std::exception_ptr`, and event subscriptions use explicit `Register*`/`Subscribe*`/`Unsubscribe*` methods.

## Native boundary

`photinox::native::Library` is a process-wide singleton that loads the native runtime when the first `Application` or static native helper is constructed. It loads:

- `PhotinoX.Native.dll` on Windows;
- `@executable_path/PhotinoX.Native.dylib` on macOS;
- `$ORIGIN/PhotinoX.Native.so` on Linux.

All required exports are resolved eagerly in the library constructor. A missing export or a failed library load throws `std::runtime_error`; the handle is closed before propagating. Every native call that returns a boolean is converted by the wrapper into an exception or a documented return value when the native layer rejects the operation.

ABI structures are mirrored in `src/native/*.hpp` with explicit `size` and `abiVersion` fields and `static_assert` checks for field offsets, total size and integer enum sizes. `Application::GetRuntimeInfo()` validates the returned `RuntimeInfo` size and ABI version in the wrapper; other structures are validated by the native layer on entry. Native-allocated strings, string arrays and custom scheme response buffers are released through the matching native memory exports (`Photino_FreeString`, `Photino_FreeStringArray`, `Photino_FreeMemory`), including on the exception path while copying results into C++ containers. `WindowInitParams::NativeAbiVersion` is 13 (adding `Photino_ExecuteScript` and the per-call script completion callback); `src/native/window.hpp` mirrors `PhotinoScriptStatus` as `ScriptStatus`.

Menu role metadata is not duplicated by the wrapper. `IsRoleKnown`, `IsRoleSupported`, `IsRoleContainer` and `IsRoleFramework` query `Photino_GetMenuItemRoleFlags`; roles in the known enum range are cached once per process, while other role values are forwarded to the native query. Unknown roles report `false` rather than throwing.

CMake downloads the matching `PhotinoX.Native` package (or uses a local `PHOTINOX_NATIVE_PACKAGE`) and exposes `photinox_copy_native_runtime(<target>)` to copy the runtime next to the executable. The C++ library is built as a static library and depends on pinned `eventpp` and `nlohmann_json` FetchContent revisions; `nlohmann_json` parses the native script exception payload.

The native prepared-run exports (`PrepareRun`, `BeginInvokePrepared`, `InvokePrepared` and `AbortPreparedRun`) are used by the managed synchronization context. PhotinoX.Cpp uses the ordinary application `Invoke` and `BeginInvoke` entry points described below.

## Ownership and lifetime

- **Application** is a final, non-copyable, non-movable PImpl object. Only one instance may exist per process: the constructor uses a process-wide atomic flag and throws `std::logic_error` for a second instance. The destructor terminates the process if the application is still running and clears the single-instance flag otherwise.
- **Application ownership:** the instance owns its `Dispatcher`, `WindowCollection`, menu models, notification state, event registries and the Windows thread apartment. It must outlive every window. On Windows the apartment is released in the `Application` destructor and only when destroyed on the thread that took it; destroying the application on another thread skips `CoUninitialize`, so the application must be destroyed on the thread that ran it.
- **Window** is a final non-copyable, non-movable PImpl object holding an `Application&` and an optional parent pointer. Its destructor terminates if a native window instance is still active. A window must be closed before it is destroyed; a closed window cannot be reinitialized or shown. Destroy windows before the owning `Application`.
- **Dispatcher** and **WindowCollection** are created by `Application`; callers receive references from `GetDispatcher()` and `Windows()`. The collection holds non-owning `Window*` entries and copies them into snapshots on request.
- **Menu** is a value type. Assigning it with `SetMainMenu` or `SetMenu` validates the tree and stores a copy in the host; the original `Menu` remains caller-owned. `Application::MainMenu()` and `Window::GetMenu()` return a pointer to the host copy valid until the next set or clear call; `Menu::FindItem(id)` returns a pointer valid while that menu is unchanged.
- **EventToken** is a value type containing an owner identifier and a token value. Handlers registered through `Register*` remain installed until the owning object is destroyed; subscriptions created through `Subscribe*` can be removed with the matching owner's `Unsubscribe*` and token.

## Application model

### Startup and Run

Before `Run`, startup configuration is stored in the application object:

- `SetName`, `SetIconPath` and `SetNotificationRegistrationId` throw `std::logic_error` after the application has started.
- `SetNotificationsEnabled` stores the flags and, while running, also updates native state through the dispatcher.
- `SetShutdownMode` validates the enum value and rejects changes while a shutdown is in progress; it may be changed while running otherwise.
- `SetMainMenu` and `ClearMainMenu` store or clear the application menu model before `Run`; while running they marshal the native update to the dispatcher and apply it immediately. A native rejection throws `std::runtime_error`.
- `SetMainWindow` stores the pointer before `Run`; while running it calls `Dispatcher::VerifyAccess()` and is therefore dispatcher-only.

`Application::Run(Window* mainWindow = nullptr)` performs the following sequence:

1. Atomically claims the running state; a second concurrent call throws `std::logic_error`.
2. Verifies the platform thread requirement: Windows short-circuits to `true` (no process-main-thread requirement; the apartment check below enforces STA); on macOS and Linux the static native `PhotinoApplication_IsMainThread` query must report that the calling thread is the process main thread (`std::runtime_error` otherwise).
3. Verifies or binds the dispatcher thread (`VerifyAccessToCreateWindow`), then takes the thread apartment on Windows (`EnsureApartment`).
4. Installs the native menu-invocation callback and applies the stored application menu, if any, before the loop starts.
5. If `mainWindow` is supplied, stores it as `MainWindow` and calls `Show()`. If `Show()` throws, the previous `MainWindow` value is restored and the exception propagates. If the main window was already closed during creation (for example from a `Created` handler) and the shutdown mode says the loop has nothing to run, `Run` clears `MainWindow`, releases the running state and returns `0` without entering the native loop. `OnExplicitShutdown` still starts the loop.
6. Calls the native application runtime, which initializes the platform application, invokes `Startup`, runs the message loop and invokes `Exit` before returning.
7. After the native call returns, clears the menu callback and notification states, checks in debug builds that the window collection is empty, rethrows the first retained lifecycle exception if any, clears `MainWindow`, releases the running state and returns the native exit code. Any exception on this path performs the same state cleanup and propagates.

The same `Application` object may be run again after `Run` returns; the Windows apartment is taken once for the application lifetime and reused.

### Shutdown modes and exit

`ShutdownMode` controls when closing a window ends the loop:

- `OnLastWindowClose` (default): the application requests shutdown when the tracked window collection becomes empty.
- `OnMainWindowClose`: closing the tracked `MainWindow` requests shutdown.
- `OnExplicitShutdown`: closing windows never ends the loop automatically.

Implicit shutdowns caused by window closure use the forced shutdown path and bypass cancellable `ShutdownRequested` handling. `Application::Shutdown(exitCode, force)` is `const noexcept` and safe from any thread and before `Run`; a request made before `Run` is stored by the native runtime and honored after startup callbacks and the windows they create have run. An explicit request with `force == false` raises `ShutdownRequested` with a `ShutdownRequestReason` (`Application`, `SessionLogoff`, `SystemShutdown` or `Unknown`); setting `cancel` prevents the shutdown. Canceling a Windows session-ending request can prevent logoff or system shutdown.

`IsRunning()` reports the wrapper's atomic running state. `IsShuttingDown()` returns `IsRunning() && native application is shutting down`, so it is false before `Run`, during the interval after `Run` returns, and while no loop is active. `ShutdownRequested`, `Startup` and `Exit` handlers run on the dispatcher thread. `ExitEventArgs::applicationExitCode` can modify the value returned by `Run`; a handler exception is retained and rethrown by `Run` after the loop exits.

When a window closes, the native closed callback clears the native pointer, marks the window closed, raises `Closed` handlers and then notifies the application. The application clears `MainWindow` if that window was the main window; while running it then applies the shutdown mode above if the mode calls for shutdown.

### Notifications

Notifications are owned by `Application`, not by windows. Notifications are disabled by default. `NotificationsEnabled` set before `Run` is passed to the native runtime at startup; while running, the getter and setter marshal to the dispatcher and update native state. `ShowNotification(title, body, iconPath, state)` validates that `title` and `body` are non-empty (`std::invalid_argument`), requires a running application that is not shutting down (`std::logic_error`), and marshals the call to the dispatcher.

The return value contract is:

- `> 0` — request accepted and assigned a notification correlation identifier; callbacks may follow asynchronously.
- `0` — not shown by policy or application state; no callback follows. The native enabled check runs before allocating notification state.
- `-1` — invalid request, ABI precondition failure or untracked state.
- `-2` — native notification backend initialization failure.
- `-3` — synchronous native display failure.

Optional user state is stored as `std::any` only when `state.has_value()`. It is keyed by notification identifier and transferred through the first terminal notification event; the tracked entry is removed when that event is delivered or when the native request fails synchronously (`result <= 0`). Remaining notification state is cleared when `Run` returns or throws. Notification identifiers are positive and wrap from `INT_MAX` back to `1`.

Notification events are `NotificationActivated`, `NotificationActionActivated`, `NotificationInputActivated`, `NotificationDismissed` (with `NotificationDismissalReason`: `Unknown`, `UserCanceled`, `ApplicationHidden`, `TimedOut`) and `NotificationFailed`. Native backends route notification callbacks through the application dispatch queue, so handlers run on the dispatcher thread. A backend that reports more than one callback for the same notification sees empty state after the first callback consumed it. Handler exceptions are forwarded through the dispatcher unhandled-exception path. Platform notification backend behavior is described in the [PhotinoX.Native architecture](https://github.com/ivanvoyager/PhotinoX.Native/blob/master/ARCHITECTURE.md#notifications).

### Runtime diagnostics

`NativeVersion()` returns the native library version string. `GetRuntimeInfo()` validates the native `RuntimeInfo` ABI and returns the native version, WebView engine, WebView runtime version and a platform-specific variant (`WindowsRuntimeInfo`, `LinuxRuntimeInfo` or `MacOSRuntimeInfo`). A size or ABI mismatch throws `std::runtime_error`.

`SetWebView2RuntimePath`, `SetWebView2RuntimeInstallAllowed` and `IsWebView2RuntimeAvailable` expose the native WebView2 runtime controls. `SetWebView2RuntimePath` is compiled only for Windows and is a no-op on other platforms; setting an invalid path can throw `std::runtime_error`.

## Threading and dispatching

### Main UI thread invariant

Native windows, message loops and WebViews have thread affinity: Win32/WebView2 objects belong to one STA thread, AppKit/WKWebView objects must be used on the macOS main thread, and GTK/WebKitGTK objects belong to the thread driving the GLib main context.

The first call to `Application::Run()`, or the first `Window::Initialize()`/`Show()` that creates a native window, binds the dispatcher to the calling thread through `Dispatcher::VerifyAccessToCreateWindow()`. Subsequent window creation or `Run()` from a different thread throws `std::runtime_error`. Creating a window before `Run()` therefore requires calling `Run()` on that same thread.

On Windows, `Application` takes a single-threaded apartment itself with `CoInitializeEx(COINIT_APARTMENTTHREADED)` and holds it until destruction. Calling `Run()` or creating a window on a thread already initialized as MTA throws `std::logic_error`; a COM initialization failure throws `std::runtime_error`. `Application` must be destroyed on the thread that ran it, where the apartment is released.

On macOS and Linux, the native runtime expects the message loop and initial window creation to run on the process main thread. `Application::Run()`, and the first `Window::Initialize()`/`Show()` that creates a native window, verify this before binding the dispatcher thread or creating platform state and throw `std::runtime_error` when called from another thread. The check uses the static native `PhotinoApplication_IsMainThread` query on macOS and Linux (it does not construct the native application singleton or initialize platform UI state). On Windows the wrapper short-circuits to `true` because the process main thread is not required and the apartment check covers the platform requirement; the native export is still loaded on all platforms so the runtime ABI requirement is uniform.

### Dispatcher semantics

`Dispatcher::CheckAccess()` returns true when the current thread is the dispatcher thread. It uses a local check against the bound thread first and then asks the native runtime for current dispatcher access. `VerifyAccess()` throws `std::runtime_error` when access is false.

Synchronous dispatch:

- `Invoke(callback)` and `TryInvoke(callback)` execute inline when `CheckAccess()` is true.
- From another thread, they schedule through the native synchronous queue and block until the callback runs or the entry is released. If scheduling fails (before `Run`, while shutting down, or when the entry is discarded), `Invoke` throws `std::runtime_error` and `TryInvoke` returns `false` instead of blocking indefinitely.
- A callback exception from a queued `Invoke`/`TryInvoke` is captured as `std::exception_ptr` and rethrown on the calling thread; an inline callback exception propagates directly. `TryInvoke` rethrows callback exceptions as well; it only maps scheduling failure to `false`.
- Before `Run`, queued dispatch from threads other than the bound dispatcher thread is rejected because the native queue requires a running application. Inline dispatch on the bound thread still works.

Result-returning `Invoke(TCallback)` and `TryInvoke(TCallback, TResult&)` require a non-void, non-reference result type; they store the result in `std::optional<TResult>` and throw `std::runtime_error` if a scheduled callback completed without producing a result.

Asynchronous dispatch:

- `BeginInvoke(callback)` queues a callback and returns `false` when the entry is not accepted. Callback exceptions are delivered to the dispatcher unhandled-exception handlers. If the application shuts down before the entry runs, its state is released without invoking the callback and the discarded counter is incremented.
- `PostAsync(callback)` and `InvokeAsync(callback)` return `std::future` values. They always schedule through the queue, including when called from the dispatcher thread, so completion requires the loop to run. The future receives the callback result or its exception. A scheduling failure or a shutdown discard faults the future with `std::runtime_error` instead of leaving it pending. Cancellation is not supported: `std::future` has no cancellation model and a queued entry cannot be withdrawn from the native queue. `InvokeAsync` accepts callbacks returning a non-void, non-reference result; `PostAsync` is for void callbacks.

**Dispatch ordering.** Synchronous (`Invoke`/`TryInvoke`) and asynchronous (`BeginInvoke`, `PostAsync`, `InvokeAsync`) operations share the same native FIFO queue. Synchronous operations do not have priority over previously queued asynchronous operations; a queued synchronous call waits for its turn in the queue. FIFO ordering applies to queued operations, while `Invoke`/`TryInvoke` called on the dispatcher thread execute inline and `PostAsync`/`InvokeAsync` always queue. The queue does not provide priority-based scheduling.

`Stats()` returns a relaxed atomic snapshot:

- `pendingInvokes` — synchronous calls waiting for the dispatcher thread right now.
- `pendingPosts` — asynchronous entries queued or running right now.
- `totalInvocations` — scheduled operations accepted since startup.
- `rejectedInvocations` — scheduling failures, typically calls made before the application starts or while it is shutting down.
- `discardedInvocations` — accepted asynchronous entries dropped during shutdown.

Inline synchronous calls on the dispatcher thread bypass the queue and are not counted in these totals.

Unhandled asynchronous exceptions are routed through `Dispatcher::OnUnhandledException`: in debug builds it asserts first, then invokes subscribed unhandled-exception handlers with the `std::exception_ptr`. An exception thrown by an unhandled-exception handler itself is swallowed. Futures from `PostAsync`/`InvokeAsync` carry callback exceptions themselves and do not route them through the unhandled-exception handlers.

### Cross-thread window and application API access

Like the managed framework, PhotinoX.Cpp allows native-backed window operations after native window initialization to be called from any thread. Each operation marshals through the application dispatcher internally: it executes inline when the caller is already on the dispatcher thread and synchronously moves the call to the dispatcher thread otherwise. Running-time application operations that change native state follow the same rule (`NotificationsEnabled`, `ShowNotification`, main-menu set/clear and menu item state setters). Native work still happens on the dispatcher thread; event handlers are raised on the dispatcher thread.

Because each public call is marshaled independently, sequences are not atomic. `SetWidth`, `SetHeight`, `SetLeft` and `SetTop` read the current geometry and then write the new value in separate operations; a group of related updates can be interleaved with the UI thread or another caller. Use `Dispatcher::Invoke` or `InvokeAsync` for multi-call updates that must execute as one unit. Wrapping a single already-marshaled call in `Dispatcher::Invoke` is redundant.

Operations that do not call native code are ordinary object state and are not marshaled: startup-only configuration, cached geometry and appearance fields, window lifecycle flags, event registrations and subscriptions. Configure startup values before `Initialize()` or `Run()` on the thread that creates the window or runs the application. Before `Run`, the dispatcher cannot be used as a queue from other threads. Concurrent mutation of plain cached state or lifecycle flags requires synchronization through the dispatcher; window creation, close and destruction must not race with background calls, and a window must stay alive for the duration of any call.

`Application::SetMainWindow` is dispatcher-only while the application is running because lifecycle state is read and cleared on the dispatcher thread during window closure. Assign it before `Run`, from a lifecycle handler, or through the dispatcher. `Application::Shutdown`, `IsRunning`, `IsShuttingDown`, `Application::Windows()` snapshot/read operations, `Dispatcher::Stats`, the static WebView2 helpers and `GetRuntimeInfo` do not require the dispatcher. `WindowHandle` is retrieved through the dispatcher, but consuming the returned native handle or WebView pointer must still follow the platform UI-thread rules. Native file and message dialogs run synchronously on the dispatcher thread and block it while open.

### Event subscriptions

Two event models are available on every supported owner (application, dispatcher, window collection and window):

- **Permanent registration:** `Register*Handler(handler)` validates that the handler is non-empty (`std::invalid_argument` otherwise), appends it and returns the owner reference for fluent chaining. There is no unregister call; the handler lives until the owner is destroyed.
- **Token subscriptions:** `Subscribe*Handler(handler)` returns an `EventToken`; `Unsubscribe*Handler(token)` removes it and returns whether a handler was removed.

`EventToken` is a lightweight value type with `ownerId` and `value`; `operator bool` is true only when both are non-zero and equality compares both fields. Each subscription registry owns a process-unique owner identifier, so a token from another object — even one with the same handler type — is rejected by `Unsubscribe` without touching the target owner. Subscribe and unsubscribe serialize through the registry mutex and store `eventpp` handles privately; a failed map insertion removes the appended handler before rethrowing.

Event arguments are typed structs. Handlers that receive a mutable `ClosingEventArgs`, `NavigationStartingEventArgs`, `ShutdownRequestedEventArgs` or `ExitEventArgs` may set `cancel` or `applicationExitCode` during the callback. `WindowCollectionChangedEventArgs` carries `std::span` views over temporary arrays; handlers must copy any data they need to retain because the spans are valid only for the duration of the callback. Handler failures follow the exception rules below.

## Exception boundaries

No C++ exception crosses the native C ABI boundary. Native callback trampolines are `noexcept`; they catch exceptions and apply one of two policies.

Synchronous lifecycle callback exceptions are retained and propagate out of `Run`:

```text
Startup / ShutdownRequested / Exit
    ↓
native trampoline catches the exception
    ↓
the first exception is retained
    ↓
the application completes or shuts down
    ↓
Application::Run() rethrows the original exception
```

- A `Startup` exception retains the first exception and requests forced shutdown with exit code `-1`.
- A `ShutdownRequested` exception retains the exception and treats the request as not canceled, so shutdown proceeds.
- An `Exit` exception retains the exception and returns the original exit code from the callback.
- A failure in the application's native window-collection bridge also retains the exception and requests forced shutdown.
- After the native run returns, `Run` rethrows the first retained exception instead of returning an exit code. Exceptions thrown during `Run` setup (for example from `Show()` or native menu application) propagate after cleanup.

Asynchronous callback exceptions are forwarded to the dispatcher unhandled-exception path:

```text
BeginInvoke / window event / menu invocation / notification event / collection event
    ↓
trampoline catches the exception
    ↓
Dispatcher::UnhandledException handlers
    ↓
the application continues running
```

Cancelable native callbacks treat an exception as not canceling the operation and still forward the exception; a `CustomSchemeHandler` failure yields no response; a monitor enumeration allocation failure is captured and rethrown by `Monitors()`. Arguments passed to handlers and event tokens are lifetime-bound to the callback or owner as described above.

Validation follows a small error taxonomy: `std::invalid_argument` for invalid arguments and invalid menu/model data, `std::logic_error` for lifecycle or state misuse (using startup-only members after initialization, changing a container role's state after application, closing a closed window, missing menu, closing a window while a script is pending), and `std::runtime_error` for thread-access and main-thread violations, native rejection, ABI/library failures, failing native operations, unsupported script results and dispatcher scheduling failures. `Load(path)` throws `std::filesystem::filesystem_error` when a local content file cannot be found. `ScriptException` is the dedicated failure type of the future returned by `ExecuteScriptAsync` for JavaScript exceptions; its diagnostics are parsed only on that failure path.

## Performance and allocations

C++ value semantics and PImpl isolation reduce shared-ownership overhead, but the wrapper does not claim zero allocations on every path:

- `Invoke` and `TryInvoke` execute inline without touching the native queue when already on the dispatcher thread; their callback is a `std::function` that may allocate if the callable exceeds small-buffer optimization. A cross-thread synchronous call builds a stack `InvokeState`, passes it through the native queue and blocks until completion.
- `BeginInvoke` allocates an `InvokeState` on the heap with `std::unique_ptr` and transfers ownership to the native queue; a shutdown discard frees it without invoking the callback. `PostAsync` and `InvokeAsync` additionally allocate a shared `std::promise` state for the returned future.
- `ExecuteScriptAsync` allocates one `ScriptOperationContext` (promise plus future shared state) and copies the script before dispatch. The success path copies the result text into the future once; the exception payload parser runs only for a `JavaScriptException` or a `NotSupported` diagnostic, never on a successful script call.
- Window getters and setters marshal by capturing the needed arguments; strings and vectors are copied into the dispatched callable so cross-thread calls do not depend on caller stack lifetime. Cached getters and startup-only setters stay on the caller thread and do not marshal.
- Menu validation walks the tree without building native items or copying strings, but uses an `unordered_set<std::string>` for duplicate identifiers. Serialization allocates a flat `std::vector` of native item parameters, a `std::deque` of stable string storage and a command-id map per application. Runtime item state updates walk the tree by identifier and scan the host's command-id map linearly. Role metadata is cached once per process.
- `WindowCollection::Snapshot()` copies the window pointer vector under the mutex; collection event payloads are spans and do not copy items. `Monitors()` enumerates through a native callback into a `std::vector`.
- Native string and dialog results are copied into C++ strings/vectors and released through the native memory exports; custom scheme responses allocate native buffers through the native allocator. `ShowNotification` checks native notification enablement before allocating notification state and stores state only when `std::any` has a value.

## Window model

### Lifecycle and initialization phases

A `Window` moves through three observable phases: constructed but not initialized, initialized and active, and closed. The implementation enforces phase rules with `ThrowIfClosed`, `ThrowIfClosedOrInitialized` and `ThrowIfClosedOrNotInitialized`, producing `std::logic_error` on misuse.

- `Initialize()` creates the native window and WebView without showing it.
- `Show()` creates and shows the window when it has not been initialized; on an initialized window it requests visibility from the native layer.
- `Hide()` is a no-op before initialization; on an initialized window it hides without destroying it.
- `Close()` requires an initialized, non-closed window and requests closing; a `Closing` handler can cancel the close. After the native closed callback runs, the window is marked closed, its native pointer is cleared and it cannot be reused.

Initialization order is explicit:

1. Reject a closed window; return immediately if already initialized; reject reentrant initialization with `std::logic_error`.
2. On macOS and Linux, verify that the calling thread is the process main thread (`std::runtime_error` if not); on Windows, verify that the WebView2 runtime is available (`std::runtime_error` if not).
3. Bind or verify the dispatcher thread and take the Windows apartment.
4. Raise `Creating` handlers; a throwing `Creating` handler aborts initialization with the current window left uninitialized.
5. Validate the aggregated startup parameters. All problems are collected before throwing a single `std::invalid_argument` listing every violation: missing initial URL/HTML, invalid `WindowState`, missing icon file, `CenterOnInitialize` with `UseOsDefaultLocation`, negative sizes, minimum larger than maximum, Windows chromeless/OS-default and transparent/chromeless combinations, and negative Linux chromeless fields.
6. Create the native window and WebView. The `Created` handler runs during native construction; it can close the window. If a `Created` handler closes the window, initialization observes the closed state, clears `isInitializing` and does not adopt the returned native pointer.
7. Apply a menu assigned before initialization (including from a `Creating` or `Created` handler) once the native window exists. A native menu rejection surfaces as `std::runtime_error`.

A `Window` passed as a parent supplies its native instance to the child only when the parent has already been initialized at child initialization time. `Parent()` always returns the configured pointer. Destroying a window while its native instance is still active terminates the process.

### Cached and native state

Startup-only settings are cached in `Window::Impl` and copied into `WindowInitParams` when the native window is created. Some remain configurable after initialization; others are startup-only and throw `std::logic_error` when changed after initialization (for example OS-default and center flags, chromeless, initial URL/HTML, user agent, user data folder, browser control init parameters and several browser permission/security switches). Geometry, title, icon, visibility, state, resizable/topmost, runtime browser toggles, messaging, monitors, native handles, dialogs and menus are native-backed after initialization and go through the dispatcher.

Cached getters (`MinSize`, `MaxSize`, `Chromeless`, `LinuxChromelessResizeBorderThickness`, startup getters and similar values) return local state without dispatching. Native-backed getters query the native layer when initialized. `WebViewAttachErrorCode()` returns the native code while initialized and retains the last reported code after the window is closed. Windows-specific constraints also apply: transparent windows must be chromeless, and transparency must be enabled before initialization on Windows. `ClearBrowserAutoFill()` is supported only on Windows and throws `std::runtime_error` elsewhere.

Windows/macOS/Linux platform behavior for geometry, state transitions, fullscreen, DPI and monitors is owned by PhotinoX.Native; see the [PhotinoX.Native architecture](https://github.com/ivanvoyager/PhotinoX.Native/blob/master/ARCHITECTURE.md).

### Navigation, custom schemes and dialogs

Before initialization, `LoadString(content)` and `Load(path)` update the startup content configuration and clear the alternative content field; `SetStartString`/`SetStartUrl` expose the same startup fields and are startup-only. After initialization, they navigate immediately through the native WebView and leave the cached startup fields unchanged.

History navigation methods (`CanGoBack()`, `CanGoForward()`, `GoBack()`, `GoForward()`, `CurrentUrl()`) delegate to the WebView engine through the native exports and never keep a separate C++ history. `CanReload()`/`Reload()` delegate to the native `Photino_CanReload`/`Photino_Reload` exports, which expose the existing `CanReloadWebView()`/`ReloadWebView()` rules: `CanReload()` is false for content loaded from a string on Linux/macOS and on Windows before the initial navigation or when WebView2 never attached, and `Reload()` does nothing when `CanReload()` is false. On Linux a reload requested while a failed navigation cycle is still open is deferred until that cycle ends, so `CanReload()` does not guarantee an immediate reload; observe `ContentLoaded`/`ContentLoadFailed` for the result. Before initialization and after close the getters return `false`/empty; `GoBack()`/`GoForward()`/`Reload()` are no-ops before initialization and throw through `ThrowIfClosed` after close; calls on an active window go through the dispatcher. `CurrentUrl()` returns the engine's current top-level URL (empty when the engine reports no URL; `about:blank` is returned as a normal URL if the engine reports it) and reflects `pushState`/`replaceState`. `GoBack()`/`GoForward()`/`Reload()` are asynchronous, so read `CurrentUrl()` after the navigation completes or after an explicit page signal for SPA history.

Mouse Back/Forward side buttons use the same engine history: WebView2 on Windows handles them natively; macOS preserves DOM `button = 3/4` events and navigates on button release; Linux consumes GDK 8/9 (WebKitGTK would deliver `button = 0`) and navigates without synthesizing DOM `button = 3/4`. There is no side-button disable setting in 5.8.0.

`Load(path)` treats an explicit URI with the `http`, `https`, `file` scheme or a registered custom scheme as a URL. Otherwise it resolves a local path: it tries the path as supplied/absolute, then relative to the executable directory, throws `std::filesystem::filesystem_error` if no regular file exists and converts the path to a percent-encoded `file://` URL.

`RegisterCustomSchemeHandler(scheme, handler)` validates and lowercases the scheme, rejects empty names, reserved `http`/`https`/`file` schemes and malformed names (must start with an ASCII letter and contain only ASCII letters, digits, `+`, `-` or `.`) and rejects a missing handler. Up to 16 scheme names can be registered before initialization. After initialization, updating an existing handler replaces the `std::function` without touching the native WebView; a new scheme registers its name with the native WebView and erases the map entry if the native layer rejects it. When a custom scheme request arrives, the handler returns a `CustomSchemeResponse`; empty content or content that cannot fit the native integer size yields no response, successful responses are copied into buffers allocated through the native allocator, and handler exceptions are forwarded through the unhandled-exception path.

File dialogs (`ShowOpenFile`, `ShowOpenFolder`, `ShowSaveFile`) and `ShowMessage` are synchronous and run on the dispatcher. File filter names and extensions are normalized into native strings for the current platform; returned string arrays are copied and released with the native memory exports.

### Events

Window events use typed argument structs declared in `event_args.hpp`. `Closing` can set `cancel`; `NavigationStarting` can set `cancel`; `NewWindowRequested` notifies the application of a requested popup and PhotinoX does not create browser-controlled popup windows, so applications open the requested URI themselves when needed. `ContentLoading` observes committed top-level loading, `ContentLoaded` fires after each completed top-level load and `InitialContentLoaded` fires once after the first completed top-level load; they do not signal that JavaScript frameworks or asynchronous page work finished rendering. Internal error pages raised by Windows and Linux after a failed navigation do not raise `ContentLoading` or `ContentLoaded`. `ContentLoadFailed` reports failed top-level navigations with `uri`, `errorDomain`, `errorCode` (`std::int64_t`) and `errorMessage` (empty when the backend provides none); cancelled and superseded navigations are not reported and a failed attempt never raises `ContentLoaded`, so one attempt reports either `ContentLoaded` or `ContentLoadFailed`.

Web messages are strings in both directions: `WebMessageReceivedEventArgs` carries the string `message`, the string `uri`, and `std::optional<std::string> origin`, and `SendWebMessage(...)` delivers a string to `window.external.receiveMessage(callback)`. `uri` is the URL of the document or frame that sent the message, as reported by the WebView engine on every platform; it is a document URL rather than a security origin, so it must not be used for security-sensitive origin validation. `origin` is the engine-reported security origin of the sending frame, never derived from `uri`: `scheme://host[:port]` with the scheme's default port omitted, `"null"` for a confirmed opaque origin (a sandboxed frame, a `data:` document), or `std::nullopt` when the engine cannot report a trustworthy origin (currently always on Windows). Non-string JavaScript values are not delivered on any platform; structured payloads must be serialized to strings by the application.

### Script execution

`ExecuteScriptAsync(std::string_view script)` uses the ABI 13 `Photino_ExecuteScript` export. The native contract has one per-call terminal callback (`ScriptCompletedCallback`): `Photino_ExecuteScript` returns `Ok` when the operation is accepted and invokes the callback exactly once on the UI thread regardless of the outcome; after the callback returns native never touches the state pointer again. Any other return value is an immediate rejection: no callback is invoked and the caller keeps ownership of the state. The callback may run synchronously before `Photino_ExecuteScript` returns.

The wrapper keeps per-call state in a heap-allocated `ScriptOperationContext` holding a `std::promise<std::string>`. `ExecuteScriptAsync` validates the window synchronously with `ThrowIfClosedOrNotInitialized` (throwing `std::logic_error` before initialization or after close), copies the script, creates the context and its future, and marshals the start to the dispatcher with `Invoke`. On the UI thread the start re-checks the closed flag and native instance, calls `Photino_ExecuteScript`, and returns without touching the context when the call was accepted. The terminal callback deletes the context after resolving the promise. An immediate rejection never reaches the callback, so the start resolves the promise from the mapped status and deletes the context itself. A dispatcher scheduling failure (for example before `Run` or during shutdown) faults the future instead of leaving it pending.

The status mapping is: `Ok` → JSON result text (`"null"` when the engine provides none); `JavaScriptException` → `ScriptException`; `Closed` → `std::logic_error`; `NotSupported` → `std::runtime_error` carrying the engine diagnostic (on Windows immediate rejection names the missing `ICoreWebView2_21` interface); `NotAvailable` → `std::runtime_error`; `InvalidArgument` → `std::invalid_argument`; `WrongThread` → `std::runtime_error`. `ScriptException` stores the engine's message in `what()` and optional `name`, `lineNumber`, `columnNumber` and `detailJson` fields parsed from the native exception payload; an unreadable payload becomes the message. `std::future` has no cancellation model. A caller must not block the dispatcher thread in `get()`/`wait()` while an operation is pending because the completion is delivered on that same thread.

Parallel calls are accepted independently and may complete in a different order; execution ordering is determined by the underlying web engine. The script runs in the document the engine selects at execution time and promises are not awaited; the engine-specific serialization rules (for example WebView2 `"{}"` versus WebKit and WebKitGTK `std::runtime_error` for a DOM node, function or promise) are shared with the managed wrapper.

`WebViewAttachFailed` reports a WebView attachment failure; only the Windows backend reports it because its attach is asynchronous and no content event follows a failure, while macOS and Linux create the WebView synchronously and abort the process when creation fails. `ZoomChanged` reports the browser zoom in percent (25..500, rounded like `Zoom()`) with the value the engine actually applied, covering user zoom, page-driven zoom and `SetZoom(...)`; the startup zoom is not reported. `ZoomEnabled` gates user zoom: on Windows the setting is applied from the next top-level navigation, so changing it reloads the page; on macOS it gates trackpad pinch, which changes `pageZoom`; on Linux it is stored only because WebKitGTK has no setting to disable user zoom, and keyboard/menu zoom there comes from the `ZoomIn`, `ZoomOut` and `ResetZoom` menu roles with an explicit `MenuShortcut`, which work while the WebView has focus. Window state events (`Maximized`, `Restored`, `Minimized`, `FullScreenEntered`, `FullScreenExited`, `StateChanged`) are native-driven transitions. Focus-in/out map to `Activated`/`Deactivated`. Exact platform event semantics are shared with PhotinoX and owned by the native backend.

## Window collection

`Application::Windows()` returns the application-owned `WindowCollection`. The collection combines native window tracking with a fallback for windows created or closed outside a running message loop:

- When a window is created, the application adds it if it was not already registered natively; when the native collection reports an add inside the loop, the collection mirrors it.
- When a window closes, the application removes it if it was not registered natively; when the native collection reports a remove inside the loop, the collection mirrors it.
- `WindowCollection` entries are raw `Window*` pointers owned by the caller; the collection does not own or keep windows alive.

`Size()`, `Empty()`, `Contains(const Window&)` and `Snapshot()` take the collection mutex and are safe to call concurrently. `Snapshot()` returns a copy of the pointer vector. `Add`, `Remove`, `AddRange` and `RemoveRange` are private to the application and run on the dispatcher thread; they modify the vector under the mutex, then raise `CollectionChanged` after releasing it. A `RemoveRange` that found no matching entries does not raise an event. `WindowCollectionChangedEventArgs` carries spans over temporary arrays valid only during the callback. Collection handler exceptions go to the dispatcher unhandled-exception path.

## Menus

### Model, validation and command identifiers

`Menu` and `MenuItem` form a value tree. `MenuItem::Command` requires a title and a non-empty unique identifier, `MenuItem::Submenu` requires both and `MenuItem::Separator` creates an item with no identifier or title. Only a submenu can contain children; `MenuItem::AddItem` throws `std::logic_error` when called on a non-submenu, and `AddSubmenu` rejects a non-submenu item with `std::invalid_argument`. `Menu::FindItem(id)` searches recursively on all levels; an empty identifier never matches because separators use the empty identifier.

The C++ serializer validates the structural rules before applying a menu: blank identifiers or titles are rejected, identifiers must be unique within a tree, separators cannot have a role or shortcut, container roles require a top-level submenu, a submenu cannot have a shortcut, a command shortcut requires a non-blank key, and a tree contains at most 4095 non-separator nodes. A failure throws `std::invalid_argument` before the host menu model changes. `Menu::Validate()` runs this C++ structural validation without building native items or touching the native menu. The native layer re-runs validation and also checks role values and shortcut key/modifier syntax when the menu is applied; a native rejection throws `std::runtime_error` and leaves the previously applied native menu unchanged.

Each tree copy gets a cyclic generation identifier in `1..15` on first serialization so trees under one application do not share command identifiers. The C++ serializer assigns each non-separator node a command identifier `(generation << 12) | index`, records it in a per-host map back to the item identifier and passes the flat preorder array to the native layer. When a command is invoked, the menu callback receives the native window state pointer and command identifier. The wrapper first resolves the identifier in that window's menu map and falls back to the application menu map, because the native layer reports the window for a command raised from an application menu installed on that window. `MenuItemInvokedEventArgs::itemId` is the resolved item identifier; `window` is the reporting window, or `nullptr` when the native layer reports no window (for example the macOS application menu bar). On Windows and Linux an application menu rendered on a window can report that window, so `window` alone does not identify which model owns the command.

### Menu roles

Roles are executed by the platform or by PhotinoX and do not raise `MenuItemInvoked`. Container roles mark top-level submenus. Role support and classification come from the native role metadata via `IsRoleKnown`, `IsRoleSupported`, `IsRoleContainer` and `IsRoleFramework`; unknown role values report `false`.

| Role(s) | Kind | Availability |
|---|---|---|
| `About`, `Quit`, `MinimizeWindow`, `CloseWindow`, `ToggleFullScreen` | Platform roles | Supported on Windows, macOS and Linux |
| `Hide`, `HideOthers`, `ShowAll`, `BringAllToFront` | AppKit application roles | macOS only; disabled on Windows and Linux |
| `Undo`, `Redo`, `Cut`, `Copy`, `Paste`, `Delete`, `SelectAll` | Editing roles | macOS only; disabled on Windows and Linux, where the WebView owns editing and browser accelerators |
| `Reload`, `GoBack`, `GoForward`, `ZoomIn`, `ZoomOut`, `ResetZoom`, `MaximizeWindow` | Framework roles | Executed by PhotinoX; supported on all platforms; `Reload`/`GoBack`/`GoForward` follow `CanReload`/`CanGoBack`/`CanGoForward` |
| `OpenDevTools` | Framework role | Supported on Windows and Linux; disabled on macOS because WKWebView cannot open the Web Inspector programmatically |
| `AppMenu`, `WindowMenu`, `HelpMenu` | Container roles | Top-level submenu markers |

Roles have conventional default shortcuts when an item has no explicit shortcut, for example `Quit` (`Primary+Q`), `Copy` (`Primary+C`), `Reload` (`Primary+R`) and `OpenDevTools` (`Primary+Alt+I` on macOS, `Primary+Shift+I` on Windows and Linux); the history roles `GoBack` and `GoForward` and the zoom roles `ZoomIn`, `ZoomOut` and `ResetZoom` have no default shortcut and need an explicit `MenuShortcut` (for example `Primary` with `=`, `-` and `0` for zoom). Unsupported roles are rendered disabled rather than acting as silent no-ops; `Reload`, `GoBack` and `GoForward` are also disabled when the window cannot currently reload or has no history entry in that direction.

### Menu shortcuts

`MenuShortcut` carries a key string and `MenuShortcutModifiers` flags: `Control`, `Alt`, `Shift`, `Meta` and `Primary`. `Primary` is the platform's conventional command modifier — Command on macOS and Control on Windows and Linux. `Meta` is the physical OS key — Command on macOS, the Windows key on Windows and Super on Linux — and is not a synonym for `Primary`; default role shortcuts use `Primary`.

The key is either one printable character that needs no Shift on the US layout (`a`–`z`, `0`–`9`, the backtick, `-`, `=`, `[`, `]`, `\`, `;`, `'`, `,`, `.` or `/`) or a case-insensitive named key: `Enter`, `Tab`, `Escape`, `Space`, `Backspace`, `Delete`, `Insert`, `Left`, `Right`, `Up`, `Down`, `Home`, `End`, `PageUp`, `PageDown`, `Plus`, `Minus`, or `F1`–`F24`. An explicit shortcut overrides the role default. Invalid keys or modifiers cause the native layer to reject the whole tree. On macOS a shortcut may collide with the standard application menu: Command+H is Hide and Command+Q is Quit, and AppKit clears the duplicate on the custom item.

### Runtime state, host copies and fallback

`Application::SetMenuItemEnabled/Checked/Text` and the matching window methods change an item by its identifier. Before the application menu is applied (before `Run`) or before the native window exists (including from a `Created` handler), the call updates only the host's model. Once applied, the native menu is updated first and the host model follows only on success. A missing host menu throws `std::logic_error`; an unknown identifier throws `std::invalid_argument`; an applied item not present in the host command map throws `std::logic_error`; changing the state of a container role after application throws `std::logic_error`; empty text throws `std::invalid_argument`; and a native refusal throws `std::runtime_error`.

Menus are value types, so each host stores its own copy of the tree and its own command map. Updating the application menu changes the application copy; updating a window menu changes that window copy. A window state setter requires the window to have its own menu and does not edit the application menu used as a fallback; use the application setter for the application menu. Changes across several hosts are separate calls and are not atomic. After a menu is applied, change only `Enabled`, `Checked` and `Text` through the host setters; to change structure or a shortcut, build and apply a new `Menu`. `Menu::FindItem` and the host menu getters remain non-synchronized views and should be used on the dispatcher thread or before `Run`.

Menu resolution is a native fallback chain: a non-empty window menu wins, otherwise a non-empty application menu applies, otherwise macOS shows the default App/Edit/Window application menu and Windows/Linux show no menu bar. AppKit always presents an application menu bar, so the macOS default menu is installed even without a custom application menu. An empty `Menu` has no items and clears the host's native model, falling back to that chain; `ClearMenu()`/`ClearMainMenu()` also clear the stored host model, after which the getter returns `nullptr`. A non-empty application menu cannot be suppressed per window. Menus are supported on Windows, macOS and Linux. Native backend semantics and platform details are described in the [PhotinoX.Native architecture](https://github.com/ivanvoyager/PhotinoX.Native/blob/master/ARCHITECTURE.md#native-menus).

## Platform helpers

`Platform` exposes compile-time `IsWindows`, `IsLinux` and `IsMacOS` constants; a `static_assert` ensures exactly one target platform is selected. Platform path helpers resolve the executable path, executable directory, default name, UTF-8 path conversion and percent-encoded `file://` URLs. Windows 32-bit builds are rejected by CMake; supported targets are Windows x64/ARM64, Linux x64/arm64 and macOS x64/arm64.

Platform-specific runtime behavior, native ABI validation, package layout and backend details are documented in the [PhotinoX.Native architecture](https://github.com/ivanvoyager/PhotinoX.Native/blob/master/ARCHITECTURE.md).
