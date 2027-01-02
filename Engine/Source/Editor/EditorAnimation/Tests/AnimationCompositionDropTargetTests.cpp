#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationCompositionChildTestBench.h"
#include "AnimationCompositionCommandsTestBench.h"

#include <Base/InitializerList.h>

// 끌어 온 클립을 슬롯 줄에 놓는 시험이다(Docs/Design/AnimationComposition 13.14.7절).
namespace animation_composition_drop_target_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_composition_commands_test_support;

namespace {

struct DropBench : CommandsBench {
    SharedPtr<AssetDragOperation> Drag(Span<const AssetDragItem> items) noexcept {
        auto made = SharedPtr<AssetDragOperation>::TryMake(screen.allocator, screen.allocator,
                                                           SharedPtr<ui::TextShaper>());
        return made && made.Value()->Initialize(items, Text::FromValue("Dragged"))
                   ? made.Value()
                   : SharedPtr<AssetDragOperation>();
    }

    SharedPtr<AssetDragOperation> Drag(const AssetDragItem& item) noexcept {
        return Drag(Span<const AssetDragItem>(&item, 1));
    }

    AnimationTimelineTrackArea& Area() const noexcept {
        return view->TrackArea();
    }

    // drag를 at 위로 끌었을 때의 판정과 안내다.
    bool Hovers(const SharedPtr<AssetDragOperation>& drag, Vec2 at, ui::DragOverReply reply,
                StringView hint) noexcept {
        const bool isReply = Area().OnDragOver(BlendWindowBench::EventAt(drag, at)) == reply;
        return isReply && drag->Verdict() == reply && ShowsAs(drag->ShownText(), hint);
    }

    // 창이 놓을 때와 같은 순서다: 놓기 직전의 over, 놓기, leave.
    bool Drop(const SharedPtr<AssetDragOperation>& drag, Vec2 at) noexcept {
        const ui::DragEvent event = BlendWindowBench::EventAt(drag, at);
        (void)Area().OnDragOver(event);
        const bool isDropped = Area().OnDrop(event);
        Area().OnDragLeave(event);
        return Refresh() && isDropped;
    }
};

AssetDragItem Jog() noexcept {
    return BlendWindowBench::Item("/Game/Jog", JogId);
}

AssetDragItem Run() noexcept {
    return BlendWindowBench::Item("/Game/Run", RunId);
}

constexpr auto Accept = ui::DragOverReply::Accept;
constexpr auto Reject = ui::DragOverReply::Reject;

} // namespace

TEST(EditorAnimation_CompositionDropStartRules) {
    DropBench bench;
    REQUIRE(bench.ready);
    CHECK(bench.drops->Start(bench.Workspace()).Error() == ErrorCode::AlreadyExists);
    auto other = SharedPtr<AnimationCompositionDropTarget>::TryMake(bench.screen.allocator,
                                                                    bench.screen.allocator);
    REQUIRE(other);
    CHECK(other.Value()->Start({}).Error() == ErrorCode::InvalidArgument);
    const auto drag = bench.Drag(Jog());
    REQUIRE(drag);
    bench.drops->Stop();
    CHECK(!bench.Drop(drag, bench.At(0.5, Base, 0.5f)));
    CHECK(bench.Area().OnDragOver(BlendWindowBench::EventAt(drag, bench.At(0.5, Base, 0.5f))) ==
          ui::DragOverReply::Unhandled);
}

TEST(EditorAnimation_CompositionDropAddsToTheSlot) {
    DropBench bench;
    REQUIRE(bench.ready);
    const usize steps = bench.Steps();
    const auto drag = bench.Drag(Run());
    REQUIRE(drag);
    CHECK(bench.Hovers(drag, bench.At(1.8, Upper, 0.5f), Accept, "Add Run to UpperBody"));
    CHECK(bench.Steps() == steps && bench.assets.Order(1, "Jog"));
    REQUIRE(bench.Drop(drag, bench.At(1.8, Upper, 0.5f)));
    CHECK(bench.assets.Order(1, "Jog,Run") && bench.Steps() == steps + 1);
    // 들어가는 자리는 세그먼트의 경계다. 새것을 고른다.
    CHECK(Near(bench.Draft().SegmentStart(1, 1), 1.0) && bench.Picks(bench.Segment(1, 1)));

    // 막대의 앞쪽이든 뒤쪽이든 그 뒤에 들어간다.
    REQUIRE(bench.Drop(drag, bench.At(0.4, Base, 0.5f)));
    CHECK(bench.assets.Order(0, "Walk,Run,Run,Jog"));
    CHECK(bench.notices == 0 && bench.assets.failures == 0);
}

TEST(EditorAnimation_CompositionDropAddsMany) {
    DropBench bench;
    REQUIRE(bench.ready);
    const AssetDragItem items[] = {Jog(), Run()};
    const auto drag = bench.Drag(Span<const AssetDragItem>(items, 2));
    REQUIRE(drag);
    const usize steps = bench.Steps();
    CHECK(bench.Hovers(drag, bench.At(0.4, Base, 0.5f), Accept, "Add 2 animations to DefaultSlot"));
    REQUIRE(bench.Drop(drag, bench.At(0.4, Base, 0.5f)));
    CHECK(bench.assets.Order(0, "Walk,Jog,Run,Run,Jog") && bench.Steps() == steps + 1);
    CHECK(bench.Lanes().SelectedCount() == 2);
}

// 줄이 하나거나 없으면 섹션 줄이나 빈 곳에 놓아도 된다. 이벤트 줄은 받지 않는다.
TEST(EditorAnimation_CompositionDropAnywhereWithOneSlot) {
    DropBench bench;
    REQUIRE(bench.ready);
    const auto drag = bench.Drag(Run());
    REQUIRE(drag);
    CHECK(bench.Hovers(drag, bench.Empty(0.5), Reject, "Drop on a slot track"));
    CHECK(bench.Hovers(drag, bench.At(0.5, Header, 0.5f), Reject, "Drop on a slot track"));
    CHECK(!bench.Drop(drag, bench.Empty(0.5)) && bench.assets.Order(1, "Jog"));

    REQUIRE(bench.assets.Modify([](AnimationComposition& composition) noexcept {
        return composition.slotTracks.TryPopBack();
    }) && bench.Refresh());
    CHECK(bench.Hovers(drag, bench.Empty(0.5), Accept, "Add Run to DefaultSlot"));
    CHECK(bench.Hovers(drag, bench.At(0.5, Header, 0.5f), Accept, "Add Run to DefaultSlot"));
    // 슬롯 줄이 하나 줄었으므로 이벤트의 줄도 한 줄씩 위에 있다.
    CHECK(
        bench.Hovers(drag, bench.At(0.5, EventsHeader - 1, 0.5f), Reject, "Drop on a slot track"));
    CHECK(bench.Hovers(drag, bench.At(0.5, Combat - 1, 0.5f), Reject, "Drop on a slot track"));
    REQUIRE(bench.Drop(drag, bench.Empty(2.4)));
    CHECK(bench.assets.Order(0, "Walk,Run,Jog,Run"));

    REQUIRE(bench.assets.Modify([](AnimationComposition& composition) noexcept {
        composition.slotTracks.Clear();
        return true;
    }) && bench.Refresh());
    CHECK(bench.Hovers(drag, bench.Empty(0.5), Accept, "Add Run to DefaultSlot"));
    REQUIRE(bench.Drop(drag, bench.Empty(0.5)));
    CHECK(bench.Draft().TrackCount() == 1 && bench.assets.Order(0, "Run"));
}

TEST(EditorAnimation_CompositionDropRefusals) {
    DropBench bench;
    const auto additive = [](AnimationClip& clip) noexcept {
        clip.additive.type = AdditiveType::LocalSpace;
        return true;
    };
    REQUIRE(bench.ready && bench.assets.MakeClip("/Game/Lean", ExtraId, SkeletonId, additive) &&
            bench.assets.MakeClip("/Game/Trot", ExtraId + 1, OtherSkeletonId));
    const Vec2 at = bench.At(0.5, Base, 0.5f);
    const usize steps = bench.Steps();
    const auto refuses = [&](Span<const AssetDragItem> items, StringView hint) noexcept {
        const auto drag = bench.Drag(items);
        return drag && bench.Hovers(drag, at, Reject, hint) && !bench.Drop(drag, at) &&
               bench.Steps() == steps;
    };
    const auto refusesOne = [&](const AssetDragItem& item, StringView hint) noexcept {
        return refuses(Span<const AssetDragItem>(&item, 1), hint);
    };
    AssetDragItem skeleton = BlendWindowBench::Item("/Game/Hero", SkeletonId);
    skeleton.type = ObjectTypeIdOf<Skeleton>();
    CHECK(refusesOne(skeleton, "Only animation clips can be placed in the composition."));
    CHECK(refusesOne(BlendWindowBench::Item("/Game/Gone", 0x9999),
                     "The animation clip could not be opened."));
    const AssetDragItem trot = BlendWindowBench::Item("/Game/Trot", ExtraId + 1);
    const AssetDragItem mixed[] = {Jog(), skeleton};
    CHECK(refuses(Span<const AssetDragItem>(mixed, 2),
                  "Hero: Only animation clips can be placed in the composition."));
    const auto horse = bench.Drag(trot);
    REQUIRE(horse);
    CHECK(bench.Area().OnDragOver(BlendWindowBench::EventAt(horse, at)) == Reject);

    // 가산 종류는 줄마다 다르다. 빈 줄에는 놓을 수 있다.
    const auto lean = bench.Drag(BlendWindowBench::Item("/Game/Lean", ExtraId));
    REQUIRE(lean);
    CHECK(bench.Area().OnDragOver(BlendWindowBench::EventAt(lean, at)) == Reject);
    REQUIRE(bench.assets.Modify([](AnimationComposition& composition) noexcept {
        composition.slotTracks[1].segments.Clear();
        return true;
    }) && bench.Refresh());
    CHECK(bench.Hovers(lean, bench.At(0.5, Upper, 0.5f), Accept, "Add Lean to UpperBody"));

    bench.assets.document->SetReadOnly(true);
    const auto drag = bench.Drag(Jog());
    REQUIRE(drag);
    CHECK(bench.Area().OnDragOver(BlendWindowBench::EventAt(drag, at)) == Reject);
    bench.assets.document->SetReadOnly(false);
    CHECK(bench.notices == 0 && bench.assets.failures == 0);

    // 에셋이 아닌 것은 다른 요소가 받을 수 있다.
    const ui::DragEvent plain = BlendWindowBench::EventAt({}, at);
    CHECK(bench.Area().OnDragOver(plain) == ui::DragOverReply::Unhandled);
    CHECK(!bench.Area().OnDrop(plain));
}

// 끄는 사이 바뀐 클립은 놓을 때 다시 읽는다. 알림이 창을 닫아도 된다.
TEST(EditorAnimation_CompositionDropChecksAgain) {
    DropBench bench;
    REQUIRE(bench.ready);
    const auto drag = bench.Drag(Run());
    REQUIRE(drag);
    const ui::DragEvent event = BlendWindowBench::EventAt(drag, bench.At(1.8, Upper, 0.5f));
    REQUIRE(bench.Area().OnDragOver(event) == Accept);
    bench.Area().OnDragLeave(event);
    CHECK(drag->Verdict() == ui::DragOverReply::Unhandled);
    // 나간 뒤의 놓기는 판정이 없다.
    CHECK(!bench.Area().OnDrop(event) && bench.assets.Order(1, "Jog"));

    REQUIRE(bench.Area().OnDragOver(event) == Accept);
    REQUIRE(bench.assets.Change<AnimationClip>(bench.assets.Asset(RunId),
                                               [](AnimationClip& clip) noexcept {
                                                   clip.rateScale = 0.0f;
                                                   return true;
                                               }));
    bench.closesOnNotice = true;
    CHECK(!bench.Area().OnDrop(event) && bench.assets.Order(1, "Jog"));
    CHECK(bench.notices == 1 && !bench.drops);
}

// 파생 컴포지션에서는 세그먼트 위에만 놓고, 그 클립을 바꾼다.
TEST(EditorAnimation_CompositionDropReplacesInAChild) {
    DropBench bench;
    REQUIRE(bench.ready && MakeChild(bench.assets) && bench.Refresh());
    const auto sprint = bench.Drag(BlendWindowBench::Item("/Game/Sprint", SprintId));
    REQUIRE(sprint);
    constexpr StringView Elsewhere = "Drop on a segment to replace its animation";
    CHECK(bench.Hovers(sprint, bench.At(1.8, Upper, 0.5f), Reject, Elsewhere));
    CHECK(bench.Hovers(sprint, bench.At(0.5, Header, 0.5f), Reject, Elsewhere));
    CHECK(bench.Hovers(sprint, bench.Empty(0.5), Reject, Elsewhere));
    CHECK(!bench.Drop(sprint, bench.Empty(0.5)) && bench.Steps() == 0);

    CHECK(bench.Hovers(sprint, bench.At(0.5, Base, 0.25f), Accept, "Replace Walk with Sprint"));
    REQUIRE(bench.Drop(sprint, bench.At(0.5, Base, 0.25f)));
    CHECK(bench.assets.Order(0, "Sprint,Run,Jog") && bench.Steps() == 1);

    // 부모의 클립을 놓으면 되돌아간다.
    const auto walk = bench.Drag(BlendWindowBench::Item("/Game/Walk", WalkId));
    REQUIRE(walk && bench.Drop(walk, bench.At(0.5, Base, 0.25f)));
    CHECK(bench.assets.Order(0, "Walk,Run,Jog") && SubstitutionCount(bench.assets) == 0);

    const auto lean = bench.Drag(BlendWindowBench::Item("/Game/Lean", LeanId));
    REQUIRE(lean && !bench.Drop(lean, bench.At(0.5, Base, 0.25f)));
    const AssetDragItem both[] = {Jog(), Run()};
    const auto many = bench.Drag(Span<const AssetDragItem>(both, 2));
    REQUIRE(many);
    CHECK(bench.Hovers(many, bench.At(0.5, Base, 0.25f), Reject,
                       "Only one animation can replace another"));
    CHECK(bench.assets.Order(0, "Walk,Run,Jog") && bench.assets.failures == 0);
}

} // namespace animation_composition_drop_target_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
