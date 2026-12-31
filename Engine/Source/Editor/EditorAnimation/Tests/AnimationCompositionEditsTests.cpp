#include "../Private/Composition/AnimationCompositionIssueTexts.h"
#include "AnimationCompositionEditsTestBench.h"
#include "SwitchedAllocator.h"

#include <Base/InitializerList.h>
#include <Platform/PlatformMath.h>

// 컴포지션 편집 클래스의 시험이다(Docs/Design/AnimationComposition 13.14.3절).
namespace rocks::editor::animation_composition_edits_tests {

using namespace animation_composition_edits_test_support;

using DraftEdit = AnimationCompositionDraftEdit;
using SegmentState = AnimationCompositionSegmentState;

// 아무것도 바꾸지 않는 편집이다.
DraftEdit KeepAll() noexcept {
    return DraftEdit::CreateLambda(
        [](AnimationCompositionDraft&) noexcept { return Result<void>::Success(); });
}

TEST(EditorAnimation_CompositionEditsReadTheAsset) {
    CompositionBench bench;
    REQUIRE(bench.ready);
    AnimationCompositionEdits& edits = bench.edits;
    CHECK(edits.CanEdit() && !edits.IsEditing() && edits.Problems().IsEmpty());
    REQUIRE(edits.Draft().TrackCount() == 2 && edits.Draft().Sections().Size() == 2);
    CHECK(bench.Order(0, "Walk,Run,Jog") && bench.Order(1, "Jog"));
    CHECK(edits.Draft().Length() == 2.5 && edits.Draft().SegmentStart(0, 2) == 2.0);
    CHECK(ShowsAs(edits.NameText(edits.Draft().TrackSlot(1)), "UpperBody"));
    CHECK(ShowsAs(edits.SlotGroupName(edits.Draft().TrackSlot(0)), "DefaultGroup"));
    CHECK(ShowsAs(edits.SlotGroupName(bench.N("Face")), "FaceGroup"));
    CHECK(edits.SlotGroupName(bench.N("Nowhere")).IsEmpty() && edits.NameText({}).IsEmpty());
    CHECK(edits.SegmentClip(0, 1) == FixedId(RunId) && edits.SegmentClip(0, 9).IsNull());
    CHECK(edits.SegmentName(7, 0).IsEmpty());
    CHECK(edits.TimelineRate() == FrameRate::TryCreate(30, 1).Value());
    CHECK(!edits.HasUnevenFrameRates());
    CHECK(!edits.IsShortTrack(0) && edits.IsShortTrack(1) && !edits.IsShortTrack(9));

    bool hasRead = false;
    CHECK(edits.ReadComposition(Delegate<void(const AnimationComposition&)>::CreateLambda(
        [&hasRead](const AnimationComposition& composition) noexcept {
            hasRead = composition.autoBlendOut;
        })));
    CHECK(hasRead);

    // 바뀐 것이 없으면 번호도 그대로다.
    const uint64 revision = edits.Revision();
    CHECK(edits.Revision() == revision);
}

TEST(EditorAnimation_CompositionEditsStartRules) {
    CompositionBench bench;
    REQUIRE(bench.ready);
    AnimationCompositionEdits other(bench.env.allocator);
    CHECK(other.Start({}).Error() == ErrorCode::InvalidArgument);
    CHECK(!other.CanEdit() && other.Draft().TrackCount() == 0);
    CHECK(other.TimelineRate() == FrameRate::TryCreate(30, 1).Value());
    // 컴포지션이 아니면 시작하지 않고, 다시 시작할 수 있다.
    CHECK(!other.Start({.document = bench.document,
                        .packages = &bench.Packages(),
                        .composition = bench.Asset(WalkId)}));
    REQUIRE(bench.StartEdits(other));
    CHECK(!bench.StartEdits(other));
    other.Release();
    CHECK(!other.CanEdit() && other.Draft().TrackCount() == 2);
    CHECK(other.NameText(other.Draft().TrackSlot(0)).IsEmpty());
    CHECK(other.OpenClip(FixedId(WalkId)).Error() == ErrorCode::NotReady);
    CHECK(other.Edit("Same", KeepAll()).Error() == ErrorCode::PermissionDenied);
}

TEST(EditorAnimation_CompositionEditIsOneStep) {
    CompositionBench bench;
    REQUIRE(bench.ready);
    AnimationCompositionEdits& edits = bench.edits;
    // 세그먼트와 섹션을 함께 바꿔도 한 단계다. 쓰지 않게 된 클립도 함께 빠진다.
    REQUIRE(edits.Edit(
        "Delete Items", DraftEdit::CreateLambda([](AnimationCompositionDraft& draft) noexcept {
            const uint32 section = 1;
            const AnimationCompositionSegmentIndex first{0, 0};
            auto done = draft.RemoveSections(Span<const uint32>(&section, 1));
            return done ? draft.RemoveSegments(
                              Span<const AnimationCompositionSegmentIndex>(&first, 1))
                        : Move(done);
        })));
    CHECK(bench.Order(0, "Run,Jog") && edits.Draft().Sections().Size() == 1);
    CHECK(bench.History().UndoCount() == 1);
    CHECK(bench.History().NextUndoTitle() == "Delete Items");
    CHECK(bench.Reads([](const AnimationComposition& composition) noexcept {
        return composition.clips.Size() == 2 && composition.sections.Size() == 1 &&
               composition.slotTracks.Size() == 2 &&
               composition.slotTracks[0].segments.Size() == 2 && composition.events.Size() == 1 &&
               composition.eventTracks.Size() == 1;
    }));

    REQUIRE(bench.History().Undo());
    (void)edits.Revision();
    CHECK(bench.Order(0, "Walk,Run,Jog") && edits.Draft().Sections().Size() == 2);
    CHECK(bench.failures == 0);
}

TEST(EditorAnimation_CompositionSameValueLeavesNoRecord) {
    CompositionBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.edits.Edit("Same", KeepAll()));
    CHECK(bench.History().UndoCount() == 0);
    // NaN은 자신과도 같지 않다. 그래도 바꾸지 않았으면 기록하지 않는다.
    REQUIRE(bench.Modify([](AnimationComposition& composition) noexcept {
        composition.slotTracks[0].segments[1].playRate = platform::PlatformMath::QuietNaN<float>();
        return true;
    }));
    REQUIRE(bench.edits.Edit("Same", KeepAll()));
    CHECK(bench.History().UndoCount() == 0 && bench.failures == 0);

    // 쓰지 않는 클립과 섹션의 순서는 다음에 고칠 때 정리한다. 정리만으로는 단계가 생기지 않는다.
    REQUIRE(bench.MakeClip("/Game/Spare", ExtraId) &&
            bench.Modify([&](AnimationComposition& composition) noexcept {
                composition.slotTracks[0].segments[1].playRate = 1.0f;
                const AnimationCompositionSection first = composition.sections[0];
                composition.sections[0] = composition.sections[1];
                composition.sections[1] = first;
                return AddAnimationCompositionClip(bench.Packages().Registry(),
                                                   bench.Packages().Access(),
                                                   bench.Asset(CompositionId), bench.Asset(ExtraId))
                    .IsOk();
            }));
    REQUIRE(bench.edits.Edit("Same", KeepAll()));
    CHECK(bench.History().UndoCount() == 0);
    REQUIRE(bench.edits.Edit("Move Segment", CompositionBench::MoveOne(0, 0, 9.0)));
    CHECK(bench.History().UndoCount() == 1);
    CHECK(bench.Reads([&](const AnimationComposition& composition) noexcept {
        return composition.clips.Size() == 3 && composition.sections[0].name == bench.N("Default");
    }));
}

TEST(EditorAnimation_CompositionEditAssetWritesFields) {
    CompositionBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.edits.EditAsset(
        "Set Rate Scale",
        AnimationCompositionAssetEdit::CreateLambda([](AnimationComposition& composition) noexcept {
            composition.rateScale = 2.0f;
            return Result<void>::Success();
        })));
    CHECK(bench.Reads([](const AnimationComposition& composition) noexcept {
        return composition.rateScale == 2.0f;
    }));
    CHECK(bench.History().UndoCount() == 1);

    // 실패한 편집은 고친 값을 되돌린다.
    CHECK(bench.edits
              .EditAsset("Set Rate Scale", AnimationCompositionAssetEdit::CreateLambda(
                                               [](AnimationComposition& composition) noexcept {
                                                   composition.rateScale = 3.0f;
                                                   return Result<void>::Failure(
                                                       ErrorCode::InvalidArgument);
                                               }))
              .Error() == ErrorCode::InvalidArgument);
    CHECK(bench.Reads([](const AnimationComposition& composition) noexcept {
        return composition.rateScale == 2.0f;
    }));
    CHECK(bench.History().UndoCount() == 1 && bench.failures == 1);
}

TEST(EditorAnimation_CompositionEditWritesEveryArray) {
    CompositionBench bench;
    REQUIRE(bench.ready && bench.Modify([&](AnimationComposition& composition) noexcept {
        composition.syncSlot = bench.N("UpperBody");
        return true;
    }));
    // 구성을 이루는 배열 모두가 달라지는 편집이다.
    REQUIRE(bench.edits.Edit(
        "Change Everything",
        DraftEdit::CreateLambda([&](AnimationCompositionDraft& draft) noexcept {
            const uint32 section = 1;
            const AnimationCompositionSegmentIndex first{0, 0};
            auto done = draft.SetTrackSlot(1, bench.N("Face"));
            done =
                done ? draft.RemoveSegments(Span<const AnimationCompositionSegmentIndex>(&first, 1))
                     : Move(done);
            done = done ? draft.RemoveSections(Span<const uint32>(&section, 1)) : Move(done);
            done = done ? draft.Events().RenameTrack(0, bench.N("Effects")) : Move(done);
            const AnimationEventMove move{.event = 0, .track = 0};
            return done ? draft.Events().MoveEvents(Span<const AnimationEventMove>(&move, 1), -0.5,
                                                    0)
                        : Move(done);
        })));
    const auto isChanged = [&](const AnimationComposition& composition) noexcept {
        return composition.syncSlot == bench.N("Face") &&
               composition.slotTracks[1].slot == bench.N("Face") &&
               composition.slotTracks[0].segments.Size() == 2 && composition.clips.Size() == 2 &&
               composition.sections.Size() == 1 &&
               composition.eventTracks[0] == bench.N("Effects") &&
               composition.events[0].time == 1.0f;
    };
    CHECK(bench.Reads(isChanged) && bench.History().UndoCount() == 1);
    // 한 단계로 모두 돌아온다.
    REQUIRE(bench.History().Undo());
    CHECK(bench.Reads([&](const AnimationComposition& composition) noexcept {
        return composition.syncSlot == bench.N("UpperBody") &&
               composition.slotTracks[1].slot == bench.N("UpperBody") &&
               composition.slotTracks[0].segments.Size() == 3 && composition.clips.Size() == 3 &&
               composition.sections.Size() == 2 &&
               composition.eventTracks[0] == bench.N("Combat") &&
               composition.events[0].time == 1.5f;
    }));
}

TEST(EditorAnimation_CompositionFailedWriteChangesNothing) {
    CompositionBench bench;
    REQUIRE(bench.ready);
    // 열 수는 있지만 클립이 아닌 에셋이다. 다른 배열을 쓴 뒤 클립의 참조를 쓸 때 실패한다.
    CHECK(!bench.edits.Edit(
        "Add Segment", DraftEdit::CreateLambda([](AnimationCompositionDraft& draft) noexcept {
            AnimationCompositionDraftClip wrong;
            wrong.asset = FixedId(SkeletonId);
            wrong.length = 1.0;
            const auto added = draft.InsertSegment(1, 0.0, wrong);
            return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
        })));
    CHECK(bench.Reads([](const AnimationComposition& composition) noexcept {
        return composition.slotTracks.Size() == 2 &&
               composition.slotTracks[1].segments.Size() == 1 && composition.clips.Size() == 3 &&
               composition.sections.Size() == 2 && composition.events.Size() == 1;
    }));
    CHECK(bench.Order(0, "Walk,Run,Jog") && bench.Order(1, "Jog"));
    CHECK(bench.failures == 1 && bench.History().UndoCount() == 0);
}

TEST(EditorAnimation_CompositionDragWritesOnce) {
    CompositionBench bench;
    REQUIRE(bench.ready);
    AnimationCompositionEdits& edits = bench.edits;
    REQUIRE(edits.BeginEdit());
    CHECK(!edits.BeginEdit() && edits.IsEditing());
    uint64 revision = edits.Revision();
    // 자리는 늘 끌기 전에서 구한다. 앞의 Preview에 더하지 않는다.
    for (const double offset : {0.9, 1.6}) {
        REQUIRE(edits.Preview("Move Segment", CompositionBench::MoveOne(0, 0, offset)));
        CHECK(edits.Revision() != revision);
        revision = edits.Revision();
    }

    CHECK(bench.Order(0, "Run,Walk,Jog"));
    CHECK(edits.Stored().FindSegmentValue(0, 0)->clip == 0);
    CHECK(bench.History().UndoCount() == 0);
    CHECK(edits.Edit("Other", KeepAll()).Error() == ErrorCode::Busy);
    CHECK(edits.TryEdit(KeepAll()).Error() == ErrorCode::Busy);
    edits.EndEdit(true);
    CHECK(bench.Order(0, "Run,Walk,Jog") && !edits.IsEditing());
    CHECK(bench.History().UndoCount() == 1);
    CHECK(bench.History().NextUndoTitle() == "Move Segment");

    // 취소하면 끌기 전의 값이다.
    REQUIRE(edits.BeginEdit());
    REQUIRE(edits.Preview("Move Segment", CompositionBench::MoveOne(0, 0, 9.0)));
    CHECK(bench.Order(0, "Walk,Jog,Run"));
    // 묶이지 않은 편집도 끌기 전의 값이다.
    REQUIRE(edits.Preview("Move Segment", {}));
    CHECK(bench.Order(0, "Run,Walk,Jog"));
    REQUIRE(edits.Preview("Move Segment", CompositionBench::MoveOne(0, 0, 9.0)));
    // 실패한 Preview는 앞의 값을 남긴다.
    CHECK(!edits.Preview("Move Segment", CompositionBench::MoveOne(0, 9, 1.0)));
    CHECK(bench.Order(0, "Walk,Jog,Run"));
    edits.EndEdit(false);
    CHECK(bench.Order(0, "Run,Walk,Jog") && bench.History().UndoCount() == 1);
}

TEST(EditorAnimation_CompositionStaleDragIsDropped) {
    CompositionBench bench;
    REQUIRE(bench.ready);
    AnimationCompositionEdits& edits = bench.edits;
    REQUIRE(edits.BeginEdit());
    REQUIRE(edits.Preview("Move Segment", CompositionBench::MoveOne(0, 0, 9.0)));
    REQUIRE(bench.Modify([](AnimationComposition& composition) noexcept {
        return composition.slotTracks[0].segments.TryRemoveAt(2).IsOk();
    }));
    // 끄는 동안에는 다시 읽지 않는다.
    (void)edits.Revision();
    CHECK(bench.Order(0, "Run,Jog,Walk"));
    edits.EndEdit(true);
    CHECK(bench.Order(0, "Walk,Run") && bench.History().UndoCount() == 0);
    CHECK(bench.failures == 1 &&
          bench.lastFailure.IsIdentical(AnimationCompositionEditErrorText(ErrorCode::Cancelled)));

    // 취소한 끌기는 알리지 않는다.
    REQUIRE(edits.BeginEdit());
    REQUIRE(bench.Modify([](AnimationComposition& composition) noexcept {
        composition.slotTracks[0].segments[0].loopCount = 2;
        return true;
    }));
    edits.EndEdit(false);
    CHECK(bench.failures == 1 && edits.Draft().FindSegmentValue(0, 0)->loopCount == 2);

    // 화면이 읽은 뒤, 묶음을 열기 바로 앞에 바뀐 것도 같다. 화면은 옛 자리로 끌기를 시작했다.
    REQUIRE(bench.Modify([](AnimationComposition& composition) noexcept {
        composition.slotTracks[0].segments[0].loopCount = 3;
        return true;
    }));
    REQUIRE(edits.BeginEdit());
    CHECK(edits.Stored().FindSegmentValue(0, 0)->loopCount == 2);
    REQUIRE(edits.Preview("Move Segment", CompositionBench::MoveOne(0, 0, 9.0)));
    edits.EndEdit(true);
    CHECK(bench.Order(0, "Walk,Run") && bench.History().UndoCount() == 0);
    CHECK(bench.failures == 2 && edits.Draft().FindSegmentValue(0, 0)->loopCount == 3);
}

TEST(EditorAnimation_CompositionEditsRefusals) {
    CompositionBench bench;
    REQUIRE(bench.ready);
    AnimationCompositionEdits& edits = bench.edits;
    // 초안이 거절한 편집은 알리고 남기지 않는다. TryEdit은 알리지 않는다.
    const auto addTaken = [&]() noexcept {
        return DraftEdit::CreateLambda(
            [name = bench.N("Loop")](AnimationCompositionDraft& draft) noexcept {
                const auto added = draft.AddSection(name, 0.5);
                return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
            });
    };
    CHECK(edits.TryEdit(addTaken()).Error() == ErrorCode::AlreadyExists && bench.failures == 0);
    CHECK(edits.Edit("Add Section", addTaken()).Error() == ErrorCode::AlreadyExists);
    CHECK(bench.failures == 1 && bench.History().UndoCount() == 0);

    // 열 수 없는 클립을 넣으면 쓰지 않는다. 초안만으로는 알 수 없어 TryEdit은 된다.
    const auto addGone = []() noexcept {
        return DraftEdit::CreateLambda([](AnimationCompositionDraft& draft) noexcept {
            AnimationCompositionDraftClip gone;
            gone.asset = FixedId(ExtraId + 9);
            gone.length = 1.0;
            const auto added = draft.InsertSegment(0, 0.0, gone);
            return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
        });
    };
    CHECK(edits.TryEdit(addGone()));
    CHECK(edits.Edit("Add Segment", addGone()).Error() == ErrorCode::NotFound);
    CHECK(bench.failures == 2 && bench.History().UndoCount() == 0);
    CHECK(bench.Order(0, "Walk,Run,Jog"));

    bench.document->SetReadOnly(true);
    CHECK(!edits.CanEdit());
    CHECK(edits.Edit("Same", KeepAll()).Error() == ErrorCode::PermissionDenied);
    CHECK(ShowsAs(bench.lastFailure, "The animation composition is read-only."));
    REQUIRE(edits.BeginEdit());
    CHECK(edits.Preview("Move Segment", CompositionBench::MoveOne(0, 0, 9.0)).Error() ==
          ErrorCode::PermissionDenied);
    edits.EndEdit(true);
    CHECK(bench.failures == 3);
    bench.document->SetReadOnly(false);

    // 문서를 놓은 뒤에 화면이 묶음을 닫아도 된다.
    REQUIRE(edits.BeginEdit());
    REQUIRE(edits.Preview("Move Segment", CompositionBench::MoveOne(0, 0, 9.0)));
    edits.Release();
    edits.EndEdit(true);
    CHECK(bench.failures == 3 && bench.History().UndoCount() == 0);
}

TEST(EditorAnimation_CompositionUnreadAssetCannotBeEdited) {
    CompositionBench bench;
    REQUIRE(bench.ready);
    SwitchedAllocator allocator(bench.env.allocator);
    AnimationCompositionEdits edits(allocator);
    REQUIRE(bench.StartEdits(edits));
    const auto touch = [&](float rate) noexcept {
        return bench.Modify([rate](AnimationComposition& composition) noexcept {
            composition.slotTracks[0].segments[0].playRate = rate;
            return true;
        });
    };
    REQUIRE(touch(2.0f));
    allocator.fails = true;
    (void)edits.Revision();
    allocator.fails = false;
    CHECK(edits.Draft().TrackCount() == 0 && !edits.CanEdit());
    // 빈 초안을 쓰면 줄이 모두 지워진다.
    CHECK(!edits.Edit("Same", KeepAll()));
    CHECK(bench.Reads([](const AnimationComposition& composition) noexcept {
        return composition.slotTracks.Size() == 2;
    }));

    // 다음에 읽으면 다시 고칠 수 있다.
    REQUIRE(touch(0.5f));
    (void)edits.Revision();
    CHECK(edits.Draft().TrackCount() == 2 && edits.CanEdit());
    edits.Release();
}

TEST(EditorAnimation_CompositionProblemsFollowTheItem) {
    CompositionBench bench;
    REQUIRE(bench.ready);
    AnimationCompositionEdits& edits = bench.edits;
    REQUIRE(bench.Modify([&](AnimationComposition& composition) noexcept {
        composition.slotTracks[0].segments[1].clipEndTime = 5.0f;
        composition.slotTracks[0].segments[2].loopCount = 0;
        composition.sections[1].nextSection = bench.N("Nowhere");
        composition.slotTracks[1].slot = bench.N("Face");
        return true;
    }));
    (void)edits.Revision();
    CHECK(edits.SegmentState(0, 0) == SegmentState::Ready &&
          edits.SegmentState(0, 1) == SegmentState::TooLong &&
          edits.SegmentState(0, 2) == SegmentState::Broken &&
          edits.SegmentState(0, 9) == SegmentState::Broken);
    CHECK(edits.FindSegmentIssue(0, 0) == nullptr);
    REQUIRE(edits.FindSegmentIssue(0, 1) != nullptr && edits.FindSectionIssue(1) != nullptr &&
            edits.FindTrackIssue(1) != nullptr);
    CHECK(edits.FindSegmentIssue(0, 1)->issue == AnimationCompositionIssue::SegmentRange);
    CHECK(edits.FindSectionIssue(1)->issue == AnimationCompositionIssue::NextSection);
    CHECK(edits.FindTrackIssue(1)->issue == AnimationCompositionIssue::SlotGroup);
    CHECK(edits.FindSectionIssue(0) == nullptr && edits.FindTrackIssue(0) == nullptr);
    // 길이를 믿을 수 없으면 짧다고 알리지 않는다.
    CHECK(!edits.IsShortTrack(1));

    // 끄는 동안 순서가 바뀌어도 문제는 제 세그먼트에 있다.
    REQUIRE(edits.BeginEdit());
    REQUIRE(edits.Preview("Move Segment", CompositionBench::MoveOne(0, 0, 9.0)));
    REQUIRE(bench.Order(0, "Run,Jog,Walk"));
    CHECK(edits.SegmentState(0, 0) == SegmentState::TooLong &&
          edits.SegmentState(0, 1) == SegmentState::Broken &&
          edits.SegmentState(0, 2) == SegmentState::Ready);
    edits.EndEdit(false);

    // 뒤집힌 구간은 클립보다 길어도 고쳐야 할 문제다.
    REQUIRE(bench.Modify([](AnimationComposition& composition) noexcept {
        composition.slotTracks[0].segments[1].clipStartTime = 6.0f;
        return true;
    }));
    (void)edits.Revision();
    CHECK(edits.SegmentState(0, 1) == SegmentState::Broken);
}

TEST(EditorAnimation_CompositionClipProblemsShowOnEverySegment) {
    CompositionBench bench;
    REQUIRE(bench.ready);
    AnimationCompositionEdits& edits = bench.edits;
    const uint64 revision = edits.Revision();
    // 다른 에셋이 바뀌어도 다시 읽는다. Jog는 두 줄이 쓴다.
    REQUIRE(bench.Change<AnimationClip>(bench.Asset(JogId), [&](AnimationClip& clip) noexcept {
        return bench.Packages()
            .Registry()
            .SetReference(bench.Packages().Access(), bench.Asset(JogId), clip.skeleton,
                          bench.Asset(OtherSkeletonId))
            .IsOk();
    }));
    CHECK(edits.Revision() != revision);
    CHECK(edits.SegmentState(0, 2) == SegmentState::Broken &&
          edits.SegmentState(1, 0) == SegmentState::Broken &&
          edits.SegmentState(0, 0) == SegmentState::Ready);
    REQUIRE(edits.FindSegmentIssue(1, 0) != nullptr);
    CHECK(edits.FindSegmentIssue(1, 0)->issue == AnimationCompositionIssue::ClipSkeleton);

    // 비어 있는 클립은 이름이 없다.
    REQUIRE(bench.Modify([&](AnimationComposition& composition) noexcept {
        const ObjectHandle clips[] = {bench.Asset(WalkId), ObjectHandle{}, bench.Asset(JogId)};
        return bench.Packages()
            .Registry()
            .AssignReferences(bench.Packages().Access(), bench.Asset(CompositionId),
                              composition.clips, Span<const ObjectHandle>(clips, 3))
            .IsOk();
    }));
    (void)edits.Revision();
    CHECK(edits.SegmentName(0, 1).IsEmpty() && edits.SegmentClip(0, 1).IsNull());
    CHECK(edits.SegmentState(0, 1) == SegmentState::Broken && edits.CanEdit());
}

TEST(EditorAnimation_CompositionReadsClipLengthsAgain) {
    CompositionBench bench;
    REQUIRE(bench.ready);
    AnimationCompositionEdits& edits = bench.edits;
    const uint32 number = edits.SegmentNumber(0, 1);
    REQUIRE(bench.Change<AnimationClip>(bench.Asset(WalkId), [](AnimationClip& clip) noexcept {
        clip.source.frameRate = FrameRate::TryCreate(60, 1).Value();
        clip.rateScale = 2.0f;
        return true;
    }));
    (void)edits.Revision();
    // 30프레임이 0.5초가 되고, 세그먼트의 1초를 두 배로 재생한다.
    CHECK(edits.Draft().SegmentLength(0, 0) == 0.5);
    CHECK(edits.SegmentState(0, 0) == SegmentState::TooLong);
    CHECK(edits.TimelineRate() == FrameRate::TryCreate(60, 1).Value());
    CHECK(!edits.HasUnevenFrameRates() && edits.SegmentNumber(0, 1) == number);

    REQUIRE(bench.Change<AnimationClip>(bench.Asset(RunId), [](AnimationClip& clip) noexcept {
        clip.source.frameRate = FrameRate::TryCreate(24, 1).Value();
        return true;
    }));
    (void)edits.Revision();
    CHECK(edits.HasUnevenFrameRates());
}

TEST(EditorAnimation_CompositionReadsTheSkeletonAgain) {
    CompositionBench bench;
    REQUIRE(bench.ready);
    AnimationCompositionEdits& edits = bench.edits;
    const uint64 revision = edits.Revision();
    CHECK(edits.FindTrackIssue(1) == nullptr);
    // 스켈레톤에서 UpperBody 슬롯을 지우고 그룹의 이름을 바꾼다.
    REQUIRE(bench.Change<Skeleton>(bench.Asset(SkeletonId), [&](Skeleton& skeleton) noexcept {
        skeleton.slotGroups[0].name = bench.N("MainGroup");
        return skeleton.slotGroups[0].slots.TryRemoveAt(1).IsOk();
    }));
    CHECK(edits.Revision() != revision);
    CHECK(ShowsAs(edits.SlotGroupName(edits.Draft().TrackSlot(0)), "MainGroup"));
    CHECK(edits.SlotGroupName(edits.Draft().TrackSlot(1)).IsEmpty());
    REQUIRE(edits.FindTrackIssue(1) != nullptr);
    CHECK(edits.FindTrackIssue(1)->issue == AnimationCompositionIssue::UnknownSlot);
}

TEST(EditorAnimation_CompositionTrackNumberSurvivesARename) {
    CompositionBench bench;
    REQUIRE(bench.ready);
    AnimationCompositionEdits& edits = bench.edits;
    const uint32 base = edits.TrackNumber(0);
    const uint32 upper = edits.TrackNumber(1);
    const uint32 jog = edits.SegmentNumber(1, 0);
    REQUIRE(edits.Edit("Set Slot",
                       DraftEdit::CreateLambda([&](AnimationCompositionDraft& draft) noexcept {
                           return draft.SetTrackSlot(1, bench.N("Face"));
                       })));
    CHECK(edits.TrackNumber(1) == upper && edits.SegmentNumber(1, 0) == jog);
    REQUIRE(bench.History().Undo());
    (void)edits.Revision();
    CHECK(ShowsAs(edits.NameText(edits.Draft().TrackSlot(1)), "UpperBody"));
    CHECK(edits.TrackNumber(0) == base && edits.TrackNumber(1) == upper &&
          edits.SegmentNumber(1, 0) == jog);
}

TEST(EditorAnimation_CompositionNumbersSurviveEdits) {
    CompositionBench bench;
    REQUIRE(bench.ready);
    AnimationCompositionEdits& edits = bench.edits;
    const uint32 walk = edits.SegmentNumber(0, 0);
    const uint32 jog = edits.SegmentNumber(0, 2);
    const uint32 loop = edits.SectionNumber(1);
    REQUIRE(edits.Edit("Move Segment", CompositionBench::MoveOne(0, 0, 9.0)));
    REQUIRE(edits.FindSegment(walk).HasValue() && edits.FindSegment(jog).HasValue());
    CHECK((*edits.FindSegment(walk) == AnimationCompositionSegmentIndex{0, 2}));
    CHECK((*edits.FindSegment(jog) == AnimationCompositionSegmentIndex{0, 1}));
    CHECK(edits.FindSection(loop) == Optional<uint32>(1u));
    CHECK(edits.FindTrack(edits.TrackNumber(1)) == Optional<uint32>(1u));

    // 더한 것의 번호를 편집 안에서 미리 안다.
    uint32 added = AnimationCompositionDraft::NoId;
    AnimationCompositionDraftClip clip;
    AdditiveType additive = AdditiveType::None;
    REQUIRE(edits.ReadClip(bench.Asset(RunId), clip, additive) == AnimationClipProblem::None);
    REQUIRE(edits.Edit("Paste Segment",
                       DraftEdit::CreateLambda([&](AnimationCompositionDraft& draft) noexcept {
                           const auto at = draft.InsertSegment(1, 0.0, clip);
                           if (!at) {
                               return Result<void>::Failure(at.Error());
                           }

                           added = edits.Numbers().SegmentNumber(draft.SegmentId(1, at.Value()));
                           return Result<void>::Success();
                       })));
    REQUIRE(edits.FindSegment(added).HasValue());
    CHECK(edits.FindSegment(added)->track == 1 && bench.Order(1, "Run,Jog"));

    // 실행 취소하면 없어지고, 다시 실행하면 같은 번호로 돌아온다.
    REQUIRE(bench.History().Undo());
    (void)edits.Revision();
    CHECK(!edits.FindSegment(added).HasValue() && edits.FindSegment(walk).HasValue());
    REQUIRE(bench.History().Redo());
    (void)edits.Revision();
    CHECK(edits.FindSegment(added).HasValue());

    // 끄는 동안 처음 자리를 번호로 찾는다.
    REQUIRE(edits.BeginEdit());
    REQUIRE(edits.Preview("Move Segment", CompositionBench::MoveOne(0, 2, -9.0)));
    CHECK(edits.FindSegment(walk)->segment == 0 && edits.FindStoredSegment(walk)->segment == 2);
    CHECK(edits.FindStoredSection(loop) == Optional<uint32>(1u));
    edits.EndEdit(false);
}

TEST(EditorAnimation_CompositionReadsClipsToPlace) {
    using Problem = AnimationClipProblem;
    CompositionBench bench;
    REQUIRE(bench.ready);
    AnimationCompositionEdits& edits = bench.edits;
    const auto additive = [](AnimationClip& clip) noexcept {
        clip.additive.type = AdditiveType::LocalSpace;
        return true;
    };
    REQUIRE(bench.MakeClip("/Game/Horse_Run", ExtraId, OtherSkeletonId) &&
            bench.MakeClip("/Game/Lean", ExtraId + 1, SkeletonId, additive));
    AnimationCompositionDraftClip clip;
    AdditiveType type = AdditiveType::None;
    CHECK(edits.ReadClip(bench.Asset(ExtraId), clip, type) == Problem::OtherSkeleton);
    CHECK(edits.ReadClip(bench.Asset(SkeletonId), clip, type) == Problem::NotClip);
    CHECK(edits.ReadClip({}, clip, type) == Problem::NotClip && clip.asset.IsNull());
    CHECK(edits.ReadClip(bench.Asset(ExtraId + 1), clip, type) == Problem::None);
    CHECK(clip.asset == FixedId(ExtraId + 1) && clip.length == 1.0 &&
          type == AdditiveType::LocalSpace);
    CHECK(edits.OpenClip(FixedId(ExtraId + 9)).Error() == ErrorCode::NotFound);

    CHECK(edits.TrackAdditiveType(0, {}) == Optional<AdditiveType>(AdditiveType::None));
    // 하나뿐인 세그먼트를 바꿀 때는 어떤 종류든 된다.
    CHECK(!edits.TrackAdditiveType(1, Optional<uint32>(0u)).HasValue());
    CHECK(!edits.TrackAdditiveType(9, {}).HasValue());
}

TEST(EditorAnimation_CompositionEventsMoveWithTheEdit) {
    CompositionBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Modify([&](AnimationComposition& composition) noexcept {
        composition.events[0].linkMethod = AnimationLinkMethod::Relative;
        composition.events[0].linkSlot = bench.N("DefaultSlot");
        return true;
    }));
    // Hit는 Run의 가운데다. Walk를 지우면 1초 당겨진다.
    REQUIRE(bench.edits.Edit(
        "Delete Segment", DraftEdit::CreateLambda([](AnimationCompositionDraft& draft) noexcept {
            const AnimationCompositionSegmentIndex first{0, 0};
            return draft.RemoveSegments(Span<const AnimationCompositionSegmentIndex>(&first, 1));
        })));
    CHECK(bench.Reads([&](const AnimationComposition& composition) noexcept {
        return composition.events.Size() == 1 && composition.events[0].time == 0.5f &&
               composition.events[0].name == bench.N("Hit");
    }));
}

} // namespace rocks::editor::animation_composition_edits_tests
