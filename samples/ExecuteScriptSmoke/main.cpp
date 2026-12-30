#include <photinox/photinox.hpp>

#include <nlohmann/json.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <ctime>
#include <exception>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

using namespace photinox;
using Json = nlohmann::json;

namespace
{
    constexpr std::string_view Html = R"(<!doctype html>
<html>
  <body style="font-family: sans-serif">
    <h1>PhotinoX execute script smoke</h1>
  </body>
</html>)";

    std::mutex g_logMutex;
    std::ofstream g_logFile;

    std::mutex g_resultMutex;
    std::vector<std::string> g_results;
    std::atomic<int> g_failed{0};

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
            g_failed.fetch_add(1);

        std::string line = std::string(condition ? "PASS " : "FAIL ") + std::string(name);

        if (!details.empty())
            line += " [" + std::string(details) + "]";

        std::scoped_lock lock(g_resultMutex);
        g_results.push_back(std::move(line));
    }

    bool ThrowsLogicError(std::string_view memberName, const std::function<void()>& action)
    {
        try
        {
            action();
            Log("Expected std::logic_error in " + std::string(memberName));
            return false;
        }
        catch (const std::logic_error& exception)
        {
            return std::string(exception.what()).find(memberName) != std::string::npos;
        }
        catch (const std::exception& exception)
        {
            Log("Unexpected exception in " + std::string(memberName) + ": " + exception.what());
            return false;
        }
    }

    std::string Run(Window& window, std::string_view script)
    {
        return window.ExecuteScriptAsync(script).get();
    }

    std::string Join(const std::vector<std::string>& values)
    {
        std::string text;

        for (const std::string& value : values)
        {
            if (!text.empty())
                text += ',';

            text += value;
        }

        return text;
    }

    std::string NameText(const ScriptException& exception)
    {
        return exception.Name().empty() ? std::string("<empty>") : exception.Name();
    }

    bool WaitForReady(Window& window, int timeoutMs)
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);

        while (std::chrono::steady_clock::now() < deadline)
        {
            try
            {
                if (Run(window, "document.readyState") == "\"complete\"")
                    return true;
            }
            catch (const std::logic_error&)
            {
                if (window.IsClosed())
                    return false;
            }
            catch (const std::exception&)
            {
                // The web view may not be attached yet.
            }

            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }

        return false;
    }

    void CheckUnsupported(Window& window, std::string_view script, std::string_view name)
    {
        const std::string checkName = std::string(name) + " unsupported";

        try
        {
            const std::string result = Run(window, script);
            Check(checkName, Platform::IsWindows && result == "{}", "result=" + result);
        }
        catch (const ScriptException& exception)
        {
            Check(checkName, false, std::string("ScriptException: ") + exception.what());
        }
        catch (const std::runtime_error& exception)
        {
            Check(checkName, !Platform::IsWindows, std::string("std::runtime_error: ") + exception.what());
        }
        catch (const std::exception& exception)
        {
            Check(checkName, false, std::string("unexpected: ") + exception.what());
        }
    }

    void RunChecks(Window& window, std::atomic<bool>& closed)
    {
        try
        {
            const bool ready = WaitForReady(window, 10000);
            Check("document ready", ready, ready ? "readyState=complete" : "timeout");

            Check("number result", Run(window, "1 + 1") == "2", "1 + 1");
            Check("string result", Run(window, "\"abc\"") == "\"abc\"", "\"abc\"");
            Check("true result", Run(window, "true") == "true", "true");
            Check("null and undefined are null",
                Run(window, "null") == "null" && Run(window, "undefined") == "null",
                "null/undefined");

            const std::string objectResult = Run(window, "({a: 1, b: [1, 2]})");
            bool objectOk = false;

            try
            {
                const Json root = Json::parse(objectResult);
                objectOk = root.is_object() &&
                    root.contains("a") && root["a"].is_number_integer() && root["a"].get<int>() == 1 &&
                    root.contains("b") && root["b"].is_array() && root["b"].size() == 2 &&
                    root["b"][0].get<int>() == 1 && root["b"][1].get<int>() == 2;
            }
            catch (const Json::exception&)
            {
            }

            Check("object result", objectOk, objectResult);
            Check("array result", Run(window, "[1, 2, 3]") == "[1,2,3]", "[1,2,3]");

            const std::string cycleResult = Run(window, "(() => { const o = {}; o.self = o; return o; })()");
            Check("cycle is null", cycleResult == "null", cycleResult);

            CheckUnsupported(window, "document.body", "dom node");
            CheckUnsupported(window, "Promise.resolve(42)", "promise");

            if (Platform::IsWindows)
            {
                Check("dom node is {} on Windows", Run(window, "document.body") == "{}", "document.body");
                Check("promise is {} on Windows", Run(window, "Promise.resolve(42)") == "{}", "Promise");
            }

            try
            {
                (void)Run(window, "(() => { throw new Error(\"boom\"); })()");
                Check("js error throws", false, "no exception");
            }
            catch (const ScriptException& exception)
            {
                const bool nameOk = Platform::IsWindows ? exception.Name() == "Error" : exception.Name().empty();
                Check("js error throws ScriptException",
                    std::string_view(exception.what()).find("boom") != std::string_view::npos && nameOk,
                    "name=" + NameText(exception) + " message=" + exception.what());
            }

            try
            {
                (void)Run(window, "(() => { throw \"str\"; })()");
                Check("thrown string throws", false, "no exception");
            }
            catch (const ScriptException& exception)
            {
                Check("thrown string throws ScriptException", !std::string_view(exception.what()).empty(),
                    "name=" + NameText(exception) + " message=" + exception.what());
            }

            try
            {
                (void)Run(window, "){");
                Check("syntax error throws", false, "no exception");
            }
            catch (const ScriptException& exception)
            {
                Check("syntax error throws ScriptException",
                    std::string_view(exception.what()).find("SyntaxError") != std::string_view::npos,
                    "name=" + NameText(exception) + " message=" + exception.what());
            }

            const auto parallelWatch = std::chrono::steady_clock::now();
            std::vector<std::future<std::string>> parallel;
            parallel.push_back(window.ExecuteScriptAsync("1 + 1"));
            parallel.push_back(window.ExecuteScriptAsync(
                "(() => { const t = Date.now(); while (Date.now() - t < 500) {} return 'slow'; })()"));
            parallel.push_back(window.ExecuteScriptAsync("3 + 3"));
            parallel.push_back(window.ExecuteScriptAsync("\"four\""));
            parallel.push_back(window.ExecuteScriptAsync("({five: 5})"));

            std::vector<std::string> parallelResults;
            parallelResults.reserve(parallel.size());

            for (std::future<std::string>& future : parallel)
                parallelResults.push_back(future.get());

            const long long parallelElapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - parallelWatch).count();
            const bool parallelOk = parallelResults.size() == 5 &&
                parallelResults[0] == "2" &&
                parallelResults[1] == "\"slow\"" &&
                parallelResults[2] == "6" &&
                parallelResults[3] == "\"four\"" &&
                parallelResults[4] == "{\"five\":5}";

            Check("parallel calls return correct results", parallelOk,
                "results=" + Join(parallelResults) + " elapsedMs=" + std::to_string(parallelElapsed));

            const std::string large = Run(window, "'x'.repeat(1024 * 1024)");
            Check("large result 1 MiB",
                large.size() == static_cast<std::size_t>(1024 * 1024 + 2) && large.front() == '"' && large.back() == '"',
                "length=" + std::to_string(large.size()));

            std::future<std::string> uiFuture;
            window.GetDispatcher().Invoke([&window, &uiFuture]
            {
                uiFuture = window.ExecuteScriptAsync("1 + 2");
            });
            const std::string uiThreadCall = uiFuture.get();
            Check("call from UI thread works", uiThreadCall == "3", uiThreadCall);

            const auto pendingWatch = std::chrono::steady_clock::now();
            std::future<std::string> pending = window.ExecuteScriptAsync(
                "(() => { const t = Date.now(); while (Date.now() - t < 5000) {} return 'late'; })()");
            std::this_thread::sleep_for(std::chrono::milliseconds(150));

            window.Close();

            if (pending.wait_for(std::chrono::seconds(2)) != std::future_status::ready)
            {
                Check("pending future faults at close", false, "timeout");
            }
            else
            {
                try
                {
                    (void)pending.get();
                    Check("pending future faults at close", false, "completed with a result");
                }
                catch (const std::logic_error& exception)
                {
                    const long long elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now() - pendingWatch).count();
                    Check("pending future faults at close", elapsed < 2000,
                        "elapsedMs=" + std::to_string(elapsed) + " message=" + exception.what());
                }
                catch (const std::exception& exception)
                {
                    Check("pending future faults at close", false, std::string("unexpected: ") + exception.what());
                }
            }

            const auto closeWatch = std::chrono::steady_clock::now();

            while (!closed.load() && std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - closeWatch).count() < 2000)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }

            const long long closeElapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - closeWatch).count();
            Check("window reports closed", window.IsClosed(), "elapsedMs=" + std::to_string(closeElapsed));

            if (window.IsClosed())
            {
                Check("call after close throws std::logic_error",
                    ThrowsLogicError("ExecuteScriptAsync", [&window]
                    {
                        (void)window.ExecuteScriptAsync("1 + 1");
                    }));
            }
        }
        catch (const std::exception& exception)
        {
            Check("unexpected exception", false, exception.what());

            try
            {
                if (!window.IsClosed())
                    window.Close();
            }
            catch (...)
            {
            }
        }
    }
}

int main()
{
    try
    {
        const std::filesystem::path logPath = std::filesystem::current_path() / "execute-script-smoke.log";
        g_logFile.open(logPath, std::ios::out | std::ios::trunc);

        Application application;
        application.SetShutdownMode(ShutdownMode::OnMainWindowClose);

        Window window(application);

        window
            .SetTitle("PhotinoX execute script smoke")
            .SetSize(800, 500)
            .Center()
            .LoadString(Html);

        std::atomic<bool> closed{false};
        window.RegisterClosedHandler([&closed]
        {
            closed.store(true);
        });

        Log(std::string("Started: platform=") +
            (Platform::IsWindows ? "windows" : (Platform::IsMacOS ? "macos" : "linux")));
        Log("Log file: " + logPath.string());

        Check("before init: ExecuteScriptAsync throws std::logic_error",
            ThrowsLogicError("ExecuteScriptAsync", [&window]
            {
                (void)window.ExecuteScriptAsync("1 + 1");
            }));

        std::thread runner(RunChecks, std::ref(window), std::ref(closed));
        int exitCode = 0;

        try
        {
            exitCode = application.Run(&window);
        }
        catch (...)
        {
            runner.join();
            throw;
        }

        runner.join();

        {
            std::scoped_lock lock(g_resultMutex);

            for (const std::string& line : g_results)
                Log(line);
        }

        const bool failed = g_failed.load() != 0;
        const int finalExit = failed ? 1 : exitCode;

        Log(std::string("Execute script smoke: ") + (failed ? "FAIL" : "PASS") +
            " (exit=" + std::to_string(finalExit) + ")");

        return finalExit;
    }
    catch (const std::exception& exception)
    {
        std::cerr << exception.what() << '\n';
        return 1;
    }
}
