# ExecuteScriptSmoke

A cross-platform check of `Window::ExecuteScriptAsync`: result types and JSON text, cycles, unsupported result types, JavaScript exceptions and `ScriptException` diagnostics, parallel calls, a 1 MiB result, a call from the dispatcher (UI) thread and from a worker thread, and closing the window while a script is pending. It also checks that the method throws `std::logic_error` before initialization and after close.

Build it with the other samples (`-DPHOTINOX_BUILD_SAMPLES=ON`) and run the `PhotinoX.Cpp.ExecuteScriptSmoke` executable. The program prints `PASS`/`FAIL` per check, writes `execute-script-smoke.log` to the working directory and exits with a non-zero code when any check fails.

The platform differences intentionally covered by the checks:

- WebView2 serializes a DOM node, a function and a promise as `{}`; WebKit and WebKitGTK reject the result type, so the future faults with `std::runtime_error`.
- WebView2 reports the JavaScript error name (`Error`, `SyntaxError`, ...); WebKit and WebKitGTK report only a message, so `ScriptException::Name()` is empty there.
