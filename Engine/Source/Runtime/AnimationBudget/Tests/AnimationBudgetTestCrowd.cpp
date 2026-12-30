#include "AnimationBudgetTestCrowd.h"

namespace rocks::animation_budget_test {

Crowd::Crowd() noexcept : entries(allocator), planner(allocator) {
}

uint32 Crowd::Add(float significance, float costMs) noexcept {
    AnimationBudgetEntry entry;
    entry.priority.significance = significance;
    entry.presence = AnimationBudgetPresence::OnScreen;
    entry.costMs = costMs;
    entry.isMeasured = true;
    entry.frameOffset = static_cast<uint32>(entries.Size());
    CHECK(entries.TryPushBack(entry).IsOk());
    return static_cast<uint32>(entries.Size() - 1);
}

void Crowd::AddMany(uint32 count, float costMs) noexcept {
    for (uint32 index = 0; index < count; ++index) {
        Add(static_cast<float>(count - index), costMs);
    }
}

const AnimationBudgetStats& Crowd::Step(uint32 frames) noexcept {
    CHECK(planner.Reserve(entries.Size()).IsOk());
    for (uint32 index = 0; index < frames; ++index) {
        stats = planner.Plan(entries.View(), {parameters, deltaSeconds, externalMs, frame, force});
        ++frame;
    }

    return stats;
}

} // namespace rocks::animation_budget_test
