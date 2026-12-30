#pragma once

#include <optional>
#include <stdexcept>
#include <string>

namespace photinox
{
    // The exception carried by the future returned from Window::ExecuteScriptAsync when the
    // JavaScript call fails with a JavaScript exception.
    //
    // what() always carries the engine's message. The other members are optional because engines
    // report different amounts of detail: WebKit and WebKitGTK expose only a message, while
    // WebView2 also reports the error name, line and column and its raw payload.
    // When the engine cannot represent the JavaScript result at all (a DOM node, a function or a
    // promise on WebKit and WebKitGTK), the future faults with std::runtime_error instead of this
    // exception.
    class ScriptException final : public std::runtime_error
    {
    public:
        ScriptException(std::string message,
                        std::string name = {},
                        std::optional<int> lineNumber = std::nullopt,
                        std::optional<int> columnNumber = std::nullopt,
                        std::string detailJson = {});

        // JavaScript error name reported by the engine, or empty when the engine did not provide
        // one (for example when a non-error value was thrown).
        [[nodiscard]] const std::string& Name() const noexcept;

        // Source line reported by the engine, or std::nullopt when it is unknown.
        [[nodiscard]] std::optional<int> LineNumber() const noexcept;

        // Source column reported by the engine, or std::nullopt when it is unknown.
        [[nodiscard]] std::optional<int> ColumnNumber() const noexcept;

        // Raw engine detail payload (for example the WebView2 exception JSON), or empty when
        // there is none.
        [[nodiscard]] const std::string& DetailJson() const noexcept;

    private:
        std::string name_;
        std::optional<int> lineNumber_;
        std::optional<int> columnNumber_;
        std::string detailJson_;
    };
}
