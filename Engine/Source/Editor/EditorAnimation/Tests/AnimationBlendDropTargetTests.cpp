#include "AnimationBlendWindowTestBench.h"

// 끌어 온 클립을 격자에 놓는 시험이다(Docs/Design/AnimationBlend 10.5.4, 10.10절).
namespace rocks::editor::animation_blend_drop_target_tests {

using namespace animation_blend_window_test_support;

constexpr uint64 SprintId = ExtraId;

AssetDragItem Jog() noexcept {
    return BlendWindowBench::Item("/Game/Jog", JogId);
}

AssetDragItem Sprint() noexcept {
    return BlendWindowBench::Item("/Game/Sprint", SprintId);
}

// drag를 at 위로 끌었을 때의 판정과 안내다.
bool Hovers(BlendWindowBench& bench, const SharedPtr<AssetDragOperation>& drag, Vec2 at,
            ui::DragOverReply reply, StringView hint, bool shift = false) noexcept {
    const bool isReply =
        bench.View().OnDragOver(BlendWindowBench::EventAt(drag, at, shift)) == reply;
    return isReply && drag->Verdict() == reply && ShowsAs(drag->ShownText(), hint);
}

TEST(EditorAnimation_BlendDropStartRules) {
    BlendWindowBench bench;
    REQUIRE(bench.ready);
    auto other = SharedPtr<AnimationBlendDropTarget>::TryMake(bench.screen.allocator,
                                                              bench.screen.allocator);
    REQUIRE(other);
    CHECK(other.Value()->Start({}).Error() == ErrorCode::InvalidArgument);
    CHECK(bench.drops->Start(bench.DropArgs()).Error() == ErrorCode::AlreadyExists);
    // 뗀 뒤에는 받지 않는다.
    bench.drops->Stop();
    const auto drag = bench.Drag(Jog());
    REQUIRE(drag);
    CHECK(!bench.Drop(drag, bench.Place(500)) && bench.assets.edits.Samples().Size() == 2);
}

TEST(EditorAnimation_BlendDropAddsSample) {
    BlendWindowBench bench;
    REQUIRE(bench.ready && bench.Select(0));
    const auto drag = bench.Drag(Jog());
    REQUIRE(drag);
    const usize records = bench.assets.History().UndoCount();
    // Shift면 눈금에 붙는다.
    CHECK(Hovers(bench, drag, bench.Place(480), ui::DragOverReply::Accept, "Add Jog at 500", true));
    REQUIRE(bench.View().DropMarks().Size() == 1);
    CHECK(bench.View().DropMarks()[0].value.x == 500.0);
    CHECK(bench.assets.edits.Samples().Size() == 2 &&
          bench.assets.History().UndoCount() == records);
    REQUIRE(bench.Drop(drag, bench.Place(480)));
    REQUIRE(bench.assets.edits.Samples().Size() == 3);
    CHECK(Near(bench.assets.Stored(2), 480, 0.01) && bench.assets.StoredClips() == 3);
    CHECK(bench.assets.History().UndoCount() == records + 1);
    // 고른 표본은 그대로이고 표시는 지운다.
    CHECK(bench.View().Selected() == Optional<uint32>(0) && bench.View().DropMarks().IsEmpty());
    CHECK(bench.assets.failures == 0 && bench.notices == 0);
}

TEST(EditorAnimation_BlendDropReplacesSample) {
    BlendWindowBench bench;
    REQUIRE(bench.ready && bench.Select(1));
    const auto drag = bench.Drag(Jog());
    REQUIRE(drag);
    const Vec2 near = bench.Place(300) + Vec2{8, 0};
    CHECK(Hovers(bench, drag, near, ui::DragOverReply::Accept, "Replace Run with Jog"));
    REQUIRE(bench.Drop(drag, near));
    REQUIRE(bench.assets.edits.Samples().Size() == 2);
    CHECK(ShowsAs(bench.assets.edits.SampleName(1), "Jog") && bench.assets.Stored(1) == 300.0f);
    CHECK(bench.View().Selected() == Optional<uint32>(1) && bench.assets.StoredClips() == 2);
}

TEST(EditorAnimation_BlendDropAddsMany) {
    BlendWindowBench bench;
    REQUIRE(bench.ready && bench.assets.MakeClip("/Game/Sprint", SprintId));
    const AssetDragItem items[] = {Jog(), Sprint()};
    const auto drag = bench.Drag(Span<const AssetDragItem>(items, 2));
    REQUIRE(drag);
    CHECK(Hovers(bench, drag, bench.Place(500), ui::DragOverReply::Accept, "Add 2 samples", true));
    CHECK(bench.View().DropMarks().Size() == 2);
    const usize records = bench.assets.History().UndoCount();
    REQUIRE(bench.Drop(drag, bench.Place(500), true));
    REQUIRE(bench.assets.edits.Samples().Size() == 4);
    CHECK(bench.assets.Stored(2) == 500.0f && bench.assets.Stored(3) == 400.0f);
    CHECK(bench.assets.History().UndoCount() == records + 1);
}

TEST(EditorAnimation_BlendDropRefusals) {
    BlendWindowBench bench;
    REQUIRE(bench.ready && bench.assets.MakeClip("/Game/Sprint", SprintId, OtherSkeletonId));
    const Vec2 at = bench.Place(500);
    const auto refuses = [&](Span<const AssetDragItem> items, StringView hint) noexcept {
        const auto drag = bench.Drag(items);
        return drag && Hovers(bench, drag, at, ui::DragOverReply::Reject, hint) &&
               bench.View().DropMarks().Size() == 1 && !bench.View().DropMarks()[0].isAllowed &&
               !bench.Drop(drag, at) && bench.assets.edits.Samples().Size() == 2;
    };
    const auto refusesOne = [&](const AssetDragItem& item, StringView hint) noexcept {
        return refuses(Span<const AssetDragItem>(&item, 1), hint);
    };
    // 종류만으로 거르면 열지 않는다.
    AssetDragItem skeleton = BlendWindowBench::Item("/Game/Hero", SkeletonId);
    skeleton.type = ObjectTypeIdOf<Skeleton>();
    CHECK(refusesOne(skeleton, "Only animation clips can be placed in the blend."));
    CHECK(refusesOne(Sprint(), "The animation clip uses a different skeleton."));
    CHECK(refusesOne(BlendWindowBench::Item("/Game/Gone", 0x9999),
                     "The animation clip could not be opened."));
    // 여럿 가운데 하나라도 놓을 수 없으면 모두 놓지 않는다.
    const AssetDragItem items[] = {Jog(), Sprint()};
    CHECK(refuses(Span<const AssetDragItem>(items, 2),
                  "Sprint: The animation clip uses a different skeleton."));
    const AssetDragItem mixed[] = {Jog(), skeleton};
    CHECK(refuses(Span<const AssetDragItem>(mixed, 2),
                  "Hero: Only animation clips can be placed in the blend."));
    bench.assets.document->SetReadOnly(true);
    CHECK(refusesOne(Jog(), "The animation blend is read-only."));
    bench.assets.document->SetReadOnly(false);
    CHECK(bench.assets.failures == 0 && bench.notices == 0);

    // 에셋이 아닌 것은 다른 요소가 받을 수 있다.
    const ui::DragEvent plain = BlendWindowBench::EventAt({}, at);
    CHECK(bench.View().OnDragOver(plain) == ui::DragOverReply::Unhandled);
    CHECK(!bench.View().OnDrop(plain));
}

TEST(EditorAnimation_BlendDropLeaves) {
    BlendWindowBench bench;
    REQUIRE(bench.ready);
    const auto drag = bench.Drag(Jog());
    REQUIRE(drag);
    const ui::DragEvent event = BlendWindowBench::EventAt(drag, bench.Place(500));
    REQUIRE(bench.View().OnDragOver(event) == ui::DragOverReply::Accept);
    bench.View().OnDragLeave(event);
    CHECK(bench.View().DropMarks().IsEmpty() && drag->Verdict() == ui::DragOverReply::Unhandled);
    // 나간 뒤의 놓기는 판정이 없다.
    CHECK(!bench.View().OnDrop(event) && bench.assets.edits.Samples().Size() == 2);
}

// 끄는 사이 바뀐 것은 놓을 때 다시 본다.
TEST(EditorAnimation_BlendDropChecksAgain) {
    BlendWindowBench bench;
    REQUIRE(bench.ready);
    const auto drag = bench.Drag(Jog());
    REQUIRE(drag);
    const ui::DragEvent event = BlendWindowBench::EventAt(drag, bench.Place(500));
    REQUIRE(bench.View().OnDragOver(event) == ui::DragOverReply::Accept);
    REQUIRE(bench.assets.Change<AnimationClip>(
        bench.assets.Asset(JogId), [&](AnimationClip& clip) noexcept {
            return bench.assets.Packages()
                .Registry()
                .SetReference(bench.assets.Packages().Access(), bench.assets.Asset(JogId),
                              clip.skeleton, bench.assets.Asset(OtherSkeletonId))
                .IsOk();
        }));
    CHECK(!bench.View().OnDrop(event) && bench.assets.edits.Samples().Size() == 2);
    CHECK(bench.notices == 1 &&
          ShowsAs(bench.lastNotice, "The animation clip uses a different skeleton."));
}

// 거절한 클립을 고친 뒤 화면에 다시 들어오면 놓을 수 있다.
TEST(EditorAnimation_BlendDropReadsAgainOnReturn) {
    BlendWindowBench bench;
    REQUIRE(bench.ready);
    const auto setRate = [&](float rate) noexcept {
        return bench.assets.Change<AnimationClip>(bench.assets.Asset(JogId),
                                                  [rate](AnimationClip& clip) noexcept {
                                                      clip.rateScale = rate;
                                                      return true;
                                                  });
    };
    REQUIRE(setRate(0.0f));
    const auto drag = bench.Drag(Jog());
    REQUIRE(drag);
    const ui::DragEvent event = BlendWindowBench::EventAt(drag, bench.Place(500));
    CHECK(bench.View().OnDragOver(event) == ui::DragOverReply::Reject);
    bench.View().OnDragLeave(event);
    REQUIRE(setRate(1.0f));
    CHECK(bench.View().OnDragOver(event) == ui::DragOverReply::Accept);
}

// 알림이 창을 닫아도 된다. 놓은 것은 남는다.
TEST(EditorAnimation_BlendDropNoticeMayClose) {
    BlendWindowBench bench;
    REQUIRE(bench.ready && bench.AnalyzeSpeed("missing"));
    bench.closesOnNotice = true;
    const auto drag = bench.Drag(Jog());
    REQUIRE(drag && bench.Drop(drag, bench.Place(500), true));
    CHECK(bench.notices == 1 && !bench.drops && bench.assets.Stored(2) == 500.0f);
    CHECK(bench.View().OnDragOver(BlendWindowBench::EventAt(drag, bench.Place(100))) ==
          ui::DragOverReply::Unhandled);
}

TEST(EditorAnimation_BlendDropUsesAnalysis) {
    BlendWindowBench bench;
    REQUIRE(bench.ready && bench.AnalyzeSpeed() && bench.SetSpeed(JogId, 150.0f));
    const auto drag = bench.Drag(Jog());
    REQUIRE(drag);
    const Vec2 at = bench.Place(500);
    CHECK(bench.View().OnDragOver(BlendWindowBench::EventAt(drag, at)) ==
          ui::DragOverReply::Accept);
    REQUIRE(bench.View().DropMarks().Size() == 1);
    CHECK(Near(bench.View().DropMarks()[0].value.x, 150, 0.02));
    REQUIRE(bench.Drop(drag, at));
    CHECK(Near(bench.assets.Stored(2), 150, 0.02) && bench.notices == 0);

    // 범위 밖이면 축을 넓힌다.
    REQUIRE(bench.assets.MakeClip("/Game/Sprint", SprintId) && bench.SetSpeed(SprintId, 850.0f) &&
            bench.Drop(bench.Drag(Sprint()), bench.Place(100)));
    CHECK(Near(bench.assets.Stored(3), 850, 0.05));
    CHECK(bench.assets.edits.Axes()[0].max == 900.0f &&
          bench.assets.edits.Axes()[0].gridDivisions == 9);
}

TEST(EditorAnimation_BlendDropKeepsMeasuredPosition) {
    BlendWindowBench bench;
    REQUIRE(bench.ready && bench.AnalyzeSpeed() && bench.SetSpeed(JogId, 300.0f));
    const auto drag = bench.Drag(Jog());
    REQUIRE(drag);
    CHECK(Hovers(bench, drag, bench.Place(500), ui::DragOverReply::Reject,
                 "Run is already at the analyzed position."));
    CHECK(!bench.Drop(drag, bench.Place(500)) && bench.assets.edits.Samples().Size() == 2);
    // 표본의 위면 잰 값과 관계없이 클립만 바꾼다.
    CHECK(Hovers(bench, drag, bench.Place(0), ui::DragOverReply::Accept, "Replace Walk with Jog"));

    // 함께 끄는 클립끼리 겹쳐도 같다.
    REQUIRE(bench.assets.MakeClip("/Game/Sprint", SprintId) && bench.SetSpeed(JogId, 450.0f) &&
            bench.SetSpeed(SprintId, 450.0f));
    const AssetDragItem items[] = {Jog(), Sprint()};
    const auto both = bench.Drag(Span<const AssetDragItem>(items, 2));
    REQUIRE(both);
    CHECK(Hovers(bench, both, bench.Place(500), ui::DragOverReply::Reject,
                 "Sprint: Jog is already at the analyzed position."));
}

TEST(EditorAnimation_BlendDropReportsUnmeasured) {
    BlendWindowBench bench;
    REQUIRE(bench.ready && bench.AnalyzeSpeed("missing") && bench.SetSpeed(JogId, 150.0f));
    REQUIRE(bench.Drop(bench.Drag(Jog()), bench.Place(500), true));
    CHECK(bench.assets.Stored(2) == 500.0f && bench.notices == 1);
    CHECK(ShowsAs(bench.lastNotice,
                  "Jog uses the drop position on an axis that could not be analyzed. The bone or "
                  "socket to analyze does not exist on the skeleton."));

    REQUIRE(bench.assets.MakeClip("/Game/Sprint", SprintId));
    const AssetDragItem items[] = {Jog(), Sprint()};
    REQUIRE(bench.Drop(bench.Drag(Span<const AssetDragItem>(items, 2)), bench.Place(100), true));
    CHECK(bench.notices == 2 && bench.assets.edits.Samples().Size() == 5);
    CHECK(ShowsAs(
        bench.lastNotice,
        "2 animations use the drop position on an axis that could not be analyzed. The bone "
        "or socket to analyze does not exist on the skeleton."));

    // 클립만 바꾸면 자리와 관계없으므로 알리지 않는다.
    REQUIRE(bench.Drop(bench.Drag(Jog()), bench.Place(0)));
    CHECK(bench.notices == 2);
}

} // namespace rocks::editor::animation_blend_drop_target_tests
