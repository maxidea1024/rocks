#include "CompositionDraftTestSupport.h"

#include <Animation/AnimationClip.generated.h>
#include <AnimationTools/AnimationCurveDraft.h>
#include <Base/Compiler.h>
#include <Object/ValueSame.h>

// 커브 초안 시험이다(Docs/Design/AnimationComposition 13.16.11절): 더하기와 이름, 메타데이터, 값
// 바꾸기, 떠도 값을 함께 쥐는 것, 컴포지션의 timeStretchCurve 따라가기.
using namespace rocks;
namespace animation_curve_draft_tests_file {

#if ROCKS_WITH_EDITOR_DATA

using namespace rocks::composition_draft_test;

namespace {

// Heat(값 1)와 Glow(값 2)를 둔다.
struct CurveScene {
    CurveScene() noexcept : draft(scene.allocator) {
        ready = scene.ready && scene.AddCurve("Heat", 1.0f) && scene.AddCurve("Glow", 2.0f) &&
                draft.Read(scene.curves.View()).IsOk();
    }

    Name N(StringView text) noexcept {
        return scene.N(text);
    }

    DraftScene scene;
    AnimationCurveDraft draft;
    bool ready = false;
};

} // namespace

TEST(AnimationCurveDraft_AddsAndRenames) {
    CurveScene bench;
    REQUIRE(bench.ready);
    AnimationCurveDraft& draft = bench.draft;
    CHECK(draft.AddCurve(Name{}, false).Error() == ErrorCode::InvalidArgument);
    CHECK(draft.AddCurve(bench.N("heat"), false).Error() == ErrorCode::AlreadyExists);
    const auto added = draft.AddCurve(bench.N("Speed"), false);
    REQUIRE(added && added.Value() == 2 && draft.CurveCount() == 3);
    CHECK(draft.Curve(2)->curve.KeyCount() == 0 && !draft.Curve(2)->metadata);
    CHECK(draft.FindCurve(bench.N("speed")) == Optional<uint32>(2u));
    CHECK(!draft.FindCurve(bench.N("Missing")) && !draft.Curve(3));

    CHECK(draft.RenameCurve(2, bench.N("GLOW")).Error() == ErrorCode::AlreadyExists);
    CHECK(draft.RenameCurve(3, bench.N("X")).Error() == ErrorCode::InvalidArgument);
    CHECK(draft.RenameCurve(0, Name{}).Error() == ErrorCode::InvalidArgument);
    // 대소문자만 바꾼다.
    REQUIRE(draft.RenameCurve(1, bench.N("GLOW")));
    CHECK(rocks::detail::SameValue(draft.Curve(1)->name, bench.N("GLOW")));
    CHECK(draft.Curve(1)->curve.Evaluate(0.0f) == 2.0f);
}

// 지워도 안쪽 번호는 같은 커브를 가리키고, 지운 번호를 다시 쓰지 않는다.
TEST(AnimationCurveDraft_RemovesAndKeepsIds) {
    CurveScene bench;
    REQUIRE(bench.ready && bench.draft.AddCurve(bench.N("Speed"), false));
    const uint32 missing[] = {0, 3};
    CHECK(bench.draft.RemoveCurves(Indices(missing)).Error() == ErrorCode::InvalidArgument);
    CHECK(bench.draft.CurveCount() == 3);
    const uint32 removed[] = {2, 0, 2};
    REQUIRE(bench.draft.RemoveCurves(Indices(removed)) && bench.draft.CurveCount() == 1);
    CHECK(bench.draft.CurveId(0) == 1 && bench.draft.CurveId(1) == AnimationCurveDraft::NoId);
    REQUIRE(bench.draft.AddCurve(bench.N("Heat"), false));
    CHECK(bench.draft.CurveId(1) == 3);
}

// 메타데이터로 바꾸면 키가 하나만 남고, 커브로 되돌려도 그 키는 그대로다. 범위 밖의 방식은 남는다.
TEST(AnimationCurveDraft_ConvertsMetadata) {
    CurveScene bench;
    REQUIRE(bench.ready);
    AnimationCurveDraft& draft = bench.draft;
    TangentCurve wave(bench.scene.allocator);
    REQUIRE(wave.TryAddKey(0.25f, 3.0f) && wave.TryAddKey(0.75f, 5.0f));
    wave.postExtrapolation = CurveExtrapolation::Cycle;
    REQUIRE(draft.SetCurve(0, wave));
    CHECK(rocks::detail::SameValue(draft.Curve(0)->curve, wave));

    const auto hasOneKey = [&](uint32 index) noexcept {
        const SharedPtr<const ClipCurve> curve = draft.Curve(index);
        return curve->curve.KeyCount() == 1 && curve->curve.Keys()[0].time == 0.0f &&
               curve->curve.Keys()[0].value == 1.0f;
    };
    REQUIRE(draft.SetMetadata(0, true));
    CHECK(draft.Curve(0)->metadata && hasOneKey(0));
    CHECK(draft.Curve(0)->curve.postExtrapolation == CurveExtrapolation::Cycle);
    CHECK(draft.SetCurve(0, wave).Error() == ErrorCode::Unsupported && hasOneKey(0));
    REQUIRE(draft.SetMetadata(0, false));
    CHECK(!draft.Curve(0)->metadata && hasOneKey(0));
    REQUIRE(draft.SetCurve(0, wave));
    CHECK(draft.Curve(0)->curve.KeyCount() == 2);

    const auto added = draft.AddCurve(bench.N("Tag"), true);
    REQUIRE(added);
    CHECK(draft.Curve(added.Value())->metadata && hasOneKey(added.Value()));
    CHECK(draft.SetMetadata(9, true).Error() == ErrorCode::InvalidArgument);
    CHECK(draft.SetCurve(9, wave).Error() == ErrorCode::InvalidArgument);
}

// 뜬 초안은 커브를 함께 쥔다. 하나를 고쳐도 다른 초안과 받은 값은 그대로다.
TEST(AnimationCurveDraft_SharesUnchangedCurves) {
    CurveScene bench;
    REQUIRE(bench.ready);
    AnimationCurveDraft copy(bench.scene.allocator);
    REQUIRE(copy.CopyFrom(bench.draft));
    CHECK(copy.Curve(0) == bench.draft.Curve(0) && copy.CurveId(1) == 1);
    const SharedPtr<const ClipCurve> held = copy.Curve(0);
    REQUIRE(copy.RenameCurve(0, bench.N("Fire")));
    CHECK(!(copy.Curve(0) == bench.draft.Curve(0)) && copy.Curve(1) == bench.draft.Curve(1));
    CHECK(held->name == bench.N("Heat") && bench.draft.Curve(0)->name == bench.N("Heat"));
    // 바꾸지 않으면 새로 만들지 않는다.
    REQUIRE(copy.SetMetadata(1, false));
    CHECK(copy.Curve(1) == bench.draft.Curve(1));

    Array<ClipCurve> out(bench.scene.allocator);
    REQUIRE(copy.CopyTo(out) && out.Size() == 2);
    CHECK(out[0].name == bench.N("Fire") && out[1].curve.Evaluate(0.0f) == 2.0f);
}

TEST(AnimationCurveDraft_AllocationFailures) {
    CurveScene bench;
    REQUIRE(bench.ready);
    test::NFailAllocator failing(bench.scene.allocator);
    AnimationCurveDraft draft(failing);
    REQUIRE(draft.Read(bench.scene.curves.View()));
    TangentCurve wave(bench.scene.allocator);
    REQUIRE(wave.TryAddKey(0.5f, 4.0f));
    // 커브 하나, 키의 차례로 실패시킨다.
    for (uint32 attempt = 1; attempt <= 2; ++attempt) {
        failing.FailOnAttempt(attempt);
        CHECK(draft.SetCurve(0, wave).Error() == ErrorCode::OutOfMemory);
        failing.FailOnAttempt(attempt);
        CHECK(draft.RenameCurve(0, bench.N("Fire")).Error() == ErrorCode::OutOfMemory);
        failing.FailOnAttempt(attempt);
        CHECK(draft.SetMetadata(0, true).Error() == ErrorCode::OutOfMemory);
        failing.FailOnAttempt(attempt);
        CHECK(draft.AddCurve(bench.N("Tag"), true).Error() == ErrorCode::OutOfMemory);
        failing.FailOnAttempt(attempt);
        CHECK(draft.Read(bench.scene.curves.View()).Error() == ErrorCode::OutOfMemory);
        failing.DisableFailure();
        CHECK(draft.CurveCount() == 2 && draft.Curve(0)->name == bench.N("Heat") &&
              !draft.Curve(0)->metadata && draft.Curve(0)->curve.Evaluate(0.0f) == 1.0f);
    }
}

// Finish는 이름을 바꾼 커브를 timeStretchCurve가 따라가게 하고, 지웠으면 비운다.
TEST(AnimationCompositionDraft_FollowsTheTimeStretchCurve) {
    DraftScene scene;
    REQUIRE(scene.ready && scene.AddCurve("Heat", 1.0f) && scene.AddCurve("Glow", 2.0f));
    scene.timeStretchCurve = scene.N("glow");
    AnimationCompositionDraft draft(scene.allocator);
    REQUIRE(scene.Read(draft) && draft.Curves().CurveCount() == 2);
    const uint32 first[] = {0};
    REQUIRE(draft.Curves().RenameCurve(1, scene.N("Slow")) &&
            draft.Curves().RemoveCurves(Indices(first)) && draft.Finish());
    CHECK(draft.TimeStretchCurve() == scene.N("Slow") && draft.Curves().CurveCount() == 1);

    // 다른 커브가 옛 이름을 받아도 따라가지 않는다.
    REQUIRE(draft.Curves().AddCurve(scene.N("Glow"), false) && draft.Finish());
    CHECK(draft.TimeStretchCurve() == scene.N("Slow"));
    AnimationCompositionDraft copy(scene.allocator);
    REQUIRE(copy.CopyFrom(draft) && copy.Curves().RemoveCurves(Indices(first)) && copy.Finish());
    CHECK(copy.TimeStretchCurve().IsNone() && draft.TimeStretchCurve() == scene.N("Slow"));
    REQUIRE(copy.Curves().AddCurve(scene.N("Slow"), false) && copy.Finish());
    CHECK(copy.TimeStretchCurve().IsNone());

    // 처음부터 없는 이름은 그대로 둔다. 문제로 보인다.
    scene.timeStretchCurve = scene.N("Missing");
    REQUIRE(scene.Read(draft) && draft.Curves().RemoveCurves(Indices(first)) && draft.Finish());
    CHECK(draft.TimeStretchCurve() == scene.N("Missing"));
}

// 세그먼트를 줄여 끝을 넘은 키는 그대로 둔다.
TEST(AnimationCompositionDraft_KeepsCurveKeysPastTheEnd) {
    DraftScene scene;
    REQUIRE(scene.ready && scene.AddCurve("Heat", 1.0f));
    REQUIRE(scene.curves[0].curve.TryAddKey(1.5f, 3.0f));
    AnimationCompositionDraft draft(scene.allocator);
    REQUIRE(scene.Read(draft));
    const AnimationCompositionSegmentIndex removed[] = {{0, 1}};
    REQUIRE(draft.RemoveSegments(Span<const AnimationCompositionSegmentIndex>(removed, 1)) &&
            draft.Finish());
    CHECK(draft.Length() == 1.0);
    CHECK(rocks::detail::SameValue(draft.Curves().Curve(0)->curve, scene.curves[0].curve));
}

#endif // ROCKS_WITH_EDITOR_DATA

} // namespace animation_curve_draft_tests_file
