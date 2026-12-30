#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Gameplay/Ai/AiRequestPriority.h>

namespace rocks {

// AI 자원(판단·이동)의 우선순위별 잠금이다(UE FAIResourceLock — Docs/Design/AiRuntime 6.5절).
// 우선순위마다 bit 하나를 둔다. 수 세기를 켜면 같은 우선순위를 여러 번 잠글 수 있고, 같은 수만큼
// 풀어야 bit가 꺼진다. 할당이 없다.
//
// 사용 예:
//   AiResourceLock lock;
//   lock.SetLock(AiRequestPriority::Logic);
//   if (!lock.IsAvailableFor(AiRequestPriority::SoftScript)) { /* 낮은 요청은 기다린다 */ }
//   lock.ClearLock(AiRequestPriority::Logic);
//
// 스레드: 값 형식이다. 같은 값을 여러 스레드가 동시에 바꾸지 않는다.
class ROCKS_GAMEPLAY_API AiResourceLock {
public:
    // 수 세기 한 칸의 상한이다(넘기는 잠금은 계약 위반 — Error 로그 뒤 수를 늘리지 않는다).
    static constexpr uint8 MaxLockCount = 255;

    // priority로 잠근다(UE SetLock). 수 세기면 그 우선순위 수를 하나 늘린다.
    void SetLock(AiRequestPriority priority) noexcept;

    // priority 잠금을 푼다(UE ClearLock). 수 세기면 수를 하나 줄이고 0이 되면 bit를 끈다. 수가
    // 이미 0이면 Error 로그 뒤 무동작이다(UE ensure).
    void ClearLock(AiRequestPriority priority) noexcept;

    // 수 세기를 켜거나 끈다(UE SetUseResourceLockCount). 모든 잠금을 푼다.
    void SetUseResourceLockCount(bool useCount) noexcept;

    // 모든 잠금을 푼다(UE ForceClearAllLocks).
    void ForceClearAllLocks() noexcept;

    bool IsLocked() const noexcept {
        return locks_ != 0;
    }

    bool IsLockedBy(AiRequestPriority priority) const noexcept {
        return (locks_ & Bit(priority)) != 0;
    }

    // priority로 이 자원을 쓸 수 있는지다(UE IsAvailableFor): priority 이상 우선순위의 잠금이
    // 없을 때 참이다. 같은 우선순위로 잠겨 있어도 거짓이다.
    bool IsAvailableFor(AiRequestPriority priority) const noexcept;

    // 수 세기를 쓰는지다.
    bool UsesResourceLockCount() const noexcept {
        return useCount_;
    }

    // 잠긴 우선순위 이름을 ", "로 이어 out 끝에 붙인다(UE GetLockPriorityName — 끝에 ", "를 붙이지
    // 않는다). 잠금이 없으면 아무것도 붙이지 않는다. 오류: 할당 실패.
    Result<void> DescribeLockPriorities(String& out) const noexcept;

    bool operator==(const AiResourceLock& other) const noexcept {
        return locks_ == other.locks_;
    }

private:
    static constexpr uint16 Bit(AiRequestPriority priority) noexcept {
        return static_cast<uint16>(1u << static_cast<uint32>(priority));
    }

    uint8 counts_[AiRequestPriorityCount] = {};
    uint16 locks_ = 0;
    bool useCount_ = false;
};

} // namespace rocks
