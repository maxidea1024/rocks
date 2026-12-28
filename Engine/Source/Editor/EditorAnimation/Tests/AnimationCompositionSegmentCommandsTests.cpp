#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Composition/AnimationCompositionIssueTexts.h"
#include "../Private/Composition/AnimationCompositionSegmentText.h"
#include "AnimationCompositionCommandsTestBench.h"

#include <Base/InitializerList.h>

// 고른 세그먼트를 지우고 옮겨 붙이고 바꾸는 시험이다(Docs/Design/AnimationComposition 13.14.6절).
namespace animation_composition_segment_commands_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_composition_commands_test_support;
using Copied = AnimationCompositionCopiedSegment;

namespace {

// 클립 id의 앞 end초를 쓰는 세그먼트다.
Copied CopyOf(uint64 id, float end = 1.0f) noexcept {
    return {.clip = FixedId(id), .value = CompositionBench::Segment(0, end)};
}

template <usize Count>
bool PutOnClipboard(CommandsBench& bench, const Copied (&segments)[Count]) noexcept {
    StringBuilder<> text(bench.screen.allocator);
    return WriteAnimationCompositionSegmentText(Span<const Copied>(segments, Count), text) &&
           TestClipboard::Write(text.View());
}

} // namespace

TEST(EditorAnimation_CompositionSegmentsCopyAndPaste) {
    CommandsBench bench;
    REQUIRE(bench.ready);
    const usize steps = bench.Steps();
    // 함께 고른 섹션은 넣지 않는다.
    REQUIRE(bench.Select(bench.Segment(0, 2), bench.Section(1)) && bench.Control(input::Key::C));
    CHECK(IsAnimationCompositionSegmentText(TestClipboard::Get().text.View()));
    CHECK(bench.Steps() == steps && bench.Lanes().SelectedCount() == 2);

    // 고른 것의 바로 뒤에 붙이고 새것을 고른다. 쓰는 구간은 그대로다.
    REQUIRE(bench.Select(bench.Segment(0, 0)) && bench.Control(input::Key::V));
    CHECK(bench.assets.Order(0, "Walk,Jog,Run,Jog") && bench.Steps() == steps + 1);
    CHECK(Near(bench.Draft().SegmentLength(0, 1), 0.5) && bench.Picks(bench.Segment(0, 1)));

    // 고른 것이 없으면 첫 줄의 현재 시간이다.
    REQUIRE(bench.Undo());
    bench.Lanes().ClearSelection();
    bench.view->SetCurrentTime(1.5);
    REQUIRE(bench.Focus() && bench.Control(input::Key::V));
    CHECK(bench.assets.Order(0, "Walk,Run,Jog,Jog") && bench.Picks(bench.Segment(0, 2)));

    // 메뉴면 누른 줄과 시간이다.
    REQUIRE(bench.OpenMenu(bench.At(1.8, Upper, 0.5f)) && bench.Invoke("Paste"));
    CHECK(bench.assets.Order(1, "Jog,Jog") && bench.Picks(bench.Segment(1, 1)));
    CHECK(bench.assets.failures == 0 && bench.notices == 0);
}

TEST(EditorAnimation_CompositionSegmentsPasteMany) {
    CommandsBench bench;
    REQUIRE(bench.ready);
    // 여러 줄에서 복사해도 한 줄에 줄과 시작의 순서로 이어 넣는다.
    REQUIRE(bench.Select(bench.Segment(1, 0), bench.Segment(0, 1)) && bench.Control(input::Key::C));
    bench.Lanes().ClearSelection();
    const usize steps = bench.Steps();
    bench.commands->Segments().Paste(Optional<AnimationCompositionPasteSpot>(
        AnimationCompositionPasteSpot{bench.assets.edits.TrackNumber(1), 0.0}));
    REQUIRE(bench.Refresh());
    CHECK(bench.assets.Order(1, "Run,Jog,Jog") && bench.Steps() == steps + 1);
    CHECK(bench.Lanes().SelectedCount() == 2 && bench.Lanes().IsSelected(bench.Segment(1, 0)) &&
          bench.Lanes().IsSelected(bench.Segment(1, 1)));

    // 없어진 줄이면 아무 일도 없다.
    bench.commands->Segments().Paste(
        Optional<AnimationCompositionPasteSpot>(AnimationCompositionPasteSpot{9999u, 0.0}));
    CHECK(bench.Steps() == steps + 1 && bench.notices == 0);

    // 줄이 하나도 없으면 기본 슬롯의 줄을 함께 만든다.
    REQUIRE(bench.assets.Modify([](AnimationComposition& composition) noexcept {
        composition.slotTracks.Clear();
        return true;
    }) && bench.Refresh());
    bench.commands->Run(GenericPasteCommand, false);
    REQUIRE(bench.Draft().TrackCount() == 1);
    CHECK(ShowsAs(bench.assets.edits.NameText(bench.Draft().TrackSlot(0)), "DefaultSlot"));
    CHECK(bench.assets.Order(0, "Run,Jog"));
}

TEST(EditorAnimation_CompositionSegmentsCut) {
    CommandsBench bench;
    REQUIRE(bench.ready && bench.Select(bench.Segment(0, 1)));
    const usize steps = bench.Steps();
    REQUIRE(bench.Control(input::Key::X));
    CHECK(bench.assets.Order(0, "Walk,Jog") && bench.Steps() == steps + 1);
    REQUIRE(bench.Undo());
    CHECK(bench.assets.Order(0, "Walk,Run,Jog"));

    // 복사하지 못하면 지우지 않는다.
    TestClipboard::Get().failsWrite = true;
    REQUIRE(bench.Select(bench.Segment(0, 1)) && bench.Control(input::Key::X));
    CHECK(bench.assets.Order(0, "Walk,Run,Jog") && bench.notices == 1);
    CHECK(ShowsAs(bench.lastNotice, "The segments could not be copied."));
}

// 줄마다 고른 마지막 것의 뒤에 넣는다. 한 단계다.
TEST(EditorAnimation_CompositionSegmentsDuplicate) {
    CommandsBench bench;
    REQUIRE(bench.ready && bench.Select(bench.Segment(0, 0), bench.Segment(1, 0)));
    REQUIRE(bench.Lanes().Select(bench.Segment(0, 1), ui::SelectMode::Add));
    const usize steps = bench.Steps();
    REQUIRE(bench.Control(input::Key::D));
    CHECK(bench.assets.Order(0, "Walk,Run,Walk,Run,Jog") && bench.assets.Order(1, "Jog,Jog"));
    CHECK(bench.Steps() == steps + 1 && bench.Lanes().SelectedCount() == 3);
    CHECK(bench.Lanes().IsSelected(bench.Segment(0, 2)) &&
          bench.Lanes().IsSelected(bench.Segment(0, 3)) &&
          bench.Lanes().IsSelected(bench.Segment(1, 1)));
}

// 다시 넣을 수 없는 것은 자르지도 복사하지도 않는다. 지울 수는 있다.
TEST(EditorAnimation_CompositionSegmentsBroken) {
    CommandsBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.assets.Modify([](AnimationComposition& composition) noexcept {
        composition.slotTracks[0].segments[0].playRate = 0.0f;
        return true;
    }) && bench.Refresh());
    REQUIRE(bench.Select(bench.Segment(0, 0), bench.Segment(0, 1)));
    AnimationCompositionSegmentCommands& segments = bench.commands->Segments();
    CHECK(!segments.CanCopy() && !segments.CanCut() && !segments.CanDuplicate());
    CHECK(!segments.CopyProblem().IsEmpty() && segments.CanRemove());
    REQUIRE(bench.Select(bench.Segment(0, 1)));
    CHECK(segments.CanCopy() && segments.CopyProblem().IsEmpty());
}

TEST(EditorAnimation_CompositionSegmentsPasteRefused) {
    CommandsBench bench;
    const auto additive = [](AnimationClip& clip) noexcept {
        clip.additive.type = AdditiveType::LocalSpace;
        return true;
    };
    REQUIRE(bench.ready && bench.assets.MakeClip("/Game/Lean", ExtraId, SkeletonId, additive) &&
            bench.assets.MakeClip("/Game/Trot", ExtraId + 1, OtherSkeletonId));
    const usize steps = bench.Steps();
    int32 expected = 0;
    // 까닭을 알리고 아무것도 붙이지 않는다.
    const auto refuses = [&](StringView reason) noexcept {
        ++expected;
        const bool canPaste = bench.commands->CanRun(GenericPasteCommand);
        bench.commands->Run(GenericPasteCommand, false);
        return canPaste && bench.notices == expected && ShowsAs(bench.lastNotice, reason) &&
               bench.Steps() == steps && bench.assets.Order(0, "Walk,Run,Jog");
    };
    const Copied gone[] = {CopyOf(JogId), CopyOf(0x9999)};
    REQUIRE(PutOnClipboard(bench, gone));
    CHECK(refuses("Unknown Animation: The animation clip could not be opened."));
    const Copied lost[] = {CopyOf(0x9999)};
    REQUIRE(PutOnClipboard(bench, lost));
    CHECK(refuses("The animation clip could not be opened."));
    const Copied horse[] = {CopyOf(ExtraId + 1)};
    REQUIRE(PutOnClipboard(bench, horse));
    CHECK(refuses(
        AnimationCompositionClipProblemText(AnimationClipProblem::OtherSkeleton).SourcePattern()));
    const Copied lean[] = {CopyOf(ExtraId)};
    REQUIRE(PutOnClipboard(bench, lean));
    CHECK(refuses(AnimationCompositionEditErrorText(ErrorCode::TypeMismatch).SourcePattern()));

    REQUIRE(TestClipboard::Write("{\"rocksAnimationCompositionSegments\":2,\"segments\":[]}"));
    CHECK(refuses("The segments were copied with another version of the editor."));
    REQUIRE(TestClipboard::Write("{\"rocksAnimationCompositionSegments\":1}"));
    CHECK(refuses("The copied segments are not complete."));

    // 다른 글이면 꺼진다.
    REQUIRE(TestClipboard::Write("hello"));
    CHECK(!bench.commands->CanRun(GenericPasteCommand));
    TestClipboard::Get().failsRead = true;
    CHECK(!bench.commands->CanRun(GenericPasteCommand) && bench.notices == expected);
}

TEST(EditorAnimation_CompositionSegmentsResetLength) {
    CommandsBench bench;
    REQUIRE(bench.ready && bench.Select(bench.Segment(0, 2)));
    const usize steps = bench.Steps();
    REQUIRE(bench.OpenMenu(bench.PlaceOf(bench.Segment(0, 2))));
    REQUIRE(bench.Invoke("Reset Segment Length"));
    CHECK(Near(bench.Draft().SegmentLength(0, 2), 1.0) && bench.Steps() == steps + 1);
    CHECK(Near(bench.Draft().Length(), 3.0));
}

TEST(EditorAnimation_CompositionSegmentsReplaceClip) {
    CommandsBench bench;
    REQUIRE(bench.ready && bench.assets.MakeClip("/Game/Trot", ExtraId, OtherSkeletonId));
    AnimationCompositionSegmentCommands& segments = bench.commands->Segments();
    const uint32 number = bench.assets.edits.SegmentNumber(0, 2);
    CHECK(segments.CouldReplace(number, FixedId(RunId)));
    CHECK(!segments.CouldReplace(number, FixedId(ExtraId)));
    CHECK(!segments.CouldReplace(9999, FixedId(RunId)));
    const usize steps = bench.Steps();
    segments.ReplaceClip(number, FixedId(RunId));
    CHECK(bench.assets.Order(0, "Walk,Run,Run") && bench.Steps() == steps + 1);
    // 쓰던 구간과 번호는 그대로다.
    CHECK(Near(bench.Draft().SegmentLength(0, 2), 0.5) &&
          bench.assets.edits.SegmentNumber(0, 2) == number);

    segments.ReplaceClip(number, FixedId(ExtraId));
    CHECK(bench.notices == 1 && bench.Steps() == steps + 1);
    segments.ReplaceClip(9999, FixedId(JogId));
    CHECK(bench.notices == 1 && bench.Steps() == steps + 1);
}

} // namespace animation_composition_segment_commands_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
