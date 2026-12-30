#include <photinox/photinox.hpp>

#include <nlohmann/json.hpp>

#include <chrono>
#include <exception>
#include <functional>
#include <future>
#include <iostream>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace photinox;
using Json = nlohmann::json;

namespace
{
    struct ScriptError final
    {
        std::string type;
        std::string message;
        std::string name;
        std::optional<int> line;
        std::optional<int> column;
        std::string detail;
    };

    struct ScriptResult final
    {
        std::string script;
        std::string outcome;
        std::optional<std::string> resultJson;
        long long elapsedMs = 0;
        std::optional<ScriptError> error;
    };

    long long ElapsedMilliseconds(std::chrono::steady_clock::time_point start)
    {
        return std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start).count();
    }

    Json ToJson(const ScriptError& error)
    {
        Json payload = Json::object();
        payload["type"] = error.type;
        payload["message"] = error.message;
        payload["name"] = error.name.empty() ? Json(nullptr) : Json(error.name);
        payload["line"] = error.line ? Json(*error.line) : Json(nullptr);
        payload["column"] = error.column ? Json(*error.column) : Json(nullptr);
        payload["detail"] = error.detail.empty() ? Json(nullptr) : Json(error.detail);
        return payload;
    }

    Json ToJson(const ScriptResult& result)
    {
        Json payload = Json::object();
        payload["script"] = result.script;
        payload["outcome"] = result.outcome;
        payload["resultJson"] = result.resultJson ? Json(*result.resultJson) : Json(nullptr);
        payload["elapsedMs"] = result.elapsedMs;
        payload["error"] = result.error ? ToJson(*result.error) : Json(nullptr);
        return payload;
    }

    ScriptResult MapScriptException(const std::string& script,
        std::chrono::steady_clock::time_point start,
        std::exception_ptr exception)
    {
        try
        {
            if (exception)
                std::rethrow_exception(exception);
        }
        catch (const ScriptException& scriptException)
        {
            return ScriptResult{
                script,
                "javascriptException",
                std::nullopt,
                ElapsedMilliseconds(start),
                ScriptError{ "ScriptException", scriptException.what(), scriptException.Name(), scriptException.LineNumber(),
                    scriptException.ColumnNumber(), scriptException.DetailJson() } };
        }
        catch (const std::invalid_argument& other)
        {
            return ScriptResult{
                script,
                "error",
                std::nullopt,
                ElapsedMilliseconds(start),
                ScriptError{ "std::invalid_argument", other.what(), {}, std::nullopt, std::nullopt, {} } };
        }
        catch (const std::logic_error& other)
        {
            return ScriptResult{
                script,
                "error",
                std::nullopt,
                ElapsedMilliseconds(start),
                ScriptError{ "std::logic_error", other.what(), {}, std::nullopt, std::nullopt, {} } };
        }
        catch (const std::runtime_error& other)
        {
            // Unsupported result types, an unavailable web view and wrong-thread rejections are
            // reported as std::runtime_error; the engine diagnostic is in what().
            return ScriptResult{
                script,
                "error",
                std::nullopt,
                ElapsedMilliseconds(start),
                ScriptError{ "std::runtime_error", other.what(), {}, std::nullopt, std::nullopt, {} } };
        }
        catch (const std::exception& other)
        {
            return ScriptResult{
                script,
                "error",
                std::nullopt,
                ElapsedMilliseconds(start),
                ScriptError{ "std::exception", other.what(), {}, std::nullopt, std::nullopt, {} } };
        }

        return ScriptResult{
            script,
            "error",
            std::nullopt,
            ElapsedMilliseconds(start),
            ScriptError{ "error", "Unknown error.", {}, std::nullopt, std::nullopt, {} } };
    }

    ScriptResult AwaitScript(const std::string& script,
        std::future<std::string> future,
        std::chrono::steady_clock::time_point start)
    {
        try
        {
            std::string resultJson = future.get();
            return ScriptResult{ script, "result", std::move(resultJson), ElapsedMilliseconds(start), std::nullopt };
        }
        catch (...)
        {
            return MapScriptException(script, start, std::current_exception());
        }
    }

    ScriptResult RunScript(Window& window, const std::string& script)
    {
        const auto start = std::chrono::steady_clock::now();

        try
        {
            return AwaitScript(script, window.ExecuteScriptAsync(script), start);
        }
        catch (...)
        {
            return MapScriptException(script, start, std::current_exception());
        }
    }

    class ExecuteScriptDemo final
    {
    public:
        explicit ExecuteScriptDemo(Window& window)
            : window_(window)
        {
        }

        ~ExecuteScriptDemo()
        {
            Join();
        }

        void HandleMessage(const std::string& message)
        {
            std::string requestId;

            try
            {
                const Json root = Json::parse(message);

                if (!root.is_object())
                    return;

                const std::string messageType = ReadString(root, "type");
                requestId = ReadString(root, "requestId");

                if (messageType == "execute")
                {
                    const std::string script = ReadString(root, "script");
                    StartWorker(requestId, [this, requestId, script]
                    {
                        SendScriptResult(requestId, "execute", RunScript(window_, script));
                    });
                }
                else if (messageType == "background")
                {
                    StartWorker(requestId, [this, requestId]
                    {
                        SendScriptResult(requestId, "background", RunScript(window_,
                            "({ title: document.title, note: 'executed from a background thread' })"));
                    });
                }
                else if (messageType == "parallel")
                {
                    StartWorker(requestId, [this, requestId] { RunParallel(requestId); });
                }
                else if (messageType == "abandon")
                {
                    StartWorker(requestId, [this, requestId] { RunAbandon(requestId); });
                }
            }
            catch (const std::exception& exception)
            {
                SendError(requestId, exception.what());
            }
        }

        void Join()
        {
            for (std::thread& worker : workers_)
            {
                if (worker.joinable())
                    worker.join();
            }

            workers_.clear();
        }

    private:
        void StartWorker(const std::string& requestId, std::function<void()> work)
        {
            workers_.emplace_back([this, requestId, work = std::move(work)]
            {
                try
                {
                    work();
                }
                catch (const std::exception& exception)
                {
                    SendError(requestId, exception.what());
                }
                catch (...)
                {
                    SendError(requestId, "Unknown error.");
                }
            });
        }

        void RunParallel(const std::string& requestId)
        {
            const std::vector<std::string> scripts{
                "1 + 1",
                "(() => { const end = Date.now() + 400; while (Date.now() < end) {} return 'slow'; })()",
                "[1, 2, 3].map(x => x * 2)",
                "({ title: document.title, note: 'parallel call' })"
            };

            const auto start = std::chrono::steady_clock::now();

            std::vector<std::chrono::steady_clock::time_point> starts;
            std::vector<std::future<std::string>> futures;
            starts.reserve(scripts.size());
            futures.reserve(scripts.size());

            for (const std::string& script : scripts)
            {
                starts.push_back(std::chrono::steady_clock::now());
                futures.push_back(window_.ExecuteScriptAsync(script));
            }

            Json items = Json::array();

            for (std::size_t index = 0; index < scripts.size(); ++index)
                items.push_back(ToJson(AwaitScript(scripts[index], std::move(futures[index]), starts[index])));

            Json message = Json::object();
            message["type"] = "result";
            message["requestId"] = requestId;
            message["operation"] = "parallel";
            message["elapsedMs"] = ElapsedMilliseconds(start);
            message["items"] = std::move(items);
            SendMessage(std::move(message));
        }

        void RunAbandon(const std::string& requestId)
        {
            const auto start = std::chrono::steady_clock::now();
            const std::string script =
                "(() => { const end = Date.now() + 2000; while (Date.now() < end) {} return 'finished'; })()";

            // std::future has no cancellation model: abandoning the future stops waiting for the
            // result while the script keeps running in the page.
            {
                std::future<std::string> future = window_.ExecuteScriptAsync(script);
                std::this_thread::sleep_for(std::chrono::milliseconds(250));
                (void)future;
            }

            const ScriptResult result{
                script,
                "abandoned",
                std::nullopt,
                ElapsedMilliseconds(start),
                ScriptError{
                    "std::future",
                    "std::future has no cancellation model. The demo stops waiting for the result; the script keeps running in the page.",
                    {},
                    std::nullopt,
                    std::nullopt,
                    {} } };

            SendScriptResult(requestId, "abandon", result);
        }

        void SendScriptResult(const std::string& requestId, const std::string& operation, const ScriptResult& result)
        {
            Json message = Json::object();
            message["type"] = "result";
            message["requestId"] = requestId;
            message["operation"] = operation;
            message["outcome"] = result.outcome;
            message["resultJson"] = result.resultJson ? Json(*result.resultJson) : Json(nullptr);
            message["elapsedMs"] = result.elapsedMs;
            message["error"] = result.error ? ToJson(*result.error) : Json(nullptr);
            SendMessage(std::move(message));
        }

        void SendError(const std::string& requestId, const std::string& error)
        {
            Json message = Json::object();
            message["type"] = "error";
            message["requestId"] = requestId;
            message["message"] = error;
            SendMessage(std::move(message));
        }

        void SendMessage(Json message)
        {
            try
            {
                window_.SendWebMessage(message.dump());
            }
            catch (const std::exception&)
            {
                // The window closed or the dispatcher is gone while the result was on its way to
                // the page; the demo has no other channel to report a send failure.
            }
        }

        static std::string ReadString(const Json& root, const char* name)
        {
            const auto iterator = root.find(name);

            if (iterator == root.end() || !iterator->is_string())
                return {};

            return iterator->get<std::string>();
        }

        Window& window_;
        std::vector<std::thread> workers_;
    };
}

int main()
{
    try
    {
        Application application;
        application.SetShutdownMode(ShutdownMode::OnMainWindowClose);

        Window window(application);

        window
            .SetTitle("PhotinoX ExecuteScript Demo")
            .SetSize(960, 800)
            .Center()
            .Load("wwwroot/index.html");

        ExecuteScriptDemo demo(window);

        window.RegisterWebMessageReceivedHandler(
            [&demo](const WebMessageReceivedEventArgs& args)
            {
                demo.HandleMessage(args.message);
            });

        int exitCode = 0;

        try
        {
            exitCode = application.Run(&window);
        }
        catch (...)
        {
            demo.Join();
            throw;
        }

        demo.Join();
        return exitCode;
    }
    catch (const std::exception& exception)
    {
        std::cerr << exception.what() << '\n';
        return 1;
    }
}
