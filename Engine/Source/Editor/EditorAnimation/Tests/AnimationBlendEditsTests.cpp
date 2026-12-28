#include "AnimationBlendEditsTestBench.h"

#include "../Private/Blend/AnimationBlendIssueTexts.h"
#include "../Private/Blend/AnimationBlendSampleText.h"
#include "SwitchedAllocator.h"

#include <Base/InitializerList.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/PlatformMath.h>

// 블렌드 편집 클래스의 시험이다(Docs/Design/AnimationBlend 10.6.1, 10.10절).
namespace rocks::editor::animation_blend_edits_tests {

using namespace animation_blend_edits_test_support;

// 파일 범위에 Text를 두면 프로그램이 끝날 때 누수로 보고된다. 쓸 때마다 만든다.
Text MoveLabel() noexcept {
    return Text::FromValue("Move Sample");
}

TEST(EditorAnimation_BlendEditsReadTheAsset) {
    EditsBench bench;
    REQUIRE(bench.ready);
    AnimationBlendEdits& edits = bench.edits;
    REQUIRE(edits.Axes().Size() == 1 && edits.Samples().Size() == 2);
    CHECK(edits.Axes()[0].max == 600.0f && edits.Samples()[1].position.x == 300.0f);
    CHECK(ShowsAs(edits.AxisName(0), "Speed") && edits.AxisName(1).IsEmpty());
    CHECK(ShowsAs(edits.SampleName(0), "Walk") && ShowsAs(edits.SampleName(1), "Run"));
    CHECK(edits.SampleName(2).IsEmpty() && edits.SampleIssue(2).IsEmpty());
    CHECK(edits.SampleClip(1) == FixedId(RunId) && edits.SampleClip(2).IsNull());
    CHECK(edits.Issues().IsEmpty() && !edits.HasPlacementIssue() && !edits.UsesGrid());
    CHECK(!edits.SampleFrame(0).HasValue() && !edits.SampleFrame(2).HasValue());
    CHECK(edits.CanEdit());

    // 바뀐 것이 없으면 번호도 그대로다.
    const uint64 revision = edits.Revision();
    CHECK(edits.Revision() == revision);
}

TEST(EditorAnimation_BlendEditsStartRules) {
    EditsBench bench;
    REQUIRE(bench.ready);
    AnimationBlendEdits other(bench.env.allocator);
    CHECK(other.Start({}).Error() == ErrorCode::InvalidArgument);
    CHECK(!other.CanEdit() && other.Samples().IsEmpty() && other.HasPlacementIssue());
    // 블렌드가 아니면 시작하지 않고, 다시 시작할 수 있다.
    CHECK(!other.Start(
        {.document = bench.document, .packages = &bench.Packages(), .blend = bench.Asset(WalkId)}));
    const auto start = [&]() noexcept {
        return other.Start({.document = bench.document,
                            .packages = &bench.Packages(),
                            .blend = bench.Asset(BlendId)});
    };
    REQUIRE(start());
    CHECK(start().Error() == ErrorCode::AlreadyExists);
    other.Release();
    CHECK(other.Samples().Size() == 2 && !other.CanEdit());
}

TEST(EditorAnimation_BlendEditsMoveIsOneUndoStep) {
    EditsBench bench;
    REQUIRE(bench.ready);
    AnimationBlendEdits& edits = bench.edits;
    const usize records = bench.History().UndoCount();
    edits.BeginEdit(MoveLabel());
    REQUIRE(bench.Drag(1, 200.0f));
    REQUIRE(bench.Drag(1, 450.0f));
    // 끄는 동안에는 화면만 바뀐다.
    CHECK(edits.Samples()[1].position.x == 450.0f && bench.Stored(1) == 300.0f);
    CHECK(bench.History().UndoCount() == records);
    edits.EndEdit(true);
    CHECK(edits.Samples()[1].position.x == 450.0f && bench.Stored(1) == 450.0f);
    CHECK(bench.History().UndoCount() == records + 1 && bench.failures == 0);

    uint64 revision = edits.Revision();
    REQUIRE(bench.History().Undo());
    CHECK(edits.Revision() != revision);
    CHECK(edits.Samples()[1].position.x == 300.0f && bench.Stored(1) == 300.0f);
    revision = edits.Revision();
    REQUIRE(bench.History().Redo());
    CHECK(edits.Revision() != revision && edits.Samples()[1].position.x == 450.0f);
}

TEST(EditorAnimation_BlendEditsMovesStartFromTheFirstValue) {
    EditsBench bench;
    REQUIRE(bench.ready);
    AnimationBlendEdits& edits = bench.edits;
    edits.BeginEdit(MoveLabel());
    // 범위 밖으로 끌면 축이 넓어지고, 돌아오면 처음 축이다.
    REQUIRE(bench.Drag(1, 750.0f));
    CHECK(edits.Axes()[0].max == 800.0f);
    REQUIRE(bench.Drag(1, 500.0f));
    CHECK(edits.Axes()[0].max == 600.0f);
    // 막힌 자리면 앞의 자리에 머문다.
    CHECK(bench.Drag(1, 0.0f).Error() == ErrorCode::AlreadyExists);
    CHECK(edits.Samples()[1].position.x == 500.0f);
    edits.EndEdit(true);
    CHECK(bench.Stored(1) == 500.0f && bench.failures == 0);
}

TEST(EditorAnimation_BlendEditsCancelAndEmptyBundle) {
    EditsBench bench;
    REQUIRE(bench.ready);
    AnimationBlendEdits& edits = bench.edits;
    const usize records = bench.History().UndoCount();
    edits.BeginEdit(MoveLabel());
    REQUIRE(bench.Drag(1, 450.0f));
    const uint64 moved = edits.Revision();
    edits.EndEdit(false);
    CHECK(edits.Revision() != moved && edits.Samples()[1].position.x == 300.0f);
    edits.BeginEdit(MoveLabel());
    edits.EndEdit(true);
    // 제자리로 끌어도 기록하지 않는다.
    edits.BeginEdit(MoveLabel());
    REQUIRE(bench.Drag(1, 300.0f));
    edits.EndEdit(true);
    CHECK(bench.Stored(1) == 300.0f && bench.History().UndoCount() == records);
    CHECK(bench.failures == 0);
}

TEST(EditorAnimation_BlendEditsOutsideChangeDuringADrag) {
    EditsBench bench;
    REQUIRE(bench.ready);
    AnimationBlendEdits& edits = bench.edits;
    const auto place = [&](float x) noexcept {
        return bench.Change<AnimationBlend>(bench.Asset(BlendId),
                                            [x](AnimationBlend& blend) noexcept {
                                                blend.samples[0].position.x = x;
                                                return true;
                                            });
    };
    edits.BeginEdit(MoveLabel());
    REQUIRE(bench.Drag(1, 450.0f));
    REQUIRE(place(100.0f));
    (void)edits.Revision();
    // 끄는 동안에는 끌기 전의 값에서 이어 간다.
    CHECK(edits.Samples()[0].position.x == 0.0f && edits.Samples()[1].position.x == 450.0f);
    REQUIRE(bench.Drag(1, 500.0f));
    CHECK(edits.Samples()[0].position.x == 0.0f);
    // 놓으면 옛 값으로 덮지 않고 알린다.
    const usize records = bench.History().UndoCount();
    edits.EndEdit(true);
    CHECK(bench.Stored(0) == 100.0f && bench.Stored(1) == 300.0f);
    CHECK(edits.Samples()[0].position.x == 100.0f && edits.Samples()[1].position.x == 300.0f);
    CHECK(bench.History().UndoCount() == records && bench.failures == 1);
    CHECK(ShowsAs(bench.lastFailure,
                  "The change was dropped because the asset changed while you were dragging."));

    // 취소하면 알리지 않고 새 값을 본다.
    edits.BeginEdit(MoveLabel());
    REQUIRE(bench.Drag(1, 450.0f) && place(200.0f));
    edits.EndEdit(false);
    CHECK(edits.Samples()[0].position.x == 200.0f && bench.failures == 1);

    // 화면이 읽기 전에 바뀐 것이면 시작한 자리가 옛 값이다. 이것도 버린다.
    REQUIRE(place(150.0f) && edits.BeginEdit(MoveLabel()) && bench.Drag(1, 450.0f));
    edits.EndEdit(true);
    CHECK(bench.Stored(0) == 150.0f && bench.Stored(1) == 300.0f && bench.failures == 2);
    // 화면이 읽은 뒤에 시작한 끌기는 쓴다.
    REQUIRE(place(120.0f));
    (void)edits.Revision();
    REQUIRE(edits.BeginEdit(MoveLabel()) && bench.Drag(1, 450.0f));
    edits.EndEdit(true);
    CHECK(bench.Stored(0) == 120.0f && bench.Stored(1) == 450.0f && bench.failures == 2);

    // 편집 하나도 먼저 다시 읽는다.
    REQUIRE(place(50.0f));
    REQUIRE(edits.Edit(
        "Scale", AnimationBlendDraftEdit::CreateLambda([](AnimationBlendDraft& draft) noexcept {
            AnimationBlendSample sample = draft.Samples()[1];
            sample.rateScale = 2.0f;
            return draft.SetSample(1, sample);
        })));
    CHECK(bench.Stored(0) == 50.0f && edits.Samples()[1].rateScale == 2.0f);
}

TEST(EditorAnimation_BlendEditsUnreadAssetCannotBeEdited) {
    EditsBench bench;
    REQUIRE(bench.ready);
    SwitchedAllocator allocator(bench.env.allocator);
    AnimationBlendEdits edits(allocator);
    REQUIRE(edits.Start({.document = bench.document,
                         .packages = &bench.Packages(),
                         .blend = bench.Asset(BlendId)}));
    const auto place = [&](float x) noexcept {
        return bench.Change<AnimationBlend>(bench.Asset(BlendId),
                                            [x](AnimationBlend& blend) noexcept {
                                                blend.samples[0].position.x = x;
                                                return true;
                                            });
    };
    REQUIRE(place(100.0f));
    allocator.fails = true;
    (void)edits.Revision();
    allocator.fails = false;
    CHECK(edits.Samples().IsEmpty() && !edits.CanEdit());
    // 빈 초안을 쓰면 축과 표본이 지워진다.
    CHECK(!edits.Edit("Same",
                      AnimationBlendDraftEdit::CreateLambda(
                          [](AnimationBlendDraft&) noexcept { return Result<void>::Success(); })));
    CHECK(bench.Stored(0) == 100.0f && bench.StoredClips() == 2);

    // 다음에 읽으면 다시 고칠 수 있다.
    REQUIRE(place(150.0f));
    (void)edits.Revision();
    CHECK(edits.Samples().Size() == 2 && edits.CanEdit());
    CHECK(edits.RemoveSample("Delete Sample", 0));
    CHECK(bench.StoredClips() == 1);
    edits.Release();
}

TEST(EditorAnimation_BlendEditsSameValueLeavesNoRecord) {
    EditsBench bench;
    REQUIRE(bench.ready);
    const usize records = bench.History().UndoCount();
    REQUIRE(bench.edits.Edit(
        "Same", AnimationBlendDraftEdit::CreateLambda([](AnimationBlendDraft& draft) noexcept {
            return draft.SetSample(1, draft.Samples()[1]);
        })));
    CHECK(bench.History().UndoCount() == records);
}

TEST(EditorAnimation_BlendEditsRemoveDropsTheClip) {
    EditsBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.edits.RemoveSample("Delete Sample", 0));
    REQUIRE(bench.edits.Samples().Size() == 1);
    CHECK(bench.StoredClips() == 1 && bench.edits.SampleClip(0) == FixedId(RunId));
    REQUIRE(bench.History().Undo());
    (void)bench.edits.Revision();
    CHECK(bench.edits.Samples().Size() == 2 && bench.StoredClips() == 2);
    CHECK(bench.edits.SampleClip(0) == FixedId(WalkId));

    // 하나도 남지 않으면 배치하지 않는다.
    REQUIRE(bench.edits.RemoveSample("Delete Sample", 0));
    REQUIRE(bench.edits.RemoveSample("Delete Sample", 0));
    CHECK(bench.edits.HasPlacementIssue() && bench.StoredClips() == 0);
    CHECK(bench.edits.RemoveSample("Delete Sample", 0).Error() == ErrorCode::InvalidArgument);
    CHECK(bench.failures == 1);
}

TEST(EditorAnimation_BlendEditsRefusals) {
    EditsBench bench;
    REQUIRE(bench.ready);
    AnimationBlendEdits& edits = bench.edits;
    edits.BeginEdit(MoveLabel());
    CHECK(edits.RemoveSample("Delete Sample", 0).Error() == ErrorCode::Busy);
    CHECK(edits.PasteSample("", {}).Error() == ErrorCode::Busy);
    edits.EndEdit(false);
    CHECK(bench.failures == 2);

    bench.document->SetReadOnly(true);
    CHECK(!edits.CanEdit());
    CHECK(edits.RemoveSample("Delete Sample", 0).Error() == ErrorCode::PermissionDenied);
    CHECK(ShowsAs(bench.lastFailure, "The animation blend is read-only."));
    edits.BeginEdit(MoveLabel());
    REQUIRE(bench.Drag(1, 450.0f));
    edits.EndEdit(true);
    CHECK(bench.failures == 4 && bench.Stored(1) == 300.0f);
    CHECK(edits.Samples()[1].position.x == 300.0f);
    bench.document->SetReadOnly(false);

    // 문서를 놓은 뒤에 화면이 묶음을 닫아도 된다.
    edits.BeginEdit(MoveLabel());
    REQUIRE(bench.Drag(1, 450.0f));
    edits.Release();
    edits.EndEdit(true);
    CHECK(bench.failures == 4 && bench.Stored(1) == 300.0f);
}

TEST(EditorAnimation_BlendEditsSeeOtherAssets) {
    EditsBench bench;
    REQUIRE(bench.ready);
    AnimationBlendEdits& edits = bench.edits;
    // 클립이 다른 곳에서 틀리게 바뀌면 그 클립의 표본만 무효다. 배치는 그대로다.
    uint64 revision = edits.Revision();
    REQUIRE(bench.Change<AnimationClip>(bench.Asset(RunId), [](AnimationClip& clip) noexcept {
        clip.rateScale = 0.0f;
        return true;
    }));
    CHECK(edits.Revision() != revision);
    CHECK(edits.SampleIssue(0).IsEmpty());
    CHECK(ShowsAs(edits.SampleIssue(1), "The rate scale of the animation clip is zero."));
    CHECK(!edits.HasPlacementIssue() && edits.Issues().Size() == 1);

    // 색인이 바뀌면 이름을 다시 읽게 번호만 오른다. 끌던 자리는 남는다.
    edits.BeginEdit(MoveLabel());
    REQUIRE(bench.Drag(1, 450.0f));
    revision = edits.Revision();
    REQUIRE(bench.MakeClip("/Game/Later", ExtraId));
    CHECK(edits.Revision() != revision && edits.Samples()[1].position.x == 450.0f);
    edits.EndEdit(false);
}

TEST(EditorAnimation_BlendEditsPlacementIssues) {
    EditsBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Change<AnimationBlend>(bench.Asset(BlendId), [](AnimationBlend& blend) noexcept {
        blend.samples[1].position.x = 900.0f;
        blend.samples[0].useSingleFrame = true;
        blend.samples[0].singleFrameTime = 0.5f;
        return true;
    }));
    (void)bench.edits.Revision();
    CHECK(bench.edits.HasPlacementIssue() && bench.edits.SampleIssue(0).IsEmpty());
    CHECK(ShowsAs(bench.edits.SampleIssue(1), "Sample 1 is outside the axis range."));
    const auto frame = bench.edits.SampleFrame(0);
    REQUIRE(frame.HasValue());
    CHECK(frame.Value() == 15);
}

TEST(EditorAnimation_BlendEditsReadClipProblems) {
    using Problem = AnimationClipProblem;
    EditsBench bench;
    REQUIRE(bench.ready);
    const auto additive = [&](uint64 id, uint64 base) noexcept {
        return [&bench, id, base](AnimationClip& clip) noexcept {
            clip.additive.type = AdditiveType::LocalSpace;
            clip.additive.basePose = AdditiveBasePose::Frame;
            return bench.Packages()
                .Registry()
                .SetReference(bench.Packages().Access(), bench.Asset(id),
                              clip.additive.basePoseClip, bench.Asset(base))
                .IsOk();
        };
    };
    REQUIRE(
        bench.MakeClip("/Game/Horse_Run", ExtraId, OtherSkeletonId) &&
        bench.MakeClip("/Game/Stopped", ExtraId + 1, SkeletonId,
                       [](AnimationClip& clip) noexcept {
                           clip.rateScale = 0.0f;
                           return true;
                       }) &&
        bench.MakeClip("/Game/Lean", ExtraId + 2, SkeletonId, additive(ExtraId + 2, WalkId)) &&
        bench.MakeClip("/Game/BadLean", ExtraId + 3, SkeletonId, additive(ExtraId + 3, ExtraId)));
    AnimationBlendDraftClip clip;
    CHECK(bench.edits.ReadClip(bench.Asset(JogId), clip) == Problem::None);
    CHECK(clip.asset == FixedId(JogId) && clip.length == 1.0);
    CHECK(bench.edits.ReadClip({}, clip) == Problem::NotClip);
    CHECK(bench.edits.ReadClip(bench.Asset(BlendId), clip) == Problem::NotClip);
    CHECK(bench.edits.ReadClip(bench.Asset(ExtraId), clip) == Problem::OtherSkeleton);
    CHECK(bench.edits.ReadClip(bench.Asset(ExtraId + 1), clip) == Problem::Rate);
    CHECK(bench.edits.ReadClip(bench.Asset(ExtraId + 3), clip) == Problem::BaseClip);
    // 놓을 수 없으면 값은 그대로다.
    CHECK(clip.asset == FixedId(JogId));
    CHECK(bench.edits.ReadClip(bench.Asset(ExtraId + 2), clip) == Problem::None);
    CHECK(clip.additiveType == AdditiveType::LocalSpace);

    // 가산 종류가 섞이는 것은 초안이 막는다.
    const auto added = bench.edits.Edit(
        "Add Sample",
        AnimationBlendDraftEdit::CreateLambda([&](AnimationBlendDraft& draft) noexcept {
            AnimationBlendSample sample;
            sample.position = Vec2(500.0f, 0.0f);
            const auto number = draft.AddSample(sample, clip);
            return number ? Result<void>::Success() : Result<void>::Failure(number.Error());
        }));
    CHECK(added.Error() == ErrorCode::TypeMismatch && bench.failures == 1);
    CHECK(bench.edits.Samples().Size() == 2 && bench.StoredClips() == 2);
}

// 목록을 거를 때는 패키지를 열지 않는다. 닫힌 클립은 색인을 본다.
TEST(EditorAnimation_BlendEditsCouldUse) {
    EditsBench bench;
    REQUIRE(bench.ready);
    const auto lean = [](AnimationClip& clip) noexcept {
        clip.additive.type = AdditiveType::LocalSpace;
        return true;
    };
    REQUIRE(bench.MakeClip("/Game/Horse_Run", ExtraId, OtherSkeletonId) &&
            bench.MakeClip("/Game/Lean", ExtraId + 1, SkeletonId, lean));
    AnimationBlendEdits& edits = bench.edits;
    for (const bool isOpen : {true, false}) {
        CHECK(edits.CouldUse(FixedId(JogId), {}) && edits.CouldUse(FixedId(JogId), 1));
        CHECK(!edits.CouldUse(FixedId(ExtraId), {}));
        CHECK(!edits.CouldUse(FixedId(ExtraId + 1), {}));
        for (const uint64 id : {JogId, ExtraId, ExtraId + 1}) {
            REQUIRE(!isOpen || bench.Packages().Close(FixedId(id)));
            CHECK(bench.Packages().Find(FixedId(id)) == nullptr);
        }
    }

    CHECK(!edits.CouldUse({}, {}) && !edits.CouldUse(FixedId(0x9999), {}));
    CHECK(!edits.CouldUse(FixedId(SkeletonId), {}) && !edits.CouldUse(FixedId(BlendId), {}));
    // 표본이 하나면 그 표본의 클립은 가산 종류를 바꿀 수 있다.
    REQUIRE(edits.RemoveSample("Remove", 1));
    CHECK(edits.CouldUse(FixedId(ExtraId + 1), 0) && !edits.CouldUse(FixedId(ExtraId + 1), {}));
    // 표본이 없으면 가산 종류를 가리지 않는다.
    REQUIRE(edits.RemoveSample("Remove", 0));
    CHECK(edits.CouldUse(FixedId(ExtraId + 1), {}) && !edits.CouldUse(FixedId(ExtraId), {}));
    edits.Release();
    CHECK(!edits.CouldUse(FixedId(JogId), {}));
}

TEST(EditorAnimation_BlendEditsReplaceClip) {
    EditsBench bench;
    REQUIRE(bench.ready && bench.MakeClip("/Game/Horse_Run", ExtraId, OtherSkeletonId));
    AnimationBlendEdits& edits = bench.edits;
    REQUIRE(bench.Packages().Close(FixedId(JogId)));
    REQUIRE(edits.ReplaceClip(1, FixedId(JogId)));
    // 닫힌 클립은 열고, 쓰지 않게 된 클립은 뺀다.
    CHECK(edits.SampleClip(1) == FixedId(JogId) && bench.StoredClips() == 2);
    CHECK(edits.Samples()[1].position.x == 300.0f);
    CHECK(edits.ReplaceClip(1, FixedId(ExtraId)).Error() == ErrorCode::InvalidArgument);
    CHECK(!edits.ReplaceClip(1, FixedId(0x9999)) && !edits.ReplaceClip(7, FixedId(RunId)));
    CHECK(bench.failures == 3 && edits.SampleClip(1) == FixedId(JogId));

    const auto frames = edits.SampleFrames(1);
    REQUIRE(frames.HasValue());
    CHECK(frames->rate == 30.0 && frames->last == 30 && frames->length == 1.0);
    CHECK(!edits.SampleFrames(2));
}

TEST(EditorAnimation_BlendEditsEditAsset) {
    EditsBench bench;
    REQUIRE(bench.ready);
    AnimationBlendEdits& edits = bench.edits;
    const auto smooth = AnimationBlendAssetEdit::CreateLambda([](AnimationBlend& blend) noexcept {
        blend.weightSpeed = 3.0f;
        return Result<void>::Success();
    });
    const auto stored = [&edits]() noexcept {
        float speed = -1.0f;
        CHECK(edits.ReadBlend(Delegate<void(const AnimationBlend&)>::CreateLambda(
            [&speed](const AnimationBlend& blend) noexcept { speed = blend.weightSpeed; })));
        return speed;
    };
    const float before = stored();
    const usize records = bench.History().UndoCount();
    REQUIRE(edits.EditAsset("Smooth", smooth));
    CHECK(stored() == 3.0f && bench.History().UndoCount() == records + 1);
    REQUIRE(bench.History().Undo());
    CHECK(stored() == before);

    REQUIRE(edits.BeginEdit(MoveLabel()));
    CHECK(edits.EditAsset("Smooth", smooth).Error() == ErrorCode::Busy);
    edits.EndEdit(false);
    bench.document->SetReadOnly(true);
    CHECK(edits.EditAsset("Smooth", smooth).Error() == ErrorCode::PermissionDenied);
    CHECK(stored() == before && bench.failures == 2);
}

TEST(EditorAnimation_BlendEditsCopyAndPaste) {
    EditsBench bench;
    REQUIRE(bench.ready);
    AnimationBlendEdits& edits = bench.edits;
    REQUIRE(edits.Edit(
        "Setup", AnimationBlendDraftEdit::CreateLambda([](AnimationBlendDraft& draft) noexcept {
            AnimationBlendSample sample = draft.Samples()[1];
            sample.rateScale = -1.5f;
            sample.useSingleFrame = true;
            sample.singleFrameTime = 0.25f;
            sample.includeInAnalyzeAll = false;
            return draft.SetSample(1, sample);
        })));
    String text(bench.env.allocator);
    REQUIRE(edits.CopySample(1, text));
    CHECK(IsAnimationBlendSampleText(text.View()));
    CHECK(edits.CopySample(2, text).Error() == ErrorCode::InvalidArgument);

    const usize records = bench.History().UndoCount();
    const auto pasted = edits.PasteSample(text.View(), Vec2(500.0f, 0.0f));
    REQUIRE(pasted);
    REQUIRE(pasted.Value() == 2 && edits.Samples().Size() == 3);
    const AnimationBlendSample& sample = edits.Samples()[2];
    CHECK(sample.position.x == 500.0f && sample.rateScale == -1.5f && sample.useSingleFrame);
    CHECK(sample.singleFrameTime == 0.25f && !sample.includeInAnalyzeAll);
    CHECK(edits.SampleClip(2) == FixedId(RunId) && bench.StoredClips() == 2);
    CHECK(bench.History().UndoCount() == records + 1);

    // 찬 자리에는 붙이지 않는다.
    CHECK(edits.PasteSample(text.View(), Vec2(500.0f, 0.0f)).Error() == ErrorCode::AlreadyExists);
    CHECK(ShowsAs(bench.lastFailure, "Another sample is already at this position."));
    CHECK(edits.Samples().Size() == 3 && bench.History().UndoCount() == records + 1);
}

TEST(EditorAnimation_BlendEditsPasteOpensTheClip) {
    EditsBench bench;
    REQUIRE(bench.ready);
    const auto textOf = [&](uint64 id, StringBuilderBase& out) noexcept {
        return WriteAnimationBlendSampleText({.clip = FixedId(id)}, out).IsOk();
    };
    StringBuilder jog(bench.env.allocator);
    REQUIRE(textOf(JogId, jog) && bench.Packages().Close(FixedId(JogId)));
    REQUIRE(bench.Packages().Find(FixedId(JogId)) == nullptr);
    REQUIRE(bench.edits.PasteSample(jog.View(), Vec2(500.0f, 0.0f)));
    CHECK(ShowsAs(bench.edits.SampleName(2), "Jog") && bench.StoredClips() == 3);

    // 없는 클립, 클립이 아닌 에셋, 우리 글이 아닌 것이다.
    StringBuilder missing(bench.env.allocator);
    StringBuilder skeleton(bench.env.allocator);
    REQUIRE(textOf(0x9999, missing) && textOf(SkeletonId, skeleton));
    CHECK(!bench.edits.PasteSample(missing.View(), Vec2(100.0f, 0.0f)));
    CHECK(ShowsAs(bench.lastFailure,
                  "The animation clip of the copied sample is not in this project."));
    CHECK(!bench.edits.PasteSample(skeleton.View(), Vec2(100.0f, 0.0f)));
    CHECK(ShowsAs(bench.lastFailure, "Only animation clips can be placed in the blend."));
    CHECK(bench.edits.PasteSample("hello", Vec2(100.0f, 0.0f)).Error() == ErrorCode::CorruptData);
    CHECK(ShowsAs(bench.lastFailure, "The clipboard does not contain a blend sample."));
    CHECK(bench.edits.PasteSample(R"({"rocksAnimationBlendSample":2})", {}).Error() ==
          ErrorCode::Unsupported);
    CHECK(ShowsAs(bench.lastFailure,
                  "The copied sample was made by a different version of the editor."));
    CHECK(bench.failures == 4 && bench.edits.Samples().Size() == 3);
}

// 손상된 파일은 열지 못한 것이고, 블렌드는 그대로다.
TEST(EditorAnimation_BlendEditsPasteBrokenClipFile) {
    EditsBench bench;
    REQUIRE(bench.ready);
    StringBuilder jog(bench.env.allocator);
    REQUIRE(WriteAnimationBlendSampleText({.clip = FixedId(JogId)}, jog) &&
            bench.Packages().Close(FixedId(JogId)));
    REQUIRE(bench.assets.WriteText(bench.assets.project.Root(), "Content/Jog.rasset", "broken"));
    CHECK(!bench.edits.PasteSample(jog.View(), Vec2(500.0f, 0.0f)));
    CHECK(bench.failures == 1 &&
          ShowsAs(bench.lastFailure, "The animation clip could not be opened."));
    CHECK(bench.edits.Samples().Size() == 2 && bench.StoredClips() == 2);
}

TEST(EditorAnimation_BlendEditsTryEditChangesNothing) {
    EditsBench bench;
    REQUIRE(bench.ready);
    AnimationBlendEdits& edits = bench.edits;
    const usize records = bench.History().UndoCount();
    const auto move = [](float x) noexcept {
        return AnimationBlendDraftEdit::CreateLambda([x](AnimationBlendDraft& draft) noexcept {
            const AnimationBlendSampleMove moved{.sample = 1, .position = Vec2(x, 0.0f)};
            return draft.MoveSamples(Span<const AnimationBlendSampleMove>(&moved, 1));
        });
    };
    CHECK(edits.TryEdit(move(450.0f)));
    CHECK(edits.TryEdit(move(0.0f)).Error() == ErrorCode::AlreadyExists);
    CHECK(edits.Samples()[1].position.x == 300.0f && bench.Stored(1) == 300.0f);
    CHECK(bench.History().UndoCount() == records);
    REQUIRE(edits.BeginEdit(MoveLabel()));
    CHECK(edits.TryEdit(move(450.0f)).Error() == ErrorCode::Busy);
    edits.EndEdit(false);
    bench.document->SetReadOnly(true);
    CHECK(edits.TryEdit(move(450.0f)).Error() == ErrorCode::PermissionDenied);
    // 해 본 것은 알리지 않는다.
    CHECK(bench.failures == 0);
}

TEST(EditorAnimation_BlendEditsIssueOfRepeatedClip) {
    EditsBench bench;
    REQUIRE(bench.ready);
    // 가져온 에셋은 같은 클립을 두 번 가질 수 있다. 검증은 앞의 것에만 문제를 단다.
    REQUIRE(bench.Change<AnimationBlend>(bench.Asset(BlendId), [&](AnimationBlend& blend) noexcept {
        const ObjectHandle clips[] = {bench.Asset(WalkId), bench.Asset(WalkId)};
        return bench.Packages()
            .Registry()
            .AssignReferences(bench.Packages().Access(), bench.Asset(BlendId), blend.clips,
                              Span<const ObjectHandle>(clips))
            .IsOk();
    }));
    REQUIRE(bench.Change<AnimationClip>(bench.Asset(WalkId), [](AnimationClip& clip) noexcept {
        clip.rateScale = 0.0f;
        return true;
    }));
    (void)bench.edits.Revision();
    CHECK(ShowsAs(bench.edits.SampleIssue(0), "The rate scale of the animation clip is zero."));
    CHECK(ShowsAs(bench.edits.SampleIssue(1), "The rate scale of the animation clip is zero."));
}

TEST(EditorAnimation_BlendSampleTextRules) {
    SystemAllocator allocator;
    const auto read = [&](StringView text) noexcept {
        return ReadAnimationBlendSampleText(text, allocator).Error();
    };
    constexpr StringView Whole =
        R"({"rocksAnimationBlendSample":1,"clip":"00000000-0000-0000-0000-000000000001",)"
        R"("rateScale":2,"useSingleFrame":false,"singleFrameTime":0.5,"includeInAnalyzeAll":true})";
    const auto whole = ReadAnimationBlendSampleText(Whole, allocator);
    REQUIRE(whole);
    CHECK(whole.Value().value.rateScale == 2.0f && whole.Value().value.singleFrameTime == 0.5f);
    CHECK(IsAnimationBlendSampleText(Whole) && !IsAnimationBlendSampleText("{\"other\":1}"));
    CHECK(read(R"({"rocksAnimationBlendSample":2})") == ErrorCode::Unsupported);
    CHECK(read(R"({"rocksAnimationBlendSample":1})") == ErrorCode::CorruptData);
    CHECK(read("[]") == ErrorCode::CorruptData && read("") == ErrorCode::CorruptData);
    // float에 들어가지 않는 수다.
    CHECK(read(R"({"rocksAnimationBlendSample":1,"clip":"00000000-0000-0000-0000-000000000001",)"
               R"("rateScale":1e300,"useSingleFrame":false,"singleFrameTime":0,)"
               R"("includeInAnalyzeAll":true})") == ErrorCode::CorruptData);

    AnimationBlendCopiedSample infinite;
    infinite.value.rateScale = platform::PlatformMath::Infinity<float>();
    StringBuilder out(allocator);
    CHECK(WriteAnimationBlendSampleText(infinite, out).Error() == ErrorCode::InvalidArgument);
}

TEST(EditorAnimation_BlendIssueTextsCoverEveryIssue) {
    CHECK(AnimationBlendIssueText({}).IsEmpty());
    AnimationBlendDiagnostic issue;
    issue.index = 0;
    issue.related = 1;
    const auto last = static_cast<uint32>(AnimationBlendIssue::EventMode);
    for (uint32 kind = 1; kind <= last; ++kind) {
        issue.issue = static_cast<AnimationBlendIssue>(kind);
        const Text text = AnimationBlendIssueText(issue);
        CHECK(!text.IsEmpty() && !ShowsAs(text, "The animation blend could not be changed."));
        CHECK(ResolveText(text, TextContextSnapshot::Source()).IsOk());
    }

    CHECK(AnimationBlendClipProblemText(AnimationClipProblem::None).IsEmpty());
    CHECK(AnimationBlendEditErrorText(ErrorCode::None).IsEmpty());
}

} // namespace rocks::editor::animation_blend_edits_tests
