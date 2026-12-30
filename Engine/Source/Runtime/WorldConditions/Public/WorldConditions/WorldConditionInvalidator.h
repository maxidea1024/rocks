#pragma once

#include <Base/Types.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>

namespace rocks {

class WorldConditionContext;
class WorldConditionStateMemory;

// 조건 하나의 캐시를 지우는 손잡이다(UE FWorldConditionResultInvalidationHandle —
// Docs/Design/SmartObject 2.6절). 조건이 활성화할 때 받아 event 구독에 넘긴다. 식의 상태를 약하게
// 가리키므로 상태가 없어진 뒤에 불러도 안전하다.
//
// 사용 예(event를 받는 함수에서):
//   invalidator.Invalidate();   // 다음 평가가 이 조건을 다시 묻는다
//
// 스레드: 식을 평가하는 스레드다.
class ROCKS_WORLDCONDITIONS_API WorldConditionInvalidator {
public:
    // 아무것도 가리키지 않는다.
    WorldConditionInvalidator() noexcept = default;

    // 상태가 살아 있으면 그 조건과 식 전체의 캐시를 지우고 참이다. 없어졌으면 Warning 뒤 거짓이다:
    // 조건이 Deactivate에서 구독을 풀지 않았다는 뜻이다. 빈 손잡이는 로그 없이 거짓이다.
    bool Invalidate() const noexcept;

    // 가리키는 상태가 살아 있는지다.
    bool IsValid() const noexcept;

private:
    friend class WorldConditionContext;

    WorldConditionInvalidator(WeakPtr<WorldConditionStateMemory> memory, uint8 index) noexcept
        : memory_(Move(memory)), index_(index), bound_(true) {
    }

    WeakPtr<WorldConditionStateMemory> memory_;
    uint8 index_ = 0;
    bool bound_ = false;
};

} // namespace rocks
