#pragma once

#include <photinox/script_exception.hpp>

#include <string>
#include <string_view>

namespace photinox::detail
{
    // Parses the native JavaScript exception payload (a flat JSON object with optional
    // name/message/line/column/detail members) and builds the exception. An unreadable payload
    // never throws here: the raw payload becomes the message.
    [[nodiscard]] ScriptException CreateScriptException(std::string_view exceptionJson);

    // Reads the diagnostic message from a native NotSupported payload, returning the fallback
    // when the payload is missing or unreadable.
    [[nodiscard]] std::string ReadScriptDiagnosticMessage(std::string_view exceptionJson, std::string_view fallback);
}
