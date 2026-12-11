#include "apartment.internal.hpp"

#include <stdexcept>

#ifdef _WIN32
#include <Windows.h>
#include <objbase.h>
#endif

namespace photinox::internal
{
    ThreadApartment::ThreadApartment(std::thread::id threadId) noexcept
        : threadId_(threadId)
    {
    }

    ThreadApartment::~ThreadApartment()
    {
#ifdef _WIN32
        // The apartment belongs to the thread that took it; releasing it elsewhere would corrupt
        // the apartment state of both threads.
        if (taken_ && std::this_thread::get_id() == threadId_)
            CoUninitialize();
#endif
    }

    void ThreadApartment::Initialize()
    {
#ifdef _WIN32
        if (taken_)
        {
            // The apartment belongs to the thread that took it; a call from another thread means the
            // caller is about to host windows on a thread without an apartment.
            if (std::this_thread::get_id() != threadId_)
            {
                throw std::logic_error(
                    "The PhotinoX thread apartment was taken on another thread; windows can only be hosted on the "
                    "thread that took it.");
            }

            return;
        }

        const HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

        if (hr == RPC_E_CHANGED_MODE)
        {
            throw std::logic_error(
                "PhotinoX windows require a single-threaded apartment: the calling thread is already initialized "
                "as MTA, and an apartment cannot be changed afterwards.");
        }

        if (FAILED(hr))
            throw std::runtime_error("COM initialization as a single-threaded apartment failed.");

        taken_ = true;
#endif
    }
}
