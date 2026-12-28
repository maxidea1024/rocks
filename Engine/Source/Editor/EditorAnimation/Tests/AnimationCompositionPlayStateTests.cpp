#include "../Private/Composition/Preview/AnimationCompositionPlayState.h"
#include "../Private/Preview/AnimationPreviewClock.h"
#include "AnimationCompositionPlayTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Optional.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

// 컴포지션 미리 보기의 재생 상태다(Docs/Design/AnimationComposition 13.15.5절). World 없이 규칙만
// 본다.
namespace animation_composition_play_state_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::composition_play_test;

namespace {

constexpr double FrameRate = 10.0;
constexpr AnimationPreviewDirection Forward = AnimationPreviewDirection::Forward;
constexpr AnimationPreviewDirection Reverse = AnimationPreviewDirection::Reverse;

// 1초씩인 섹션들의 판을 준다.
struct StateBench {
    SystemAllocator allocator;
    AnimationCompositionPlayState state{allocator};

    template <usize Count>
    bool Give(const uint32 (&next)[Count], const uint32 (&numbers)[Count], float rateScale = 1.0f,
              bool isLatest = true) noexcept {
        const TestSections<Count> sections(next);
        return state
            .SetContent({.sections = sections.View(),
                         .numbers = Span<const uint32>(numbers, Count),
                         .rateScale = rateScale,
                         .frameRate = FrameRate,
                         .isLatest = isLatest})
            .IsOk();
    }

    // 놓인 순서로 이은 셋이다. 번호는 10, 11, 12다.
    bool GiveThree(float rateScale = 1.0f) noexcept {
        return Give({1, 2, None}, {10, 11, 12}, rateScale);
    }

    bool IsPlaced(uint32 section, float time) const noexcept {
        return IsAt(state.Place(), section, time);
    }

    // 옮긴 것을 시작했다고 알리고, 있었는지 준다.
    bool TakeStart() noexcept {
        const bool needed = state.NeedsStart();
        state.Started();
        return needed;
    }
};

} // namespace

TEST(EditorAnimation_CompositionPlayStateStartsPlayingInALoop) {
    StateBench bench;
    CHECK(bench.state.IsPlaying() && bench.state.IsLooping() && !bench.state.HasContent());
    CHECK(!bench.state.NeedsStart() && bench.state.Length() == 0.0f);
    REQUIRE(bench.GiveThree());
    CHECK(bench.state.HasContent() && bench.state.Length() == 3.0f);
    CHECK(bench.IsPlaced(0, 0.0f) && bench.TakeStart() && !bench.state.NeedsStart());
    CHECK(IsSamePlay(bench.state.Path().Steps(), {0, 1, 2}) && bench.state.Path().Next(2) == 0);
    CHECK(bench.state.PlayRate() == 1.0f && bench.state.MovesForward());
}

// 판이 오기 전에 고른 시간과 섹션에서 시작한다.
TEST(EditorAnimation_CompositionPlayStateRemembersEarlyMoves) {
    StateBench bench;
    bench.state.Seek(1.5);
    CHECK(!bench.state.IsPlaying() && !bench.state.NeedsStart());
    REQUIRE(bench.GiveThree());
    CHECK(bench.IsPlaced(1, 1.5f) && bench.state.NeedsStart());

    StateBench second;
    second.state.GoToSection(12);
    REQUIRE(second.GiveThree());
    CHECK(second.IsPlaced(2, 2.0f) && second.state.IsPlaying());

    StateBench third;
    third.state.GoToSection(12);
    third.state.Seek(0.5);
    REQUIRE(third.GiveThree());
    CHECK(third.IsPlaced(0, 0.5f));

    // 모두 보기는 고른 시간을 버리고 길의 처음에서 시작한다. 거꾸로 가면 끝이다.
    StateBench fourth;
    fourth.state.Seek(1.5);
    fourth.state.PreviewAll();
    REQUIRE(fourth.GiveThree());
    CHECK(fourth.IsPlaced(0, 0.0f) && fourth.state.IsPreviewingAll());

    StateBench fifth;
    fifth.state.Play(Reverse);
    REQUIRE(fifth.GiveThree());
    CHECK(fifth.IsPlaced(2, 3.0f));
}

TEST(EditorAnimation_CompositionPlayStateSeeks) {
    StateBench bench;
    REQUIRE(bench.GiveThree());
    (void)bench.TakeStart();
    bench.state.Seek(1.25);
    CHECK(!bench.state.IsPlaying() && bench.IsPlaced(1, 1.25f) && bench.TakeStart());
    // 두 섹션이 만나는 시간은 뒤 섹션이다.
    bench.state.Seek(2.0);
    CHECK(bench.IsPlaced(2, 2.0f));
    bench.state.Seek(9.0);
    CHECK(bench.IsPlaced(2, 3.0f));
    bench.state.Seek(-1.0);
    CHECK(bench.IsPlaced(0, 0.0f) && bench.TakeStart());
    bench.state.Seek(platform::PlatformMath::QuietNaN<double>());
    CHECK(bench.IsPlaced(0, 0.0f) && !bench.state.NeedsStart());
}

// 길에 없는 섹션으로 옮기면 그것이 든 첫 사슬을 본다.
TEST(EditorAnimation_CompositionPlayStateChangesChains) {
    StateBench bench;
    // A→C, B→C
    REQUIRE(bench.Give({2, 2, None}, {10, 11, 12}));
    CHECK(IsSamePlay(bench.state.Path().Steps(), {0, 2}));
    bench.state.Seek(1.5);
    CHECK(IsSamePlay(bench.state.Path().Steps(), {1, 2}));
    // C는 보던 사슬에도 있다.
    bench.state.Seek(2.5);
    CHECK(IsSamePlay(bench.state.Path().Steps(), {1, 2}));
    // 줄을 고르면 그 줄의 사슬이다.
    bench.state.GoToSection(12, Optional<uint32>(10));
    CHECK(IsSamePlay(bench.state.Path().Steps(), {0, 2}) && bench.IsPlaced(2, 2.0f));
    bench.state.GoToSection(12);
    CHECK(IsSamePlay(bench.state.Path().Steps(), {0, 2}));
}

TEST(EditorAnimation_CompositionPlayStatePreviewsAll) {
    StateBench bench;
    REQUIRE(bench.Give({2, 2, None}, {10, 11, 12}));
    bench.state.PreviewAll();
    CHECK(bench.state.IsPreviewingAll() && bench.state.IsPlaying() && bench.IsPlaced(0, 0.0f));
    CHECK(IsSamePlay(bench.state.Path().Steps(), {0, 1, 2}) && bench.state.Path().Next(2) == 0);
    // 긁거나 섹션을 눌러도 길은 그대로다.
    bench.state.Seek(1.5);
    bench.state.GoToSection(12);
    CHECK(bench.state.IsPreviewingAll() && IsSamePlay(bench.state.Path().Steps(), {0, 1, 2}));
    // 새 판에서도 남는다.
    REQUIRE(bench.Give({None, None}, {10, 11}));
    CHECK(IsSamePlay(bench.state.Path().Steps(), {0, 1}));
    // 줄을 고르면 끝난다.
    bench.state.GoToSection(11, Optional<uint32>(11));
    CHECK(!bench.state.IsPreviewingAll() && IsSamePlay(bench.state.Path().Steps(), {1}));
}

TEST(EditorAnimation_CompositionPlayStateMovesByStepsAndEnds) {
    StateBench bench;
    REQUIRE(bench.Give({2, None, 1}, {10, 11, 12}));
    bench.state.ToEnd();
    CHECK(bench.IsPlaced(1, 2.0f) && !bench.state.IsPlaying());
    bench.state.ToStart();
    CHECK(bench.IsPlaced(0, 0.0f));
    bench.state.Seek(0.9);
    bench.state.Step(1);
    CHECK(bench.IsPlaced(2, 2.0f));
    bench.state.Step(-1);
    CHECK(bench.IsPlaced(0, 0.9f));
}

// 끝은 단추의 방향이 아니라 시간이 가는 방향이다.
TEST(EditorAnimation_CompositionPlayStatePlaysAgainFromTheEnd) {
    for (const float rateScale : {1.0f, -1.0f}) {
        StateBench bench;
        const AnimationPreviewDirection onward = rateScale > 0.0f ? Forward : Reverse;
        const AnimationPreviewDirection backward = rateScale > 0.0f ? Reverse : Forward;
        bench.state.SetLooping(false);
        REQUIRE(bench.GiveThree(rateScale));
        bench.state.ToEnd();
        bench.state.Play(onward);
        CHECK(bench.IsPlaced(0, 0.0f) && bench.state.IsPlaying() && bench.state.MovesForward());
        bench.state.ToStart();
        bench.state.Play(backward);
        CHECK(bench.IsPlaced(2, 3.0f) && !bench.state.MovesForward());
        // 끝이 아니면 있던 자리다.
        bench.state.ToEnd();
        (void)bench.TakeStart();
        bench.state.Play(backward);
        CHECK(bench.IsPlaced(2, 3.0f) && !bench.state.NeedsStart());
    }
}

TEST(EditorAnimation_CompositionPlayStateCannotMoveAtZeroRate) {
    StateBench bench;
    REQUIRE(bench.GiveThree(0.0f));
    CHECK(!bench.state.CanMove() && !bench.state.IsPlaying());
    bench.state.Pause();
    bench.state.Play(Reverse);
    CHECK(!bench.state.IsPlaying() && bench.state.Direction() == Reverse);
    // 자리는 옮길 수 있다.
    bench.state.Seek(1.5);
    CHECK(bench.IsPlaced(1, 1.5f) && bench.state.NeedsStart());
}

TEST(EditorAnimation_CompositionPlayStateStopsAtTheEnd) {
    StateBench bench;
    bench.state.SetLooping(false);
    REQUIRE(bench.GiveThree());
    (void)bench.TakeStart();
    CHECK(bench.state.See({0, 0.5f}) && bench.state.See({2, 2.5f}));
    CHECK(bench.state.IsPlaying());
    CHECK(bench.state.See({2, 3.0f}) && !bench.state.IsPlaying() && !bench.state.NeedsStart());

    // 멈춘 채 끝에 있는 것은 끝에 닿은 것이 아니다.
    bench.state.SetLooping(true);
    bench.state.ToEnd();
    (void)bench.TakeStart();
    CHECK(bench.state.See({2, 3.0f}) && bench.IsPlaced(2, 3.0f) && !bench.state.NeedsStart());
}

// 돌아온 것은 이어진 것이 아니다. 장면의 속도를 지울 때를 정한다.
TEST(EditorAnimation_CompositionPlayStateKnowsWhenItWentRound) {
    StateBench bench;
    REQUIRE(bench.GiveThree());
    (void)bench.TakeStart();
    CHECK(bench.state.See({1, 1.5f}) && bench.state.See({1, 1.5f}) && !bench.state.See({1, 1.2f}));
    CHECK(bench.state.See({2, 2.0f}) && !bench.state.See({0, 0.1f}));
    bench.state.Play(Reverse);
    CHECK(!bench.state.See({2, 2.9f}) && bench.state.See({2, 2.5f}) && bench.state.See({1, 1.9f}));
    CHECK(!bench.state.See({1, 1.95f}));
}

// 중간으로 돌아가는 순환은 거꾸로 갈 때만 끝이 있다.
TEST(EditorAnimation_CompositionPlayStateLoopsBackwardFromTheMiddle) {
    StateBench bench;
    // C→B→A→B. B의 앞은 뒤에 놓인 C라 거꾸로 가면 C의 시작에 닿는다.
    REQUIRE(bench.Give({1, 0, 1}, {10, 11, 12}));
    bench.state.GoToSection(12);
    REQUIRE(IsSamePlay(bench.state.Path().Steps(), {2, 1, 0}) && bench.state.Path().Next(0) == 1);
    bench.state.Play(Reverse);
    (void)bench.TakeStart();
    (void)bench.state.See({2, 2.5f});
    (void)bench.state.See({2, 2.0f});
    // 반복이면 길의 마지막 끝에서 이어 간다.
    CHECK(bench.state.IsPlaying() && bench.IsPlaced(0, 1.0f) && bench.TakeStart());

    bench.state.SetLooping(false);
    (void)bench.TakeStart();
    (void)bench.state.See({2, 2.0f});
    CHECK(!bench.state.IsPlaying() && bench.IsPlaced(2, 2.0f) && !bench.state.NeedsStart());
}

TEST(EditorAnimation_CompositionPlayStateEntersSectionsByDirection) {
    StateBench bench;
    REQUIRE(bench.GiveThree());
    bench.state.GoToSection(11);
    CHECK(bench.IsPlaced(1, 1.0f) && bench.state.IsPlaying());
    bench.state.Play(Reverse);
    bench.state.GoToSection(11);
    CHECK(bench.IsPlaced(1, 2.0f) && bench.state.IsPlaying());
    bench.state.PreviewAll();
    CHECK(bench.IsPlaced(2, 3.0f));
    // 멈춰 있으면 멈춘 채 시작이다.
    bench.state.Pause();
    bench.state.GoToSection(11);
    CHECK(bench.IsPlaced(1, 1.0f) && !bench.state.IsPlaying());
}

TEST(EditorAnimation_CompositionPlayStateRelinksWhenLoopingChanges) {
    StateBench bench;
    REQUIRE(bench.GiveThree());
    bench.state.Seek(1.5);
    (void)bench.TakeStart();
    bench.state.SetLooping(true);
    CHECK(!bench.state.NeedsStart());
    bench.state.SetLooping(false);
    CHECK(bench.TakeStart() && bench.IsPlaced(1, 1.5f) && bench.state.Path().Next(2) == None);
    // 스스로 순환하는 사슬은 반복을 꺼도 돈다.
    REQUIRE(bench.Give({0}, {10}));
    CHECK(bench.state.Path().Next(0) == 0);
}

// 새 판에서는 번호로 이어서 찾는다.
TEST(EditorAnimation_CompositionPlayStateFollowsSectionsThroughEdits) {
    StateBench bench;
    REQUIRE(bench.GiveThree());
    bench.state.Seek(1.5);
    (void)bench.TakeStart();
    // 앞에 섹션이 생겨 뒤로 밀렸다. 시간은 새 범위로 자른다.
    REQUIRE(bench.Give({1, 2, 3, None}, {10, 13, 11, 12}));
    CHECK(bench.IsPlaced(2, 2.0f) && !bench.state.IsPlaying() && bench.TakeStart());
    // 섹션이 없어졌으면 시간으로 찾는다.
    REQUIRE(bench.Give({1, 2, None}, {10, 13, 12}));
    CHECK(bench.IsPlaced(2, 2.0f));
    // 짧아졌으면 끝이다.
    REQUIRE(bench.Give({None}, {10}));
    CHECK(bench.IsPlaced(0, 1.0f));
}

TEST(EditorAnimation_CompositionPlayStateFollowsTheChainThroughEdits) {
    StateBench bench;
    // A→C, B→C에서 B의 사슬을 본다.
    REQUIRE(bench.Give({2, 2, None}, {10, 11, 12}));
    bench.state.GoToSection(12, Optional<uint32>(11));
    REQUIRE(bench.Give({2, 2, None}, {10, 11, 12}));
    CHECK(IsSamePlay(bench.state.Path().Steps(), {1, 2}));
    // B가 더는 사슬의 처음이 아니다.
    REQUIRE(bench.Give({1, 2, None}, {10, 11, 12}));
    CHECK(IsSamePlay(bench.state.Path().Steps(), {0, 1, 2}));

    REQUIRE(bench.Give({2, 2, None}, {10, 11, 12}));
    bench.state.GoToSection(12, Optional<uint32>(11));
    // B는 처음이지만 C로 가지 않는다.
    REQUIRE(bench.Give({2, None, None}, {10, 11, 12}));
    CHECK(IsSamePlay(bench.state.Path().Steps(), {0, 2}));
}

// 막 만든 섹션을 누르면 그것이 든 판을 기다린다.
TEST(EditorAnimation_CompositionPlayStateWaitsForNewSections) {
    StateBench bench;
    REQUIRE(bench.GiveThree());
    (void)bench.TakeStart();
    bench.state.GoToSection(13);
    CHECK(!bench.state.NeedsStart() && bench.IsPlaced(0, 0.0f));
    // 밀린 앞 판이 먼저 와도 기다린다.
    REQUIRE(bench.Give({1, 2, None}, {10, 11, 12}, 1.0f, false));
    REQUIRE(bench.Give({1, 2, 3, None}, {10, 11, 12, 13}));
    CHECK(bench.IsPlaced(3, 3.0f) && bench.state.IsPlaying());

    // 다른 곳으로 옮기면 버린다.
    bench.state.GoToSection(14);
    bench.state.Seek(0.5);
    REQUIRE(bench.Give({1, 2, 3, 4, None}, {10, 11, 12, 13, 14}));
    CHECK(bench.IsPlaced(0, 0.5f));
    // 가장 새 판에도 없으면 버린다.
    bench.state.GoToSection(15);
    REQUIRE(bench.GiveThree());
    REQUIRE(bench.Give({1, 2, 3, None}, {10, 11, 12, 15}));
    CHECK(bench.IsPlaced(0, 0.5f));
}

// 늘어난 구간을 긁으면 늘어난 판이 온 뒤에 간다. 그동안 도는 판은 끝에 있다.
TEST(EditorAnimation_CompositionPlayStateWaitsForALaterTime) {
    StateBench bench;
    REQUIRE(bench.GiveThree());
    bench.state.Seek(3.5);
    CHECK(bench.IsPlaced(2, 3.0f) && bench.state.ShownTime() == 3.5f);
    // 밀린 앞 판이 먼저 와도 기다린다.
    REQUIRE(bench.Give({1, 2, None}, {10, 11, 12}, 1.0f, false));
    CHECK(bench.IsPlaced(2, 3.0f) && bench.state.ShownTime() == 3.5f);
    REQUIRE(bench.Give({1, 2, 3, None}, {10, 11, 12, 13}));
    CHECK(bench.IsPlaced(3, 3.5f) && bench.state.ShownTime() == 3.5f);

    // 다른 곳으로 옮기거나, 가장 새 판도 짧으면 버린다.
    bench.state.Seek(4.5);
    bench.state.Seek(0.5);
    REQUIRE(bench.Give({1, 2, 3, 4, None}, {10, 11, 12, 13, 14}));
    CHECK(bench.IsPlaced(0, 0.5f));
    bench.state.Seek(5.5);
    REQUIRE(bench.GiveThree());
    CHECK(bench.IsPlaced(2, 3.0f) && bench.state.ShownTime() == 3.0f);
    REQUIRE(bench.Give({1, 2, 3, 4, 5, None}, {10, 11, 12, 13, 14, 15}));
    CHECK(bench.IsPlaced(2, 3.0f));
}

// 늘어난 구간을 긁은 뒤 재생하면 재생한 자리에 남는다. 멈추거나 새 판이 와도 긁은 시간으로 뛰지
// 않는다.
TEST(EditorAnimation_CompositionPlayStateForgetsTheLaterTimeWhenItPlays) {
    StateBench bench;
    REQUIRE(bench.GiveThree());
    bench.state.Seek(3.5);
    bench.state.Play(Forward);
    (void)bench.TakeStart();
    (void)bench.state.See({0, 0.7f});
    bench.state.Pause();
    CHECK(bench.state.ShownTime() == 0.7f);
    REQUIRE(bench.Give({1, 2, 3, None}, {10, 11, 12, 13}));
    CHECK(bench.IsPlaced(0, 0.7f) && bench.state.ShownTime() == 0.7f);
}

// 있던 자리로 옮긴 것도 센다. 재생이 간 것은 세지 않는다.
TEST(EditorAnimation_CompositionPlayStateCountsMoves) {
    StateBench bench;
    REQUIRE(bench.GiveThree());
    (void)bench.TakeStart();
    const uint32 moves = bench.state.MoveCount();
    (void)bench.state.See({0, 0.5f});
    bench.state.Play(Reverse);
    CHECK(bench.state.MoveCount() == moves);
    bench.state.ToStart();
    bench.state.ToStart();
    CHECK(bench.state.MoveCount() == moves + 2);
}

// 연결을 고치고 바로 그 줄을 누르면, 섹션은 도는 판에 있어도 줄의 사슬은 아직 없다.
TEST(EditorAnimation_CompositionPlayStateWaitsForTheChain) {
    // N(12)을 만들어 B(11)로 잇고 N 줄의 B를 누른다.
    StateBench bench;
    REQUIRE(bench.Give({1, None}, {10, 11}));
    (void)bench.TakeStart();
    bench.state.GoToSection(11, Optional<uint32>(12u));
    CHECK(bench.IsPlaced(1, 1.0f) && bench.TakeStart());
    CHECK(IsSamePlay(bench.state.Path().Steps(), {0, 1}));
    // 밀린 앞 판이 먼저 와도 기다린다. 그동안 재생한 자리는 지킨다.
    REQUIRE(bench.Give({1, None}, {10, 11}, 1.0f, false));
    (void)bench.TakeStart();
    (void)bench.state.See({1, 1.5f});
    REQUIRE(bench.Give({1, None, 1}, {10, 11, 12}));
    CHECK(IsSamePlay(bench.state.Path().Steps(), {2, 1}) && bench.IsPlaced(1, 1.5f));

    // 따로 있던 C(12)를 B로 잇고 C 줄의 B를 누른다. 재생이 A로 넘어갔으면 B로 돌아온다.
    StateBench second;
    REQUIRE(second.Give({1, None, None}, {10, 11, 12}));
    (void)second.TakeStart();
    second.state.GoToSection(11, Optional<uint32>(12u));
    (void)second.TakeStart();
    (void)second.state.See({0, 0.5f});
    REQUIRE(second.Give({1, None, 1}, {10, 11, 12}));
    CHECK(IsSamePlay(second.state.Path().Steps(), {2, 1}) && second.IsPlaced(1, 1.0f));

    // 가장 새 판에서도 이어지지 않으면 버린다.
    StateBench third;
    REQUIRE(third.Give({1, None, None}, {10, 11, 12}));
    third.state.GoToSection(11, Optional<uint32>(12u));
    REQUIRE(third.Give({1, None, None}, {10, 11, 12}));
    REQUIRE(third.Give({1, None, 1}, {10, 11, 12}));
    CHECK(IsSamePlay(third.state.Path().Steps(), {0, 1}));

    // 다른 곳으로 옮기면 버린다.
    StateBench fourth;
    REQUIRE(fourth.Give({1, None, None}, {10, 11, 12}));
    fourth.state.GoToSection(11, Optional<uint32>(12u));
    fourth.state.Seek(0.5);
    REQUIRE(fourth.Give({1, None, 1}, {10, 11, 12}));
    CHECK(IsSamePlay(fourth.state.Path().Steps(), {0, 1}) && fourth.IsPlaced(0, 0.5f));
}

// 반복이 되감은 것은 옮긴 것이 아니라 기다리던 섹션을 버리지 않는다.
TEST(EditorAnimation_CompositionPlayStateWaitsThroughALoop) {
    StateBench bench;
    // C→B→A→B를 거꾸로 가면 C의 시작에서 되감는다.
    REQUIRE(bench.Give({1, 0, 1}, {10, 11, 12}));
    bench.state.GoToSection(12);
    bench.state.Play(Reverse);
    (void)bench.TakeStart();
    bench.state.GoToSection(13);
    (void)bench.state.See({2, 2.0f});
    REQUIRE(bench.TakeStart() && bench.IsPlaced(0, 1.0f));
    REQUIRE(bench.Give({1, 0, 1, None}, {10, 11, 12, 13}));
    CHECK(bench.IsPlaced(3, 4.0f));
}

// 적어 둔 자리로 돌아가면 길, 재생 여부, 모두 보기도 돌아온다.
TEST(EditorAnimation_CompositionPlayStateRestores) {
    StateBench bench;
    // 사슬이 둘이다: 10 → 11, 12 → 11.
    REQUIRE(bench.Give({1, None, 1}, {10, 11, 12}));
    bench.state.GoToSection(11, Optional<uint32>(12u));
    (void)bench.TakeStart();
    (void)bench.state.See({1, 1.5f});
    const AnimationCompositionPlayState::Moment before = bench.state.Capture();
    bench.state.Seek(0.25);
    (void)bench.TakeStart();
    CHECK(!bench.state.IsPlaying() && IsSamePlay(bench.state.Path().Steps(), {0, 1}));
    bench.state.Restore(before);
    CHECK(bench.IsPlaced(1, 1.5f) && bench.state.IsPlaying() && bench.TakeStart());
    CHECK(IsSamePlay(bench.state.Path().Steps(), {2, 1}) && !bench.state.IsPreviewingAll());

    // 그 사이 번호의 자리가 바뀌어도 같은 섹션이다. 짧아진 판에서는 섹션 안으로 온다.
    bench.state.PreviewAll();
    const AnimationCompositionPlayState::Moment all = bench.state.Capture();
    bench.state.Seek(2.5);
    REQUIRE(bench.Give({1, None}, {12, 10}));
    bench.state.Restore(all);
    CHECK(bench.state.IsPreviewingAll() && bench.IsPlaced(1, 1.0f));

    // 판이 없으면 할 일이 없다.
    StateBench empty;
    empty.state.Restore(before);
    CHECK(!empty.state.HasContent() && !empty.state.NeedsStart());
}

// 기다리던 시간과 섹션도 돌아온다. 그 사이 온 판에 있으면 바로 간다.
TEST(EditorAnimation_CompositionPlayStateRestoresWhatItWaitsFor) {
    StateBench bench;
    REQUIRE(bench.GiveThree());
    bench.state.Seek(3.5);
    const AnimationCompositionPlayState::Moment later = bench.state.Capture();
    bench.state.Seek(0.5);
    bench.state.Restore(later);
    CHECK(bench.IsPlaced(2, 3.0f) && bench.state.ShownTime() == 3.5f);
    bench.state.Seek(0.5);
    REQUIRE(bench.Give({1, 2, 3, None}, {10, 11, 12, 13}));
    CHECK(bench.IsPlaced(0, 0.5f));
    bench.state.Restore(later);
    CHECK(bench.IsPlaced(3, 3.5f));

    StateBench second;
    REQUIRE(second.GiveThree());
    second.state.GoToSection(13);
    const AnimationCompositionPlayState::Moment waiting = second.state.Capture();
    second.state.Seek(0.5);
    second.state.Restore(waiting);
    REQUIRE(second.Give({1, 2, 3, None}, {10, 11, 12, 13}));
    CHECK(second.IsPlaced(3, 3.0f) && second.state.IsPlaying());
    second.state.Seek(0.5);
    second.state.Restore(waiting);
    CHECK(second.IsPlaced(3, 3.0f) && second.TakeStart());
    // 다 갔으니 다음 판에서 다시 가지 않는다.
    second.state.Seek(0.5);
    REQUIRE(second.Give({1, 2, 3, None}, {10, 11, 12, 13}));
    CHECK(second.IsPlaced(0, 0.5f));
}

// 옮긴 뒤 새로 시작하기 전에 온 자리는 앞 재생의 것이다.
TEST(EditorAnimation_CompositionPlayStateIgnoresTheOldPlayback) {
    StateBench bench;
    REQUIRE(bench.GiveThree());
    (void)bench.TakeStart();
    bench.state.GoToSection(12);
    CHECK(!bench.state.See({0, 0.5f}) && bench.IsPlaced(2, 2.0f) && bench.state.NeedsStart());
}

TEST(EditorAnimation_CompositionPlayStateRejectsBadContent) {
    StateBench bench;
    REQUIRE(bench.GiveThree());
    const uint32 next[] = {1, None};
    const TestSections<2> sections(next);
    const uint32 number = 10;
    CHECK(bench.state
              .SetContent({.sections = sections.View(), .numbers = Span<const uint32>(&number, 1)})
              .Error() == ErrorCode::InvalidArgument);
    CHECK(bench.state.SetContent({}).Error() == ErrorCode::InvalidArgument);
    CHECK(bench.state.Sections().Size() == 3 && bench.state.NumberOf(1) == 11);
    CHECK(bench.state.NumberOf(9) == None);
}

TEST(EditorAnimation_CompositionPlayStateScalesTimeBySpeed) {
    StateBench bench;
    REQUIRE(bench.state.SetSpeed(2.0).IsOk());
    CHECK(bench.state.SetSpeed(0.0).Error() == ErrorCode::InvalidArgument);
    CHECK(bench.state.AdvanceSeconds(0.01) == 0.02);
    CHECK(bench.state.AdvanceSeconds(-1.0) == 0.0);
    CHECK(bench.state.AdvanceSeconds(9.0) == AnimationPreviewClock::MaxFrameSeconds * 2.0);
}

TEST(EditorAnimation_CompositionPlayStateStartsAgainAfterLosingThePlayback) {
    StateBench bench;
    bench.state.Lose();
    CHECK(!bench.state.NeedsStart());
    REQUIRE(bench.GiveThree());
    (void)bench.TakeStart();
    (void)bench.state.See({1, 1.25f});
    bench.state.Lose();
    CHECK(bench.state.NeedsStart() && bench.IsPlaced(1, 1.25f));
}

} // namespace animation_composition_play_state_tests_file
