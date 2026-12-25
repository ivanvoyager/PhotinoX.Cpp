#include <photinox/photinox.hpp>

#include <algorithm>
#include <atomic>
#include <charconv>
#include <chrono>
#include <csignal>
#include <cstddef>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <vector>

#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#include <WinSock2.h>
#include <WS2tcpip.h>

#else

#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

#endif

using namespace photinox;

namespace
{
#ifdef _WIN32
    using SocketHandle = SOCKET;
    constexpr SocketHandle InvalidSocket = INVALID_SOCKET;

    void CloseSocket(SocketHandle socket) noexcept
    {
        ::closesocket(socket);
    }

    void ShutdownSocket(SocketHandle socket) noexcept
    {
        ::shutdown(socket, SD_BOTH);
    }
#else
    using SocketHandle = int;
    constexpr SocketHandle InvalidSocket = -1;

    void CloseSocket(SocketHandle socket) noexcept
    {
        ::close(socket);
    }

    void ShutdownSocket(SocketHandle socket) noexcept
    {
        ::shutdown(socket, SHUT_RDWR);
    }
#endif

    class SocketGuard final
    {
    public:
        explicit SocketGuard(SocketHandle socket) noexcept
            : socket_(socket)
        {
        }

        ~SocketGuard()
        {
            if (socket_ != InvalidSocket)
                CloseSocket(socket_);
        }

        SocketGuard(const SocketGuard&) = delete;
        SocketGuard& operator=(const SocketGuard&) = delete;

    private:
        SocketHandle socket_;
    };

    void SetReceiveTimeout(SocketHandle socket, int milliseconds) noexcept
    {
#ifdef _WIN32
        const unsigned long timeout = static_cast<unsigned long>(milliseconds);
        ::setsockopt(
            socket,
            SOL_SOCKET,
            SO_RCVTIMEO,
            reinterpret_cast<const char*>(&timeout),
            static_cast<int>(sizeof(timeout)));
#else
        const timeval timeout{ milliseconds / 1000, (milliseconds % 1000) * 1000 };
        ::setsockopt(socket, SOL_SOCKET, SO_RCVTIMEO, &timeout, static_cast<socklen_t>(sizeof(timeout)));
#endif
    }

    std::mutex g_logMutex;
    std::ofstream g_logFile;
    std::atomic<bool> g_failed{false};

    std::string BoolText(bool value)
    {
        return value ? "true" : "false";
    }

    void Log(std::string_view message)
    {
        const auto now = std::chrono::system_clock::now();
        const auto time = std::chrono::system_clock::to_time_t(now);
        const auto milliseconds =
            std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()) % 1000;

        std::tm localTime{};
#ifdef _WIN32
        localtime_s(&localTime, &time);
#else
        localtime_r(&time, &localTime);
#endif

        char timeBuffer[16]{};
        std::strftime(timeBuffer, sizeof(timeBuffer), "%H:%M:%S", &localTime);

        std::ostringstream line;
        line << '[' << timeBuffer << '.'
             << std::setw(3) << std::setfill('0') << milliseconds.count()
             << "] " << message;

        const std::string text = line.str();

        std::scoped_lock lock(g_logMutex);
        std::cout << text << '\n';

        if (g_logFile.is_open())
        {
            g_logFile << text << '\n';
            g_logFile.flush();
        }
    }

    void Check(std::string_view name, bool condition)
    {
        if (!condition)
            g_failed.store(true);

        Log(std::string(condition ? "PASS " : "FAIL ") + std::string(name));
    }

    bool DoesNotThrow(std::string_view name, const std::function<void()>& action)
    {
        try
        {
            action();
            return true;
        }
        catch (const std::exception& exception)
        {
            Log("Unexpected exception in " + std::string(name) + ": " + exception.what());
            return false;
        }
    }

    bool ThrowsLogicError(std::string_view name, const std::function<void()>& action)
    {
        try
        {
            action();
            Log("Expected std::logic_error in " + std::string(name));
            return false;
        }
        catch (const std::logic_error&)
        {
            return true;
        }
        catch (const std::exception& exception)
        {
            Log("Unexpected exception type in " + std::string(name) + ": " + exception.what());
            return false;
        }
    }

    int ParseInt(std::string_view value)
    {
        int result = 0;
        const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), result);
        return error == std::errc{} && end == value.data() + value.size() ? result : 0;
    }

    struct WebMessage
    {
        std::string type;
        std::string page;
        std::string href;
        std::string event;
        std::string command;
        int button = 0;
        int buttons = 0;
    };

    WebMessage ParseMessage(std::string_view message)
    {
        WebMessage result;

        const std::size_t separator = message.find('|');

        if (separator == std::string_view::npos)
        {
            result.type = std::string(message);
            return result;
        }

        result.type = std::string(message.substr(0, separator));

        std::string_view fields = message.substr(separator + 1);

        while (!fields.empty())
        {
            const std::size_t end = fields.find(';');
            const std::string_view field = fields.substr(0, end);
            const std::size_t equals = field.find('=');

            if (equals != std::string_view::npos)
            {
                const std::string_view key = field.substr(0, equals);
                const std::string_view value = field.substr(equals + 1);

                if (key == "page")
                    result.page = std::string(value);
                else if (key == "href")
                    result.href = std::string(value);
                else if (key == "event")
                    result.event = std::string(value);
                else if (key == "command")
                    result.command = std::string(value);
                else if (key == "button")
                    result.button = ParseInt(value);
                else if (key == "buttons")
                    result.buttons = ParseInt(value);
            }

            if (end == std::string_view::npos)
                break;

            fields.remove_prefix(end + 1);
        }

        return result;
    }

    std::string PageHtml(const std::string& page)
    {
        std::ostringstream html;

        html << R"(<!DOCTYPE html>
<html><head><meta charset="utf-8"><title>Navigation history smoke - )" << page << R"(</title>
<style>
    body { font-family: Segoe UI, sans-serif; margin: 32px; }
    h1 { margin: 0 0 16px; }
    nav, .controls { display: flex; gap: 16px; flex-wrap: wrap; margin-bottom: 20px; }
    a, button { display: inline-block; padding: 16px 24px; color: white; text-decoration: none; border: 0; border-radius: 8px; font-size: 20px; cursor: pointer; }
    a { background: #0b5cad; }
    a.current { background: #666; }
    button { background: #444; }
    .hint { font-size: 16px; line-height: 1.5; }
    .location { font-family: Consolas, monospace; font-size: 16px; background: #eef; padding: 12px; border-radius: 8px; margin-bottom: 20px; word-break: break-all; }
</style>
</head><body>
<h1>)" << page << R"(</h1>
<p id="location" class="location"></p>
<nav>
    <a href="/page1" class=")" << (page == "page1" ? "current" : "") << R"(">page1</a>
    <a href="/page2" class=")" << (page == "page2" ? "current" : "") << R"(">page2</a>
    <a href="/page3" class=")" << (page == "page3" ? "current" : "") << R"(">page3</a>
</nav>
<div class="controls">
    <button id="back">GoBack()</button>
    <button id="forward">GoForward()</button>
    <button id="push">pushState /spa/one</button>
    <button id="replace">replaceState /spa/two</button>
</div>
<p class="hint">Click page links to build history, then use the on-page GoBack/GoForward buttons, the mouse Back/Forward buttons, or the Navigate menu (Back, Forward, Reload). Watch the console window or navigation-history-smoke.log for DOM events and CurrentUrl/CanGoBack/CanGoForward changes.</p>
<script>
    const page = ')" << page << R"(';
    const send = (type, extra) => {
        const fields = [`page=${page}`, `href=${location.href}`, `historyLength=${history.length}`];
        if (extra) {
            for (const [key, value] of Object.entries(extra))
                fields.push(`${key}=${value}`);
        }
        window.external.sendMessage(`${type}|${fields.join(';')}`);
    };
    const sendDom = e => send('dom', { event: e.type, button: e.button, buttons: e.buttons });
    const interesting = e => e.type === 'auxclick' || e.button !== 0 || (e.buttons & 24) !== 0;
    for (const name of ['pointerdown', 'mousedown', 'pointerup', 'mouseup', 'auxclick', 'click']) {
        window.addEventListener(name, e => { if (interesting(e)) sendDom(e); }, true);
    }
    document.getElementById('back').addEventListener('click', () => send('command', { command: 'back' }));
    document.getElementById('forward').addEventListener('click', () => send('command', { command: 'forward' }));
    document.getElementById('push').addEventListener('click', () => {
        history.pushState({ spa: 1 }, '', '/spa/one');
        updateLocation();
        send('spa-pushed');
    });
    document.getElementById('replace').addEventListener('click', () => {
        history.replaceState({ spa: 2 }, '', '/spa/two');
        updateLocation();
        send('spa-replaced');
    });
    const locationElement = document.getElementById('location');
    const updateLocation = () => {
        locationElement.textContent = location.href + ' (history.length=' + history.length + ')';
    };
    window.addEventListener('pageshow', () => { updateLocation(); send('pageshow'); });
    window.addEventListener('popstate', () => { updateLocation(); send('popstate'); });
    updateLocation();
    send('ready');
</script>
</body></html>)";

        return html.str();
    }

    bool SendAll(SocketHandle socket, std::string_view data)
    {
        std::size_t sent = 0;

        while (sent < data.size())
        {
            const std::size_t remaining = data.size() - sent;

#ifdef _WIN32
            const int result = ::send(socket, data.data() + sent, static_cast<int>(remaining), 0);
#else
#ifdef MSG_NOSIGNAL
            constexpr int sendFlags = MSG_NOSIGNAL;
#else
            constexpr int sendFlags = 0;
#endif
            const ssize_t result = ::send(socket, data.data() + sent, remaining, sendFlags);
#endif

            if (result <= 0)
                return false;

            sent += static_cast<std::size_t>(result);
        }

        return true;
    }

    class MiniHttpServer final
    {
    public:
        MiniHttpServer()
        {
#ifdef _WIN32
            WSADATA data{};

            if (::WSAStartup(MAKEWORD(2, 2), &data) != 0)
                throw std::runtime_error("Failed to initialize Winsock.");

            wsaStarted_ = true;
#else
            std::signal(SIGPIPE, SIG_IGN);
#endif

            try
            {
                listenSocket_ = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);

                if (listenSocket_ == InvalidSocket)
                    throw std::runtime_error("Failed to create the HTTP server socket.");

                int reuse = 1;
                ::setsockopt(
                    listenSocket_,
                    SOL_SOCKET,
                    SO_REUSEADDR,
                    reinterpret_cast<const char*>(&reuse),
                    sizeof(reuse));

                sockaddr_in address{};
                address.sin_family = AF_INET;
                address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
                address.sin_port = 0;

                if (::bind(listenSocket_, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0)
                    throw std::runtime_error("Failed to bind the HTTP server socket.");

#ifdef _WIN32
                int addressLength = sizeof(address);
#else
                socklen_t addressLength = sizeof(address);
#endif

                if (::getsockname(listenSocket_, reinterpret_cast<sockaddr*>(&address), &addressLength) != 0)
                    throw std::runtime_error("Failed to read the HTTP server port.");

                port_ = ntohs(address.sin_port);

                if (::listen(listenSocket_, SOMAXCONN) != 0)
                    throw std::runtime_error("Failed to listen on the HTTP server socket.");
            }
            catch (...)
            {
                Stop();
                throw;
            }

            acceptThread_ = std::thread([this]
            {
                AcceptLoop();
            });
        }

        ~MiniHttpServer()
        {
            Stop();
        }

        MiniHttpServer(const MiniHttpServer&) = delete;
        MiniHttpServer& operator=(const MiniHttpServer&) = delete;

        [[nodiscard]] int Port() const noexcept
        {
            return port_;
        }

        void Stop() noexcept
        {
            if (stop_.exchange(true))
                return;

            if (acceptThread_.joinable())
                acceptThread_.join();

            if (listenSocket_ != InvalidSocket)
            {
                CloseSocket(listenSocket_);
                listenSocket_ = InvalidSocket;
            }

            std::vector<std::thread> clientThreads;
            {
                std::scoped_lock lock(clientsMutex_);
                for (const SocketHandle client : activeClients_)
                    ShutdownSocket(client);
                clientThreads.swap(clientThreads_);
            }

            for (std::thread& thread : clientThreads)
            {
                if (thread.joinable())
                    thread.join();
            }

#ifdef _WIN32
            if (wsaStarted_)
            {
                ::WSACleanup();
                wsaStarted_ = false;
            }
#endif
        }

    private:
        void HandleClientThread(SocketHandle client) noexcept
        {
            SocketGuard clientGuard(client);

            try
            {
                HandleClient(client);
            }
            catch (const std::exception& exception)
            {
                Log(std::string("HTTP server error: ") + exception.what());
            }
            catch (...)
            {
                Log("HTTP server error: unknown exception");
            }

            {
                std::scoped_lock lock(clientsMutex_);
                const auto clientEntry = std::find(activeClients_.begin(), activeClients_.end(), client);
                if (clientEntry != activeClients_.end())
                    activeClients_.erase(clientEntry);
            }
        }

        void AcceptLoop() noexcept
        {
            while (!stop_.load())
            {
                fd_set readSet;
                FD_ZERO(&readSet);
                FD_SET(listenSocket_, &readSet);

                timeval timeout{};
                timeout.tv_sec = 0;
                timeout.tv_usec = 200000;

#ifdef _WIN32
                const int ready = ::select(0, &readSet, nullptr, nullptr, &timeout);
#else
                const int ready = ::select(listenSocket_ + 1, &readSet, nullptr, nullptr, &timeout);
#endif

                if (stop_.load())
                    break;

                if (ready <= 0)
                    continue;

                sockaddr_in clientAddress{};
#ifdef _WIN32
                int clientLength = sizeof(clientAddress);
#else
                socklen_t clientLength = sizeof(clientAddress);
#endif

                const SocketHandle client = ::accept(
                    listenSocket_,
                    reinterpret_cast<sockaddr*>(&clientAddress),
                    &clientLength);

                if (client == InvalidSocket)
                {
                    if (stop_.load())
                        break;

                    continue;
                }

                std::scoped_lock lock(clientsMutex_);
                activeClients_.push_back(client);
                clientThreads_.emplace_back([this, client]
                {
                    HandleClientThread(client);
                });
            }
        }

        void HandleClient(SocketHandle client)
        {
            SetReceiveTimeout(client, 2000);

            std::string request;
            char buffer[2048];

            while (!stop_.load() && request.find("\r\n\r\n") == std::string::npos && request.size() < 16384)
            {
#ifdef _WIN32
                const int received = ::recv(client, buffer, static_cast<int>(sizeof(buffer)), 0);
#else
                const ssize_t received = ::recv(client, buffer, sizeof(buffer), 0);
#endif

                if (received <= 0)
                    break;

                request.append(buffer, static_cast<std::size_t>(received));
            }

            if (stop_.load())
                return;

            std::string target = "/";
            const std::size_t lineEnd = request.find("\r\n");
            const std::string requestLine = request.substr(0, lineEnd);

            if (const std::size_t firstSpace = requestLine.find(' '); firstSpace != std::string::npos)
            {
                const std::size_t secondSpace = requestLine.find(' ', firstSpace + 1);
                target = requestLine.substr(
                    firstSpace + 1,
                    secondSpace == std::string::npos ? std::string::npos : secondSpace - firstSpace - 1);
            }

            const std::size_t queryStart = target.find('?');
            const std::string path = target.substr(0, queryStart);

            std::string body;
            bool found = true;

            if (path == "/favicon.ico")
            {
                found = false;
            }
            else if (path == "/page1" || path == "/")
            {
                body = PageHtml("page1");
            }
            else if (path == "/page2")
            {
                body = PageHtml("page2");
            }
            else if (path == "/page3" || path == "/spa/one" || path == "/spa/two")
            {
                body = PageHtml("page3");
            }
            else
            {
                found = false;
                body = "<!DOCTYPE html><html><body>Not found</body></html>";
            }

            const std::string header =
                "HTTP/1.1 " + std::string(found ? "200 OK" : "404 Not Found") + "\r\n" +
                "Content-Type: text/html; charset=utf-8\r\n" +
                "Content-Length: " + std::to_string(body.size()) + "\r\n" +
                "Connection: close\r\n\r\n";

            if (SendAll(client, header))
                SendAll(client, body);
        }

        SocketHandle listenSocket_ = InvalidSocket;
        int port_ = 0;
        std::atomic<bool> stop_{false};
        std::thread acceptThread_;
        std::mutex clientsMutex_;
        std::vector<SocketHandle> activeClients_;
        std::vector<std::thread> clientThreads_;

#ifdef _WIN32
        bool wsaStarted_ = false;
#endif
    };

    void OnMessage(Window& window, const WebMessageReceivedEventArgs& args)
    {
        const WebMessage message = ParseMessage(args.message);

        if (message.type == "dom")
        {
            Log("DOM page=" + message.page +
                " event=" + message.event +
                " button=" + std::to_string(message.button) +
                " buttons=" + std::to_string(message.buttons) +
                " href=" + message.href);
            return;
        }

        Log("MSG type=" + message.type + " page=" + message.page + " href=" + message.href);

        if (message.type == "command")
        {
            try
            {
                if (message.command == "back")
                    window.GoBack();
                else if (message.command == "forward")
                    window.GoForward();
            }
            catch (const std::exception& exception)
            {
                g_failed.store(true);
                Log("COMMAND " + message.command + " error: " + exception.what());
            }
        }

        try
        {
            const std::string url = window.CurrentUrl();
            Log("API url=" + (url.empty() ? std::string("<empty>") : url) +
                " canBack=" + BoolText(window.CanGoBack()) +
                " canForward=" + BoolText(window.CanGoForward()));
        }
        catch (const std::exception& exception)
        {
            g_failed.store(true);
            Log(std::string("API error: ") + exception.what());
        }
    }

    void PollState(Window& window, const std::atomic<bool>& stop)
    {
        std::string lastUrl;
        bool lastCanGoBack = false;
        bool lastCanGoForward = false;
        bool haveState = false;

        while (!stop.load())
        {
            try
            {
                if (window.IsClosed())
                    break;

                const std::string url = window.CurrentUrl();
                const bool canGoBack = window.CanGoBack();
                const bool canGoForward = window.CanGoForward();

                if (!haveState || url != lastUrl || canGoBack != lastCanGoBack || canGoForward != lastCanGoForward)
                {
                    Log("STATE url=" + (url.empty() ? std::string("<empty>") : url) +
                        " canBack=" + BoolText(canGoBack) +
                        " canForward=" + BoolText(canGoForward));

                    lastUrl = url;
                    lastCanGoBack = canGoBack;
                    lastCanGoForward = canGoForward;
                    haveState = true;
                }
            }
            catch (const std::exception& exception)
            {
                Log(std::string("STATE error: ") + exception.what());
                break;
            }

            for (int i = 0; i < 25 && !stop.load(); ++i)
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    }

    Menu BuildMenu()
    {
        constexpr MenuShortcutModifiers primary = MenuShortcutModifiers::Primary;

        MenuItem navigate = MenuItem::Submenu("navigate", "Navigate");
        navigate
            .AddCommand("go-back", "Back", MenuItemRole::GoBack, MenuShortcut{"[", primary})
            .AddCommand("go-forward", "Forward", MenuItemRole::GoForward, MenuShortcut{"]", primary})
            .AddSeparator()
            .AddCommand("reload", "Reload", MenuItemRole::Reload);

        return Menu().AddSubmenu(std::move(navigate));
    }
}

int main()
{
    try
    {
        const std::filesystem::path logPath = std::filesystem::current_path() / "navigation-history-smoke.log";
        g_logFile.open(logPath, std::ios::out | std::ios::trunc);

        MiniHttpServer server;
        const std::string page1Url = "http://127.0.0.1:" + std::to_string(server.Port()) + "/page1";

        Application application;
        Window window(application);

        application.SetShutdownMode(ShutdownMode::OnMainWindowClose);

        window
            .SetTitle("PhotinoX navigation history smoke")
            .SetSize(960, 640)
            .Center()
            .SetMenu(BuildMenu())
            .Load(page1Url)
            .RegisterWebMessageReceivedHandler([&window](const WebMessageReceivedEventArgs& args)
            {
                OnMessage(window, args);
            });

        Log("Started: " + page1Url);
        Log("Click links to build history, then use the on-page GoBack/GoForward buttons, the mouse Back/Forward buttons, or the Navigate menu (Back, Forward, Reload).");
        Log("Log file: " + logPath.string());

        Check("before init: CanGoBack false", !window.CanGoBack());
        Check("before init: CanGoForward false", !window.CanGoForward());
        Check("before init: CurrentUrl empty", window.CurrentUrl().empty());
        Check("before init: GoBack no-op", DoesNotThrow("GoBack", [&window] { window.GoBack(); }));
        Check("before init: GoForward no-op", DoesNotThrow("GoForward", [&window] { window.GoForward(); }));

        std::atomic<bool> stopPolling{false};
        std::thread poller(PollState, std::ref(window), std::cref(stopPolling));

        int exitCode = 0;

        try
        {
            exitCode = application.Run(&window);
        }
        catch (...)
        {
            stopPolling.store(true);
            poller.join();
            throw;
        }

        stopPolling.store(true);
        poller.join();

        Check("after close: CanGoBack false", !window.CanGoBack());
        Check("after close: CanGoForward false", !window.CanGoForward());
        Check("after close: CurrentUrl empty", window.CurrentUrl().empty());
        Check("after close: GoBack throws std::logic_error",
            ThrowsLogicError("GoBack", [&window] { window.GoBack(); }));
        Check("after close: GoForward throws std::logic_error",
            ThrowsLogicError("GoForward", [&window] { window.GoForward(); }));

        const int finalExit = g_failed.load() ? 1 : exitCode;

        Log(std::string("Navigation history smoke: ") + (g_failed.load() ? "FAIL" : "PASS") +
            " (exit=" + std::to_string(finalExit) + ")");

        return finalExit;
    }
    catch (const std::exception& exception)
    {
        std::cerr << exception.what() << '\n';
        return 1;
    }
}
