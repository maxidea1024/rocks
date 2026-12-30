#pragma once

#include "AnimationBudgetEntry.h"
#include "AnimationBudgetForce.h"

#include <AnimationBudget/AnimationBudgetParameters.h>
#include <AnimationBudget/AnimationBudgetStats.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks {

// 이번 프레임에 어느 묶음이 pose를 계산할지 정한다(Docs/Design/AnimationBudget 2장). World를
// 모른다. 같은 차례로 같은 입력을 주면 결과가 같다. 한 스레드에서만 부른다.
//
//   if (auto reserved = planner.Reserve(entries.Size()); !reserved) { ... }
//   const AnimationBudgetStats stats =
//       planner.Plan(entries.View(), {parameters.Clamped(), deltaSeconds, externalMs, frame});
//   // entries[i].evaluatesPose, entries[i].blend, entries[i].reducedWork를 쓴다.
class ROCKS_ANIMATIONBUDGET_API AnimationBudgetPlanner {
public:
    // 배분 한 번의 입력이다. parameters는 Clamped()를 거친 것이어야 한다.
    struct Frame {
        AnimationBudgetParameters parameters;
        float deltaSeconds = 0.0f;
        // 배분기 밖에서 쓴 애니메이션 시간이다(ms). 예산에서 뺀다.
        float externalMs = 0.0f;
        uint64 index = 0;
        // 켜져 있으면 정한 간격과 줄인 일 대신 이 값을 쓴다.
        AnimationBudgetForce force = {};
    };

    explicit AnimationBudgetPlanner(Allocator& allocator) noexcept
        : order_(allocator), scratch_(allocator) {
    }

    // 묶음 count개까지 할당 없이 배분하게 한다. 오류: OutOfMemory(있던 자리는 그대로다).
    Result<void> Reserve(size_t count) noexcept;

    // 배분한다. 할당하지 않는다. entries의 수는 Reserve한 수를 넘지 않아야 한다.
    AnimationBudgetStats Plan(Span<AnimationBudgetEntry> entries, const Frame& frame) noexcept;

    // 부드럽게 한 평균과 압박을 처음으로 되돌린다. 예산을 껐다 켤 때 쓴다.
    void Reset() noexcept;

private:
    // 배분에 넣을 것을 골라 order_의 앞 planned_개에 중요한 차례로 놓는다.
    void Collect(Span<AnimationBudgetEntry> entries, const Frame& frame) noexcept;

    // 묶음마다 원하는 간격을 정한다(2.2절의 식).
    void Distribute(Span<AnimationBudgetEntry> entries, const Frame& frame,
                    AnimationBudgetStats& stats) noexcept;

    // 이번 프레임에 계산할지와 보간 비율을 정한다.
    void Schedule(Span<AnimationBudgetEntry> entries, const Frame& frame) noexcept;

    // frame.force가 정한 간격을 원하는 간격으로 한다. 바로 바뀐다.
    void ForceRates(Span<AnimationBudgetEntry> entries, const AnimationBudgetForce& force) noexcept;

    // 억지로 정한 값을 끈 첫 프레임에 정한 간격으로 바로 돌아가고, 줄인 일을 모두 되돌린다.
    void EndForcing(Span<AnimationBudgetEntry> entries) noexcept;

    // 일을 줄이거나 되돌린다.
    void UpdateReducedWork(Span<AnimationBudgetEntry> entries, const Frame& frame) noexcept;

    // 매 프레임 묶음의 앞 절반에 든 것을 압박과 상관없이 되돌린다. 되돌린 수를 준다.
    uint32 RestoreImportantWork(Span<AnimationBudgetEntry> entries, uint32 limit) noexcept;

    // 화면에 있는 것부터, 그 안에서 중요한 차례로 limit개까지 되돌린다. 화면 밖 후보는 두고 간다.
    uint32 RestoreWork(Span<AnimationBudgetEntry> entries, uint32 limit,
                       bool onlyEmergency) noexcept;
    uint32 RestoreWorkOf(Span<AnimationBudgetEntry> entries, AnimationBudgetPresence presence,
                         uint32 limit, bool onlyEmergency) noexcept;

    // 압박이 aggressivePressure를 넘은 정도다(0–1).
    float PressureAlpha(const AnimationBudgetParameters& parameters) const noexcept;

    Array<uint32> order_;
    Array<uint32> scratch_;
    uint32 planned_ = 0;
    // 매 프레임 계산하기로 한 것의 끝이다(order_의 자리).
    uint32 fullEnd_ = 0;
    // 음수면 아직 정하지 않았다(첫 배분이 initialWorkUnitMs로 시작한다).
    float workUnitMs_ = -1.0f;
    // 압박을 시간에 걸쳐 부드럽게 한 값과 이번 프레임의 값이다.
    float pressure_ = 0.0f;
    float framePressure_ = 0.0f;
    bool isEmergency_ = false;
    // 앞 프레임에 간격을 억지로 정했다.
    bool wasForced_ = false;
    int32 reducedWorkWait_ = 0;
};

} // namespace rocks
