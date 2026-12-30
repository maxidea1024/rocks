#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 경로 추종 이동 요청 id다(UE FAIRequestID — Docs/Design/EngineRuntime 39.4절 ERD128). 경로 추종
// 컴포넌트마다 1부터 센다. Current(0)는 "지금 요청"을 뜻하는 와일드카드(UE AnyRequest·
// CurrentRequest), Invalid(최댓값)는 요청 없음이다. 기본값은 Invalid다.
//
// 사용 예:
//   const AiRequestId id = pathFollowing.CurrentRequestId();
//   pathFollowing.AbortMove(self, PathFollowingResultFlags::UserAbort, id);
ROCKS_STRUCT()
struct AiRequestId {
    ROCKS_GENERATED_BODY()

    static constexpr uint32 CurrentValue = 0;
    static constexpr uint32 InvalidValue = NumericLimits<uint32>::Max();

    static constexpr AiRequestId Current() noexcept {
        AiRequestId id;
        id.value = CurrentValue;
        return id;
    }

    static constexpr AiRequestId Invalid() noexcept {
        return AiRequestId();
    }

    static constexpr AiRequestId FromValue(uint32 raw) noexcept {
        AiRequestId id;
        id.value = raw;
        return id;
    }

    // Invalid가 아닌지다(UE IsValid — Current도 유효).
    constexpr bool IsValid() const noexcept {
        return value != InvalidValue;
    }

    // 어느 쪽이 Current이거나 값이 같은지다(UE IsEquivalent).
    constexpr bool IsEquivalent(AiRequestId other) const noexcept {
        return value == CurrentValue || other.value == CurrentValue || value == other.value;
    }

    constexpr bool operator==(const AiRequestId& other) const noexcept {
        return value == other.value;
    }

    constexpr bool operator!=(const AiRequestId& other) const noexcept {
        return value != other.value;
    }

    ROCKS_PROPERTY(ReadOnly, Name = "value", Help = "Request id value.")
    uint32 value = InvalidValue;
};

} // namespace rocks
