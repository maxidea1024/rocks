#include "OidnFilterPool.h"

#include <Core/Math/MathUtility.h>

namespace rocks::ignis {

namespace OidnFilterPool_cpp {

// 필터마다 따로 두는 가중치의 메모리다. 작업 메모리와 달리 남겨 둔 필터 수만큼 든다.
constexpr uint64 WeightBytesPerFilter = uint64{4} << 20;
constexpr uint64 RetainedBytes = WeightBytesPerFilter * OidnFilterSet::MaxFilters;

} // namespace OidnFilterPool_cpp

OidnFilterPool::~OidnFilterPool() {
    budget_.Release(reserved_);
}

ErrorCode OidnFilterPool::AddSet() noexcept {
    auto made = UniquePtr<OidnFilterSet>::TryMake(allocator_);
    if (!made) {
        return made.Error();
    }

    if (const ErrorCode error = made.Value()->Open(); error != ErrorCode::None) {
        return error;
    }

    return sets_.TryPushBack(static_cast<UniquePtr<OidnFilterSet>&&>(made.Value()))
               ? ErrorCode::None
               : ErrorCode::OutOfMemory;
}

void OidnFilterPool::Shrink(usize count) noexcept {
    while (sets_.Size() > count) {
        (void)sets_.TryPopBack();
    }
}

ErrorCode OidnFilterPool::Reserve(uint64 bytes) noexcept {
    if (bytes > reserved_ && !budget_.TryReserve(bytes - reserved_)) {
        return ErrorCode::OutOfMemory;
    }

    if (bytes < reserved_) {
        budget_.Release(reserved_ - bytes);
    }

    reserved_ = bytes;
    return ErrorCode::None;
}

ErrorCode OidnFilterPool::Measure(const Demand& demand, uint64& bytes) noexcept {
    if (sets_.IsEmpty()) {
        if (const ErrorCode error = AddSet(); error != ErrorCode::None) {
            return error;
        }
    }

    return sets_[0]->Measure(demand.image.width, demand.image.height, bytes);
}

uint32 OidnFilterPool::CountWithinBudget(const Demand& demand, uint64 imageBytes,
                                         uint64& needed) const noexcept {
    const uint64 used = budget_.UsedBytes() - reserved_ + demand.fixedBytes;
    const uint64 available = budget_.LimitBytes() - math::Min(used, budget_.LimitBytes());
    uint32 count = 0;
    needed = 0;
    while (count < demand.parallel) {
        // 전에 더 큰 그림을 거른 묶음은 그때의 작업 메모리를 그대로 가지고 있다.
        const uint64 peak = count < sets_.Size() ? sets_[count]->PeakBytes() : 0;
        const uint64 next =
            needed + math::Max(peak, imageBytes) + OidnFilterPool_cpp::RetainedBytes;
        if (next + demand.bytesPerImage * (count + 1) > available) {
            break;
        }

        needed = next;
        ++count;
    }

    return count;
}

bool OidnFilterPool::HasLargerThan(uint64 imageBytes) const noexcept {
    for (const UniquePtr<OidnFilterSet>& set : sets_) {
        if (set->PeakBytes() > imageBytes) {
            return true;
        }
    }

    return false;
}

ErrorCode OidnFilterPool::PrepareBatch(const Demand& demand) noexcept {
    uint64 imageBytes = 0;
    if (const ErrorCode error = Measure(demand, imageBytes); error != ErrorCode::None) {
        return error;
    }

    uint64 needed = 0;
    uint32 count = CountWithinBudget(demand, imageBytes, needed);
    if (count < demand.parallel && HasLargerThan(imageBytes)) {
        // 큰 그림이 남긴 메모리가 자리를 차지하므로 모두 버리고 다시 센다.
        Shrink(0);
        if (const ErrorCode error = Reserve(0); error != ErrorCode::None) {
            return error;
        }

        if (const ErrorCode error = Measure(demand, imageBytes); error != ErrorCode::None) {
            return error;
        }

        count = CountWithinBudget(demand, imageBytes, needed);
    }

    if (count == 0) {
        // 얼마가 모자랐는지 상한에 남긴다.
        const uint64 one = imageBytes + OidnFilterPool_cpp::RetainedBytes + demand.fixedBytes +
                           demand.bytesPerImage;
        if (budget_.TryReserve(one)) {
            budget_.Release(one);
        }

        return ErrorCode::OutOfMemory;
    }

    Shrink(count);
    if (const ErrorCode error = Reserve(needed); error != ErrorCode::None) {
        return error;
    }

    while (sets_.Size() < count) {
        if (const ErrorCode error = AddSet(); error != ErrorCode::None) {
            return error;
        }
    }

    platform::LockGuard lock(mutex_);
    idle_.Clear();
    if (!idle_.TryReserve(sets_.Size())) {
        return ErrorCode::OutOfMemory;
    }

    for (const UniquePtr<OidnFilterSet>& set : sets_) {
        (void)idle_.TryPushBack(set.Get());
    }

    return ErrorCode::None;
}

void OidnFilterPool::Release() noexcept {
    {
        platform::LockGuard lock(mutex_);
        idle_.Clear();
    }

    Shrink(0);
    // 줄이는 것이라 실패하지 않는다.
    (void)Reserve(0);
}

OidnFilterSet& OidnFilterPool::Lend() noexcept {
    platform::LockGuard lock(mutex_);
    while (idle_.IsEmpty()) {
        (void)returned_.Wait(mutex_);
    }

    OidnFilterSet* const set = idle_[idle_.Size() - 1];
    (void)idle_.TryPopBack();
    return *set;
}

void OidnFilterPool::Return(OidnFilterSet& set) noexcept {
    {
        platform::LockGuard lock(mutex_);
        // PrepareBatch가 자리를 미리 잡았으므로 실패하지 않는다.
        (void)idle_.TryPushBack(&set);
    }

    returned_.NotifyOne();
}

} // namespace rocks::ignis
