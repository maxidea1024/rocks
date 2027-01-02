#include <Renderer/InstanceRunBatcher.h>

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Shared/InstanceRunLayout.h>

namespace rocks::render {

namespace layout = instance_run_layout;

static_assert(sizeof(InstanceRun) == layout::InstanceRunWords * sizeof(uint32));
static_assert(InstanceRun::BatchSize == layout::InstanceRunBatchSize);
static_assert(InstanceRun::CountBits == layout::InstanceRunCountBits &&
              InstanceRun::CountMask == layout::InstanceRunCountMask);
static_assert(InstanceRun::PrefixBits == layout::InstanceRunPrefixBits &&
              InstanceRun::PrefixMask == layout::InstanceRunPrefixMask);

void InstanceRunBatcher::Clear() noexcept {
    runs_.Clear();
    batches_.Clear();
    firstRun_ = 0;
    filled_ = 0;
}

Result<void> InstanceRunBatcher::CloseBatch() noexcept {
    const uint32 count = static_cast<uint32>(runs_.Size()) - firstRun_;
    auto pushed = batches_.TryPushBack(firstRun_ << InstanceRun::CountBits | count);
    firstRun_ = static_cast<uint32>(runs_.Size());
    filled_ = 0;
    return pushed;
}

Result<void> InstanceRunBatcher::Add(uint32 firstRow, uint32 count, uint32 payload,
                                     uint32 mask) noexcept {
    if (count == 0) {
        return Result<void>::Success();
    }

    if (firstRow > InstanceRun::MaxRow || count - 1 > InstanceRun::MaxRow - firstRow ||
        payload > InstanceRun::MaxPayload) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    while (count != 0) {
        if (runs_.Size() >= maxRuns_) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        const uint32 taken = math::Min(count, InstanceRun::BatchSize - filled_);
        if (auto pushed =
                runs_.TryPushBack(InstanceRun{firstRow << InstanceRun::CountBits | taken,
                                              payload << InstanceRun::PrefixBits | filled_, mask});
            !pushed) {
            return pushed;
        }

        filled_ += taken;
        firstRow += taken;
        count -= taken;
        if (filled_ == InstanceRun::BatchSize) {
            if (auto closed = CloseBatch(); !closed) {
                return closed;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> InstanceRunBatcher::AddSlots(uint32 firstRow, uint64 slots, uint32 payload,
                                          uint32 mask) noexcept {
    using platform::PlatformMath;
    while (slots != 0) {
        const uint32 first = static_cast<uint32>(PlatformMath::CountTrailingZeros64(slots));
        const uint64 rest = ~(slots >> first);
        // 끝까지 이어지면 rest의 아래 (64 - first)개가 모두 0이다.
        const uint32 count =
            rest == 0 ? 64u : static_cast<uint32>(PlatformMath::CountTrailingZeros64(rest));
        if (auto added = Add(firstRow + first, count, payload, mask); !added) {
            return added;
        }

        slots = first + count >= 64u ? 0 : slots >> (first + count) << (first + count);
    }

    return Result<void>::Success();
}

Result<void> InstanceRunBatcher::Finish() noexcept {
    return filled_ != 0 ? CloseBatch() : Result<void>::Success();
}

} // namespace rocks::render
