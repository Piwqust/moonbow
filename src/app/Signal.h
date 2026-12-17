#pragma once
#include <deque>
#include <functional>
#include <utility>

namespace app {

// Minimal UI-thread signal. Connect returns an id for Disconnect; widgets that
// connect must disconnect in their destructor (or use ScopedConnection).
template <class... Args>
class Signal {
public:
    int Connect(std::function<void(Args...)> fn) {
        slots_.emplace_back(++next_, std::move(fn));
        return next_;
    }
    void Disconnect(int id) {
        for (auto& s : slots_)
            if (s.first == id) {
                // A handler can disconnect itself. Keep it alive until it returns.
                s.first = 0;
                if (!depth_) s.second = nullptr;
                dirty_ = true;
                break;
            }
    }
    void Emit(Args... args) {
        // Slots may connect/disconnect while running. Keep indices stable through
        // nested notifications, and never rebuild an unchanged list on a player tick.
        struct Dispatch {
            Signal& signal;
            ~Dispatch() {
                if (--signal.depth_ == 0 && signal.dirty_) {
                    std::erase_if(signal.slots_, [](const auto& s) { return !s.first; });
                    signal.dirty_ = false;
                }
            }
        } dispatch{*this};
        ++depth_;
        for (size_t i = 0; i < slots_.size(); ++i)
            if (auto& s = slots_[i]; s.first && s.second) s.second(args...);
    }

private:
    // Connecting another handler must not relocate the one currently on the stack.
    std::deque<std::pair<int, std::function<void(Args...)>>> slots_;
    int next_ = 0;
    int depth_ = 0;
    bool dirty_ = false;
};

// Disconnects automatically when destroyed.
class ScopedConnection {
public:
    ScopedConnection() = default;
    template <class S>
    ScopedConnection(S& signal, int id) : disconnect_([&signal, id] { signal.Disconnect(id); }) {}
    ScopedConnection(ScopedConnection&& o) noexcept : disconnect_(std::move(o.disconnect_)) { o.disconnect_ = nullptr; }
    ScopedConnection& operator=(ScopedConnection&& o) noexcept {
        Reset();
        disconnect_ = std::move(o.disconnect_);
        o.disconnect_ = nullptr;
        return *this;
    }
    ~ScopedConnection() { Reset(); }
    void Reset() {
        if (disconnect_) disconnect_();
        disconnect_ = nullptr;
    }

private:
    std::function<void()> disconnect_;
};

template <class S, class F>
ScopedConnection Connect(S& signal, F&& fn) {
    return ScopedConnection(signal, signal.Connect(std::forward<F>(fn)));
}

}  // namespace app
