#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationCompositionPreviewTestBench.h"

#include <AnimationRuntime/Composition/AnimationCompositionData.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Time/TrackLaneView.h>
#include <UiFramework/Application/Commands.h>

#include <Base/InitializerList.h>

// 컴포지션 창의 미리 보기 화면이다(Docs/Design/AnimationComposition 13.15.5, 13.15.8절): 안내 글,
// 판, 편집한 뒤의 자리, 메시, 탭, 수명. 재생은 AnimationCompositionPreviewPlayTests.cpp다.
namespace animation_composition_preview_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_composition_preview_test_support;

namespace {

using Command = AnimationPreviewCommand;
using Message = AnimationCompositionPreviewMessage;

// 시험이 더 만드는 에셋이다. 앞의 번호는 미리 보기 메시가 쓴다.
constexpr uint64 NewCompositionId = ExtraId + 8;

// 안내 글이 message이고 그 자리에만 보이는지다.
bool Shows(CompositionPreviewBench& bench, Message message) noexcept {
    const EditorPreviewViewport& viewport = bench.Viewport();
    const bool isCenter = IsCenterMessage(message);
    return bench.Preview().Message() == message &&
           (viewport.Hint() == EditorPreviewHint::Problem) == isCenter &&
           viewport.IsAlertShown() == (message != Message::None && !isCenter);
}

bool IsOtherAsset(AssetId played) noexcept {
    return !played.IsNull() && !(played == FixedId(CompositionId));
}

// 첫 세그먼트의 끝을 바꾼다. 클립은 1초라 그보다 길면 문제가 된다. 실행 취소 한 단계다.
bool EndFirstSegmentAt(CompositionPreviewBench& bench, float end) noexcept {
    return bench.Edits()
               .EditAsset("Set End", AnimationCompositionAssetEdit::CreateLambda(
                                         [end](AnimationComposition& composition) noexcept {
                                             composition.slotTracks[0].segments[0].clipEndTime =
                                                 end;
                                             return Result<void>::Success();
                                         }))
               .IsOk() &&
           bench.Settle();
}

bool StartLoopAt(CompositionPreviewBench& bench, float time) noexcept {
    return bench.Change("Move Section", [time](AnimationCompositionDraft& draft) noexcept {
        AnimationCompositionSection section = draft.Sections()[1];
        section.startTime = time;
        return draft.SetSection(1, section);
    });
}

bool AddSection(CompositionPreviewBench& bench, StringView name, double time) noexcept {
    const Name added = bench.assets.N(name);
    return bench.Change("Add Section", [added, time](AnimationCompositionDraft& draft) noexcept {
        const auto section = draft.AddSection(added, time);
        return section ? Result<void>::Success() : Result<void>::Failure(section.Error());
    });
}

// 세그먼트와, 길이가 0이면 문제가 되는 뒤의 섹션과 이벤트를 모두 뺀다.
bool RemoveAllSegments(CompositionPreviewBench& bench) noexcept {
    return bench.Change("Remove", [](AnimationCompositionDraft& draft) noexcept {
        Result<void> removed = Result<void>::Success();
        for (uint32 track = 0; track < draft.TrackCount(); ++track) {
            while (removed && draft.SegmentCount(track) > 0) {
                const AnimationCompositionSegmentIndex last{track, draft.SegmentCount(track) - 1};
                removed =
                    draft.RemoveSegments(Span<const AnimationCompositionSegmentIndex>(&last, 1));
            }
        }

        while (removed && draft.Sections().Size() > 1) {
            const uint32 last = static_cast<uint32>(draft.Sections().Size() - 1);
            removed = draft.RemoveSections(Span<const uint32>(&last, 1));
        }

        while (removed && !draft.Events().Events().IsEmpty()) {
            const uint32 last = static_cast<uint32>(draft.Events().Events().Size() - 1);
            removed = draft.Events().RemoveEvents(Span<const uint32>(&last, 1));
        }

        draft.ClearSectionLinks();
        return removed;
    });
}

AssetId OwnMesh(CompositionPreviewBench& bench) noexcept {
    AssetId mesh{};
    CHECK(bench.Edits().ReadComposition(Delegate<void(const AnimationComposition&)>::CreateLambda(
        [&mesh](const AnimationComposition& composition) noexcept {
            mesh = composition.previewMesh.asset;
        })));
    return mesh;
}

bool ShowsMesh(CompositionPreviewBench& bench, uint64 mesh) noexcept {
    return bench.Preview().Panel()->Meshes().Shown() == FixedId(mesh);
}

// 슬롯 그룹에서 도는 재생이 있는지다.
bool PlaysInGroup(CompositionPreviewBench& bench, StringView group) noexcept {
    const Name name = bench.meshes.Intern(group);
    return bench.With([name](SkeletalMeshComponent& mesh) noexcept {
        return !mesh.ActiveAnimationComposition(name).IsNull();
    });
}

// 에셋에 있는 이름과 길이만 든 재생 자료다.
bool FillNames(const AnimationCompositionDraft& draft, AnimationCompositionData& data) noexcept {
    data.length = static_cast<float>(draft.Length());
    for (const AnimationCompositionSection& section : draft.Sections()) {
        if (!data.sections.TryPushBack(section)) {
            return false;
        }
    }

    for (uint32 track = 0; track < draft.TrackCount(); ++track) {
        AnimationCompositionTrack added(data.tracks.GetAllocator());
        added.slot = draft.TrackSlot(track);
        if (!data.tracks.TryPushBack(Move(added))) {
            return false;
        }
    }

    return true;
}

} // namespace

// 겹치면 표의 위에 있는 것이다. 줄마다 아래의 까닭을 모두 함께 켠다.
TEST(EditorAnimation_CompositionPreviewMessageOrder) {
    using Mesh = AnimationPreviewMeshChoice;
    using State = AnimationCompositionState;
    const auto check = [](const AnimationCompositionPreviewStatus& status, Message message,
                          StringView text, bool isCenter) noexcept {
        CHECK(ChooseAnimationCompositionPreviewMessage(status) == message);
        CHECK(ShowsAs(AnimationCompositionPreviewMessageText(message), text));
        CHECK(IsCenterMessage(message) == isCenter);
    };

    AnimationCompositionPreviewStatus status{.mesh = Mesh::NoSkeleton,
                                             .isMeshFailed = true,
                                             .composition = State::HasIssues,
                                             .isShown = false,
                                             .isPlayFailed = true,
                                             .unshown = UnshownEditsReason::NoFile,
                                             .isUpdateFailed = true};
    check(status, Message::NoSkeleton, "The skeleton of this composition is missing", true);
    status.mesh = Mesh::NoMesh;
    check(status, Message::NoMesh, "No skeletal mesh uses this skeleton", true);
    status.mesh = Mesh::Chosen;
    check(status, Message::MeshFailed, "The preview mesh could not be loaded; see the log", true);

    status.isMeshFailed = false;
    check(status, Message::HasIssues, "The composition has problems. Fix them to see the preview",
          false);
    status.composition = State::Empty;
    check(status, Message::Empty, "Add an animation to see the preview", false);
    status.isShown = true;
    check(status, Message::LastValid, "Preview is showing the last valid composition", false);
    status.composition = State::HasIssues;
    check(status, Message::LastValid, "Preview is showing the last valid composition", false);

    // 알릴 것만 있으면 재생한다.
    status.composition = State::Notice;
    check(status, Message::NotSaved, "Save the composition to see the preview", false);
    status.unshown = UnshownEditsReason::MissingReference;
    check(status, Message::MissingAsset, "The composition uses an asset that no longer exists",
          false);
    // 읽기 전용이면 원래 에셋을 재생하므로 알릴 것이 없다.
    status.unshown = UnshownEditsReason::ReadOnly;
    check(status, Message::UpdateFailed, "The preview could not be updated; see the log", false);
    status.isUpdateFailed = false;
    check(status, Message::PlayFailed, "The composition could not be played; see the log", false);
    status.isPlayFailed = false;
    CHECK(ChooseAnimationCompositionPreviewMessage(status) == Message::None);
    CHECK(AnimationCompositionPreviewMessageText(Message::None).IsEmpty());
}

// 로드한 자료와 쓴 판을 이름으로 짝짓는다. 이름을 되돌리면 가장 나중 판이다.
TEST(EditorAnimation_CompositionPreviewVersionsMatchByName) {
    CompositionBench bench;
    REQUIRE(bench.ready);
    AnimationCompositionPreviewVersions versions(bench.env.allocator);
    AnimationCompositionData before(bench.env.allocator);
    AnimationCompositionData after(bench.env.allocator);
    REQUIRE(FillNames(bench.edits.Stored(), before) && versions.Add(bench.edits));
    CHECK(versions.Match(after, bench.env.names) == nullptr);
    const uint32 loop = bench.edits.SectionNumber(1);
    const Name spin = bench.N("Spin");
    REQUIRE(bench.edits.Edit("Rename", AnimationCompositionDraftEdit::CreateLambda(
                                           [spin](AnimationCompositionDraft& draft) noexcept {
                                               AnimationCompositionSection section =
                                                   draft.Sections()[1];
                                               section.name = spin;
                                               section.nextSection = spin;
                                               return draft.SetSection(1, section);
                                           })));
    (void)bench.edits.Revision();
    REQUIRE(FillNames(bench.edits.Stored(), after) && versions.Add(bench.edits));

    const AnimationCompositionPreviewVersion* found = versions.Match(before, bench.env.names);
    REQUIRE(found != nullptr && found->sections.Size() == 2 && found->tracks.Size() == 2);
    CHECK(found->sections[1] == loop && found->tracks[1] == bench.edits.TrackNumber(1));
    CHECK(Near(found->frameRate, 30.0) && !versions.IsLatest());
    found = versions.Match(after, bench.env.names);
    REQUIRE(found != nullptr);
    CHECK(found->sections[1] == loop && versions.IsLatest());

    REQUIRE(bench.History().Undo());
    (void)bench.edits.Revision();
    REQUIRE(versions.Add(bench.edits));
    found = versions.Match(before, bench.env.names);
    REQUIRE(found != nullptr);
    CHECK(found->sections[1] == loop && versions.IsLatest());

    // 끄는 동안의 번호는 에셋에 없는 값의 것이다.
    REQUIRE(bench.edits.BeginEdit());
    CHECK(versions.Add(bench.edits).Error() == ErrorCode::Busy);
    bench.edits.EndEdit(false);
    versions.Clear();
    CHECK(versions.Match(before, bench.env.names) == nullptr);
}

// 이름이 같아도 연결이나 시작 시간이 다르면 가장 새 판이 아니다. 번호는 준다.
TEST(EditorAnimation_CompositionPreviewVersionsTellTheLatest) {
    CompositionBench bench;
    REQUIRE(bench.ready);
    AnimationCompositionPreviewVersions versions(bench.env.allocator);
    AnimationCompositionData moved(bench.env.allocator);
    AnimationCompositionData linked(bench.env.allocator);
    const uint32 loop = bench.edits.SectionNumber(1);
    const auto change = [&](auto&& edit) noexcept {
        const bool isDone =
            bench.edits
                .Edit("Change", AnimationCompositionDraftEdit::CreateLambda(
                                    [&edit](AnimationCompositionDraft& draft) noexcept {
                                        AnimationCompositionSection section = draft.Sections()[1];
                                        edit(section);
                                        return draft.SetSection(1, section);
                                    }))
                .IsOk();
        (void)bench.edits.Revision();
        return isDone && versions.Add(bench.edits).IsOk();
    };
    REQUIRE(
        change([](AnimationCompositionSection& section) noexcept { section.startTime = 1.25f; }));
    REQUIRE(FillNames(bench.edits.Stored(), moved));
    REQUIRE(
        change([](AnimationCompositionSection& section) noexcept { section.nextSection = {}; }));
    REQUIRE(FillNames(bench.edits.Stored(), linked) && versions.Count() == 2);

    const AnimationCompositionPreviewVersion* found = versions.Match(moved, bench.env.names);
    REQUIRE(found != nullptr);
    CHECK(found->sections[1] == loop && !versions.IsLatest());
    REQUIRE(versions.Match(linked, bench.env.names) != nullptr);
    CHECK(versions.IsLatest());
    // 적은 적이 없는 시작 시간이면 이름으로만 찾는다.
    moved.sections[1].startTime = 1.5f;
    found = versions.Match(moved, bench.env.names);
    REQUIRE(found != nullptr);
    CHECK(found->sections[1] == loop && !versions.IsLatest());

    // 세그먼트만 고쳐 길이가 다른 판이다.
    linked.length += 0.5f;
    REQUIRE(versions.Match(linked, bench.env.names) != nullptr);
    CHECK(!versions.IsLatest());

    // 그대로면 더하지 않고, 아무리 고쳐도 정한 수만 남는다.
    REQUIRE(versions.Add(bench.edits));
    CHECK(versions.Count() == 2);
    for (usize index = 0; index < AnimationCompositionPreviewVersions::MaxVersions; ++index) {
        const float time = index % 2 == 0 ? 1.5f : 1.75f;
        REQUIRE(change(
            [time](AnimationCompositionSection& section) noexcept { section.startTime = time; }));
    }

    CHECK(versions.Count() == AnimationCompositionPreviewVersions::MaxVersions);
}

TEST(EditorAnimation_CompositionPreviewFollowsLoads) {
    CompositionPreviewBench bench;
    REQUIRE(bench.ready && bench.Open());
    CHECK(ShowsMesh(bench, AntId) && Shows(bench, Message::MeshFailed));
    REQUIRE(bench.LoadMesh());
    CHECK(Shows(bench, Message::PlayFailed) && !bench.Preview().Time());
    CHECK(!bench.IsEnabled(Command::ToStart) && bench.IsEnabled(Command::PlayPause));
    // 레벨이 읽는 원래 에셋이 아니라 미리 보기 에셋을 재생한다.
    CHECK(IsOtherAsset(bench.Preview().PlayedAsset()));

    // 재생하기 전에 옮긴 시간에서 시작한다.
    bench.Preview().SeekTime(1.5);
    REQUIRE(bench.LoadComposition());
    CHECK(Shows(bench, Message::None) && bench.IsAt(1.5) && !bench.Preview().IsPlaying());
    CHECK(bench.IsEnabled(Command::ToStart));
}

// 문제가 없는 편집만 미리 보기 에셋에 간다. 새 판이 올 때까지 앞의 판이 돈다.
TEST(EditorAnimation_CompositionPreviewShowsTheLastValidComposition) {
    CompositionPreviewBench bench;
    REQUIRE(bench.OpenPlaying() && bench.SeekTo(0.5));
    const AssetId played = bench.Preview().PlayedAsset();
    const uint32 writes = bench.PreviewWrites();
    REQUIRE(StartLoopAt(bench, 1.25f));
    CHECK(bench.PreviewWrites() == writes + 1 && bench.Preview().PlayedAsset() == played);
    CHECK(bench.IsAt(0.5) && bench.Preview().State().Sections()[1].start == 1.0f);
    REQUIRE(bench.LoadComposition());
    CHECK(bench.IsAt(0.5) && bench.Preview().State().Sections()[1].start == 1.25f);

    REQUIRE(EndFirstSegmentAt(bench, 9.0f));
    CHECK(Shows(bench, Message::LastValid) && bench.PreviewWrites() == writes + 1);
    CHECK(bench.IsPosedAt(0.5) && IsNear(*bench.Preview().Time(), 0.5));
    REQUIRE(EndFirstSegmentAt(bench, 1.0f));
    CHECK(Shows(bench, Message::None) && bench.PreviewWrites() == writes + 2);

    // 실행 취소도 편집이다.
    REQUIRE(bench.assets.History().Undo() && bench.Settle());
    CHECK(Shows(bench, Message::LastValid));
    REQUIRE(bench.assets.History().Undo() && bench.Settle());
    CHECK(Shows(bench, Message::None) && bench.PreviewWrites() == writes + 3);
    // 바뀐 것이 없으면 쓰지 않는다.
    CHECK(bench.Settle() && bench.PreviewWrites() == writes + 3);
}

TEST(EditorAnimation_CompositionPreviewWaitsForTheEndOfADrag) {
    CompositionPreviewBench bench;
    REQUIRE(bench.OpenPlaying());
    AnimationCompositionEdits& edits = bench.Edits();
    const uint32 writes = bench.PreviewWrites();
    const auto move = [&](double offset) noexcept {
        return edits.Preview("Move Segment", CompositionBench::MoveOne(0, 0, offset)).IsOk() &&
               bench.Settle();
    };
    REQUIRE(edits.BeginEdit() && move(1.2) && move(2.0));
    CHECK(bench.PreviewWrites() == writes && Shows(bench, Message::None));
    edits.EndEdit(true);
    CHECK(bench.Settle() && bench.PreviewWrites() == writes + 1);

    REQUIRE(edits.BeginEdit() && move(1.2));
    edits.EndEdit(false);
    CHECK(bench.Settle() && bench.PreviewWrites() == writes + 1);
}

// 보던 섹션은 이름을 바꾸거나 앞에 다른 섹션이 들어와도 그대로다. 없어지면 시간으로 찾는다.
TEST(EditorAnimation_CompositionPreviewKeepsTheSectionThroughEdits) {
    CompositionPreviewBench bench;
    REQUIRE(bench.OpenPlaying() && bench.SeekTo(1.5) && bench.PlayedSection() == 1);
    const Name spin = bench.assets.N("Spin");
    REQUIRE(bench.Change("Rename", [spin](AnimationCompositionDraft& draft) noexcept {
        AnimationCompositionSection section = draft.Sections()[1];
        section.name = spin;
        section.nextSection = spin;
        return draft.SetSection(1, section);
    }) && bench.LoadComposition());
    CHECK(bench.PlayedSection() == 1 && bench.IsAt(1.5));

    REQUIRE(AddSection(bench, "Middle", 0.5) && bench.LoadComposition());
    CHECK(bench.PlayedSection() == 2 && bench.IsAt(1.5));
    // 섹션이 자리 뒤로 가면 그 섹션의 처음이다.
    REQUIRE(bench.Change("Move", [](AnimationCompositionDraft& draft) noexcept {
        AnimationCompositionSection section = draft.Sections()[2];
        section.startTime = 1.75f;
        return draft.SetSection(2, section);
    }) && bench.LoadComposition());
    CHECK(bench.PlayedSection() == 2 && bench.IsAt(1.75));

    REQUIRE(bench.Change("Remove", [](AnimationCompositionDraft& draft) noexcept {
        const uint32 section = 2;
        return draft.RemoveSections(Span<const uint32>(&section, 1));
    }) && bench.LoadComposition());
    CHECK(bench.PlayedSection() == 1 && bench.IsAt(1.75) && !bench.Preview().IsPlaying());
}

// 새로 만든 섹션을 바로 고르면 새 판이 온 뒤에 간다. 그 사이에 옮기면 버린다.
TEST(EditorAnimation_CompositionPreviewGoesToANewSection) {
    CompositionPreviewBench bench;
    REQUIRE(bench.OpenPlaying() && bench.SeekTo(0.5) && AddSection(bench, "Extra", 2.0));
    const uint32 extra = bench.Edits().SectionNumber(2);
    bench.Preview().GoToSection(extra);
    REQUIRE(bench.Step(0.0));
    CHECK(bench.IsAt(0.5));
    REQUIRE(bench.LoadComposition());
    CHECK(bench.PlayedSection() == 2 && bench.IsAt(2.0));

    REQUIRE(AddSection(bench, "Late", 2.25));
    bench.Preview().GoToSection(bench.Edits().SectionNumber(3));
    REQUIRE(bench.SeekTo(0.75) && bench.LoadComposition());
    CHECK(bench.PlayedSection() == 0 && bench.IsAt(0.75));
}

// 멈춘 채 짧아졌다가 되돌아오면 눈금도 자세의 시간으로 돌아온다.
TEST(EditorAnimation_CompositionPreviewRulerReturnsAfterUndo) {
    CompositionPreviewBench bench;
    REQUIRE(bench.OpenPlaying() && bench.SeekTo(2.25) && bench.IsAt(2.25));
    REQUIRE(bench.Change("Delete", [](AnimationCompositionDraft& draft) noexcept {
        const AnimationCompositionSegmentIndex segment{.track = 0, .segment = 2};
        return draft.RemoveSegments(Span<const AnimationCompositionSegmentIndex>(&segment, 1));
    }));
    CHECK(IsNear(bench.Timeline().CurrentTime(), 2.0));
    REQUIRE(bench.assets.History().Undo() && bench.Settle());
    CHECK(bench.IsAt(2.25));
}

// 있던 자리로 옮겨도 눈금이 돌아온다. 눈금만 옮겨 두었을 때다.
TEST(EditorAnimation_CompositionPreviewCommandsBringTheRulerBack) {
    CompositionPreviewBench bench;
    REQUIRE(bench.OpenPlaying() && bench.SeekTo(0.0));
    bench.Timeline().SetCurrentTime(1.5);
    REQUIRE(bench.Step(0.0));
    CHECK(IsNear(bench.Timeline().CurrentTime(), 1.5));
    REQUIRE(bench.Run(Command::ToStart) && bench.Step(0.0));
    CHECK(bench.IsAt(0.0));
}

// 길이가 줄어도 재생은 멈추지 않는다.
TEST(EditorAnimation_CompositionPreviewKeepsPlayingWhenItGetsShorter) {
    CompositionPreviewBench bench;
    REQUIRE(bench.OpenPlaying() && bench.SeekTo(2.25) && bench.Run(Command::PlayForward));
    REQUIRE(bench.Change("Remove", [](AnimationCompositionDraft& draft) noexcept {
        const AnimationCompositionSegmentIndex last{.track = 0, .segment = 2};
        return draft.RemoveSegments(Span<const AnimationCompositionSegmentIndex>(&last, 1));
    }));
    CHECK(Near(bench.Timeline().Length(), 2.0) && Near(bench.Timeline().CurrentTime(), 2.0));
    CHECK(bench.Preview().IsPlaying() && IsNear(*bench.Preview().Time(), 2.25));
    REQUIRE(bench.LoadComposition() && bench.Step());
    CHECK(bench.Preview().IsPlaying() && bench.PlayedSection() == 1);
    CHECK(*bench.Preview().Time() <= 2.0);
}

// 슬롯 그룹이 바뀌면 앞의 재생이 남지 않는다.
TEST(EditorAnimation_CompositionPreviewLeavesTheOldGroup) {
    CompositionPreviewBench bench;
    REQUIRE(bench.OpenPlaying() && bench.SeekTo(0.5));
    CHECK(PlaysInGroup(bench, "DefaultGroup") && !PlaysInGroup(bench, "FaceGroup"));
    REQUIRE(bench.LoadComposition({.slotGroup = "FaceGroup"}));
    CHECK(!PlaysInGroup(bench, "DefaultGroup") && PlaysInGroup(bench, "FaceGroup"));
    CHECK(bench.IsAt(0.5));
}

// 새 판을 재생하지 못하면 알리고 앞의 재생을 둔다. 다음 판이 오면 그 자리에서 잇는다.
TEST(EditorAnimation_CompositionPreviewKeepsTheOldPlaybackOnFailure) {
    CompositionPreviewBench bench;
    REQUIRE(bench.OpenPlaying() && bench.SeekTo(0.5));
    REQUIRE(bench.LoadComposition({.skeleton = CompositionId}));
    CHECK(Shows(bench, Message::PlayFailed));
    CHECK(PlaysInGroup(bench, "DefaultGroup") && bench.IsPosedAt(0.5));
    REQUIRE(bench.LoadComposition());
    CHECK(Shows(bench, Message::None) && bench.IsAt(0.5));
}

// viewport가 가려진 동안 여러 번 고쳐도 다시 보일 때 보던 섹션을 찾는다.
TEST(EditorAnimation_CompositionPreviewFollowsEditsWhileHidden) {
    CompositionPreviewBench bench;
    REQUIRE(bench.OpenPlaying() && bench.SeekTo(1.5) && bench.PlayedSection() == 1);
    ui::DockManager& docks = *bench.content.docks;
    REQUIRE(docks.CloseTab(AnimationCompositionViewportTab) && bench.Settle());
    const Name spin = bench.assets.N("Spin");
    REQUIRE(bench.Change("Rename", [spin](AnimationCompositionDraft& draft) noexcept {
        AnimationCompositionSection section = draft.Sections()[1];
        section.name = spin;
        section.nextSection = spin;
        return draft.SetSection(1, section);
    }));
    REQUIRE(AddSection(bench, "Middle", 0.5) && AddSection(bench, "Early", 0.25));
    REQUIRE(docks.OpenTab(AnimationCompositionViewportTab) && bench.Settle() &&
            bench.LoadComposition());
    CHECK(bench.PlayedSection() == 3 && bench.IsAt(1.5));
}

// 미리 보기 에셋이 없는 셸에서는 원래 에셋을 재생한다. 끄는 동안의 값은 적지 않고, 놓은 판에서
// 보던 섹션을 찾는다.
TEST(EditorAnimation_CompositionPreviewDragsTheOriginalAsset) {
    CompositionPreviewBench bench;
    bench.hasAppliedEdits = false;
    REQUIRE(bench.OpenPlaying() && bench.SeekTo(1.5));
    CHECK(bench.Preview().PlayedAsset() == FixedId(CompositionId));
    AnimationCompositionEdits& edits = bench.Edits();
    const uint32 loop = edits.SectionNumber(1);
    REQUIRE(edits.BeginEdit());
    for (const double offset : {1.2, 1.6, 2.0}) {
        REQUIRE(edits.Preview("Move Segment", CompositionBench::MoveOne(0, 0, offset)) &&
                bench.Settle());
    }

    edits.EndEdit(true);
    REQUIRE(bench.Settle() && bench.LoadComposition());
    CHECK(Shows(bench, Message::None) && bench.PreviewWrites() == 0);
    CHECK(bench.Preview().State().NumberOf(bench.PlayedSection()) == loop);
}

// 문제가 있는 채로 열면 재생할 것이 없고, 고치면 재생한다.
TEST(EditorAnimation_CompositionPreviewPlaysAfterTheProblemIsFixed) {
    CompositionPreviewBench bench;
    REQUIRE(bench.ready && bench.assets.Modify([](AnimationComposition& composition) noexcept {
        composition.slotTracks[0].segments[0].clipEndTime = 9.0f;
        return true;
    }));
    REQUIRE(bench.Open() && bench.LoadMesh());
    CHECK(Shows(bench, Message::HasIssues) && bench.Preview().PlayedAsset().IsNull());
    REQUIRE(EndFirstSegmentAt(bench, 1.0f));
    CHECK(IsOtherAsset(bench.Preview().PlayedAsset()));
    REQUIRE(bench.LoadComposition());
    CHECK(Shows(bench, Message::None) && bench.IsAt(0.0));
}

TEST(EditorAnimation_CompositionPreviewOfAnEmptyComposition) {
    CompositionPreviewBench bench;
    REQUIRE(bench.ready && bench.Open() && bench.LoadMesh() && RemoveAllSegments(bench));
    CHECK(Shows(bench, Message::Empty));
    REQUIRE(bench.assets.History().Undo() && bench.Settle() && bench.LoadComposition());
    CHECK(Shows(bench, Message::None));
    REQUIRE(RemoveAllSegments(bench));
    CHECK(Shows(bench, Message::LastValid));
}

// 저장한 적 없는 컴포지션은 재생할 파일이 없다.
TEST(EditorAnimation_CompositionPreviewAsksToSaveANewComposition) {
    CompositionPreviewBench bench;
    REQUIRE(bench.ready &&
            bench.assets.Create<AnimationComposition>("/Game/NewAttack", NewCompositionId));
    REQUIRE(bench.assets.Change<AnimationComposition>(
        bench.assets.Asset(NewCompositionId), [&](AnimationComposition& composition) noexcept {
            return bench.assets.FillComposition(composition, NewCompositionId);
        }));
    bench.assetId = NewCompositionId;
    REQUIRE(bench.Open() && bench.LoadMesh());
    CHECK(Shows(bench, Message::NotSaved) && bench.Preview().PlayedAsset().IsNull());
    REQUIRE(StartLoopAt(bench, 1.25f));
    CHECK(Shows(bench, Message::NotSaved) && bench.PreviewWrites() == 0);

    REQUIRE(bench.SaveAsset());
    CHECK(bench.PreviewWrites() > 0 && IsOtherAsset(bench.Preview().PlayedAsset()));
    REQUIRE(bench.LoadComposition());
    CHECK(Shows(bench, Message::None));
}

// 미리 보기 에셋을 쓰지 못하면 알리고, 다음 편집에서 다시 쓴다. 앞의 판은 계속 보인다.
TEST(EditorAnimation_CompositionPreviewReportsAFailedUpdate) {
    CompositionPreviewBench bench;
    REQUIRE(bench.OpenPlaying() && bench.SeekTo(0.5));
    bench.previews.previewError = ErrorCode::IoError;
    REQUIRE(StartLoopAt(bench, 1.25f));
    CHECK(Shows(bench, Message::UpdateFailed) && bench.IsAt(0.5));
    const uint32 tries = bench.PreviewWrites();
    CHECK(bench.Settle() && bench.PreviewWrites() == tries);
    bench.previews.previewError = ErrorCode::None;
    REQUIRE(StartLoopAt(bench, 1.5f));
    CHECK(Shows(bench, Message::None));
}

// 쓸 수 없는 콘텐츠의 컴포지션은 원래 에셋을 재생한다.
TEST(EditorAnimation_CompositionPreviewOfAReadOnlyComposition) {
    CompositionPreviewBench bench;
    REQUIRE(bench.ready && bench.assets.Packages().MarkWriteProtected(FixedId(CompositionId)));
    REQUIRE(bench.Open() && bench.LoadMesh() && bench.LoadComposition());
    CHECK(Shows(bench, Message::None) && bench.PreviewWrites() == 0);
    CHECK(bench.Preview().PlayedAsset() == FixedId(CompositionId) && bench.SeekTo(0.5));
    CHECK(bench.IsAt(0.5));
}

// 메시를 바꿔도 자리, 방향, 멈춤, 보이는 줄이 남는다.
TEST(EditorAnimation_CompositionPreviewKeepsTheStateForTheNextMesh) {
    CompositionPreviewBench bench;
    REQUIRE(bench.OpenPlaying() && bench.Run(Command::PlayReverse) && bench.SeekTo(0.5));
    const uint32 upper = bench.Edits().TrackNumber(1);
    bench.Preview().ShowTrack(upper);
    bench.Preview().Panel()->ChooseMesh(FixedId(BearId));
    REQUIRE(bench.Settle());
    CHECK(ShowsMesh(bench, BearId) && Shows(bench, Message::MeshFailed));
    REQUIRE(bench.LoadMesh() && bench.LoadComposition());
    CHECK(Shows(bench, Message::None) && IsNear(*bench.Preview().Time(), 0.5));
    CHECK(bench.IsPosedAt(0.5, 1) && !bench.Preview().IsPlaying());
    REQUIRE(bench.Run(Command::PlayPause) && bench.Step());
    CHECK(IsNear(*bench.Preview().Time(), 0.5 - PlayFrame));
}

// 메시를 고르는 것은 이 창만의 일이고, 명령을 불러야 에셋에 적힌다.
TEST(EditorAnimation_CompositionPreviewMeshIsAppliedToTheAsset) {
    CompositionPreviewBench bench;
    REQUIRE(bench.ready && bench.Open());
    const Guid apply = AnimationCompositionApplyPreviewMeshCommand;
    const ui::CommandList& commands = *bench.content.commands;
    TransactionHistory& history = bench.assets.History();
    bench.Preview().Panel()->ChooseMesh(FixedId(BearId));
    REQUIRE(bench.Settle());
    CHECK(ShowsMesh(bench, BearId) && OwnMesh(bench).IsNull() && history.UndoCount() == 0);
    REQUIRE(commands.IsEnabled(apply) && commands.Execute(apply) && bench.Settle());
    CHECK(OwnMesh(bench) == FixedId(BearId) && history.UndoCount() == 1);
    CHECK(!commands.IsEnabled(apply));
    REQUIRE(history.Undo() && bench.Settle());
    CHECK(OwnMesh(bench).IsNull() && ShowsMesh(bench, BearId) && commands.IsEnabled(apply));

    bench.assets.document->SetReadOnly(true);
    CHECK(bench.Settle() && !commands.IsEnabled(apply));
}

// 고른 것의 속성이 미리 보기 설정보다 앞에 있다.
TEST(EditorAnimation_CompositionPreviewTabs) {
    CompositionPreviewBench bench;
    REQUIRE(bench.ready && bench.Open());
    const ui::DockManager& docks = *bench.content.docks;
    CHECK(docks.IsActive(AnimationCompositionViewportTab) &&
          docks.IsActive(AnimationCompositionTimelineTab));
    CHECK(docks.IsOpen(AnimationCompositionPreviewSceneTab) &&
          docks.IsActive(AnimationCompositionDetailsTab) &&
          !docks.IsActive(AnimationCompositionPreviewSceneTab));
    CHECK(docks.IsActive(AnimationCompositionAssetBrowserTab));
    CHECK(bench.Timeline().Lanes().GetGeometry().size.y > 0.0f &&
          bench.Viewport().GetGeometry().size.y > 0.0f);
}

// 창을 닫으면 World와 미리 보기 에셋이 남지 않는다. 명령은 살아 있어도 하는 일이 없다.
TEST(EditorAnimation_CompositionPreviewEndsWithTheWindow) {
    CompositionPreviewBench bench;
    REQUIRE(bench.OpenPlaying() && StartLoopAt(bench, 1.25f));
    const SharedPtr<ui::CommandList> commands = bench.content.commands;
    const SharedPtr<AnimationCompositionWindow> window = bench.window;
    const Guid play = CompositionPreviewBench::CommandId(Command::PlayPause);
    CHECK(commands->IsEnabled(play) && !bench.previews.copies.IsEmpty());
    const AssetId played = bench.Preview().PlayedAsset();
    bench.CloseContent();
    bench.applied->Tick();
    bench.unsaved->Tick();
    CHECK(bench.host.clients.IsEmpty() && window->Preview()->Preview() == nullptr);
    for (const auto& copy : bench.previews.copies) {
        CHECK(!(copy.asset == played));
    }

    CHECK(!commands->IsEnabled(play) &&
          !commands->IsEnabled(AnimationCompositionApplyPreviewMeshCommand));
    window->Preview()->Update();
    window->Preview()->SeekTime(1.0);
    window->Preview()->Release();
    CHECK(!window->Preview()->Time() && !window->Preview()->CanSeek());
}

// 셸이 렌더를 갖지 못하면 창은 열리고 미리 보기만 없다. 눈금은 사용자가 옮길 수 있다.
TEST(EditorAnimation_CompositionPreviewWithoutARenderer) {
    CompositionPreviewBench bench;
    REQUIRE(bench.ready);
    bench.host.ready = false;
    REQUIRE(bench.Open());
    CHECK(!bench.Shown().HasScene() && bench.host.clients.IsEmpty());
    CHECK(bench.Preview().Message() == Message::None && !bench.Viewport().IsAlertShown());
    for (const Command command : {Command::PlayPause, Command::PlayForward, Command::ToEnd,
                                  Command::Loop, Command::PostProcess}) {
        CHECK(!bench.IsEnabled(command));
    }

    bench.Timeline().SetCurrentTime(1.5);
    CHECK(bench.Settle() && Near(bench.Timeline().CurrentTime(), 1.5));
}

} // namespace animation_composition_preview_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
