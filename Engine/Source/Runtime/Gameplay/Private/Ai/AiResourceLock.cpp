#include <Core/Diagnostics/Log.h>
#include <Gameplay/Ai/AiResourceLock.h>
#include <Gameplay/GameplayTypes.h>

namespace rocks {

namespace {

// 설명에 쓰는 우선순위 이름이다(AiRequestPriority 순서 — UE 열거 이름).
constexpr StringView AiRequestPriorityNames[AiRequestPriorityCount] = {
    "SoftScript", "Logic", "HardScript", "Reaction", "Ultimate"};

constexpr StringView AiResourceLockSeparator = ", ";

} // namespace

void AiResourceLock::SetLock(AiRequestPriority priority) noexcept {
    if (useCount_) {
        uint8& count = counts_[static_cast<uint32>(priority)];
        if (count == MaxLockCount) {
            Log::Error(LogGameplay, "AI resource lock count for {Priority} is already at {Limit}",
                       AiRequestPriorityNames[static_cast<uint32>(priority)], MaxLockCount);
        } else {
            ++count;
        }
    }

    locks_ = static_cast<uint16>(locks_ | Bit(priority));
}

void AiResourceLock::ClearLock(AiRequestPriority priority) noexcept {
    if (!useCount_) {
        locks_ = static_cast<uint16>(locks_ & ~Bit(priority));
        return;
    }

    uint8& count = counts_[static_cast<uint32>(priority)];
    if (count == 0) {
        Log::Error(LogGameplay, "AI resource lock for {Priority} is cleared more often than set",
                   AiRequestPriorityNames[static_cast<uint32>(priority)]);
        return;
    }

    --count;
    if (count == 0) {
        locks_ = static_cast<uint16>(locks_ & ~Bit(priority));
    }
}

void AiResourceLock::SetUseResourceLockCount(bool useCount) noexcept {
    useCount_ = useCount;
    ForceClearAllLocks();
}

void AiResourceLock::ForceClearAllLocks() noexcept {
    locks_ = 0;
    for (uint8& count : counts_) {
        count = 0;
    }
}

bool AiResourceLock::IsAvailableFor(AiRequestPriority priority) const noexcept {
    for (uint32 level = static_cast<uint32>(priority); level < AiRequestPriorityCount; ++level) {
        if ((locks_ & (1u << level)) != 0) {
            return false;
        }
    }

    return true;
}

Result<void> AiResourceLock::DescribeLockPriorities(String& out) const noexcept {
    bool first = true;
    for (uint32 level = 0; level < AiRequestPriorityCount; ++level) {
        if ((locks_ & (1u << level)) == 0) {
            continue;
        }

        if (!first) {
            if (auto appended = out.TryAppend(AiResourceLockSeparator); !appended) {
                return appended;
            }
        }

        if (auto appended = out.TryAppend(AiRequestPriorityNames[level]); !appended) {
            return appended;
        }

        first = false;
    }

    return Result<void>::Success();
}

} // namespace rocks
