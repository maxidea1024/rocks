#include "ObjectRegistryInternal.h"

#include <Core/Algorithms.h>
#include <Platform/Clock.h>

// 슬롯 묶음(ObjectSlotHold)이다: 등록·놓기와 되살리기 조회(Docs/Design/RocksStrata/
// 17-StructuralChanges.ko.md 17.4절). 붙잡기는 회수 끝(ResetReclaimedLocked)이, 되살리기는
// CreatePending이 한다.
namespace rocks {

using namespace registry_detail;

namespace {

constexpr uint32 SlotHoldTag = 0x484f4c44u; // 'HOLD'

} // namespace

ObjectSlotHold::~ObjectSlotHold() {
    Release();
}

ObjectSlotHold::ObjectSlotHold(ObjectSlotHold&& other) noexcept
    : registry_(other.registry_), block_(other.block_), entries_(other.entries_),
      keys_(other.keys_), count_(other.count_), keyedCount_(other.keyedCount_) {
    other.registry_ = nullptr;
    other.block_ = nullptr;
    other.entries_ = nullptr;
    other.keys_ = nullptr;
    other.count_ = 0;
    other.keyedCount_ = 0;
}

ObjectSlotHold& ObjectSlotHold::operator=(ObjectSlotHold&& other) noexcept {
    if (this != &other) {
        Release();
        registry_ = other.registry_;
        block_ = other.block_;
        entries_ = other.entries_;
        keys_ = other.keys_;
        count_ = other.count_;
        keyedCount_ = other.keyedCount_;
        other.registry_ = nullptr;
        other.block_ = nullptr;
        other.entries_ = nullptr;
        other.keys_ = nullptr;
        other.count_ = 0;
        other.keyedCount_ = 0;
    }

    return *this;
}

ObjectHandle ObjectSlotHold::HandleAt(usize position) const noexcept {
    if (position >= count_) {
        platform::Fatal("ObjectSlotHold::HandleAt position is out of range");
    }

    return entries_[position].handle;
}

void ObjectSlotHold::Release() noexcept {
    if (registry_ != nullptr) {
        registry_->ReleaseHold(*this);
    }
}

ObjectHandle ObjectSlotHold::Find(ObjectHandle outer, uint64 keyHash,
                                  StringView key) const noexcept {
    const Span<const Entry> keyed(entries_, keyedCount_);
    usize position = algo::LowerBound(keyed, keyHash, [](const Entry& entry, uint64 hash) noexcept {
        return entry.keyHash < hash;
    });
    for (; position < keyed.Size() && keyed[position].keyHash == keyHash; ++position) {
        const Entry& entry = keyed[position];
        if (entry.outer == outer && StringView(keys_ + entry.keyOffset, entry.keyBytes) == key) {
            return entry.handle;
        }
    }

    return ObjectHandle{};
}

Result<ObjectSlotHold> ObjectRegistry::HoldSlots(const ObjectAccessContext& access,
                                                 Span<const ObjectHandle> handles) noexcept {
    using Entry = ObjectSlotHold::Entry;
    if (auto valid = CheckAccess(access); !valid) {
        return Result<ObjectSlotHold>::Failure(valid.Error());
    }

    // (1) 잠금 안에서 handle을 검사하고 열쇠 byte를 센다. 처리 표시 아래 잠금 밖에서
    // 할당한다(그동안 생성·회수·Discard는 Busy라 슬롯 상태와 이름 기록이 바뀌지 않는다).
    uint64 keyBytes = 0;
    {
        platform::LockGuard lock(gate_);
        if (auto open = OpenState(closed_, processing_); !open) {
            return Result<ObjectSlotHold>::Failure(open.Error());
        }

        if (handles.IsEmpty()) {
            return Result<ObjectSlotHold>::Success(ObjectSlotHold{});
        }

        // 중복 없는 목록은 슬롯 상한을 넘지 않는다.
        if (handles.Size() > options_.maxSlots) {
            return Result<ObjectSlotHold>::Failure(ErrorCode::InvalidArgument);
        }

        for (const ObjectHandle handle : handles) {
            const Slot* slot = FindSlot(handle);
            if (slot == nullptr || slot->state == SlotState::Free ||
                slot->state == SlotState::Exhausted) {
                return Result<ObjectSlotHold>::Failure(ErrorCode::StaleHandle);
            }

            if (slot->state == SlotState::Reserved || slot->state == SlotState::Held ||
                slot->held) {
                return Result<ObjectSlotHold>::Failure(ErrorCode::InvalidArgument);
            }

            if (const NameRecord* record = ColdOf(*slot).name) {
                keyBytes += record->keyBytes;
            }
        }

        processing_ = true;
    }

    const usize count = handles.Size();
    const uint64 blockBytes = uint64(count) * sizeof(Entry) + keyBytes;
    if (blockBytes > MaxSize || keyBytes > NumericLimits<uint32>::Max()) {
        return Result<ObjectSlotHold>::Failure(
            EndProcessing(Result<void>::Failure(ErrorCode::CapacityExceeded)).Error());
    }

    auto block = allocator_.Allocate(static_cast<usize>(blockBytes), alignof(Entry), SlotHoldTag);
    if (!block) {
        return Result<ObjectSlotHold>::Failure(
            EndProcessing(Result<void>::Failure(block.Error())).Error());
    }

    ObjectSlotHold hold;
    hold.block_ = block.Value();
    hold.entries_ = static_cast<Entry*>(block.Value());
    char* keys = reinterpret_cast<char*>(hold.entries_ + count);
    hold.keys_ = keys;
    hold.count_ = static_cast<uint32>(count);
    // (2) 항목을 채운다(열쇠는 등록 때의 이름 기록 — Discard 뒤에도 회수까지 남는다).
    {
        platform::LockGuard lock(gate_);
        uint32 offset = 0;
        for (usize position = 0; position < count; ++position) {
            const Slot& slot = *FindSlot(handles[position]);
            Entry* entry = ::new (hold.entries_ + position) Entry();
            entry->handle = handles[position];
            entry->outer = ColdOf(slot).outer;
            entry->order = static_cast<uint32>(position);
            if (const NameRecord* record = ColdOf(slot).name) {
                entry->keyed = true;
                entry->keyHash = record->keyHash;
                entry->keyOffset = offset;
                entry->keyBytes = record->keyBytes;
                platform::MemoryCopy(keys + offset, record->Key().Data(), record->keyBytes);
                offset += record->keyBytes;
                ++hold.keyedCount_;
            }
        }
    }

    // (3) 열쇠 있는 항목을 해시 순으로 앞에 모으고 열쇠 없는 항목은 등록 순서대로 뒤에 둔다(잠금
    // 밖 — Registry 상태를 읽지 않는다). 같은 (Outer, 열쇠) 둘은 되살릴 슬롯을 정할 수 없어
    // 거부한다.
    algo::Sort(Span<Entry>(hold.entries_, count),
               [](const Entry& left, const Entry& right) noexcept {
                   if (left.keyed != right.keyed) {
                       return left.keyed;
                   }

                   return left.keyed ? left.keyHash < right.keyHash : left.order < right.order;
               });
    for (uint32 position = 0; position < hold.keyedCount_; ++position) {
        const Entry& entry = hold.entries_[position];
        for (uint32 next = position + 1;
             next < hold.keyedCount_ && hold.entries_[next].keyHash == entry.keyHash; ++next) {
            const Entry& other = hold.entries_[next];
            if (other.outer == entry.outer &&
                StringView(keys + other.keyOffset, other.keyBytes) ==
                    StringView(keys + entry.keyOffset, entry.keyBytes)) {
                ReleaseRegistryMemory(allocator_, hold.block_);
                hold.block_ = nullptr;
                hold.count_ = 0;
                return Result<ObjectSlotHold>::Failure(
                    EndProcessing(Result<void>::Failure(ErrorCode::InvalidArgument)).Error());
            }
        }
    }

    // (4) 등록 bit를 켠다. 이미 켜진 슬롯은 같은 호출 안의 중복 handle이다 — 켠 것을 되돌린다.
    {
        platform::LockGuard lock(gate_);
        processing_ = false;
        for (uint32 position = 0; position < hold.count_; ++position) {
            Slot& slot = *FindSlot(hold.entries_[position].handle);
            if (slot.held) {
                for (uint32 undo = 0; undo < position; ++undo) {
                    FindSlot(hold.entries_[undo].handle)->held = false;
                }

                ReleaseRegistryMemory(allocator_, hold.block_);
                hold.block_ = nullptr;
                hold.count_ = 0;
                return Result<ObjectSlotHold>::Failure(ErrorCode::InvalidArgument);
            }

            slot.held = true;
        }

        hold.registry_ = this;
        ++liveHolds_;
    }

    return Result<ObjectSlotHold>::Success(Move(hold));
}

void ObjectRegistry::ReleaseHold(ObjectSlotHold& hold) noexcept {
    if (platform::CurrentThreadId() != ownerThread_) {
        platform::Fatal("ObjectSlotHold released off the registry owner thread");
    }

    {
        platform::LockGuard lock(gate_);
        for (uint32 position = 0; position < hold.count_; ++position) {
            // 등록한 슬롯은 붙잡혀 있거나 되살아 있어 generation이 그대로다.
            Slot* slot = FindSlot(hold.entries_[position].handle);
            if (slot == nullptr || !slot->held) {
                platform::Fatal("ObjectSlotHold entry lost its registered slot");
            }

            slot->held = false;
            if (slot->state == SlotState::Held) {
                RecycleSlotLocked(*slot);
            }
        }

        --liveHolds_;
    }

    ReleaseRegistryMemory(allocator_, hold.block_);
    hold.registry_ = nullptr;
    hold.block_ = nullptr;
    hold.entries_ = nullptr;
    hold.keys_ = nullptr;
    hold.count_ = 0;
    hold.keyedCount_ = 0;
}

} // namespace rocks
