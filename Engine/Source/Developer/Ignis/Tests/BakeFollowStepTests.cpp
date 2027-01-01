// 굽는 동안 고친 것을 따라가는 순서의 시험이다(Docs/Design/Ignis 14.20.9절 IG-V6b): 언제 다시
// 읽는지, 상태의 모든 짝에서 다음에 할 일이 규칙을 지키고 끝에 닿는지.
#include "../Private/Session/Follow/BakeEdits.h"
#include "../Private/Session/Follow/BakeFollowStep.h"

#include <Base/InitializerList.h>
#include <TestSupport/Test.h>

namespace rocks::bake_follow_step_tests_file {

namespace {

using namespace rocks::bake_session;

constexpr uint64 Delay = 100;
constexpr uint32 AttemptStates = 5;
constexpr uint32 CandidateStates = 5;
constexpr uint32 EditStates = 3;
// 어느 상태에서 시작해도 이만큼 하기 전에 끝난다.
constexpr uint32 LongestRun = 32;

bool HasLiveAttempt(const BakeFollowInput& input) noexcept {
    return input.attempt == BakeAttemptState::Computing ||
           input.attempt == BakeAttemptState::Computed || input.attempt == BakeAttemptState::Failed;
}

// 상태의 모든 짝을 본다. World가 없는데 따라가는 상태는 없다.
template <typename Visit>
void ForEachInput(Visit&& visit) noexcept {
    for (uint32 attempt = 0; attempt < AttemptStates; ++attempt) {
        for (uint32 candidate = 0; candidate < CandidateStates; ++candidate) {
            for (uint32 edits = 0; edits < EditStates; ++edits) {
                for (uint32 flags = 0; flags < 16; ++flags) {
                    BakeFollowInput input;
                    input.attempt = static_cast<BakeAttemptState>(attempt);
                    input.candidate = static_cast<BakeCandidateState>(candidate);
                    input.edits = static_cast<BakeEditState>(edits);
                    input.isFollowing = (flags & 1) != 0;
                    input.hasWorld = (flags & 2) != 0;
                    input.isSameScene = (flags & 4) != 0;
                    input.areAssetsCurrent = (flags & 8) != 0;
                    if (input.hasWorld || !input.isFollowing) {
                        visit(input);
                    }
                }
            }
        }
    }
}

// step을 한 뒤의 상태다. Wait면 기다리던 것 하나가 끝난다.
BakeFollowInput After(const BakeFollowInput& input, BakeFollowStep step,
                      BakeCandidateState extracted) noexcept {
    BakeFollowInput next = input;
    switch (step) {
    case BakeFollowStep::Wait:
        if (input.candidate == BakeCandidateState::Stopping) {
            next.candidate = BakeCandidateState::None;
        } else if (input.candidate == BakeCandidateState::Extracting) {
            next.candidate = extracted;
            // 두 번째 읽기에는 같은 장면이 나온다.
            next.isSameScene = HasLiveAttempt(input);
        } else if (input.attempt == BakeAttemptState::Retiring) {
            next.attempt = BakeAttemptState::None;
        } else if (input.edits == BakeEditState::Waiting) {
            next.edits = BakeEditState::Due;
        } else if (input.attempt == BakeAttemptState::Computing) {
            next.attempt = BakeAttemptState::Computed;
        } else {
            next.areAssetsCurrent = true;
        }

        break;
    case BakeFollowStep::Extract:
        next.candidate = BakeCandidateState::Extracting;
        next.edits = BakeEditState::None;
        next.areAssetsCurrent = false;
        break;
    case BakeFollowStep::StopExtract:
        next.candidate = BakeCandidateState::Stopping;
        break;
    case BakeFollowStep::DropCandidate:
    case BakeFollowStep::Adopt:
        next.candidate = BakeCandidateState::None;
        break;
    case BakeFollowStep::Retire:
        next.attempt = BakeAttemptState::Retiring;
        break;
    case BakeFollowStep::Launch:
        next.candidate = BakeCandidateState::None;
        next.attempt = BakeAttemptState::Computing;
        break;
    case BakeFollowStep::AllowBuild:
    case BakeFollowStep::EndWithAttempt:
    case BakeFollowStep::EndBlocked:
    case BakeFollowStep::EndWithoutWorld:
        break;
    }

    return next;
}

bool IsEnd(BakeFollowStep step) noexcept {
    return step == BakeFollowStep::AllowBuild || step == BakeFollowStep::EndWithAttempt ||
           step == BakeFollowStep::EndBlocked || step == BakeFollowStep::EndWithoutWorld;
}

} // namespace

// 마지막으로 고친 뒤 조용해야 읽는다. 끝나지 않은 편집이 있으면 기다리고, 끝난 때부터 센다.
TEST(BakeEdits_WaitUntilQuiet) {
    BakeEdits edits;
    edits.SetDelay(Delay);
    CHECK(edits.State(0) == BakeEditState::None);
    edits.Note(10);
    CHECK(edits.State(10 + Delay - 1) == BakeEditState::Waiting);
    edits.Note(50);
    CHECK(edits.State(10 + Delay) == BakeEditState::Waiting);
    CHECK(edits.State(50 + Delay) == BakeEditState::Due);
    edits.Take();
    CHECK(edits.State(1000) == BakeEditState::None);

    edits.SetEditing(true, 1000);
    CHECK((edits.IsEditing() && edits.State(9000) == BakeEditState::Waiting));
    edits.SetEditing(true, 9000);
    edits.SetEditing(false, 9000);
    CHECK(edits.State(9000 + Delay - 1) == BakeEditState::Waiting);
    CHECK(edits.State(9000 + Delay) == BakeEditState::Due);
    // 이미 끝났다고 알린 것을 또 알려도 고친 것이 아니다.
    edits.Take();
    edits.SetEditing(false, 9500);
    CHECK(edits.State(20000) == BakeEditState::None);

    edits.Note(30000);
    edits.MakeDue();
    CHECK(edits.State(30000) == BakeEditState::Due);
}

// 잠깐의 실패는 간격을 두 배씩 늘려 다시 한다. 읽고 나면 처음 간격으로 돌아간다.
TEST(BakeEdits_RetryBacksOff) {
    BakeEdits edits;
    uint64 now = 0;
    uint64 interval = BakeEdits::FirstRetryNanoseconds;
    for (uint32 round = 0; round < 10; ++round) {
        edits.Take();
        edits.Retry(now);
        CHECK(edits.State(now + interval - 1) == BakeEditState::None);
        now += interval;
        CHECK(edits.State(now) == BakeEditState::Due);
        interval = interval * 2 < BakeEdits::LongestRetryNanoseconds
                       ? interval * 2
                       : BakeEdits::LongestRetryNanoseconds;
    }

    CHECK(interval == BakeEdits::LongestRetryNanoseconds);
    edits.NoteRead();
    CHECK(edits.State(now + interval) == BakeEditState::None);
    edits.Retry(now);
    CHECK(edits.State(now + BakeEdits::FirstRetryNanoseconds) == BakeEditState::Due);
    // 끌기 중에는 다시 하지 않는다.
    edits.SetEditing(true, now);
    CHECK(edits.State(now + interval) == BakeEditState::Waiting);
}

// 어느 상태에서도 어기지 않는 규칙이다.
TEST(BakeFollowStep_KeepsRules) {
    ForEachInput([](const BakeFollowInput& input) noexcept {
        const BakeFollowStep step = NextFollowStep(input);
        const bool isLive = HasLiveAttempt(input);
        const bool isIdle = input.candidate == BakeCandidateState::None ||
                            input.candidate == BakeCandidateState::Blocked;
        // 추출 스레드는 하나다. 끌기 중이거나 World가 없으면 읽지 않는다.
        CHECK((step != BakeFollowStep::Extract ||
               (isIdle && input.hasWorld && input.edits != BakeEditState::Waiting)));
        // worker는 하나다. 물러나는 것이 끝난 뒤에 띄운다.
        CHECK((step != BakeFollowStep::Launch || (input.attempt == BakeAttemptState::None &&
                                                  input.candidate == BakeCandidateState::Ready)));
        // 고친 것을 남긴 채 저장하지 않는다.
        CHECK((step != BakeFollowStep::AllowBuild ||
               (input.attempt == BakeAttemptState::Computed &&
                input.candidate == BakeCandidateState::None &&
                (!input.isFollowing ||
                 (input.edits == BakeEditState::None && input.areAssetsCurrent)))));
        CHECK(((step != BakeFollowStep::Adopt && step != BakeFollowStep::Retire) ||
               (isLive && input.isFollowing && input.candidate == BakeCandidateState::Ready &&
                input.edits == BakeEditState::None &&
                input.isSameScene == (step == BakeFollowStep::Adopt))));
        // 고친 것이나 후보가 있으면 worker의 실패로 끝내지 않는다.
        CHECK((step != BakeFollowStep::EndWithAttempt ||
               (input.attempt == BakeAttemptState::Failed &&
                input.candidate == BakeCandidateState::None &&
                (!input.isFollowing || input.edits == BakeEditState::None))));
        // 도는 worker가 있으면 구울 수 없는 장면이나 없어진 World로 끝내지 않는다.
        CHECK((step != BakeFollowStep::EndBlocked ||
               (input.attempt == BakeAttemptState::None && !input.isFollowing)));
        CHECK((step != BakeFollowStep::EndWithoutWorld ||
               (input.attempt == BakeAttemptState::None && !input.hasWorld)));
        // 고친 뒤에는 섞인 장면을 끝까지 읽지 않는다.
        const bool readsEdited =
            input.candidate == BakeCandidateState::Extracting && input.edits != BakeEditState::None;
        CHECK((!readsEdited || step == BakeFollowStep::StopExtract));
    });
}

// 더 고치지 않으면 어느 상태에서 시작해도 끝난다. 구울 수 없는 장면을 따라가는 때만 다음 편집을
// 기다린다.
TEST(BakeFollowStep_AlwaysEnds) {
    for (const bool isBakeable : {true, false}) {
        ForEachInput([isBakeable](const BakeFollowInput& start) noexcept {
            BakeFollowInput input = start;
            uint32 count = 0;
            for (; count < LongestRun; ++count) {
                const BakeFollowStep step = NextFollowStep(input);
                if (IsEnd(step)) {
                    break;
                }

                input = After(input, step,
                              isBakeable ? BakeCandidateState::Ready : BakeCandidateState::Blocked);
            }

            const bool isWaitingForEdit = input.isFollowing &&
                                          input.candidate == BakeCandidateState::Blocked &&
                                          input.edits == BakeEditState::None;
            CHECK((count < LongestRun || isWaitingForEdit));
        });
    }
}

} // namespace rocks::bake_follow_step_tests_file
