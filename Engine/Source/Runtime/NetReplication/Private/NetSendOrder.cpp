#include "NetSendOrder.h"

#include <Core/Algorithms.h>
#include <Core/Assert.h>
#include <NetBase/NetMemory.h>
#include <Platform/Fatal.h>

namespace rocks::net {

NetSendQueue::NetSendQueue() noexcept : entries_(NetAllocator()), setAside_(NetAllocator()) {
}

Result<void> NetSendQueue::TryReserve(usize count) noexcept {
    auto reserved = entries_.TryReserve(count);
    return reserved ? setAside_.TryReserve(count) : Move(reserved);
}

void NetSendQueue::FailFull() noexcept {
    platform::Fatal("NetSendQueue was given more objects than were reserved");
}

void NetSendQueue::Build() noexcept {
    algo::MakeHeap(entries_.View(), Later{});
}

uint32 NetSendQueue::Pop() noexcept {
    ROCKS_ASSERT(!entries_.IsEmpty());
    algo::PopHeap(entries_.View(), Later{});
    last_ = entries_[entries_.Size() - 1];
    (void)entries_.TryPopBack();
    return last_.index;
}

void NetSendQueue::SetAside() noexcept {
    (void)setAside_.TryPushBack(last_);
}

void NetSendQueue::ReturnSetAside() noexcept {
    for (const Entry& entry : setAside_) {
        (void)entries_.TryPushBack(entry);
        algo::PushHeap(entries_.View(), Later{});
    }

    setAside_.Clear();
}

} // namespace rocks::net
