#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "IkRigPreviewTestBench.h"

#include <ToolElements/Docking/DockManager.h>

// IK Rig 창의 미리 보기다(Docs/Design/IkRig 6.8·6.10절): 메시와 안내, 풀어 본 자세, 애니메이션 세
// 종류의 재생, 메시 바꾸기, 놓은 뒤.
namespace ik_rig_preview_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::ik_rig_preview_test_support;

namespace {

using Command = AnimationPreviewCommand;

// 재생 중인 창에서 초를 이만큼 보낸다. 한 프레임은 1/32초다.
bool StepBy(RigPreviewBench& bench, int32 frames) noexcept {
    for (int32 frame = 0; frame < frames; ++frame) {
        if (!bench.Step()) {
            return false;
        }
    }

    return true;
}

} // namespace

TEST(EditorAnimation_IkRigPreview_SaysWhatIsMissing) {
    RigPreviewBench bench;
    REQUIRE(bench.ready && bench.Open());
    const IkRigPreview& preview = bench.Preview();
    CHECK(preview.Message() == IkRigPreviewMessage::NoMesh);
    CHECK(preview.Health() == IkRigPreviewHealth::CannotSolve);
    CHECK(preview.Skeleton().IsNull() && preview.PlayedAsset().IsNull());
    // 메시가 없으면 목록도 비고, 재생할 것도 없다.
    CHECK(!bench.picked.filter.Execute(FixedId(WalkId)));
    CHECK(!bench.Preview().PlayAsset(FixedId(WalkId)));

    REQUIRE(bench.UseMesh(AntId));
    CHECK(preview.Message() == IkRigPreviewMessage::NoSolvers);
    CHECK(preview.Health() == IkRigPreviewHealth::CannotSolve);
    CHECK(preview.Skeleton() == FixedId(SkeletonId));

    REQUIRE(bench.AddArmSolver());
    CHECK(preview.Message() == IkRigPreviewMessage::None);
    CHECK(preview.Health() == IkRigPreviewHealth::Ready);

    // 지금 메시에 없는 본을 쓰면 도는 솔버가 없다.
    auto solvers = bench.assets.Edits().Solvers();
    REQUIRE(solvers && solvers.Value().Size() == 1);
    REQUIRE(bench.assets.Change<SetTransformIkSolverDefinition>(
        solvers.Value()[0], [&](SetTransformIkSolverDefinition& solver) noexcept {
            solver.settings.bone = bench.assets.Intern("tail");
            return true;
        }));
    REQUIRE(bench.Settle());
    CHECK(preview.Message() == IkRigPreviewMessage::NoRunningSolver);
    CHECK(preview.Health() == IkRigPreviewHealth::CannotSolve);
}

// 이 에셋에는 스켈레톤이 없다. 고른 메시는 바로 에셋에 적힌다.
TEST(EditorAnimation_IkRigPreview_WritesTheChosenMesh) {
    RigPreviewBench bench;
    REQUIRE(bench.ready && bench.Open());
    REQUIRE(bench.Preview().Panel()->CanChangeMesh());
    REQUIRE(bench.UseMesh(AntId));
    CHECK(bench.assets.Rig().previewMesh.asset == FixedId(AntId));
    // 스켈레톤이 다른 메시도 고를 수 있다.
    REQUIRE(bench.UseMesh(HorseId));
    CHECK(bench.assets.Rig().previewMesh.asset == FixedId(HorseId));
    CHECK(bench.Preview().Skeleton() == FixedId(OtherSkeletonId));

    REQUIRE(bench.assets.Undo() && bench.Settle());
    CHECK(bench.assets.Rig().previewMesh.asset == FixedId(AntId));
    CHECK(bench.Preview().Panel()->Meshes().Shown() == FixedId(AntId));
    REQUIRE(bench.assets.Undo() && bench.Settle());
    CHECK(bench.assets.Rig().previewMesh.asset.IsNull());
    CHECK(bench.Preview().Message() == IkRigPreviewMessage::NoMesh);
}

// 목표를 옮긴 프레임에 캐릭터도 움직인다.
TEST(EditorAnimation_IkRigPreview_SolvesInTheSameFrame) {
    RigPreviewBench bench;
    REQUIRE(bench.OpenSolving());
    const double start = bench.SolvedArm();
    const IkRigPreviewGoal* const goal =
        bench.Preview().Solver().FindGoal(bench.assets.Intern("arm_goal"));
    REQUIRE(goal != nullptr);
    CHECK(goal->bone == ArmBone && IsNear(goal->place.translation.x, start));

    REQUIRE(bench.HoldArm(Vec3d(7.0, 0.0, 0.0)));
    CHECK(IsNear(bench.SolvedArm(), start + 7.0));
    // 에셋은 그대로다.
    CHECK(bench.assets.Rig().goals[0].preview.positionOffset == Vec3d::Zero());

    bench.Preview().Solver().ReleaseGoals();
    REQUIRE(bench.Step(0.0));
    CHECK(IsNear(bench.SolvedArm(), start));

    // 에셋에 적은 차이도 같은 자리로 옮긴다.
    const Name name = bench.assets.Intern("arm_goal");
    REQUIRE(bench.assets.Edits().EditGoals(Span<const Name>(&name, 1), "Move",
                                           [](IkRigGoal& edited) noexcept {
                                               edited.preview.positionOffset = Vec3d(3.0, 0.0, 0.0);
                                               return Result<bool>::Success(true);
                                           }));
    REQUIRE(bench.Settle());
    CHECK(IsNear(bench.SolvedArm(), start + 3.0));
}

TEST(EditorAnimation_IkRigPreview_PlaysAClip) {
    RigPreviewBench bench;
    REQUIRE(bench.OpenSolving());
    IkRigPreview& preview = bench.Preview();
    CHECK(!preview.CanSeek() && !preview.WhyStill().IsEmpty());
    // 지금 메시의 것만 목록에 있다. 목록에서 두 번 누르면 재생한다.
    CHECK(bench.pickedTypes.Size() == 3);
    REQUIRE(bench.Step());
    CHECK(bench.picked.filter.Execute(FixedId(WalkId)));
    CHECK(bench.picked.filter.Execute(FixedId(RigBlendId)));
    CHECK(bench.picked.filter.Execute(FixedId(RigCompositionId)));
    CHECK(!bench.picked.filter.Execute(FixedId(HorseClipId)));
    CHECK(!preview.PlayAsset(FixedId(HorseClipId)) && !preview.PlayAsset(FixedId(AntId)));
    CHECK(!preview.PlayAsset(FixedId(MissingMeshId)) && preview.PlayedAsset().IsNull());
    const AssetId chosen = FixedId(WalkId);
    REQUIRE(bench.picked.onConfirmed.IsBound());
    bench.picked.onConfirmed.Execute(Span<const AssetId>(&chosen, 1));
    CHECK(preview.PlayedAsset() == chosen && preview.IsPlaying());

    REQUIRE(bench.PlayClip());
    CHECK(preview.CanSeek() && preview.WhyStill().IsEmpty() && bench.IsAt(0.0));
    REQUIRE(StepBy(bench, 16));
    CHECK(bench.IsAt(0.5));
    // 재생하는 자세에 목표의 차이가 얹힌다.
    REQUIRE(bench.HoldArm(Vec3d(5.0, 0.0, 0.0)));
    CHECK(IsNear(bench.SolvedArm(), ArmStart + ArmSpeed * 0.5 + 5.0));
    preview.Solver().ReleaseGoals();

    REQUIRE(bench.SeekTo(0.25));
    CHECK(!preview.IsPlaying() && bench.IsAt(0.25));
    REQUIRE(StepBy(bench, 4));
    CHECK(bench.IsAt(0.25));
    REQUIRE(bench.Run(Command::PlayPause));
    REQUIRE(StepBy(bench, 8));
    CHECK(bench.IsAt(0.5));
    // 한 바퀴 돌아 처음으로 간다.
    REQUIRE(StepBy(bench, 20));
    CHECK(bench.IsAt(0.125));
}

// Reset은 기준 자세로 돌리고 끄던 값과 에셋의 차이를 모두 버린다.
TEST(EditorAnimation_IkRigPreview_ResetShowsTheReferencePose) {
    RigPreviewBench bench;
    REQUIRE(bench.OpenSolving());
    const double start = bench.SolvedArm();
    REQUIRE(bench.PlayClip() && StepBy(bench, 16));
    REQUIRE(bench.HoldArm(Vec3d(5.0, 0.0, 0.0)));
    REQUIRE(bench.content.commands->Execute(IkRigResetCommand) && bench.Settle());
    CHECK(bench.Preview().PlayedAsset().IsNull() && !bench.Preview().IsPlaying());
    CHECK(bench.Preview().Solver().HeldGoals().IsEmpty());
    CHECK(IsNear(bench.SolvedArm(), start));
}

TEST(EditorAnimation_IkRigPreview_PlaysABlendAndAComposition) {
    RigPreviewBench bench;
    REQUIRE(bench.OpenSolving());
    REQUIRE(bench.PlayBlend());
    CHECK(bench.Preview().CanSeek() && bench.IsAt(0.0));
    REQUIRE(StepBy(bench, 8));
    CHECK(bench.IsAt(0.25));
    REQUIRE(bench.SeekTo(0.75));
    CHECK(bench.IsAt(0.75));

    // 기본 슬롯이 아닌 트랙도 보인다.
    REQUIRE(bench.PlayComposition());
    CHECK(bench.Preview().CanSeek() && bench.Preview().IsPlaying() && bench.IsAt(0.0));
    REQUIRE(StepBy(bench, 8));
    CHECK(bench.IsAt(0.25));
    REQUIRE(bench.SeekTo(0.5));
    CHECK(!bench.Preview().IsPlaying() && bench.IsAt(0.5));
    REQUIRE(StepBy(bench, 2));
    CHECK(bench.IsAt(0.5));

    // 클립으로 돌아와도 컴포지션이 남지 않는다.
    REQUIRE(bench.PlayClip());
    CHECK(bench.IsAt(0.0));
}

// 반복하지 않으면 끝에서 멈춘다.
TEST(EditorAnimation_IkRigPreview_StopsAtTheEndWithoutLooping) {
    RigPreviewBench bench;
    REQUIRE(bench.OpenSolving());
    bench.Preview().SetLooping(false);
    REQUIRE(bench.PlayClip() && StepBy(bench, 40));
    CHECK(!bench.Preview().IsPlaying() && bench.IsAt(1.0));
    REQUIRE(bench.PlayComposition() && StepBy(bench, 40));
    CHECK(!bench.Preview().IsPlaying() && bench.IsAt(1.0));
}

// 새 메시의 스켈레톤이 다르면 재생을 끝낸다. 같으면 이어 간다.
TEST(EditorAnimation_IkRigPreview_FollowsTheMeshChange) {
    RigPreviewBench bench;
    REQUIRE(bench.OpenSolving() && bench.PlayClip() && bench.SeekTo(0.5));
    REQUIRE(bench.UseMesh(BearId));
    CHECK(bench.Preview().PlayedAsset() == FixedId(WalkId));
    CHECK(IsNear(bench.Preview().Position(), 0.5));

    const int32 refreshes = bench.pickerRefreshes;
    REQUIRE(bench.UseMesh(HorseId));
    CHECK(bench.Preview().PlayedAsset().IsNull());
    CHECK(bench.pickerRefreshes > refreshes);
    CHECK(bench.picked.filter.Execute(FixedId(HorseClipId)));
    CHECK(!bench.picked.filter.Execute(FixedId(WalkId)));
}

TEST(EditorAnimation_IkRigPreview_StopsAfterRelease) {
    RigPreviewBench bench;
    REQUIRE(bench.OpenSolving() && bench.PlayClip());
    CHECK(bench.content.docks->IsOpen(IkRigPreviewSceneTab));
    CHECK(bench.content.docks->IsActive(IkRigDetailsTab));
    const SharedPtr<IkRigPreview> preview = bench.window->Preview();
    const SharedPtr<ui::CommandList> commands = bench.content.commands;
    const SharedPtr<IkRigWindow> window = bench.window;
    bench.content.release.Execute();
    CHECK(preview->Preview() == nullptr && !preview->CanPlay());
    CHECK(!preview->PlayAsset(FixedId(WalkId)));
    CHECK(!commands->Execute(
        AnimationPreviewCommandId(IkRigEditorCommandDomain, Command::PlayPause)));
    CHECK(!commands->Execute(IkRigResetCommand));
    CHECK(!bench.picked.filter.Execute(FixedId(WalkId)));
    window->Update();
    preview->Update();
}

} // namespace ik_rig_preview_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
