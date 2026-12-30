#pragma once

#include "strings.hpp"

namespace photinox::native
{
    // Outcome of one Photino_ExecuteScript operation. The numeric values mirror
    // PhotinoScriptStatus in PhotinoX.Native/Photino.Native/Photino.Enums.h and must stay in sync.
    enum class ScriptStatus : int
    {
        Ok = 0,
        JavaScriptException = 1,
        Closed = 2,
        NotSupported = 3,
        NotAvailable = 4,
        InvalidArgument = 5,
        WrongThread = 6
    };

    static_assert(sizeof(ScriptStatus) == sizeof(int));

    // ExecuteScript terminal callback. Added in ABI 13. Invoked exactly once for an accepted
    // operation, on the UI thread, regardless of the outcome (Ok, JavaScriptException, Closed,
    // NotSupported, NotAvailable). The strings are UTF-8 and valid only during the callback:
    // resultJson is non-null only for Ok; exceptionJson carries the JavaScript exception for
    // JavaScriptException and a diagnostic message for NotSupported, and is null otherwise.
    // After this callback returns native never touches state again, so the callee may free it
    // here. Any other first result from Photino_ExecuteScript is an immediate rejection: no
    // callback is invoked and the caller keeps ownership of state.
    using ScriptCompletedCallback = void (*)(ScriptStatus status, Utf8String resultJson, Utf8String exceptionJson, void* state);
}
