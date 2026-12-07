#include <photinox/photinox.hpp>

#include <nlohmann/json.hpp>

#include <atomic>
#include <chrono>
#include <exception>
#include <fstream>
#include <iostream>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <variant>
#include <vector>

using namespace photinox;
using Json = nlohmann::json;

namespace
{
    std::string_view GetPlatformName() noexcept
    {
        if constexpr (Platform::IsWindows)
            return "Windows";

        if constexpr (Platform::IsLinux)
            return "Linux";

        if constexpr (Platform::IsMacOS)
            return "MacOS";
    }

    std::string_view GetArchitecture() noexcept
    {
#if defined(_M_X64) || defined(__x86_64__)
        return "x64";
#elif defined(_M_ARM64) || defined(__aarch64__)
        return "arm64";
#elif defined(_M_IX86) || defined(__i386__)
        return "x86";
#elif defined(_M_ARM) || defined(__arm__)
        return "arm";
#else
        return "unknown";
#endif
    }

    Json CreateRuntimeInfoMessage(const RuntimeInfo& info)
    {
        Json result
        {
            { "Platform", GetPlatformName() },
            { "ProcessArchitecture", GetArchitecture() },
            { "LanguageRuntime", "C++20" },
            { "NativeVersion", info.nativeVersion },
            { "WebViewEngine", info.webViewEngine },
            { "WebViewRuntimeVersion", info.webViewRuntimeVersion }
        };

        std::visit(
            [&result](const auto& platformInfo)
            {
                using TPlatformInfo = std::decay_t<decltype(platformInfo)>;

                if constexpr (std::same_as<TPlatformInfo, WindowsRuntimeInfo>)
                {
                    result["Windows"] =
                    {
                        { "WebView2RuntimeVersion", platformInfo.webView2RuntimeVersion }
                    };
                }
                else if constexpr (std::same_as<TPlatformInfo, LinuxRuntimeInfo>)
                {
                    result["Linux"] =
                    {
                        { "GlibcVersion", platformInfo.glibcVersion },
                        { "GtkVersion", platformInfo.gtkVersion },
                        { "WebKitGtkApiTarget", platformInfo.webKitGtkApiTarget },
                        { "WebKitGtkRuntimeVersion", platformInfo.webKitGtkRuntimeVersion }
                    };
                }
                else if constexpr (std::same_as<TPlatformInfo, MacOSRuntimeInfo>)
                {
                    result["MacOS"] =
                    {
                        { "WebKitVersion", platformInfo.webKitVersion }
                    };
                }
            },
            info.platform);

        return result;
    }

    struct DispatchCheck final
    {
        std::string name;
        bool passed = false;
        std::string detail;
    };

    Json CreateDispatchChecksMessage(const std::vector<DispatchCheck>& checks)
    {
        Json items = Json::array();

        for (const auto& check : checks)
        {
            items.push_back(
                {
                    { "Name", check.name },
                    { "Passed", check.passed },
                    { "Detail", check.detail }
                });
        }

        return Json { { "DispatcherChecks", items } };
    }

    void PrintDispatchChecks(std::string_view title, const std::vector<DispatchCheck>& checks)
    {
        std::cout << title << '\n';

        for (const auto& check : checks)
            std::cout << "  " << (check.passed ? "PASS" : "FAIL") << "  " << check.name << " - " << check.detail << '\n';

        std::cout << std::flush;
    }

    std::vector<DispatchCheck> RunDispatchChecks(Dispatcher& dispatcher)
    {
        std::vector<DispatchCheck> checks;

        bool executed = false;
        bool onDispatcher = false;

        const auto invokeStarted = std::chrono::steady_clock::now();

        dispatcher.Invoke([&]
        {
            executed = true;
            onDispatcher = dispatcher.CheckAccess();
        });

        const auto invokeElapsed = std::chrono::duration<double, std::micro>(
            std::chrono::steady_clock::now() - invokeStarted).count();

        checks.push_back({ "Invoke executes the callback on the dispatcher thread", executed && onDispatcher, onDispatcher ? "CheckAccess() == true inside callback" : "CheckAccess() == false inside callback" });
        checks.push_back({ "Invoke returns after the callback completed", executed, std::to_string(static_cast<long long>(invokeElapsed)) + " us round trip" });

        bool tryExecuted = false;
        const bool tryAccepted = dispatcher.TryInvoke([&] { tryExecuted = true; });

        checks.push_back({ "TryInvoke accepts and executes the callback", tryAccepted && tryExecuted, tryAccepted ? "accepted" : "rejected" });

        bool nestedExecuted = false;
        bool nestedInline = false;

        dispatcher.Invoke([&]
        {
            dispatcher.Invoke([&]
            {
                nestedExecuted = true;
                nestedInline = dispatcher.CheckAccess();
            });
        });

        checks.push_back({ "Nested Invoke from the dispatcher thread runs inline", nestedExecuted && nestedInline, nestedExecuted ? "no deadlock" : "callback not executed" });

        std::string order;

        const bool firstQueued = dispatcher.BeginInvoke([&] { order.push_back('A'); });
        const bool secondQueued = dispatcher.BeginInvoke([&] { order.push_back('B'); });

        dispatcher.Invoke([&] { order.push_back('C'); });

        const bool ordered = firstQueued && secondQueued && order == "ABC";

        checks.push_back({ "Queued work keeps FIFO order (A, B, C)", ordered, order.empty() ? "no callbacks executed" : order });

        return checks;
    }

    std::vector<DispatchCheck> RunShutdownChecks(Dispatcher& dispatcher)
    {
        std::vector<DispatchCheck> checks;

        bool tryInvokeSucceeded = true;
        std::string tryInvokeDetail = "returned true (invoke was still accepted)";

        try
        {
            tryInvokeSucceeded = dispatcher.TryInvoke([] {});

            if (!tryInvokeSucceeded)
                tryInvokeDetail = "returned false as expected";
        }
        catch (const std::exception& exception)
        {
            tryInvokeSucceeded = true;
            tryInvokeDetail = std::string("threw: ") + exception.what();
        }

        checks.push_back({ "TryInvoke after shutdown returns false", !tryInvokeSucceeded, tryInvokeDetail });

        bool invokeThrew = false;
        std::string invokeDetail = "returned without executing the callback";

        try
        {
            dispatcher.Invoke([] {});
        }
        catch (const std::runtime_error& exception)
        {
            invokeThrew = true;
            invokeDetail = std::string("std::runtime_error: ") + exception.what();
        }
        catch (const std::exception& exception)
        {
            invokeThrew = true;
            invokeDetail = std::string("std::exception: ") + exception.what();
        }

        checks.push_back({ "Invoke after shutdown throws instead of blocking", invokeThrew, invokeDetail });

        return checks;
    }
}

int main()
{
    try
    {
        Application application;
        Window window(application);

        std::thread checksWorker;
        std::thread shutdownWorker;
        std::atomic<bool> checksRunning{ false };

        application
            .SetNotificationsEnabled(false);

        window
            .SetTitle("PhotinoX Runtime Diagnostics")
            .SetSize(960, 640)
            .Center()
            .Load("wwwroot/index.html")
            .RegisterWebMessageReceivedHandler(
                [&](const WebMessageReceivedEventArgs& args)
                {
                    if (args.message == "getRuntimeInfo")
                    {
                        const RuntimeInfo runtimeInfo = application.GetRuntimeInfo();
                        window.SendWebMessage(CreateRuntimeInfoMessage(runtimeInfo).dump(2));
                        return;
                    }

                    if (args.message == "dispatchChecks")
                    {
                        if (checksRunning.exchange(true))
                            return;

                        if (checksWorker.joinable())
                            checksWorker.join();

                        checksWorker = std::thread([&]
                        {
                            std::vector<DispatchCheck> results;

                            try
                            {
                                results = RunDispatchChecks(application.GetDispatcher());
                            }
                            catch (const std::exception& exception)
                            {
                                results.push_back({ "Dispatch checks", false, exception.what() });
                            }

                            PrintDispatchChecks("Dispatcher checks (worker thread):", results);

                            try
                            {
                                application.GetDispatcher().Invoke([&]
                                {
                                    window.SendWebMessage(CreateDispatchChecksMessage(results).dump(2));
                                });
                            }
                            catch (const std::exception& exception)
                            {
                                std::cerr << "Unable to report dispatch checks: " << exception.what() << '\n';
                            }

                            checksRunning.store(false);
                        });

                        return;
                    }

                    if (args.message == "dispatchShutdown")
                    {
                        if (shutdownWorker.joinable())
                            return;

                        shutdownWorker = std::thread([&]
                        {
                            std::this_thread::sleep_for(std::chrono::milliseconds(500));

                            const auto results = RunShutdownChecks(application.GetDispatcher());

                            PrintDispatchChecks("Dispatcher checks after shutdown:", results);

                            std::ofstream log("dispatch-shutdown.log", std::ios::app);
                            log << CreateDispatchChecksMessage(results).dump(2) << '\n';
                        });

                        window.Close();
                        return;
                    }
                });

        const int exitCode = application.Run(&window);

        if (checksWorker.joinable())
            checksWorker.join();

        if (shutdownWorker.joinable())
            shutdownWorker.join();

        return exitCode;
    }
    catch (const std::exception& exception)
    {
        std::cerr << exception.what() << '\n';
        return 1;
    }
}
