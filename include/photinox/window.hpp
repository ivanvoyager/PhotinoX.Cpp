#pragma once

#include <photinox/callbacks.hpp>
#include <photinox/dialogs.hpp>
#include <photinox/event_token.hpp>
#include <photinox/geometry.hpp>
#include <photinox/menu.hpp>

#include <cstdint>
#include <future>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace photinox
{
    class Application;
    class Dispatcher;

    class Window final
    {
    public:
        explicit Window(Application& application, Window* parent = nullptr);
        ~Window();

        Window(const Window&) = delete;
        Window& operator=(const Window&) = delete;

        Window(Window&&) = delete;
        Window& operator=(Window&&) = delete;

        // Startup / initialization

        [[nodiscard]] std::string Title() const;
        Window& SetTitle(std::string_view title);

        [[nodiscard]] std::string IconFile() const;
        Window& SetIconFile(std::string_view iconFile);

        [[nodiscard]] bool UseOsDefaultSize() const noexcept;
        Window& SetUseOsDefaultSize(bool useDefault);

        [[nodiscard]] bool UseOsDefaultLocation() const noexcept;
        Window& SetUseOsDefaultLocation(bool useDefault);

        [[nodiscard]] bool CenterOnInitialize() const noexcept;
        Window& SetCenterOnInitialize(bool center);

        [[nodiscard]] bool UseNativeWindowOwner() const noexcept;
        Window& SetUseNativeWindowOwner(bool useNativeWindowOwner);

        // Geometry

        [[nodiscard]] Size GetSize() const;
        Window& SetSize(Size size);
        Window& SetSize(int width, int height);

        [[nodiscard]] int Width() const;
        Window& SetWidth(int width);

        [[nodiscard]] int Height() const;
        Window& SetHeight(int height);

        [[nodiscard]] Size MinSize() const noexcept;
        Window& SetMinSize(Size size);
        Window& SetMinSize(int width, int height);

        [[nodiscard]] int MinWidth() const noexcept;
        Window& SetMinWidth(int width);

        [[nodiscard]] int MinHeight() const noexcept;
        Window& SetMinHeight(int height);

        [[nodiscard]] Size MaxSize() const noexcept;
        Window& SetMaxSize(Size size);
        Window& SetMaxSize(int width, int height);

        [[nodiscard]] int MaxWidth() const noexcept;
        Window& SetMaxWidth(int width);

        [[nodiscard]] int MaxHeight() const noexcept;
        Window& SetMaxHeight(int height);

        [[nodiscard]] Point Location() const;
        Window& SetLocation(Point location);
        Window& SetLocation(int left, int top);

        [[nodiscard]] int Left() const;
        Window& SetLeft(int left);

        [[nodiscard]] int Top() const;
        Window& SetTop(int top);

        Window& Center();

        // Window state

        [[nodiscard]] WindowState GetWindowState() const;
        Window& SetWindowState(WindowState state);

        [[nodiscard]] bool Maximized() const;
        Window& SetMaximized(bool maximized);

        [[nodiscard]] bool Minimized() const;
        Window& SetMinimized(bool minimized);

        [[nodiscard]] bool FullScreen() const;
        Window& SetFullScreen(bool fullScreen);

        [[nodiscard]] bool Resizable() const;
        Window& SetResizable(bool resizable);

        [[nodiscard]] bool Topmost() const;
        Window& SetTopmost(bool topmost);

        [[nodiscard]] bool Activate();
        Window& BringToFront();
        Window& Maximize();
        Window& Minimize();
        Window& Restore();

        // Appearance

        [[nodiscard]] bool Chromeless() const noexcept;
        Window& SetChromeless(bool chromeless);

        [[nodiscard]] bool Transparent() const;
        Window& SetTransparent(bool transparent);

        // Browser

        [[nodiscard]] std::string_view StartString() const noexcept;
        Window& SetStartString(std::string_view content);

        Window& LoadString(std::string_view content);

        [[nodiscard]] std::string_view StartUrl() const noexcept;
        Window& SetStartUrl(std::string_view url);

        Window& Load(std::string_view path);

        [[nodiscard]] bool CanGoBack() const;
        [[nodiscard]] bool CanGoForward() const;
        [[nodiscard]] bool CanReload() const;
        void GoBack();
        void GoForward();
        void Reload();

        [[nodiscard]] std::string CurrentUrl() const;

        [[nodiscard]] bool ContextMenuEnabled() const;
        Window& SetContextMenuEnabled(bool enabled);

        [[nodiscard]] bool ZoomEnabled() const;
        Window& SetZoomEnabled(bool enabled);

        [[nodiscard]] bool StatusBarEnabled() const;
        Window& SetStatusBarEnabled(bool enabled);

        [[nodiscard]] bool DevToolsEnabled() const;
        Window& SetDevToolsEnabled(bool enabled);

        [[nodiscard]] bool BrowserAcceleratorKeysEnabled() const;
        Window& SetBrowserAcceleratorKeysEnabled(bool enabled);

        [[nodiscard]] bool GeneralAutofillEnabled() const;
        Window& SetGeneralAutofillEnabled(bool enabled);

        [[nodiscard]] bool PasswordAutosaveEnabled() const;
        Window& SetPasswordAutosaveEnabled(bool enabled);

        [[nodiscard]] bool ReputationCheckingRequired() const;
        Window& SetReputationCheckingRequired(bool required);

        [[nodiscard]] int Zoom() const;
        Window& SetZoom(int zoom);

        [[nodiscard]] std::string UserAgent() const;
        Window& SetUserAgent(std::string_view userAgent);

        [[nodiscard]] std::string_view BrowserControlInitParameters() const noexcept;
        Window& SetBrowserControlInitParameters(std::string_view parameters);

        [[nodiscard]] bool GrantBrowserPermissions() const;
        Window& SetGrantBrowserPermissions(bool grant);

        [[nodiscard]] bool MediaAutoplayEnabled() const;
        Window& SetMediaAutoplayEnabled(bool enabled);

        [[nodiscard]] bool FileSystemAccessEnabled() const;
        Window& SetFileSystemAccessEnabled(bool enabled);

        [[nodiscard]] bool WebSecurityEnabled() const;
        Window& SetWebSecurityEnabled(bool enabled);

        [[nodiscard]] bool JavascriptClipboardAccessEnabled() const;
        Window& SetJavascriptClipboardAccessEnabled(bool enabled);

        [[nodiscard]] bool MediaStreamEnabled() const;
        Window& SetMediaStreamEnabled(bool enabled);

        [[nodiscard]] bool IgnoreCertificateErrorsEnabled() const;
        Window& SetIgnoreCertificateErrorsEnabled(bool enabled);

        [[nodiscard]] bool SmoothScrollingEnabled() const;
        Window& SetSmoothScrollingEnabled(bool enabled);

        [[nodiscard]] std::string_view UserDataFolder() const noexcept;
        Window& SetUserDataFolder(std::string_view userDataFolder);

        Window& ClearBrowserAutoFill();

        // Sends a string message to JavaScript, delivered to window.external.receiveMessage as a string.
        // The web message channel supports string payloads only; serialize structured data yourself.
        Window& SendWebMessage(std::string_view message);

        // Executes JavaScript in the web view and returns the engine's JSON result text.
        //
        // The call is marshalled to the dispatcher thread, so it may be called from any thread.
        // The script is copied before the call is queued; std::string_view does not need to stay
        // valid after the method returns. Parallel calls are accepted independently and may
        // complete in a different order; execution ordering is determined by the underlying web
        // engine. The script runs in the document the engine selects at execution time and
        // promises are not awaited. The result is the engine's JSON text and is not deserialized:
        // null and undefined are reported as "null", and a cyclic object is reported as "null" as
        // well (WebView2 serializes a DOM node, a function or a promise as "{}", while WebKit and
        // WebKitGTK fault the future with std::runtime_error).
        //
        // The returned future carries the JSON result text on success and faults with:
        // - ScriptException when the script throws a JavaScript exception;
        // - std::runtime_error when the engine cannot represent the result type (NotSupported),
        //   the web view is not available right now (NotAvailable), or the native layer reports a
        //   wrong-thread call;
        // - std::invalid_argument when the native layer rejects the call as invalid;
        // - std::logic_error when the window closes before the script completes.
        //
        // Calling the method before the window is initialized or after it has been closed throws
        // std::logic_error synchronously. A dispatcher scheduling failure faults the future instead
        // of leaving it pending. A call made before the content loaded is allowed and runs against
        // the current document.
        //
        // Do not call get() or wait() on the dispatcher (UI) thread while the operation is
        // pending: the completion is delivered on that same thread, so blocking it prevents
        // completion.
        [[nodiscard]] std::future<std::string> ExecuteScriptAsync(std::string_view script);

        [[nodiscard]] int WebViewAttachErrorCode() const;

        // Menu

        // The returned pointer stays valid until the next SetMenu or ClearMenu call. The window
        // menu takes precedence over Application::MainMenu. A menu assigned before the window is
        // initialized, including from a Created handler, is stored and applied once when the
        // native window is created.
        [[nodiscard]] const Menu* GetMenu() const noexcept;
        Window& SetMenu(const Menu& menu);
        Window& ClearMenu();

        // Runtime state of an applied item, addressed by its identifier. Before the native window
        // exists the model is updated only; afterwards the native menu is updated first and the
        // model follows.
        Window& SetMenuItemEnabled(std::string_view id, bool enabled);
        Window& SetMenuItemChecked(std::string_view id, bool checked);
        Window& SetMenuItemText(std::string_view id, std::string_view text);

        // Native window API

        [[nodiscard]] void* WindowHandle() const;
        [[nodiscard]] unsigned int ScreenDpi() const;
        [[nodiscard]] std::vector<Monitor> Monitors() const;
        [[nodiscard]] Monitor MainMonitor() const;

        Window& BeginWindowDrag();
        Window& BeginWindowResize(WindowEdge edge);

        // Linux

        Window& SetLinuxChromelessDragRegion(int height, int rightInset = 0, int leftInset = 0, int topInset = 0);
        Window& SetLinuxChromelessDragRegions(std::span<const LayoutRegion> dragRegions, std::span<const LayoutRegion> noDragRegions = {});

        [[nodiscard]] int LinuxChromelessResizeBorderThickness() const noexcept;
        Window& SetLinuxChromelessResizeBorderThickness(int thickness);

        // State and services

        [[nodiscard]] bool IsInitialized() const noexcept;
        [[nodiscard]] bool IsClosed() const noexcept;
        [[nodiscard]] bool IsVisible() const;

        [[nodiscard]] Application& GetApplication() const noexcept;
        [[nodiscard]] Dispatcher& GetDispatcher() noexcept;
        [[nodiscard]] const Dispatcher& GetDispatcher() const noexcept;
        [[nodiscard]] Window* Parent() const noexcept;

        // Lifecycle methods

        void Initialize();
        void Show();
        void Hide();
        void Close();

        // Dialogs

        [[nodiscard]] std::vector<std::string> ShowOpenFile(
            std::string_view title = "Choose file",
            std::string_view defaultPath = {},
            bool multiSelect = false,
            std::span<const FileDialogFilter> filters = {});

        [[nodiscard]] std::vector<std::string> ShowOpenFolder(
            std::string_view title = "Select folder",
            std::string_view defaultPath = {},
            bool multiSelect = false);

        [[nodiscard]] std::string ShowSaveFile(
            std::string_view title = "Save file",
            std::string_view defaultPath = {},
            std::span<const FileDialogFilter> filters = {},
            std::string_view defaultFileName = {});

        [[nodiscard]] DialogResult ShowMessage(
            std::string_view title,
            std::string_view text,
            DialogButtons buttons = DialogButtons::Ok,
            DialogIcon icon = DialogIcon::Info);

        // Event handlers

        Window& RegisterCreatingHandler(WindowHandler handler);
        [[nodiscard]] EventToken SubscribeCreatingHandler(WindowHandler handler);
        bool UnsubscribeCreatingHandler(EventToken token);

        Window& RegisterCreatedHandler(WindowHandler handler);
        [[nodiscard]] EventToken SubscribeCreatedHandler(WindowHandler handler);
        bool UnsubscribeCreatedHandler(EventToken token);

        Window& RegisterClosingHandler(ClosingHandler handler);
        [[nodiscard]] EventToken SubscribeClosingHandler(ClosingHandler handler);
        bool UnsubscribeClosingHandler(EventToken token);

        Window& RegisterClosedHandler(WindowHandler handler);
        [[nodiscard]] EventToken SubscribeClosedHandler(WindowHandler handler);
        bool UnsubscribeClosedHandler(EventToken token);

        Window& RegisterActivatedHandler(WindowHandler handler);
        [[nodiscard]] EventToken SubscribeActivatedHandler(WindowHandler handler);
        bool UnsubscribeActivatedHandler(EventToken token);

        Window& RegisterDeactivatedHandler(WindowHandler handler);
        [[nodiscard]] EventToken SubscribeDeactivatedHandler(WindowHandler handler);
        bool UnsubscribeDeactivatedHandler(EventToken token);

        Window& RegisterSizeChangedHandler(SizeChangedHandler handler);
        [[nodiscard]] EventToken SubscribeSizeChangedHandler(SizeChangedHandler handler);
        bool UnsubscribeSizeChangedHandler(EventToken token);

        Window& RegisterLocationChangedHandler(LocationChangedHandler handler);
        [[nodiscard]] EventToken SubscribeLocationChangedHandler(LocationChangedHandler handler);
        bool UnsubscribeLocationChangedHandler(EventToken token);

        Window& RegisterMaximizedHandler(WindowHandler handler);
        [[nodiscard]] EventToken SubscribeMaximizedHandler(WindowHandler handler);
        bool UnsubscribeMaximizedHandler(EventToken token);

        Window& RegisterRestoredHandler(WindowHandler handler);
        [[nodiscard]] EventToken SubscribeRestoredHandler(WindowHandler handler);
        bool UnsubscribeRestoredHandler(EventToken token);

        Window& RegisterMinimizedHandler(WindowHandler handler);
        [[nodiscard]] EventToken SubscribeMinimizedHandler(WindowHandler handler);
        bool UnsubscribeMinimizedHandler(EventToken token);

        Window& RegisterFullScreenEnteredHandler(WindowHandler handler);
        [[nodiscard]] EventToken SubscribeFullScreenEnteredHandler(WindowHandler handler);
        bool UnsubscribeFullScreenEnteredHandler(EventToken token);

        Window& RegisterFullScreenExitedHandler(WindowHandler handler);
        [[nodiscard]] EventToken SubscribeFullScreenExitedHandler(WindowHandler handler);
        bool UnsubscribeFullScreenExitedHandler(EventToken token);

        Window& RegisterStateChangedHandler(StateChangedHandler handler);
        [[nodiscard]] EventToken SubscribeStateChangedHandler(StateChangedHandler handler);
        bool UnsubscribeStateChangedHandler(EventToken token);

        Window& RegisterWebMessageReceivedHandler(WebMessageReceivedHandler handler);
        [[nodiscard]] EventToken SubscribeWebMessageReceivedHandler(WebMessageReceivedHandler handler);
        bool UnsubscribeWebMessageReceivedHandler(EventToken token);

        Window& RegisterNavigationStartingHandler(NavigationStartingHandler handler);
        [[nodiscard]] EventToken SubscribeNavigationStartingHandler(NavigationStartingHandler handler);
        bool UnsubscribeNavigationStartingHandler(EventToken token);

        Window& RegisterNewWindowRequestedHandler(NewWindowRequestedHandler handler);
        [[nodiscard]] EventToken SubscribeNewWindowRequestedHandler(NewWindowRequestedHandler handler);
        bool UnsubscribeNewWindowRequestedHandler(EventToken token);

        Window& RegisterContentLoadingHandler(ContentLoadingHandler handler);
        [[nodiscard]] EventToken SubscribeContentLoadingHandler(ContentLoadingHandler handler);
        bool UnsubscribeContentLoadingHandler(EventToken token);

        Window& RegisterContentLoadedHandler(ContentLoadedHandler handler);
        [[nodiscard]] EventToken SubscribeContentLoadedHandler(ContentLoadedHandler handler);
        bool UnsubscribeContentLoadedHandler(EventToken token);

        Window& RegisterInitialContentLoadedHandler(ContentLoadedHandler handler);
        [[nodiscard]] EventToken SubscribeInitialContentLoadedHandler(ContentLoadedHandler handler);
        bool UnsubscribeInitialContentLoadedHandler(EventToken token);

        Window& RegisterWebViewAttachFailedHandler(WebViewAttachFailedHandler handler);
        [[nodiscard]] EventToken SubscribeWebViewAttachFailedHandler(WebViewAttachFailedHandler handler);
        bool UnsubscribeWebViewAttachFailedHandler(EventToken token);

        Window& RegisterZoomChangedHandler(ZoomChangedHandler handler);
        [[nodiscard]] EventToken SubscribeZoomChangedHandler(ZoomChangedHandler handler);
        bool UnsubscribeZoomChangedHandler(EventToken token);

        Window& RegisterContentLoadFailedHandler(ContentLoadFailedHandler handler);
        [[nodiscard]] EventToken SubscribeContentLoadFailedHandler(ContentLoadFailedHandler handler);
        bool UnsubscribeContentLoadFailedHandler(EventToken token);

        // Custom schemes

        Window& RegisterCustomSchemeHandler(std::string_view scheme, CustomSchemeHandler handler);

    private:
        friend class Application;

        class Impl;
        std::unique_ptr<Impl> impl_;

        // Internals

        void InternalClose();
        void InitializeCore(bool showOnInitialize);

        [[nodiscard]] bool IsRegisteredNatively() const noexcept;

        [[nodiscard]] bool TryGetMenuItemId(std::int32_t commandId, std::string& itemId) const;
    };
}