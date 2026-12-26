// leader pose로 이어진 컴포넌트를 묶음 하나로 모으는 규칙의 시험이다(Docs/Design/AnimationBudget
// 2.1절).
#include "../Private/AnimationBudgetEntry.h"
#include "AnimationBudgetTestCrowd.h"

using namespace rocks;
using namespace rocks::animation_budget_test;

namespace animation_budget_group_tests_file {

AnimationBudgetMember Member(float significance, float costMs) noexcept {
    AnimationBudgetMember member;
    member.priority.significance = significance;
    member.priority.prefersInterpolation = false;
    member.presence = AnimationBudgetPresence::OnScreen;
    member.costMs = costMs;
    member.isMeasured = true;
    return member;
}

} // namespace animation_budget_group_tests_file

using namespace animation_budget_group_tests_file;

TEST(AnimationBudgetGroup_OneMemberKeepsItsValues) {
    AnimationBudgetMember member = Member(-3.0f, 0.2f);
    member.priority.neverSkip = true;
    member.priority.updateOffScreen = true;
    member.priority.allowReducedWork = false;
    member.priority.prefersInterpolation = true;
    member.presence = AnimationBudgetPresence::OffScreen;
    member.canReduceWork = true;

    AnimationBudgetEntry entry;
    entry.poseRequested = false;
    entry.BeginGather();
    entry.Gather(member);
    CHECK(entry.priority == member.priority);
    CHECK(entry.presence == AnimationBudgetPresence::OffScreen);
    CHECK(entry.costMs == 0.2f && entry.isMeasured);
    CHECK(entry.canReduceWork && !entry.poseRequested);
}

TEST(AnimationBudgetGroup_TakesTheStrongestNeedOfItsMembers) {
    AnimationBudgetEntry entry;
    entry.poseRequested = false;
    entry.BeginGather();
    AnimationBudgetMember body = Member(1.0f, 0.10f);
    body.presence = AnimationBudgetPresence::Absent;
    entry.Gather(body);
    CHECK(!entry.priority.neverSkip && !entry.priority.prefersInterpolation);

    AnimationBudgetMember coat = Member(5.0f, 0.03f);
    coat.priority.prefersInterpolation = true;
    coat.poseRequested = true;
    entry.Gather(coat);

    AnimationBudgetMember hat = Member(2.0f, 100.0f);
    hat.priority.neverSkip = true;
    hat.presence = AnimationBudgetPresence::OffScreen;
    hat.isMeasured = false;
    entry.Gather(hat);

    CHECK(entry.priority.significance == 5.0f);
    CHECK(entry.priority.neverSkip && entry.priority.prefersInterpolation);
    CHECK(entry.presence == AnimationBudgetPresence::OnScreen);
    CHECK(entry.poseRequested);
    // 재지 않은 것의 비용은 더하지 않는다.
    CHECK(entry.isMeasured && entry.costMs == 0.10f + 0.03f);

    // 다시 모으면 지난 값이 남지 않는다. 아직 들어주지 못한 요청은 남는다.
    entry.rate = 7;
    entry.BeginGather();
    entry.Gather(Member(-2.0f, 0.01f));
    CHECK(entry.priority.significance == -2.0f && !entry.priority.neverSkip);
    CHECK(!entry.priority.prefersInterpolation && entry.costMs == 0.01f);
    CHECK(entry.poseRequested && entry.rate == 7);
}

TEST(AnimationBudgetGroup_OnlyListenersDecideReducedWork) {
    AnimationBudgetEntry entry;
    entry.BeginGather();
    AnimationBudgetMember silent = Member(1.0f, 0.1f);
    silent.priority.allowReducedWork = false;
    entry.Gather(silent);
    CHECK(!entry.canReduceWork && entry.priority.allowReducedWork);

    AnimationBudgetMember allowing = Member(1.0f, 0.1f);
    allowing.canReduceWork = true;
    entry.Gather(allowing);
    CHECK(entry.canReduceWork && entry.priority.allowReducedWork);

    AnimationBudgetMember refusing = allowing;
    refusing.priority.allowReducedWork = false;
    entry.Gather(refusing);
    entry.Gather(allowing);
    CHECK(entry.canReduceWork && !entry.priority.allowReducedWork);
}

TEST(AnimationBudgetGroup_AttachedPartsDoNotStarveTheCrowd) {
    // 몸 0.04ms 20개는 1ms에 들어간다. 저마다 작은 부품 넷이 붙어도 그대로 매 프레임이다.
    Crowd crowd;
    crowd.AddMany(20);
    for (AnimationBudgetEntry& entry : crowd.entries) {
        const float significance = entry.priority.significance;
        entry.BeginGather();
        entry.Gather(Member(significance, 0.04f));
        for (uint32 part = 0; part < 4; ++part) {
            entry.Gather(Member(0.0f, 0.001f));
        }
    }

    crowd.Step(120);
    CHECK(crowd.stats.planned == 20 && crowd.stats.fullRate == 20);
    CHECK(crowd.stats.pressure < 1.0f);
}
