#include <photinox/dispatcher.hpp>

#include "native/library.hpp"

#include "event_subscription.internal.hpp"

#include <eventpp/callbacklist.h>

#include <atomic>
#include <cassert>
#include <cstdint>
#include <exception>
#include <future>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <unordered_map>
#include <utility>

namespace photinox
{
    namespace
    {
        struct InvokeState final
        {
            DispatcherCallback callback;
            std::exception_ptr exception = nullptr;
            const Dispatcher* dispatcher = nullptr;
            // Reports a record the native layer refused or dropped without running it.
            std::function<void(std::exception_ptr)> onDiscard;
        };

        template<typename TCallback>
        void ValidateCallback(const TCallback& callback)
        {
            if (!callback)
                throw std::invalid_argument("callback");
        }
    } // namespace

    class Dispatcher::Impl final
    {
    public:
        explicit Impl(native::Library& library)
            : library(library)
        {
        }

        native::Library& library;
        std::mutex threadMutex;
        std::thread::id threadId;

        std::atomic<std::uint64_t> pendingInvokes = 0;
        std::atomic<std::uint64_t> pendingPosts = 0;
        std::atomic<std::uint64_t> totalInvocations = 0;
        std::atomic<std::uint64_t> rejectedInvocations = 0;
        std::atomic<std::uint64_t> discardedInvocations = 0;

        using UnhandledExceptionHandlerList = eventpp::CallbackList<void(std::exception_ptr)>;

        UnhandledExceptionHandlerList unhandledExceptionHandlers;

        EventSubscriptionRegistry eventSubscriptions;

        std::unordered_map<std::uint64_t, UnhandledExceptionHandlerList::Handle> unhandledExceptionHandlerSubscriptions;
    };

    Dispatcher::Dispatcher(native::Library& library)
        : impl_(std::make_unique<Impl>(library))
    {
    }

    Dispatcher::~Dispatcher() = default;

    void Dispatcher::OnUnhandledException(std::exception_ptr exception) const noexcept
    {
#ifndef NDEBUG
        // Mirrors Debug.Fail: an exception reached the dispatcher boundary unhandled.
        assert(false && "Unhandled dispatcher exception");
#endif

        try
        {
            impl_->unhandledExceptionHandlers(std::move(exception));
        }
        catch (...)
        {
        }
    }

    Dispatcher::Statistics Dispatcher::Stats() const
    {
        return Statistics
        {
            .pendingInvokes = impl_->pendingInvokes.load(std::memory_order_relaxed),
            .pendingPosts = impl_->pendingPosts.load(std::memory_order_relaxed),
            .totalInvocations = impl_->totalInvocations.load(std::memory_order_relaxed),
            .rejectedInvocations = impl_->rejectedInvocations.load(std::memory_order_relaxed),
            .discardedInvocations = impl_->discardedInvocations.load(std::memory_order_relaxed)
        };
    }

    bool Dispatcher::CheckAccess() const
    {
        {
            std::scoped_lock lock(impl_->threadMutex);

            if (impl_->threadId != std::thread::id{} &&
                impl_->threadId == std::this_thread::get_id())
            {
                return true;
            }
        }

        return impl_->library.ApplicationCheckAccess();
    }

    void Dispatcher::VerifyAccess() const
    {
        if (!CheckAccess())
        {
            throw std::runtime_error("The current thread does not have access to the dispatcher.");
        }
    }

    void Dispatcher::VerifyAccessToCreateWindow()
    {
        const auto currentThreadId = std::this_thread::get_id();

        std::scoped_lock lock(impl_->threadMutex);

        if (impl_->threadId == currentThreadId)
            return;

        if (impl_->threadId == std::thread::id{})
        {
            impl_->threadId = currentThreadId;
            return;
        }

        throw std::runtime_error("Photino windows must be created on the dispatcher thread.");
    }

    void Dispatcher::InvokeCallback(void* state) noexcept
    {
        auto* invokeState = static_cast<InvokeState*>(state);

        try
        {
            invokeState->callback();
        }
        catch (...)
        {
            invokeState->exception = std::current_exception();
        }
    }

    void Dispatcher::BeginInvokeCallback(void* state) noexcept
    {
        std::unique_ptr<InvokeState> invokeState(static_cast<InvokeState*>(state));

        try
        {
            invokeState->callback();
        }
        catch (...)
        {
            if (invokeState->dispatcher)
                invokeState->dispatcher->OnUnhandledException(std::current_exception());
        }

        if (invokeState->dispatcher)
            invokeState->dispatcher->impl_->pendingPosts.fetch_sub(1, std::memory_order_relaxed);
    }

    void Dispatcher::ReleaseInvokeState(void* state) noexcept
    {
        std::unique_ptr<InvokeState> invokeState(static_cast<InvokeState*>(state));

        if (invokeState->dispatcher)
        {
            invokeState->dispatcher->impl_->pendingPosts.fetch_sub(1, std::memory_order_relaxed);
            invokeState->dispatcher->impl_->discardedInvocations.fetch_add(1, std::memory_order_relaxed);
        }

        if (!invokeState->onDiscard)
            return;

        try
        {
            invokeState->onDiscard(std::make_exception_ptr(
                std::runtime_error("The dispatcher callback was discarded before it ran.")));
        }
        catch (...)
        {
            if (invokeState->dispatcher)
                invokeState->dispatcher->OnUnhandledException(std::current_exception());
        }
    }

    void Dispatcher::Invoke(DispatcherCallback callback) const
    {
        ValidateCallback(callback);

        if (CheckAccess())
        {
            callback();
            return;
        }

        InvokeState state
        {
            .callback = std::move(callback),
            .dispatcher = this,
            .onDiscard = nullptr
        };

        impl_->pendingInvokes.fetch_add(1, std::memory_order_relaxed);
        const bool scheduled = impl_->library.ApplicationInvoke(InvokeCallback, &state);
        impl_->pendingInvokes.fetch_sub(1, std::memory_order_relaxed);

        if (!scheduled)
        {
            impl_->rejectedInvocations.fetch_add(1, std::memory_order_relaxed);
            throw std::runtime_error("Failed to schedule the callback on the dispatcher thread.");
        }

        impl_->totalInvocations.fetch_add(1, std::memory_order_relaxed);

        if (state.exception)
            std::rethrow_exception(state.exception);
    }

    bool Dispatcher::TryInvoke(DispatcherCallback callback) const
    {
        ValidateCallback(callback);

        if (CheckAccess())
        {
            callback();
            return true;
        }

        InvokeState state
        {
            .callback = std::move(callback),
            .dispatcher = this,
            .onDiscard = nullptr
        };

        impl_->pendingInvokes.fetch_add(1, std::memory_order_relaxed);
        const bool scheduled = impl_->library.ApplicationInvoke(InvokeCallback, &state);
        impl_->pendingInvokes.fetch_sub(1, std::memory_order_relaxed);

        if (!scheduled)
        {
            impl_->rejectedInvocations.fetch_add(1, std::memory_order_relaxed);
            return false;
        }

        impl_->totalInvocations.fetch_add(1, std::memory_order_relaxed);

        if (state.exception)
            std::rethrow_exception(state.exception);

        return true;
    }

    bool Dispatcher::BeginInvoke(DispatcherCallback callback) const
    {
        return ScheduleAsync(std::move(callback), nullptr);
    }

    std::future<void> Dispatcher::PostAsync(DispatcherCallback callback) const
    {
        auto completion = std::make_shared<std::promise<void>>();
        std::future<void> future = completion->get_future();

        (void)ScheduleAsync([callback = std::move(callback), completion]
                            {
                                try
                                {
                                    callback();
                                    completion->set_value();
                                }
                                catch (...)
                                {
                                    completion->set_exception(std::current_exception());
                                }
                            },
                            [completion](std::exception_ptr exception)
                            {
                                completion->set_exception(std::move(exception));
                            });

        return future;
    }

    bool Dispatcher::ScheduleAsync(DispatcherCallback callback, std::function<void(std::exception_ptr)> onDiscard) const
    {
        ValidateCallback(callback);

        auto state = std::make_unique<InvokeState>();
        state->callback = std::move(callback);
        state->dispatcher = this;
        state->onDiscard = std::move(onDiscard);

        impl_->pendingPosts.fetch_add(1, std::memory_order_relaxed);

        if (!impl_->library.ApplicationBeginInvoke(BeginInvokeCallback, ReleaseInvokeState, state.get()))
        {
            impl_->pendingPosts.fetch_sub(1, std::memory_order_relaxed);
            impl_->rejectedInvocations.fetch_add(1, std::memory_order_relaxed);

            if (state->onDiscard)
            {
                try
                {
                    state->onDiscard(std::make_exception_ptr(
                        std::runtime_error("Failed to schedule the callback on the dispatcher thread.")));
                }
                catch (...)
                {
                    OnUnhandledException(std::current_exception());
                }
            }

            return false;
        }

        impl_->totalInvocations.fetch_add(1, std::memory_order_relaxed);
        state.release();
        return true;
    }

    // Event handlers

    // Unhandled Exception Handlers

    Dispatcher& Dispatcher::RegisterUnhandledExceptionHandler(UnhandledExceptionHandler handler)
    {
        RegisterEventHandler(impl_->unhandledExceptionHandlers, std::move(handler));
        return *this;
    }

    EventToken Dispatcher::SubscribeUnhandledExceptionHandler(UnhandledExceptionHandler handler)
    {
        return impl_->eventSubscriptions.Subscribe(impl_->unhandledExceptionHandlers, impl_->unhandledExceptionHandlerSubscriptions, std::move(handler));
    }

    bool Dispatcher::UnsubscribeUnhandledExceptionHandler(EventToken token)
    {
        return impl_->eventSubscriptions.Unsubscribe(impl_->unhandledExceptionHandlers, impl_->unhandledExceptionHandlerSubscriptions, token);
    }
}