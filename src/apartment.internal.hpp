#pragma once

#include <thread>

namespace photinox::internal
{
    // Owns the COM apartment of the thread that hosts the windows. WebView2 requires a
    // single-threaded apartment, an apartment cannot be changed after it is initialized, and
    // WebView2 only keeps the thread initialized for the duration of the environment creation.
    // So the apartment belongs to the application, not to a window or to a loop iteration.
    // On other platforms this is a no-op.
    class ThreadApartment final
    {
    public:
        explicit ThreadApartment(std::thread::id threadId) noexcept;
        ~ThreadApartment();

        ThreadApartment(const ThreadApartment&) = delete;
        ThreadApartment& operator=(const ThreadApartment&) = delete;

        // Takes the apartment on the current thread. Throws std::logic_error when the thread is
        // already initialized as MTA, std::runtime_error when COM initialization fails.
        void Initialize();

    private:
        std::thread::id threadId_;
#ifdef _WIN32
        // Set when Initialize() takes the COM single-threaded apartment; guards CoUninitialize().
        bool taken_ = false;
#endif
    };
}
