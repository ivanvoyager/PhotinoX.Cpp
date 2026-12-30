#pragma once

namespace photinox::native
{
    // Non-owning, null-terminated UTF-8 pointer passed across the native ABI.
    // Do not store this pointer; copy it before the callback returns or before the call ends.
    using Utf8String = const char*;
}
