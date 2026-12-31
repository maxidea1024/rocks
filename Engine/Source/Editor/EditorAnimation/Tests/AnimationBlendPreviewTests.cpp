#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationBlendPreviewTestBench.h"

#include <Platform/PlatformMath.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Controls/Slider.h>

#include <Base/InitializerList.h>

// 블렌드 창의 미리 보기 화면이다(Docs/Design/AnimationBlend 10.7절): 안내 글, 적용, 미리 보기 점,
// 바탕, 메시, 수명. 재생은 AnimationBlendPreviewPlayTests.cpp다.
namespace animation_blend_preview_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_blend_preview_test_support;

namespace {

using Command = AnimationPreviewCommand;
using Message = AnimationBlendPreviewMessage;

// 시험이 더 만드는 에셋이다. 앞의 번호는 미리 보기 메시가 쓴다.
constexpr uint64 NewBlendId = ExtraId + 8;
// 오른쪽 표본의 자리다. 창을 열면 미리 보기 점도 여기에 있다.
constexpr float RightAt = 300.0f;

// 안내 글이 message이고 그 자리에만 보이는지다.
bool Shows(BlendPreviewBench& bench, Message message) noexcept {
    const EditorPreviewViewport& viewport = bench.Viewport();
    const bool isCenter = IsCenterMessage(message);
    return bench.Preview().Message() == message &&
           (viewport.Hint() == EditorPreviewHint::Problem) == isCenter &&
           viewport.IsAlertShown() == (message != Message::None && !isCenter);
}

// 오른쪽 표본을 x에 둔다. 0이면 왼쪽 표본과 겹쳐 문제가 된다. 실행 취소 한 단계다.
bool PutRight(BlendPreviewBench& bench, float x) noexcept {
    return bench.window->Edits()
               .EditAsset("Put Sample", AnimationBlendAssetEdit::CreateLambda(
                                            [x](AnimationBlend& blend) noexcept {
                                                blend.samples[1].position.x = x;
                                                return Result<void>::Success();
                                            }))
               .IsOk() &&
           bench.Settle();
}

bool IsOtherAsset(AssetId played) noexcept {
    return !played.IsNull() && !(played == FixedId(BlendId));
}

// Walk와 Run을 base에 더하는 가산 클립으로 바꾼다. 창을 열기 전에 부른다.
bool MakeAdditive(BlendPreviewBench& bench, uint64 base) noexcept {
    EditorPackageSet& packages = bench.assets.Packages();
    const auto change = [&](uint64 id) noexcept {
        const ObjectHandle self = bench.assets.Asset(id);
        return bench.assets.Change<AnimationClip>(self, [&](AnimationClip& clip) noexcept {
            clip.additive.type = AdditiveType::LocalSpace;
            clip.additive.basePose = AdditiveBasePose::Frame;
            return packages.Registry()
                .SetReference(packages.Access(), self, clip.additive.basePoseClip,
                              bench.assets.Asset(base))
                .IsOk();
        });
    };
    return change(WalkId) && change(RunId);
}

bool SetOwnBase(BlendPreviewBench& bench, uint64 clip) noexcept {
    return bench.window->Edits()
               .EditAsset(
                   "Set Base",
                   AnimationBlendAssetEdit::CreateLambda([clip](AnimationBlend& blend) noexcept {
                       return blend.previewBaseClip.TryAssign(FixedId(clip), {});
                   }))
               .IsOk() &&
           bench.Settle();
}

AssetId OwnMesh(BlendPreviewBench& bench) noexcept {
    AssetId mesh{};
    CHECK(bench.window->Edits().ReadBlend(Delegate<void(const AnimationBlend&)>::CreateLambda(
        [&mesh](const AnimationBlend& blend) noexcept { mesh = blend.previewMesh.asset; })));
    return mesh;
}

bool ShowsMesh(BlendPreviewBench& bench, uint64 mesh) noexcept {
    return bench.Preview().Panel()->Meshes().Shown() == FixedId(mesh);
}

// 점이 x이고 격자 화면도 그 점을 보이는지다.
bool IsInputAt(BlendPreviewBench& bench, double x) noexcept {
    const Optional<Vec2d>& input = bench.Preview().Input();
    const Optional<Vec2d>& shown = bench.GridView().Preview();
    constexpr double Tolerance = 0.01;
    return input && shown && Near(input->x, x, Tolerance) && Near(shown->x, x, Tolerance);
}

} // namespace

// 겹치면 표의 위에 있는 것이다. 줄마다 아래의 까닭을 모두 함께 켠다.
TEST(EditorAnimation_BlendPreviewMessageOrder) {
    using Mesh = AnimationPreviewMeshChoice;
    const AnimationBlendPreviewStatus all{.mesh = Mesh::Chosen,
                                          .isMeshFailed = true,
                                          .blend = AnimationBlendState::HasIssues,
                                          .isShown = false,
                                          .isPlayFailed = true,
                                          .isBaseFailed = true,
                                          .unshown = UnshownEditsReason::NoFile,
                                          .isUpdateFailed = true};
    const auto check = [](const AnimationBlendPreviewStatus& status, Message message,
                          StringView text, bool isCenter) noexcept {
        CHECK(ChooseAnimationBlendPreviewMessage(status) == message);
        CHECK(ShowsAs(AnimationBlendPreviewMessageText(message), text));
        CHECK(IsCenterMessage(message) == isCenter);
    };

    AnimationBlendPreviewStatus status = all;
    status.mesh = Mesh::NoSkeleton;
    check(status, Message::NoSkeleton, "The skeleton of this blend is missing", true);
    status.mesh = Mesh::NoMesh;
    check(status, Message::NoMesh, "No skeletal mesh uses this skeleton", true);
    status = all;
    check(status, Message::MeshFailed, "The preview mesh could not be loaded; see the log", true);

    status.isMeshFailed = false;
    check(status, Message::HasIssues, "The blend has problems. Fix them to see the preview", false);
    status.blend = AnimationBlendState::Empty;
    check(status, Message::Empty, "Place a sample to see the preview", false);
    status.isShown = true;
    check(status, Message::LastValid, "Preview is showing the last valid blend", false);
    status.blend = AnimationBlendState::HasIssues;
    check(status, Message::LastValid, "Preview is showing the last valid blend", false);

    status.blend = AnimationBlendState::Ready;
    check(status, Message::NotSaved, "Save the blend to see the preview", false);
    status.unshown = UnshownEditsReason::MissingReference;
    check(status, Message::MissingAsset, "The blend uses an asset that no longer exists", false);
    // 읽기 전용이면 원래 에셋을 재생하므로 알릴 것이 없다.
    status.unshown = UnshownEditsReason::ReadOnly;
    check(status, Message::UpdateFailed, "The preview could not be updated; see the log", false);
    status.isUpdateFailed = false;
    check(status, Message::PlayFailed, "The blend could not be played; see the log", false);
    status.isPlayFailed = false;
    check(status, Message::BaseFailed,
          "The preview base clip could not be used; the reference pose is shown instead", false);
    status.isBaseFailed = false;
    CHECK(ChooseAnimationBlendPreviewMessage(status) == Message::None);
    CHECK(AnimationBlendPreviewMessageText(Message::None).IsEmpty());
    // 메시를 찾는 동안에는 알리지 않는다.
    status.mesh = Mesh::Waiting;
    CHECK(ChooseAnimationBlendPreviewMessage(status) == Message::None);
}

TEST(EditorAnimation_BlendPreviewFollowsLoads) {
    BlendPreviewBench bench;
    REQUIRE(bench.ready && bench.Open());
    CHECK(ShowsMesh(bench, AntId) && Shows(bench, Message::MeshFailed));
    REQUIRE(bench.LoadMesh());
    CHECK(Shows(bench, Message::PlayFailed) && bench.Preview().PositionText().IsEmpty());
    // 레벨이 읽는 원래 에셋이 아니라 미리 보기 에셋을 재생한다.
    CHECK(IsOtherAsset(bench.Preview().PlayedAsset()));
    REQUIRE(bench.LoadBlend());
    CHECK(Shows(bench, Message::None) && bench.IsAt(0.0));
}

// 문제가 없는 편집만 미리 보기 에셋에 간다. 자리와 점은 그대로다.
TEST(EditorAnimation_BlendPreviewShowsTheLastValidBlend) {
    BlendPreviewBench bench;
    REQUIRE(bench.OpenPlaying() && bench.SeekTo(0.5));
    const AssetId played = bench.Preview().PlayedAsset();
    const uint32 writes = bench.PreviewWrites();
    REQUIRE(bench.Place(0, 100.0f));
    CHECK(bench.PreviewWrites() == writes + 1 && bench.Preview().PlayedAsset() == played);
    CHECK(bench.IsAt(0.5) && IsInputAt(bench, RightAt));

    REQUIRE(PutRight(bench, 100.0f));
    CHECK(Shows(bench, Message::LastValid) && bench.PreviewWrites() == writes + 1);
    CHECK(bench.IsAt(0.5));
    REQUIRE(PutRight(bench, RightAt));
    CHECK(Shows(bench, Message::None) && bench.PreviewWrites() == writes + 2);

    // 실행 취소도 편집이다.
    REQUIRE(bench.assets.History().Undo() && bench.Settle());
    CHECK(Shows(bench, Message::LastValid));
    REQUIRE(bench.assets.History().Undo() && bench.Settle());
    CHECK(Shows(bench, Message::None) && bench.PreviewWrites() == writes + 3);
    // 바뀐 것이 없으면 쓰지 않는다.
    CHECK(bench.Settle() && bench.PreviewWrites() == writes + 3);
}

TEST(EditorAnimation_BlendPreviewWaitsForTheEndOfADrag) {
    BlendPreviewBench bench;
    REQUIRE(bench.OpenPlaying());
    AnimationBlendEdits& edits = bench.window->Edits();
    const uint32 writes = bench.PreviewWrites();
    const auto move = [&](float x) noexcept {
        return edits.MoveSample({.sample = 0, .position = Vec2(x, 0.0f)}).IsOk() && bench.Settle();
    };
    REQUIRE(edits.BeginEdit(Text::FromValue("Move Sample")) && move(100.0f) && move(200.0f));
    CHECK(bench.PreviewWrites() == writes);
    edits.EndEdit(true);
    CHECK(bench.Settle() && bench.PreviewWrites() == writes + 1);

    REQUIRE(edits.BeginEdit(Text::FromValue("Move Sample")) && move(100.0f));
    edits.EndEdit(false);
    CHECK(bench.Settle() && bench.PreviewWrites() == writes + 1);
}

// 문제가 있는 채로 열면 재생할 것이 없고, 고치면 재생한다.
TEST(EditorAnimation_BlendPreviewPlaysAfterTheProblemIsFixed) {
    BlendPreviewBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.assets.Change<AnimationBlend>(bench.assets.Asset(BlendId),
                                                [](AnimationBlend& blend) noexcept {
                                                    blend.samples[1].position.x = 0.0f;
                                                    return true;
                                                }));
    REQUIRE(bench.Open() && bench.LoadMesh());
    CHECK(Shows(bench, Message::HasIssues) && bench.Preview().PlayedAsset().IsNull());
    CHECK(!bench.IsEnabled(Command::ToStart) && bench.IsEnabled(Command::PlayPause));
    REQUIRE(PutRight(bench, RightAt));
    CHECK(IsOtherAsset(bench.Preview().PlayedAsset()));
    REQUIRE(bench.LoadBlend());
    CHECK(Shows(bench, Message::None) && bench.IsEnabled(Command::ToStart));
}

TEST(EditorAnimation_BlendPreviewOfAnEmptyBlend) {
    BlendPreviewBench bench;
    REQUIRE(bench.ready && bench.Open() && bench.LoadMesh() && bench.RemoveSamples());
    CHECK(Shows(bench, Message::Empty));
    REQUIRE(bench.assets.History().Undo() && bench.Settle() && bench.LoadBlend());
    CHECK(Shows(bench, Message::None));
    REQUIRE(bench.RemoveSamples());
    CHECK(Shows(bench, Message::LastValid));
}

// 저장한 적 없는 블렌드는 재생할 파일이 없다.
TEST(EditorAnimation_BlendPreviewAsksToSaveANewBlend) {
    BlendPreviewBench bench;
    REQUIRE(bench.ready && bench.assets.Create<AnimationBlend>("/Game/NewMove", NewBlendId));
    REQUIRE(bench.assets.Change<AnimationBlend>(
        bench.assets.Asset(NewBlendId),
        [&](AnimationBlend& blend) noexcept { return bench.assets.FillBlend(blend, NewBlendId); }));
    bench.assetId = NewBlendId;
    REQUIRE(bench.Open() && bench.LoadMesh());
    CHECK(Shows(bench, Message::NotSaved) && bench.Preview().PlayedAsset().IsNull());
    // 고쳐도 마찬가지다.
    REQUIRE(bench.Place(0, 100.0f));
    CHECK(Shows(bench, Message::NotSaved) && bench.PreviewWrites() == 0);

    REQUIRE(bench.SaveAsset());
    const AssetId played = bench.Preview().PlayedAsset();
    CHECK(bench.PreviewWrites() > 0 && !played.IsNull() && !(played == FixedId(NewBlendId)));
    REQUIRE(bench.LoadBlend());
    CHECK(Shows(bench, Message::None));
}

// 미리 보기 에셋을 쓰지 못하면 알리고, 다음 편집에서 다시 쓴다.
TEST(EditorAnimation_BlendPreviewReportsAFailedUpdate) {
    BlendPreviewBench bench;
    REQUIRE(bench.ready);
    bench.previews.previewError = ErrorCode::IoError;
    REQUIRE(bench.Open() && bench.LoadMesh());
    CHECK(Shows(bench, Message::UpdateFailed) && bench.Preview().PlayedAsset().IsNull());
    const uint32 tries = bench.PreviewWrites();
    CHECK(bench.Settle() && bench.PreviewWrites() == tries);

    bench.previews.previewError = ErrorCode::None;
    REQUIRE(bench.Place(0, 100.0f) && bench.LoadBlend());
    CHECK(Shows(bench, Message::None) && bench.SeekTo(0.5));

    // 앞의 판은 계속 보인다.
    bench.previews.previewError = ErrorCode::IoError;
    REQUIRE(bench.Place(0, 50.0f));
    CHECK(Shows(bench, Message::UpdateFailed) && bench.IsAt(0.5));
    bench.previews.previewError = ErrorCode::None;
    REQUIRE(bench.Place(0, 100.0f));
    CHECK(Shows(bench, Message::None));
}

// 쓸 수 없는 콘텐츠의 블렌드는 원래 에셋을 재생한다.
TEST(EditorAnimation_BlendPreviewOfAReadOnlyBlend) {
    BlendPreviewBench bench;
    REQUIRE(bench.ready && bench.assets.Packages().MarkWriteProtected(FixedId(BlendId)));
    REQUIRE(bench.Open() && bench.LoadMesh() && bench.LoadBlend());
    CHECK(Shows(bench, Message::None) && bench.Preview().PlayedAsset() == FixedId(BlendId));
    CHECK(bench.PreviewWrites() == 0);
    bench.Preview().SetInput(Vec2d{RightAt / 2.0, 0.0});
    CHECK(bench.SeekTo(0.0) && IsNear(bench.Arm(), ArmStart + LeftArmOffset * 0.5));
}

// 점은 가운데에서 시작하고, 격자 화면과 캐릭터가 같은 점을 쓴다.
TEST(EditorAnimation_BlendPreviewPointMovesTheBlend) {
    BlendPreviewBench bench;
    REQUIRE(bench.OpenPlaying() && bench.SeekTo(0.0));
    CHECK(IsInputAt(bench, RightAt) && IsNear(bench.Arm(), ArmStart));
    bench.Preview().SetInput(Vec2d{RightAt / 2.0, 0.0});
    REQUIRE(bench.Settle());
    CHECK(IsInputAt(bench, RightAt / 2.0));
    CHECK(IsNear(bench.Arm(), ArmStart + LeftArmOffset * 0.5));
    REQUIRE(bench.Preview().SmoothedInput());
    CHECK(IsNear(bench.Preview().SmoothedInput()->x, RightAt / 2.0));

    constexpr double NotANumber = platform::PlatformMath::QuietNaN<double>();
    bench.Preview().SetInput(Vec2d{NotANumber, 0.0});
    bench.Preview().SetInput(Vec2d{0.0, platform::PlatformMath::Infinity<double>()});
    CHECK(bench.Settle() && IsInputAt(bench, RightAt / 2.0));

    // 격자 화면에서 Ctrl을 누른 채 움직이면 점이 따라온다.
    const AnimationBlendGridView& grid = bench.GridView();
    const auto at = [&grid](double x) noexcept {
        return grid.GetGeometry().render.Apply(
            grid.Transform().ToLocal({x, 0.0}, grid.Transform().Area()));
    };
    REQUIRE(bench.screen.MoveTo(at(RightAt)) && bench.screen.Key(input::Key::LeftControl) &&
            bench.screen.MoveTo(at(0.0)) && bench.screen.Key(input::Key::LeftControl, false) &&
            bench.Settle());
    CHECK(IsInputAt(bench, 0.0) && Near(bench.Arm(), ArmStart + LeftArmOffset, 0.05));
}

// 바탕은 에셋에 고른 클립이고, 없으면 표본의 기준 클립이다. 표본을 모두 지워도 남는다.
TEST(EditorAnimation_BlendPreviewBaseClip) {
    BlendPreviewBench bench;
    REQUIRE(bench.ready && MakeAdditive(bench, JogId));
    REQUIRE(bench.OpenPlaying({.additiveType = AdditiveType::LocalSpace}));
    CHECK(bench.Preview().BaseClip() == FixedId(JogId) && Shows(bench, Message::BaseFailed));
    const auto base = mesh_fixture::MakeAnimatedClip(bench.host.allocator, bench.meshes.skeleton,
                                                     bench.meshes.Intern("m0"));
    REQUIRE(base);
    const_cast<AnimationClipShared&>(*base).skeleton = FixedId(SkeletonId);
    REQUIRE(bench.With([&](SkeletalMeshComponent& mesh) noexcept {
        return mesh.ApplyLoadedPreviewBaseClip(FixedId(JogId), base).IsOk();
    }) && bench.Settle());
    CHECK(Shows(bench, Message::None));

    REQUIRE(SetOwnBase(bench, WalkId));
    CHECK(bench.Preview().BaseClip() == FixedId(WalkId) && Shows(bench, Message::BaseFailed));
    REQUIRE(bench.assets.History().Undo() && bench.Settle());
    CHECK(bench.Preview().BaseClip() == FixedId(JogId));
    REQUIRE(bench.RemoveSamples());
    CHECK(bench.Preview().BaseClip() == FixedId(JogId));

    // 가산이 아니면 바탕이 필요 없다. 표본 둘을 되돌려야 바탕을 알리는 차례가 온다.
    TransactionHistory& history = bench.assets.History();
    REQUIRE(history.Undo() && history.Undo() && bench.Settle());
    CHECK(Shows(bench, Message::BaseFailed));
    REQUIRE(bench.LoadBlend());
    CHECK(Shows(bench, Message::None));
}

// 메시를 바꿔도 자리, 방향, 점, 멈춤이 남는다.
TEST(EditorAnimation_BlendPreviewKeepsTheStateForTheNextMesh) {
    BlendPreviewBench bench;
    REQUIRE(bench.OpenPlaying() && bench.Run(Command::PlayReverse) && bench.SeekTo(0.5));
    bench.Preview().SetInput(Vec2d{RightAt / 2.0, 0.0});
    bench.Preview().Panel()->ChooseMesh(FixedId(BearId));
    REQUIRE(bench.Settle());
    CHECK(ShowsMesh(bench, BearId) && Shows(bench, Message::MeshFailed));
    REQUIRE(bench.LoadMesh() && bench.LoadBlend());
    CHECK(Shows(bench, Message::None) && IsNear(bench.Preview().Position(), 0.5));
    CHECK(IsNear(bench.Arm(), ArmStart + ArmSpeed * 0.5 + LeftArmOffset * 0.5));
    CHECK(!bench.Preview().IsPlaying() && IsInputAt(bench, RightAt / 2.0));
    REQUIRE(bench.Run(Command::PlayPause) && bench.Step());
    CHECK(IsNear(bench.Preview().Position(), 0.5 - PlayFrame));
}

// 고른 LOD가 새 메시에 없으면 로드가 끝난 뒤 자동으로 돌아간다. 로드하는 동안에는 그대로다.
TEST(EditorAnimation_BlendPreviewDropsAMissingLod) {
    BlendPreviewBench bench;
    REQUIRE(bench.OpenPlaying() && bench.Shown().SetLod(1) && bench.Settle());
    CHECK(bench.Shown().Lod() == 1);
    bench.Preview().Panel()->ChooseMesh(FixedId(BearId));
    REQUIRE(bench.Settle());
    CHECK(ShowsMesh(bench, BearId) && bench.Shown().Lod() == 1);
    REQUIRE(bench.LoadMesh(1));
    CHECK(bench.Shown().LodCount() == 1 && bench.Shown().Lod() == AnimationPreview::AutoLod);
}

// 메시를 고르는 것은 이 창만의 일이고, 명령을 불러야 에셋에 적힌다.
TEST(EditorAnimation_BlendPreviewMeshIsAppliedToTheAsset) {
    BlendPreviewBench bench;
    REQUIRE(bench.ready && bench.Open());
    const Guid apply = AnimationBlendEditorApplyPreviewMeshCommand;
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

TEST(EditorAnimation_BlendPreviewSceneSettingsTab) {
    BlendPreviewBench bench;
    REQUIRE(bench.ready && bench.Open());
    const ui::DockManager& docks = *bench.content.docks;
    CHECK(docks.IsActive(AnimationBlendViewportTab) && docks.IsActive(AnimationBlendGridTab));
    CHECK(docks.IsActive(AnimationBlendPreviewSceneTab) &&
          docks.IsActive(AnimationBlendAssetBrowserTab));
    CHECK(bench.viewports.scene != nullptr && bench.viewports.scene == bench.Shown().Scene());
}

// 창을 닫으면 World와 미리 보기 에셋이 남지 않는다. 명령과 막대는 살아 있어도 하는 일이 없다.
TEST(EditorAnimation_BlendPreviewEndsWithTheWindow) {
    BlendPreviewBench bench;
    REQUIRE(bench.OpenPlaying() && bench.Place(0, 100.0f));
    const SharedPtr<ui::CommandList> commands = bench.content.commands;
    const SharedPtr<AnimationBlendWindow> window = bench.window;
    const Guid play = BlendPreviewBench::CommandId(Command::PlayPause);
    CHECK(commands->IsEnabled(play) && !bench.previews.copies.IsEmpty());
    const AssetId played = bench.Preview().PlayedAsset();
    bench.CloseContent();
    bench.applied->Tick();
    bench.unsaved->Tick();
    CHECK(bench.host.clients.IsEmpty() && window->Preview()->Preview() == nullptr);
    for (const auto& copy : bench.previews.copies) {
        CHECK(!(copy.asset == played));
    }

    CHECK(!commands->IsEnabled(play));
    CHECK(!commands->IsEnabled(AnimationBlendEditorApplyPreviewMeshCommand));
    window->Preview()->Update();
    window->Preview()->Release();
    CHECK(window->Preview()->ScrubBar() != nullptr &&
          !window->Preview()->ScrubBar()->Bar()->IsEnabled());
}

// 셸이 렌더를 갖지 못하면 창은 열리고 미리 보기만 없다. 격자 화면의 점은 움직인다.
TEST(EditorAnimation_BlendPreviewWithoutARenderer) {
    BlendPreviewBench bench;
    REQUIRE(bench.ready);
    bench.host.ready = false;
    REQUIRE(bench.Open());
    CHECK(!bench.Shown().HasScene() && bench.host.clients.IsEmpty());
    CHECK(bench.Preview().Message() == Message::None && !bench.Viewport().IsAlertShown());
    for (const Command command : {Command::PlayPause, Command::PlayForward, Command::ToEnd,
                                  Command::Loop, Command::PostProcess}) {
        CHECK(!bench.IsEnabled(command));
    }

    CHECK(!bench.Preview().ScrubBar()->Bar()->IsEnabled());
    bench.Preview().SetInput(Vec2d{100.0, 0.0});
    CHECK(bench.Settle() && IsInputAt(bench, 100.0));
}

} // namespace animation_blend_preview_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
