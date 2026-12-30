# ExecuteScriptDemo

Interactive playground for `Window::ExecuteScriptAsync`; results are shown as JSON text.

The page sends requests to the host over the web message channel: the host executes the script with `Window::ExecuteScriptAsync`, waits for the returned `std::future` off the UI thread and sends the JSON result (or the exception details) back. The background, parallel and abandon-wait buttons demonstrate calling script execution from a worker thread, issuing parallel calls, and stopping the wait for a result; `std::future` has no cancellation model, so the demo abandons the future while the script keeps running in the page.

Run it from the sample directory so `wwwroot/index.html` is resolved relative to the working directory.
