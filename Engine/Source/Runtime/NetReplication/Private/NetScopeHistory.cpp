#include <Core/Assert.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetScopeHistory.h>

namespace rocks::net {

NetScopeHistory::NetScopeHistory() noexcept : changes_(NetAllocator()) {
}

Result<void> NetScopeHistory::TryInitialize() noexcept {
    return changes_.TryResize(Capacity);
}

void NetScopeHistory::Add(const NetScopeChange& change) noexcept {
    changes_[total_ % Capacity] = change;
    ++total_;
}

const NetScopeChange& NetScopeHistory::At(uint32 age) const noexcept {
    ROCKS_ASSERT(age < Count());
    return changes_[(total_ - 1 - age) % Capacity];
}

} // namespace rocks::net
