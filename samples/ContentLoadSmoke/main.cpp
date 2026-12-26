#include <photinox/photinox.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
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

    std::mutex g_stateMutex;
    std::vector<std::string> g_results;
    std::vector<std::string> g_events;
    std::vector<std::string> g_messages;

    std::atomic<int> g_failed{0};
    std::atomic<int> g_cancelNext{0};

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

    void Check(std::string_view name, bool condition, std::string_view details = {})
    {
        if (!condition)
            g_failed.store(true);

        std::string line = std::string(condition ? "PASS " : "FAIL ") + std::string(name);
        if (!details.empty())
            line += " [" + std::string(details) + "]";

        std::scoped_lock lock(g_stateMutex);
        g_results.push_back(std::move(line));
    }

    void AddEvent(std::string line)
    {
        Log("event: " + line);
        std::scoped_lock lock(g_stateMutex);
        g_events.push_back(std::move(line));
    }

    std::size_t Mark()
    {
        std::scoped_lock lock(g_stateMutex);
        return g_events.size();
    }

    std::size_t CountEvents(std::size_t mark, std::string_view prefix)
    {
        std::scoped_lock lock(g_stateMutex);
        std::size_t count = 0;

        for (std::size_t index = mark; index < g_events.size(); ++index)
        {
            const std::string& entry = g_events[index];
            if (entry.size() > prefix.size() && entry.compare(0, prefix.size(), prefix) == 0 && entry[prefix.size()] == ' ')
                ++count;
        }

        return count;
    }

    std::size_t CountEventsContaining(std::size_t mark, std::string_view prefix, std::string_view value)
    {
        std::scoped_lock lock(g_stateMutex);
        std::size_t count = 0;

        for (std::size_t index = mark; index < g_events.size(); ++index)
        {
            const std::string& entry = g_events[index];
            if (entry.size() > prefix.size() && entry.compare(0, prefix.size(), prefix) == 0 && entry[prefix.size()] == ' ' &&
                entry.find(value) != std::string::npos)
                ++count;
        }

        return count;
    }

    std::optional<std::string> FailedField(std::size_t mark, std::string_view field)
    {
        std::scoped_lock lock(g_stateMutex);

        for (std::size_t index = g_events.size(); index > mark; --index)
        {
            const std::string& entry = g_events[index - 1];

            if (entry.size() <= 18 || entry.compare(0, 18, "ContentLoadFailed ") != 0)
                continue;

            std::string_view fields = std::string_view(entry).substr(18);
            const std::string prefix = std::string(field) + "=";

            while (!fields.empty())
            {
                const std::size_t end = fields.find(' ');
                const std::string_view token = fields.substr(0, end);

                if (token.size() >= prefix.size() && token.compare(0, prefix.size(), prefix) == 0)
                    return std::string(token.substr(prefix.size()));

                if (end == std::string_view::npos)
                    break;

                fields.remove_prefix(end + 1);
            }

            return std::nullopt;
        }

        return std::nullopt;
    }

    std::string FormatEvents(std::size_t mark)
    {
        std::scoped_lock lock(g_stateMutex);

        std::string text;
        for (std::size_t index = mark; index < g_events.size(); ++index)
        {
            if (!text.empty())
                text += " | ";

            text += g_events[index];
        }

        return text;
    }

    bool HasMessage(std::string_view message)
    {
        std::scoped_lock lock(g_stateMutex);
        return std::find(g_messages.begin(), g_messages.end(), std::string(message)) != g_messages.end();
    }

    std::size_t CountMessages(std::string_view message)
    {
        std::scoped_lock lock(g_stateMutex);
        const std::string target(message);
        return static_cast<std::size_t>(std::count(g_messages.begin(), g_messages.end(), target));
    }

    void WaitUntil(const std::function<bool()>& condition, int timeoutMs, std::string_view name)
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);

        while (!condition())
        {
            if (std::chrono::steady_clock::now() >= deadline)
                throw std::runtime_error("Timed out waiting for " + std::string(name));

            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    }

    void WaitForFailures(std::size_t mark, std::size_t count, int timeoutMs, std::string_view name)
    {
        WaitUntil([mark, count]
        {
            return CountEvents(mark, "ContentLoadFailed") >= count;
        }, timeoutMs, name);
    }

    std::string EventText(std::string_view prefix, const std::string& uri)
    {
        return std::string(prefix) + " uri=" + uri;
    }

    std::string FailedText(const ContentLoadFailedEventArgs& args)
    {
        return std::string("ContentLoadFailed uri=") +
            (args.uri.empty() ? std::string("<null>") : args.uri) +
            " domain=" + args.errorDomain +
            " code=" + std::to_string(args.errorCode) +
            " message=" + (args.errorMessage.empty() ? std::string("<null>") : args.errorMessage);
    }

    void Orchestrate(
        Window& window,
        const std::string& goodUrl,
        const std::string& good2Url,
        const std::string& slowUrl,
        const std::string& cancelledUrl,
        const std::string& failUrl,
        const std::string& reentrantUrl,
        const std::string& sameUrl)
    {
        try
        {
            // 1. A successful load raises ContentLoading, ContentLoaded and InitialContentLoaded,
            //    and never ContentLoadFailed.
            std::size_t mark = Mark();
            WaitUntil([] { return HasMessage("loaded:ok"); }, 15000, "initial ok page loaded");
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
            Check("success: no ContentLoadFailed", CountEvents(mark, "ContentLoadFailed") == 0, FormatEvents(mark));
            Check("success: ContentLoading ok", CountEvents(mark, "ContentLoading") >= 1, FormatEvents(mark));
            Check("success: ContentLoaded ok", CountEvents(mark, "ContentLoaded") >= 1, FormatEvents(mark));
            Check("success: InitialContentLoaded once", CountEvents(mark, "InitialContentLoaded") == 1, FormatEvents(mark));

            // 2. Connection failure raises ContentLoadFailed and no content events for the internal error page.
            mark = Mark();
            window.Load(failUrl);
            WaitForFailures(mark, 1, 8000, "failUrl failed");
            std::this_thread::sleep_for(std::chrono::milliseconds(1200));
            Check("fail: one ContentLoadFailed", CountEvents(mark, "ContentLoadFailed") == 1, FormatEvents(mark));
            Check("fail: error domain reported", FailedField(mark, "domain").has_value() && !FailedField(mark, "domain")->empty(),
                "domain=" + FailedField(mark, "domain").value_or("<null>"));
            Check("fail: URI is failing URL", FailedField(mark, "uri").value_or("<null>") == failUrl,
                "uri=" + FailedField(mark, "uri").value_or("<null>"));
            Check("fail: no ContentLoading for error page", CountEvents(mark, "ContentLoading") == 0, FormatEvents(mark));
            Check("fail: no ContentLoaded for error page", CountEvents(mark, "ContentLoaded") == 0, FormatEvents(mark));

            // 3. Navigating to a good URL after the failure raises the normal content events.
            mark = Mark();
            window.Load(goodUrl);
            WaitUntil([] { return CountMessages("loaded:good") >= 1; }, 8000, "good page loaded after failure");
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
            Check("recover: ContentLoading good", CountEvents(mark, "ContentLoading") >= 1, FormatEvents(mark));
            Check("recover: ContentLoaded good", CountEvents(mark, "ContentLoaded") >= 1, FormatEvents(mark));
            Check("recover: no ContentLoadFailed", CountEvents(mark, "ContentLoadFailed") == 0, FormatEvents(mark));

            // 4. Cancelling a navigation in NavigationStarting is not a load failure.
            mark = Mark();
            g_cancelNext.store(1);
            window.Load(cancelledUrl);
            std::this_thread::sleep_for(std::chrono::milliseconds(1200));
            Check("cancel: no ContentLoadFailed", CountEvents(mark, "ContentLoadFailed") == 0, FormatEvents(mark));
            Check("cancel: no ContentLoading", CountEvents(mark, "ContentLoading") == 0, FormatEvents(mark));
            Check("cancel: no ContentLoaded", CountEvents(mark, "ContentLoaded") == 0, FormatEvents(mark));
            Check("cancel: no page message", CountMessages("loaded:cancelled") == 0);

            // 5. Superseding a slow navigation with a new one is not a load failure.
            mark = Mark();
            window.Load(slowUrl);
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            window.Load(good2Url);
            WaitUntil([] { return HasMessage("loaded:good2"); }, 8000, "good2 page loaded after supersede");
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            Check("supersede: no ContentLoadFailed", CountEvents(mark, "ContentLoadFailed") == 0, FormatEvents(mark));
            Check("supersede: good2 ContentLoaded", CountEventsContaining(mark, "ContentLoaded", "/good2") >= 1, FormatEvents(mark));
            Check("supersede: no ContentLoaded for slow page", CountEventsContaining(mark, "ContentLoaded", "/slow") == 0, FormatEvents(mark));

            // 6. Reentrant navigation from the ContentLoadFailed handler works and reports one failure.
            mark = Mark();
            window.Load(reentrantUrl);
            WaitUntil([] { return CountMessages("loaded:good") >= 2; }, 8000, "reentrant good page loaded");
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            Check("reentrant: one ContentLoadFailed", CountEvents(mark, "ContentLoadFailed") == 1, FormatEvents(mark));
            Check("reentrant: good page ContentLoaded", CountEventsContaining(mark, "ContentLoaded", "/good") >= 1, FormatEvents(mark));
            Check("reentrant: no second ContentLoadFailed", CountEvents(mark, "ContentLoadFailed") == 1, FormatEvents(mark));

            // 7. Navigating to the same failing URL twice reports a failure each time.
            mark = Mark();
            window.Load(sameUrl);
            WaitForFailures(mark, 1, 8000, "sameUrl first failure");
            std::this_thread::sleep_for(std::chrono::milliseconds(800));
            window.Load(sameUrl);
            WaitForFailures(mark, 2, 8000, "sameUrl second failure");
            std::this_thread::sleep_for(std::chrono::milliseconds(800));
            Check("same URL: two ContentLoadFailed", CountEvents(mark, "ContentLoadFailed") == 2, FormatEvents(mark));
            Check("same URL: no ContentLoading", CountEvents(mark, "ContentLoading") == 0, FormatEvents(mark));
            Check("same URL: no ContentLoaded", CountEvents(mark, "ContentLoaded") == 0, FormatEvents(mark));
        }
        catch (const std::exception& exception)
        {
            Check("orchestrator", false, exception.what());
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(200));

        try
        {
            window.GetDispatcher().Invoke([&window]
            {
                if (!window.IsClosed())
                    window.Close();
            });
        }
        catch (const std::exception& exception)
        {
            Check("close", false, exception.what());
        }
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

            if (path == "/favicon.ico")
            {
                const std::string header =
                    "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
                SendAll(client, header);
                return;
            }

            if (path == "/slow")
            {
                for (int step = 0; step < 30 && !stop_.load(); ++step)
                    std::this_thread::sleep_for(std::chrono::milliseconds(100));

                if (stop_.load())
                    return;
            }

            std::string page = path;
            while (!page.empty() && page.front() == '/')
                page.erase(page.begin());

            if (page.empty())
                page = "ok";

            const std::string body = PageHtml(page);
            const std::string header =
                "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: " +
                std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n";

            if (SendAll(client, header))
                SendAll(client, body);
        }

        static std::string PageHtml(const std::string& page)
        {
            std::ostringstream html;

            html << R"(<!DOCTYPE html>
<html><head><meta charset="utf-8"><title>Content load smoke - )" << page << R"(</title>
<style>
    body { font-family: Segoe UI, sans-serif; margin: 32px; }
    h1 { margin: 0 0 16px; }
    .hint { font-size: 16px; line-height: 1.5; }
</style>
</head><body>
<h1>)" << page << R"(</h1>
<p class="hint">The sample runs automated checks and closes the window when the smoke finishes.</p>
<script>
    window.external.sendMessage('loaded:)" << page << R"(');
</script>
</body></html>)";

            return html.str();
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

    int GetUnusedPort()
    {
        const SocketHandle socket = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);

        if (socket == InvalidSocket)
            throw std::runtime_error("Failed to create a socket for an unused port.");

        SocketGuard guard(socket);

        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        address.sin_port = 0;

        if (::bind(socket, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0)
            throw std::runtime_error("Failed to bind a socket for an unused port.");

#ifdef _WIN32
        int addressLength = sizeof(address);
#else
        socklen_t addressLength = sizeof(address);
#endif

        if (::getsockname(socket, reinterpret_cast<sockaddr*>(&address), &addressLength) != 0)
            throw std::runtime_error("Failed to read the unused port.");

        return ntohs(address.sin_port);
    }
}

int main()
{
    try
    {
        const std::filesystem::path logPath = std::filesystem::current_path() / "content-load-smoke.log";
        g_logFile.open(logPath, std::ios::out | std::ios::trunc);

        MiniHttpServer server;
        const std::string base = "http://127.0.0.1:" + std::to_string(server.Port());
        const std::string okUrl = base + "/ok";
        const std::string goodUrl = base + "/good";
        const std::string good2Url = base + "/good2";
        const std::string slowUrl = base + "/slow";
        const std::string cancelledUrl = base + "/cancelled";
        const std::string failUrl = "http://127.0.0.1:" + std::to_string(GetUnusedPort()) + "/fail";
        const std::string reentrantUrl = "http://127.0.0.1:" + std::to_string(GetUnusedPort()) + "/reentrant";
        const std::string sameUrl = "http://127.0.0.1:" + std::to_string(GetUnusedPort()) + "/same";

        Application application;
        Window window(application);

        application.SetShutdownMode(ShutdownMode::OnMainWindowClose);

        window
            .SetTitle("PhotinoX content load smoke")
            .SetSize(900, 600)
            .Center()
            .Load(okUrl);

        window.RegisterWebMessageReceivedHandler([](const WebMessageReceivedEventArgs& args)
        {
            std::scoped_lock lock(g_stateMutex);
            g_messages.push_back(args.message);
        });

        window.RegisterNavigationStartingHandler([](NavigationStartingEventArgs& args)
        {
            if (g_cancelNext.exchange(0) == 1)
            {
                Log("NavigationStarting cancelled: " + args.uri);
                args.cancel = true;
            }
        });

        window.RegisterInitialContentLoadedHandler([](const ContentLoadedEventArgs& args)
        {
            AddEvent(EventText("InitialContentLoaded", args.uri));
        });

        window.RegisterContentLoadingHandler([](const ContentLoadingEventArgs& args)
        {
            AddEvent(EventText("ContentLoading", args.uri));
        });

        window.RegisterContentLoadedHandler([](const ContentLoadedEventArgs& args)
        {
            AddEvent(EventText("ContentLoaded", args.uri));
        });

        window.RegisterContentLoadFailedHandler([&window, &goodUrl](const ContentLoadFailedEventArgs& args)
        {
            AddEvent(FailedText(args));

            if (args.uri.ends_with("/reentrant"))
            {
                // Reentrant navigation straight from the native callback.
                window.Load(goodUrl);
            }
        });

        Log("Started: " + okUrl);
        Log("Log file: " + logPath.string());

        std::thread runner([&]
        {
            Orchestrate(window, goodUrl, good2Url, slowUrl, cancelledUrl, failUrl, reentrantUrl, sameUrl);
        });

        int exitCode = 0;

        try
        {
            exitCode = application.Run(&window);
        }
        catch (...)
        {
            if (runner.joinable())
                runner.join();
            throw;
        }

        runner.join();

        {
            std::scoped_lock lock(g_stateMutex);
            for (const std::string& line : g_results)
                Log(line);
        }

        const bool failed = g_failed.load() != 0;
        const int finalExit = failed ? 1 : exitCode;

        Log(std::string("Content load smoke: ") + (failed ? "FAIL" : "PASS") +
            " (exit=" + std::to_string(finalExit) + ")");

        return finalExit;
    }
    catch (const std::exception& exception)
    {
        std::cerr << exception.what() << '\n';
        return 1;
    }
}
