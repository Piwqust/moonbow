#include "PlayQueue.h"

#include <algorithm>
#include <cwctype>
#include <iterator>
#include <numeric>
#include <random>
#include <unordered_map>

namespace app {

namespace {
std::mt19937& Rng() {
    static std::mt19937 rng{std::random_device{}()};
    return rng;
}
}  // namespace

const QueueItem* PlayQueue::CurrentItem() const {
    return current_ >= 0 && current_ < static_cast<int>(items_.size()) ? &items_[static_cast<size_t>(current_)] : nullptr;
}

std::vector<QueueItem> PlayQueue::Set(std::vector<QueueItem> items, int current, std::wstring name) {
    items_.swap(items);
    current_ = items_.empty() ? -1 : std::clamp(current, 0, static_cast<int>(items_.size()) - 1);
    name_ = std::move(name);
    Reshuffle();
    changed.Emit();
    return items;
}

// Edits keep the shuffled order of the items already queued (a full reshuffle would change
// what plays next on every drag); new items get random places among those still to play.
void PlayQueue::Add(std::vector<QueueItem> items) {
    const int first = static_cast<int>(items_.size());
    for (auto& i : items) items_.push_back(std::move(i));
    if (current_ < 0 && !items_.empty()) current_ = 0;
    if (shuffle_) {
        // The new items in random order, merged at random into what is still to play: each
        // interleaving equally likely, in one pass (one insert per item was O(n) each).
        std::vector<int> added(items_.size() - static_cast<size_t>(first));
        std::iota(added.begin(), added.end(), first);
        std::shuffle(added.begin(), added.end(), Rng());
        const auto cur = std::find(order_.begin(), order_.end(), current_);
        const size_t from = cur == order_.end() ? 0 : static_cast<size_t>(cur - order_.begin()) + 1;
        std::vector<int> merged(order_.begin(), order_.begin() + static_cast<std::ptrdiff_t>(from));
        merged.reserve(order_.size() + added.size());
        size_t a = from, b = 0;
        while (a < order_.size() || b < added.size()) {
            const size_t oldLeft = order_.size() - a, newLeft = added.size() - b;
            const bool takeNew = newLeft > 0 && std::uniform_int_distribution<size_t>(0, oldLeft + newLeft - 1)(Rng()) < newLeft;
            merged.push_back(takeNew ? added[b++] : order_[a++]);
        }
        order_ = std::move(merged);
    }
    changed.Emit();
}

void PlayQueue::InsertNext(std::vector<QueueItem> items) {
    const int at = current_ < 0 ? static_cast<int>(items_.size()) : current_ + 1;
    const int n = static_cast<int>(items.size());
    items_.insert(items_.begin() + at, std::make_move_iterator(items.begin()), std::make_move_iterator(items.end()));
    if (current_ < 0 && !items_.empty()) current_ = 0;
    if (shuffle_) {
        for (int& o : order_)
            if (o >= at) o += n;
        auto cur = std::find(order_.begin(), order_.end(), current_);
        auto pos = order_.insert(cur == order_.end() ? order_.begin() : cur + 1, static_cast<size_t>(n), 0);
        std::iota(pos, pos + n, at);
    }
    changed.Emit();
}

void PlayQueue::Remove(int index) {
    if (index < 0 || index >= static_cast<int>(items_.size())) return;
    // The current item goes: its successor in play order becomes current.
    int successor = index == current_ ? NextIndex(true) : -1;
    if (successor == index) successor = -1;
    items_.erase(items_.begin() + index);
    order_.erase(std::remove(order_.begin(), order_.end(), index), order_.end());
    for (int& o : order_)
        if (o > index) --o;
    if (successor > index) --successor;
    if (index == current_ && successor >= 0)
        current_ = successor;
    else if (index < current_)
        --current_;
    if (current_ >= static_cast<int>(items_.size())) current_ = static_cast<int>(items_.size()) - 1;
    changed.Emit();
}

void PlayQueue::Move(int from, int to) {
    const int n = static_cast<int>(items_.size());
    if (from < 0 || from >= n || to < 0 || to >= n || from == to) return;
    QueueItem item = std::move(items_[static_cast<size_t>(from)]);
    items_.erase(items_.begin() + from);
    items_.insert(items_.begin() + to, std::move(item));
    auto remap = [from, to](int k) {
        if (k == from) return to;
        if (from < to && k > from && k <= to) return k - 1;
        if (from > to && k >= to && k < from) return k + 1;
        return k;
    };
    current_ = remap(current_);
    for (int& o : order_) o = remap(o);
    changed.Emit();
    reordered.Emit();
}

void PlayQueue::Clear() {
    items_.clear();
    order_.clear();
    current_ = -1;
    changed.Emit();
}

void PlayQueue::SetCurrent(int index) {
    if (index < 0 || index >= static_cast<int>(items_.size())) return;
    current_ = index;
    changed.Emit();
}

void PlayQueue::SetShuffle(bool on) {
    shuffle_ = on;
    Reshuffle();
    changed.Emit();
}

void PlayQueue::SetRepeat(Repeat r) {
    repeat_ = r;
    changed.Emit();
}

void PlayQueue::SetInfo(int index, const std::wstring& title, double duration) {
    if (index < 0 || index >= static_cast<int>(items_.size())) return;
    QueueItem& item = items_[static_cast<size_t>(index)];
    if (!title.empty()) item.title = title;
    if (duration > 0) item.duration = duration;
}

void PlayQueue::Reshuffle() {
    if (!shuffle_) {
        order_.clear();
        return;
    }
    order_.resize(items_.size());
    std::iota(order_.begin(), order_.end(), 0);
    if (order_.size() < 2) return;
    std::shuffle(order_.begin(), order_.end(), Rng());
    // The current item stays first so "next" walks the rest.
    auto it = std::find(order_.begin(), order_.end(), current_);
    if (it != order_.end()) std::iter_swap(order_.begin(), it);
}

int PlayQueue::NextIndex(bool userAction) const {
    if (items_.empty()) return -1;
    if (repeat_ == Repeat::One && !userAction) return current_;
    if (!shuffle_) {
        if (current_ + 1 < static_cast<int>(items_.size())) return current_ + 1;
        return repeat_ == Repeat::All ? 0 : -1;
    }
    auto it = std::find(order_.begin(), order_.end(), current_);
    if (it == order_.end() || it + 1 == order_.end()) return repeat_ == Repeat::All ? order_.front() : -1;
    return *(it + 1);
}

int PlayQueue::PrevIndex() const {
    if (items_.empty()) return -1;
    if (!shuffle_) return current_ > 0 ? current_ - 1 : (repeat_ == Repeat::All ? static_cast<int>(items_.size()) - 1 : -1);
    auto it = std::find(order_.begin(), order_.end(), current_);
    if (it == order_.end()) return -1;
    // At the start of the shuffled order Repeat All wraps to its end, as NextIndex wraps forward.
    if (it == order_.begin()) return repeat_ == Repeat::All ? order_.back() : -1;
    return *(it - 1);
}

int PlayQueue::GaplessNextIndex() const {
    if (!CurrentItem()) return -1;
    const int i = NextIndex(false);
    return i == current_ ? -1 : i;
}

int PlayQueue::IndexOfStarted(const std::wstring& path, int hint) const {
    const int n = static_cast<int>(items_.size());
    if (hint >= 0 && hint < n && items_[static_cast<size_t>(hint)].path == path) return hint;
    // Walk the play order from the current item on, wrapping around.
    int start = current_ + 1;
    if (shuffle_) {
        const auto cur = std::find(order_.begin(), order_.end(), current_);
        start = cur == order_.end() ? 0 : static_cast<int>(cur - order_.begin()) + 1;
    }
    for (int k = 0; k < n; ++k) {
        const int pos = (start + k) % n;
        const int i = shuffle_ ? order_[static_cast<size_t>(pos)] : pos;
        if (items_[static_cast<size_t>(i)].path == path) return i;
    }
    return -1;
}

std::vector<std::wstring> ApplySavedOrder(std::vector<std::wstring> files, const std::wstring& folder,
                                          const std::vector<std::wstring>& saved) {
    if (saved.empty() || folder.empty()) return files;
    auto lower = [](std::wstring s) {
        for (wchar_t& c : s) c = static_cast<wchar_t>(std::towlower(c));
        return s;
    };
    std::unordered_map<std::wstring, size_t> rank;
    rank.reserve(saved.size());
    for (size_t i = 0; i < saved.size(); ++i) rank.emplace(lower(saved[i]), i);
    const std::wstring prefix = lower(folder);
    const size_t skip = folder.size() + 1;  // "<folder>\"
    // Compute each rank once. The last bucket holds new files, in their original order.
    std::vector<size_t> ranks, offsets(saved.size() + 1);
    ranks.reserve(files.size());
    for (const auto& path : files) {
        size_t place = saved.size();
        if (path.size() > skip && (path[skip - 1] == L'\\' || path[skip - 1] == L'/')) {
            const auto it = rank.find(lower(path.substr(skip)));
            if (it != rank.end() && lower(path.substr(0, folder.size())) == prefix) place = it->second;
        }
        ranks.push_back(place);
        ++offsets[place];
    }
    std::exclusive_scan(offsets.begin(), offsets.end(), offsets.begin(), size_t{0});
    std::vector<std::wstring> ordered(files.size());
    for (size_t i = 0; i < files.size(); ++i) ordered[offsets[ranks[i]]++] = std::move(files[i]);
    return ordered;
}

}  // namespace app
