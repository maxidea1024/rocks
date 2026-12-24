#include "NetFieldChange.h"

#include <NetBase/NetMemory.h>
#include <Object/RuntimeTypeOps.h>

namespace rocks::net {

NetValueCopy::NetValueCopy(NetValueCopy&& other) noexcept
    : ops_(other.ops_), allocator_(other.allocator_), value_(other.value_) {
    other.value_ = nullptr;
}

NetValueCopy& NetValueCopy::operator=(NetValueCopy&& other) noexcept {
    if (this != &other) {
        Reset();
        ops_ = other.ops_;
        allocator_ = other.allocator_;
        value_ = other.value_;
        other.value_ = nullptr;
    }

    return *this;
}

Result<void> NetValueCopy::TryMake(const RuntimeValueOps& ops) noexcept {
    Reset();
    Allocator& allocator = NetAllocator();
    auto storage = allocator.Allocate(ops.size, ops.alignment);
    if (!storage) {
        return Result<void>::Failure(storage.Error());
    }

    if (auto made = rocks::detail::ConstructValue(ops, storage.Value(), allocator); !made) {
        (void)allocator.Deallocate(storage.Value());
        return made;
    }

    ops_ = &ops;
    allocator_ = &allocator;
    value_ = storage.Value();
    return Result<void>::Success();
}

Result<void> NetValueCopy::TryAssign(const RuntimeValueOps& ops, const void* source) noexcept {
    if (auto made = TryMake(ops); !made) {
        return made;
    }

    auto copied = ops.copy(value_, source, *allocator_);
    if (!copied) {
        Reset();
    }

    return copied;
}

void NetValueCopy::Reset() noexcept {
    if (value_ != nullptr) {
        ops_->destroy(value_);
        (void)allocator_->Deallocate(value_);
        value_ = nullptr;
    }
}

NetFieldChange::NetFieldChange() noexcept : before(NetAllocator()), after(NetAllocator()) {
}

NetFieldChanges::NetFieldChanges() noexcept : entries(NetAllocator()) {
}

NetFieldChange* NetFieldChanges::Find(NetStateRef state, uint32 number) noexcept {
    for (NetFieldChange& change : entries) {
        if (change.state == state && change.number == number) {
            return &change;
        }
    }

    return nullptr;
}

bool NetFieldChanges::HasAny(NetStateRef state) const noexcept {
    for (const NetFieldChange& change : entries) {
        if (change.state == state) {
            return true;
        }
    }

    return false;
}

void NetFieldChanges::RemoveState(NetStateRef state) noexcept {
    for (usize entry = entries.Size(); entry > 0; --entry) {
        if (entries[entry - 1].state == state) {
            (void)entries.TryRemoveAt(entry - 1);
        }
    }
}

void NetFieldChanges::AbandonState(NetStateRef state) noexcept {
    for (NetFieldChange& change : entries) {
        if (change.state == state) {
            change.state = NetStateRef{};
            change.told = true;
        }
    }
}

void NetFieldChanges::RemoveTold() noexcept {
    usize kept = 0;
    for (usize entry = 0; entry < entries.Size(); ++entry) {
        if (entries[entry].told) {
            continue;
        }

        if (kept != entry) {
            entries[kept] = Move(entries[entry]);
        }

        ++kept;
    }

    while (entries.Size() > kept) {
        (void)entries.TryPopBack();
    }
}

} // namespace rocks::net
