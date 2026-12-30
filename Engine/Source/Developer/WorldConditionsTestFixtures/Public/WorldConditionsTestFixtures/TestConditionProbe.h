#pragma once

#include <Base/Types.h>
#include <Core/Text/String.h>
#include <WorldConditions/WorldConditionInvalidator.h>

namespace rocks {

class WorldConditionContext;

namespace world_condition_fixture {

// 시험 조건의 콜백 종류다.
enum class TestConditionCall : uint8 {
    Activate,
    Evaluate,
    Deactivate
};

// 시험 조건 하나의 답과 불린 기록이다. 시험이 가지고 실행 조건이 가리킨다. 만든 뒤에도 값을 바꿀 수
// 있다.
struct TestConditionProbe {
    explicit TestConditionProbe(Allocator& allocator) noexcept : seenText(allocator) {
    }

    // 콜백에 쓰는 값이다.
    bool answer = true;
    bool canBeCached = false;
    bool activates = true;
    // Evaluate 안에서 자기 캐시를 지운다.
    bool invalidateWhileEvaluating = false;
    // 콜백마다 끝에서 부른다. 시험이 콜백 안에서 할 일을 정한다. hookData는 그 시험의 값이다.
    void (*hook)(TestConditionProbe& probe, TestConditionCall call,
                 WorldConditionContext& context) noexcept = nullptr;
    void* hookData = nullptr;

    // 같은 순번표를 쓰는 조건들이 불린 순서를 activatedAt·deactivatedAt에 적는다.
    uint32* sequence = nullptr;
    uint32 activatedAt = 0;
    uint32 deactivatedAt = 0;
    uint32 activations = 0;
    uint32 evaluations = 0;
    uint32 deactivations = 0;
    int32 liveStates = 0;
    bool statesAligned = true;
    WorldConditionInvalidator invalidator;
    String seenText;
};

} // namespace world_condition_fixture
} // namespace rocks
