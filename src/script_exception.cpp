#include "script_exception.internal.hpp"

#include <nlohmann/json_view.hpp>

#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace photinox
{
    ScriptException::ScriptException(std::string message,
                                     std::string name,
                                     std::optional<int> lineNumber,
                                     std::optional<int> columnNumber,
                                     std::string detailJson)
        : std::runtime_error(message)
        , name_(std::move(name))
        , lineNumber_(lineNumber)
        , columnNumber_(columnNumber)
        , detailJson_(std::move(detailJson))
    {
    }

    const std::string& ScriptException::Name() const noexcept
    {
        return name_;
    }

    std::optional<int> ScriptException::LineNumber() const noexcept
    {
        return lineNumber_;
    }

    std::optional<int> ScriptException::ColumnNumber() const noexcept
    {
        return columnNumber_;
    }

    const std::string& ScriptException::DetailJson() const noexcept
    {
        return detailJson_;
    }
}

namespace photinox::detail
{
    namespace
    {
        constexpr std::string_view FallbackScriptExceptionMessage = "JavaScript exception";
        constexpr std::string_view FallbackDiagnosticMessage = "The script operation is not supported by the web engine.";

        // Parsed fields of a failed script call: a JavaScript exception payload or the
        // diagnostic message of a NotSupported status.
        struct ScriptPayload final
        {
            std::string message;
            std::string name;
            std::optional<int> lineNumber;
            std::optional<int> columnNumber;
            std::string detailJson;
        };

        std::string ReadString(const nlohmann::json_view& root, const char* name)
        {
            const nlohmann::json_view value = root[name];

            if (!value.is_string())
                return {};

            return value.get<std::string>();
        }

        std::optional<int> ReadInt(const nlohmann::json_view& root, const char* name)
        {
            const nlohmann::json_view value = root[name];

            if (!value.is_number_integer())
                return std::nullopt;

            try
            {
                return value.get<int>();
            }
            catch (...)
            {
                return std::nullopt;
            }
        }

        bool TryReadPayload(std::string_view exceptionJson, ScriptPayload& fields)
        {
            try
            {
                // parse() borrows the lvalue source text; the document, its root view and the
                // strings read from it stay inside this call, so nothing outlives exceptionJson.
                const nlohmann::json_document document = nlohmann::json_document::parse(exceptionJson);
                const nlohmann::json_view root = document.root();

                if (!root.is_object())
                    return false;

                fields.message = ReadString(root, "message");
                fields.name = ReadString(root, "name");
                fields.lineNumber = ReadInt(root, "line");
                fields.columnNumber = ReadInt(root, "column");
                fields.detailJson = ReadString(root, "detail");
                return true;
            }
            catch (...)
            {
                return false;
            }
        }
    } // namespace

    ScriptException CreateScriptException(std::string_view exceptionJson)
    {
        if (exceptionJson.empty())
            return ScriptException(std::string(FallbackScriptExceptionMessage), {}, std::nullopt, std::nullopt, {});

        ScriptPayload fields;

        if (!TryReadPayload(exceptionJson, fields))
        {
            // Native owns the payload shape; an unreadable payload still carries a message.
            return ScriptException(std::string(exceptionJson), {}, std::nullopt, std::nullopt, {});
        }

        if (fields.message.empty())
            fields.message = std::string(FallbackScriptExceptionMessage);

        return ScriptException(std::move(fields.message), std::move(fields.name),
            fields.lineNumber, fields.columnNumber, std::move(fields.detailJson));
    }

    std::string ReadScriptDiagnosticMessage(std::string_view exceptionJson, std::string_view fallback)
    {
        const std::string_view fallbackMessage = fallback.empty() ? FallbackDiagnosticMessage : fallback;

        if (exceptionJson.empty())
            return std::string(fallbackMessage);

        ScriptPayload fields;

        if (!TryReadPayload(exceptionJson, fields) || fields.message.empty())
            return std::string(fallbackMessage);

        return std::move(fields.message);
    }
}
