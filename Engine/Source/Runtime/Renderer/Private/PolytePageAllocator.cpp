#include <Renderer/PolytePageAllocator.h>

#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Shared/PolyteLayout.h>

namespace rocks::render {

namespace {

constexpr uint32 PolyteUnitsPerSlot = polyte_layout::PolyteStreamingPageUnits;
constexpr uint8 PolyteEmptySlot = 0;
constexpr uint8 PolyteFullRootSlot = (1u << PolyteUnitsPerSlot) - 1u;
constexpr uint8 PolyteStreamingSlot = 1u << PolyteUnitsPerSlot;

} // namespace

PolytePageAllocator::PolytePageAllocator(Allocator& allocator) noexcept : slots_(allocator) {
}

void PolytePageAllocator::SetCapacity(uint32 slots, uint32 streamingSlots) noexcept {
    capacity_ = slots;
    streamingCapacity_ = math::Min(slots, streamingSlots);
}

uint32 PolytePageAllocator::StreamingRoom() const noexcept {
    const uint32 rootSlots = usedSlots_ - streamingPages_;
    return math::Min(streamingCapacity_, capacity_ > rootSlots ? capacity_ - rootSlots : 0);
}

uint32 PolytePageAllocator::FreeStreamingPages() const noexcept {
    const uint32 slots = capacity_ > usedSlots_ ? capacity_ - usedSlots_ : 0;
    const uint32 pages =
        streamingCapacity_ > streamingPages_ ? streamingCapacity_ - streamingPages_ : 0;
    return math::Min(slots, pages);
}

Result<uint32> PolytePageAllocator::TakeEmptySlot() noexcept {
    if (usedSlots_ >= capacity_) {
        return Result<uint32>::Failure(ErrorCode::CapacityExceeded);
    }

    uint32 slot = firstEmpty_;
    while (slot < slots_.Size() && slots_[slot] != PolyteEmptySlot) {
        ++slot;
    }

    if (slot == slots_.Size()) {
        if (auto grown = slots_.TryPushBack(PolyteEmptySlot); !grown) {
            return Result<uint32>::Failure(grown.Error());
        }
    }

    firstEmpty_ = slot + 1;
    ++usedSlots_;
    return Result<uint32>::Success(slot);
}

Result<uint32> PolytePageAllocator::AllocateRoot() noexcept {
    uint32 slot = firstPartial_;
    while (slot < slots_.Size() &&
           (slots_[slot] == PolyteEmptySlot || slots_[slot] >= PolyteFullRootSlot)) {
        ++slot;
    }

    if (slot == slots_.Size()) {
        auto taken = TakeEmptySlot();
        if (!taken) {
            firstPartial_ = slot;
            return taken;
        }

        slot = taken.Value();
    }

    // 새 칸은 앞쪽에 있을 수 있다. 그보다 앞에는 자리가 남은 루트 칸이 없다.
    firstPartial_ = slot;
    uint32 unit = 0;
    while ((slots_[slot] & (1u << unit)) != 0) {
        ++unit;
    }

    slots_[slot] = static_cast<uint8>(slots_[slot] | (1u << unit));
    ++rootPages_;
    return Result<uint32>::Success(slot * PolyteUnitsPerSlot + unit);
}

Result<uint32> PolytePageAllocator::AllocateStreaming() noexcept {
    if (streamingPages_ >= streamingCapacity_) {
        return Result<uint32>::Failure(ErrorCode::CapacityExceeded);
    }

    auto slot = TakeEmptySlot();
    if (!slot) {
        return slot;
    }

    slots_[slot.Value()] = PolyteStreamingSlot;
    ++streamingPages_;
    return Result<uint32>::Success(slot.Value() * PolyteUnitsPerSlot);
}

void PolytePageAllocator::Free(uint32 unit) noexcept {
    const uint32 slot = unit / PolyteUnitsPerSlot;
    if (slots_[slot] == PolyteStreamingSlot) {
        slots_[slot] = PolyteEmptySlot;
        --streamingPages_;
    } else {
        slots_[slot] = static_cast<uint8>(slots_[slot] & ~(1u << (unit % PolyteUnitsPerSlot)));
        --rootPages_;
        firstPartial_ = math::Min(firstPartial_, slot);
    }

    if (slots_[slot] != PolyteEmptySlot) {
        return;
    }

    --usedSlots_;
    firstEmpty_ = math::Min(firstEmpty_, slot);
    while (!slots_.IsEmpty() && slots_.Last() == PolyteEmptySlot) {
        (void)slots_.TryPopBack();
    }

    firstEmpty_ = math::Min(firstEmpty_, SlotCount());
    firstPartial_ = math::Min(firstPartial_, SlotCount());
}

} // namespace rocks::render
