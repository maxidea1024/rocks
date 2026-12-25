#include <Renderer/LinkedIndexList.h>

namespace rocks::render {

Result<void> LinkedIndexList::Reserve(uint32 count) noexcept {
    return count > links_.Size() ? links_.TryResize(count) : Result<void>::Success();
}

void LinkedIndexList::Clear() noexcept {
    for (Link& link : links_) {
        link = Link{};
    }

    first_ = NoIndex;
    last_ = NoIndex;
    size_ = 0;
}

void LinkedIndexList::PushBack(uint32 index) noexcept {
    Remove(index);
    links_[index] = Link{last_, NoIndex};
    if (last_ != NoIndex) {
        links_[last_].next = index;
    } else {
        first_ = index;
    }

    last_ = index;
    ++size_;
}

void LinkedIndexList::Remove(uint32 index) noexcept {
    if (!Contains(index)) {
        return;
    }

    const Link link = links_[index];
    if (link.previous != NoIndex) {
        links_[link.previous].next = link.next;
    } else {
        first_ = link.next;
    }

    if (link.next != NoIndex) {
        links_[link.next].previous = link.previous;
    } else {
        last_ = link.previous;
    }

    links_[index] = Link{};
    --size_;
}

} // namespace rocks::render
