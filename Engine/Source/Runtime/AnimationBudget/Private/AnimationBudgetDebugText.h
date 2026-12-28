#pragma once

#include "AnimationBudgetEntry.h"

#include <AnimationBudget/AnimationBudgetStats.h>
#include <Base/Compiler.h>
#include <Core/Text/StringBuilder.h>
#include <World/Debug/DebugTextSource.h>

namespace rocks {

class AnimationBudgetSubsystem;
class World;

// 묶음 하나의 글이다. 예: "0.85 1/4 I Lo 0.050ms"는 중요도, 간격, 보간, 줄인 일, 마지막 비용이다.
ROCKS_ANIMATIONBUDGET_API void AppendBudgetEntryText(const AnimationBudgetEntry& entry,
                                                     StringBuilderBase& out) noexcept;

// 화면 위에 쌓을 요약 줄을 out에 넣는다. budgetMs보다 오래 걸린 프레임은 빨갛다.
ROCKS_ANIMATIONBUDGET_API void AddBudgetSummary(const AnimationBudgetStats& stats, float budgetMs,
                                                DebugTextBatch& out) noexcept;

// animation_budget.debug_draw가 켜져 있으면 배분의 결과를 화면에 적는 공급자다
// (Docs/Design/AnimationBudget 4장). 배분기가 지닌다. World가 멈춰도 마지막 결과가 보인다.
class AnimationBudgetDebugText final : public DebugTextSource {
public:
    AnimationBudgetDebugText(World& world, AnimationBudgetSubsystem& budget) noexcept
        : world_(world), budget_(budget) {
    }

    AnimationBudgetDebugText(const AnimationBudgetDebugText&) = delete;
    AnimationBudgetDebugText& operator=(const AnimationBudgetDebugText&) = delete;

    // World의 공급자 목록에 든다. 글자를 그리지 않는 World에서는 아무 일도 하지 않는다.
    void Attach() noexcept;

    // World의 공급자 목록에서 빠진다. World가 Subsystem을 정리하기 전에 부른다.
    void Detach() noexcept;

    void DrawDebugText(const DebugDrawView& view, DebugTextBatch& out) noexcept override;

private:
    World& world_;
    AnimationBudgetSubsystem& budget_;
    bool isAttached_ = false;
};

} // namespace rocks
