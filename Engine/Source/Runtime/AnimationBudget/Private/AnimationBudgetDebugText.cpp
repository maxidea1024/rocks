#include "AnimationBudgetDebugText.h"

#include "AnimationBudgetLog.h"
#include "AnimationBudgetSettings.h"
#include "AnimationBudgetState.h"

#include <AnimationBudget/AnimationBudgetSubsystem.h>
#include <AnimationBudget/BudgetedSkeletalMeshComponent.generated.h>
#include <AnimationBudget/BudgetedSkeletalMeshComponent.h>
#include <Core/Math/Color.h>
#include <World/Debug/DebugTextBatch.h>
#include <World/Debug/DebugTextSubsystem.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr usize BudgetTextBytes = 160;
constexpr Color PausedBudgetColor(128, 128, 128, 255);

// 매 프레임이면 초록, 보간하면 노랑, 건너뛰면 흰색, 계산하지 않으면 회색이다.
Color ColorOfBudgetEntry(const AnimationBudgetEntry& entry) noexcept {
    if (!entry.isPlanned) {
        return PausedBudgetColor;
    }

    if (entry.rate <= 1) {
        return Color::Green();
    }

    return entry.interpolates ? Color::Yellow() : Color::White();
}

} // namespace

void AppendBudgetEntryText(const AnimationBudgetEntry& entry, StringBuilderBase& out) noexcept {
    (void)out.AppendFormat("{:.2f} ", entry.priority.significance);
    if (entry.isPlanned) {
        (void)out.AppendFormat("1/{}", entry.rate);
    } else {
        (void)out.Append("paused");
    }

    if (entry.isPlanned && entry.interpolates) {
        (void)out.Append(" I");
    }

    if (entry.reducedWork) {
        (void)out.Append(" Lo");
    }

    if (entry.isMeasured) {
        (void)out.AppendFormat(" {:.3f}ms", entry.costMs);
    }
}

void AddBudgetSummary(const AnimationBudgetStats& stats, float budgetMs,
                      DebugTextBatch& out) noexcept {
    char buffer[BudgetTextBytes];
    FixedStringBuilder time(buffer);
    (void)time.AppendFormat("Animation budget: {:.3f} / {:.3f} ms, pressure {:.2f}", stats.spentMs,
                            budgetMs, stats.pressure);
    out.AddLine(time.View(), stats.spentMs > budgetMs ? Color::Red() : Color::White());

    FixedStringBuilder counts(buffer);
    (void)counts.AppendFormat("{} planned: {} every frame, {} interpolated, {} skipping; {} "
                              "evaluated, {} with reduced work",
                              stats.planned, stats.fullRate, stats.interpolated, stats.skipping,
                              stats.evaluated, stats.reducedWork);
    out.AddLine(counts.View());
    if (stats.isEmergency) {
        out.AddLine("Emergency: work is also reduced where it is not allowed", Color::Red());
    }
}

void AnimationBudgetDebugText::Attach() noexcept {
    auto* const texts = world_.GetSubsystem<DebugTextSubsystem>();
    if (ROCKS_DEBUG_DRAWING == 0 || texts == nullptr) {
        return;
    }

    const auto added = texts->AddSource(*this);
    isAttached_ = added.IsOk();
    if (!added) {
        Log::Warning(LogAnimationBudget,
                     "The animation budget will not be drawn with animation_budget.debug_draw: "
                     "{Error}",
                     ErrorCodeName(added.Error()));
    }
}

void AnimationBudgetDebugText::Detach() noexcept {
    if (!isAttached_) {
        return;
    }

    isAttached_ = false;
    if (auto* const texts = world_.GetSubsystem<DebugTextSubsystem>()) {
        (void)texts->RemoveSource(*this);
    }
}

void AnimationBudgetDebugText::DrawDebugText(const DebugDrawView& view,
                                             DebugTextBatch& out) noexcept {
    (void)view;
    if (!DrawsAnimationBudget()) {
        return;
    }

    if (!budget_.IsDistributing()) {
        out.AddLine("Animation budget: off", PausedBudgetColor);
        return;
    }

    AddBudgetSummary(budget_.Stats(), budget_.CurrentParameters().budgetMs, out);
    AnimationBudgetGroups& groups = budget_.state_->groups;
    for (uint32 slot = 0; slot < groups.SlotCount() && !out.IsFull(); ++slot) {
        // 묶음마다 이끄는 것 위에 한 번 적는다.
        const AnimationBudgetEntry* const entry = groups.EntryOf(slot);
        if (!groups.IsUsed(slot) || entry == nullptr || groups.Slot(slot).root != slot) {
            continue;
        }

        (void)world_.With<BudgetedSkeletalMeshComponent>(
            groups.Slot(slot).component, [&](BudgetedSkeletalMeshComponent& component) noexcept {
                const ComponentBounds& bounds = component.Bounds();
                char buffer[BudgetTextBytes];
                FixedStringBuilder text(buffer);
                AppendBudgetEntryText(*entry, text);
                out.AddLabel(bounds.origin + Vec3d(0.0, 0.0, bounds.boxExtent.z), text.View(),
                             ColorOfBudgetEntry(*entry), DebugTextAnchor::BottomCenter);
            });
    }
}

} // namespace rocks
