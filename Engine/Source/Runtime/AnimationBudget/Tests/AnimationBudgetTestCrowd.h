#pragma once

#include "../Private/AnimationBudgetPlanner.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>

namespace rocks::animation_budget_test {

// 배분기에 넣을 컴포넌트들과 프레임 번호를 지닌 시험용 무리다. 엔진의 하위 시스템이 하는 일을
// 대신한다.
class Crowd {
public:
    Crowd() noexcept;

    // 화면에 있는 컴포넌트를 더하고 번호를 돌려준다. 비용은 costMs로 잰 것으로 둔다.
    uint32 Add(float significance, float costMs = 0.1f) noexcept;

    // count개를 중요도가 1씩 줄게 더한다.
    void AddMany(uint32 count, float costMs = 0.1f) noexcept;

    // 한 프레임을 진행한다.
    const AnimationBudgetStats& Step(uint32 frames = 1) noexcept;

    AnimationBudgetEntry& operator[](uint32 index) noexcept {
        return entries[index];
    }

    SystemAllocator allocator;
    Array<AnimationBudgetEntry> entries;
    AnimationBudgetParameters parameters;
    AnimationBudgetPlanner planner;
    AnimationBudgetStats stats;
    float deltaSeconds = 1.0f / 60.0f;
    float externalMs = 0.0f;
    uint64 frame = 100;
    AnimationBudgetForce force;
};

} // namespace rocks::animation_budget_test
