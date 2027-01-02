#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "IkRigSelfCheck.h"

#include "../EditorAnimationLog.h"
#include "../Preview/AnimationPreview.h"
#include "../Preview/AnimationPreviewPanel.h"
#include "../SelfCheckAssets.h"
#include "../SelfCheckPose.h"
#include "Hierarchy/IkRigHierarchyPanel.h"
#include "IkRigCreate.h"
#include "IkRigEdits.h"
#include "IkRigMesh.h"
#include "IkRigState.h"
#include "IkRigWindow.h"
#include "Preview/IkRigPreview.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Optional.h>
#include <EditorAnimation/IkRigEditorIds.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportView.h>
#include <IkRig/IkRigGoal.h>
#include <IkRig/SetTransformIkSolverDefinition.generated.h>
#include <IkRig/SetTransformIkSolverDefinition.h>
#include <Object/NativeClass.h>
#include <Platform/Clock.h>
#include <ToolElements/Docking/DockManager.h>

namespace rocks::editor {

namespace ik_rig_self_check {

constexpr StringView EditorName = "IK rig editor";
constexpr StringView GoalName = "SelfTestGoal";
constexpr StringView ChainName = "SelfTestChain";
constexpr StringView EmptyCapture = "IkRigWindowEmpty.ppm";
constexpr StringView SolvedCapture = "IkRigWindowSolved.ppm";
constexpr StringView ResolvedCapture = "IkRigWindowResolved.ppm";
// 메시를 읽고 처음 보는 셰이더를 컴파일하는 시간의 상한이다. 닿으면 실패다.
constexpr uint64 LoadTimeoutSeconds = 300;

class WindowCheck {
public:
    WindowCheck(Allocator& allocator, IkRigWindow& window,
                const PanelSelfCheckContext& context) noexcept
        : allocator_(allocator), window_(window), context_(context) {
    }

    bool Run() noexcept {
        CheckTabs();
        const bool canDraw = context_.capture.IsBound() && context_.drawFrames.IsBound();
        if (window_.State().PreviewMesh().IsNull()) {
            // 사용자의 에셋은 열어 둔 그대로 둔다.
            if (context_.scratchProject && canDraw) {
                CheckEmpty();
            }

            return passed_;
        }

        if (!Expect(canDraw, "the window can be drawn")) {
            return false;
        }

        if (context_.scratchProject) {
            if (const auto filled = Fill(); !filled) {
                Log::Error(LogEditorAnimation, "The self check could not fill the IK rig ({Error})",
                           ErrorCodeName(filled.Error()));
                return false;
            }

            window_.Update();
        }

        if (Expect(IsFilled(), "the rig has a solver, a goal on the last bone and a chain")) {
            CheckSolving();
        }

        return passed_;
    }

private:
    bool Expect(bool condition, StringView check) noexcept {
        ExpectSelfCheck(condition, EditorName, check, passed_);
        return condition;
    }

    void CheckTabs() noexcept {
        const ui::DockManager& docks = *window_.Docks();
        Expect(docks.IsOpen(IkRigViewportTab) && docks.IsOpen(IkRigOutputLogTab) &&
                   docks.IsOpen(IkRigDetailsTab) && docks.IsOpen(IkRigAssetBrowserTab) &&
                   docks.IsOpen(IkRigHierarchyTab) && docks.IsOpen(IkRigSolverStackTab) &&
                   docks.IsOpen(IkRigRetargetingTab),
               "the Viewport, Output Log, Details, Asset Browser, Hierarchy, Solver Stack and IK "
               "Retargeting tabs are open");
        Expect(docks.IsTabWellHidden(IkRigViewportTab), "the tab well of the viewport is hidden");
    }

    // 메시가 없는 rig다. Hierarchy는 트리 대신 메시를 고르는 단추를 보인다.
    void CheckEmpty() noexcept {
        window_.Update();
        const IkRigPreview& preview = *window_.Preview();
        Expect(context_.capture.Execute(EmptyCapture), "the empty rig is captured");
        Expect(!window_.Hierarchy()->IsTreeShown(), "the hierarchy asks for a mesh");
        // 장면을 만들 수 없는 셸에서는 viewport가 그 까닭을 보인다.
        Expect(!HasScene() || (preview.Message() == IkRigPreviewMessage::NoMesh &&
                               preview.Health() == IkRigPreviewHealth::CannotSolve),
               "the preview asks for a mesh");
    }

    bool HasScene() const noexcept {
        const SharedPtr<AnimationPreviewPanel>& panel = window_.Preview()->Panel();
        return panel && panel->HasScene();
    }

    Name LastBone() const noexcept {
        const SharedPtr<const IkRigMesh>& mesh = window_.State().Mesh();
        const uint32 count = mesh ? mesh->Hierarchy().BoneCount() : 0;
        return count > 0 ? mesh->Hierarchy().BoneName(count - 1) : Name{};
    }

    // 마지막 본을 SelfCheckBendDegrees만큼 돌리는 rig다.
    Result<void> Fill() noexcept {
        const Name bone = LastBone();
        IkRigEdits* const edits = window_.Edits();
        if (edits == nullptr || bone == Name{}) {
            return Result<void>::Failure(ErrorCode::NotReady);
        }

        const auto turn = Quatd::TryFromAxisAngle(
            Vec3d(0.0, 1.0, 0.0),
            math::DegreesToRadians(static_cast<double>(SelfCheckBendDegrees)));
        if (!turn) {
            return Result<void>::Failure(turn.Error());
        }

        Array<Name> goals(allocator_);
        const IkRigGoalRequest goal{.name = GoalName, .bone = bone};
        if (auto added = edits->AddGoals(
                Span<const IkRigGoalRequest>(&goal, 1),
                {.newSolver = ObjectTypeIdOf<SetTransformIkSolverDefinition>()}, goals);
            !added) {
            return added;
        }

        if (auto turned = edits->EditGoals(goals.View(), "Turn Goal",
                                           [&turn](IkRigGoal& value) noexcept {
                                               value.preview.rotationOffset = turn.Value();
                                               return Result<bool>::Success(true);
                                           });
            !turned) {
            return turned;
        }

        Array<Name> chains(allocator_);
        const IkRigChainRequest chain{
            .name = ChainName, .startBone = bone, .endBone = bone, .goal = goals[0]};
        return edits->AddChains(Span<const IkRigChainRequest>(&chain, 1), {}, chains);
    }

    bool IsFilled() const noexcept {
        const IkRigSnapshot& rig = window_.State().Snapshot();
        const Name bone = LastBone();
        return bone != Name{} && rig.solvers.Size() == 1 && rig.goals.Size() == 1 &&
               rig.goalBones[0] == bone && rig.solvers[0].goals.Size() == 1 &&
               rig.solvers[0].goals[0] == rig.goals[0] && rig.chains.Size() == 1 &&
               rig.chainEndBones[0] == bone && rig.chainGoals[0] == rig.goals[0];
    }

    void CheckSolving() noexcept {
        if (!Expect(HasScene(), "the preview has a scene")) {
            return;
        }

        IkRigPreview& preview = *window_.Preview();
        // 원격 접속이면 미리 보기가 Realtime을 끄고 시작한다.
        preview.Preview()->Viewport()->View().SetRealtime(true);
        if (!Expect(DrawUntil([&preview]() noexcept {
                        return preview.Health() == IkRigPreviewHealth::Ready;
                    }),
                    "the preview loads the mesh and solves the rig without issues")) {
            return;
        }

        // 저장한 차이를 잠깐 0으로 두면 입력 자세가 보인다. 거기서 얼마나 돌았는지 잰다.
        const Name goal = window_.State().Snapshot().goals[0];
        const Name bone = LastBone();
        const IkRigGoalOffset rest{.goal = goal};
        if (!Expect(preview.Solver().HoldGoals(Span<const IkRigGoalOffset>(&rest, 1)).IsOk() &&
                        DrawUntil([&]() noexcept { return TurnOf(preview, bone) < RestDegrees; }),
                    "a goal without an offset leaves the character in its pose")) {
            preview.Solver().ReleaseGoals();
            return;
        }

        preview.Solver().ReleaseGoals();
        Expect(DrawUntil([&]() noexcept { return TurnOf(preview, bone) >= SelfCheckBentDegrees; }),
               "the goal turns the last bone of the character");
        Expect(window_.Hierarchy()->IsTreeShown(), "the hierarchy shows the bones");
        // 고른 목표의 상자와 세부 창이 함께 찍힌다.
        const IkRigItem selected{.kind = IkRigItemKind::Goal, .name = goal};
        Expect(
            window_.State().Selection().SetItems(Span<const IkRigItem>(&selected, 1)).IsOk() &&
                context_.capture.Execute(context_.scratchProject ? SolvedCapture : ResolvedCapture),
            "the turned character and the selected goal are captured");
        Expect(preview.Message() == IkRigPreviewMessage::None, "the preview has nothing to report");
    }

    // 기준 자세에서 본이 돌아간 각도(도)다. 모르면 음수다.
    float TurnOf(const IkRigPreview& preview, Name bone) const noexcept {
        const Optional<Transform> place = preview.ReadBone(bone);
        const IkHierarchy& bones = window_.State().Mesh()->Hierarchy();
        const int32 index = bones.FindBone(bone);
        if (!place || index < 0) {
            return -1.0f;
        }

        const Quatd& rest = bones.ReferenceComponent(static_cast<uint32>(index)).rotation;
        const double cosine = math::Min(math::Abs(Dot(place->rotation, rest)), 1.0);
        return static_cast<float>(math::RadiansToDegrees(2.0 * math::Acos(cosine)));
    }

    // isDone이 참일 때까지 그린다. 기다림의 끝은 화면의 상태가 정하고, 시간은 상한일 뿐이다.
    template <class Condition>
    bool DrawUntil(const Condition& isDone) noexcept {
        const uint64 start = platform::MonotonicTicks();
        const uint64 limit = LoadTimeoutSeconds * platform::MonotonicTickFrequency();
        do {
            if (!context_.drawFrames.Execute()) {
                return false;
            }

            if (isDone()) {
                return true;
            }
        } while (platform::MonotonicTicks() - start < limit);

        return false;
    }

    // 기준 자세로 볼 각도(도)다.
    static constexpr float RestDegrees = 1.0f;

    Allocator& allocator_;
    IkRigWindow& window_;
    const PanelSelfCheckContext& context_;
    bool passed_ = true;
};

} // namespace ik_rig_self_check

Result<AssetId> MakeIkRigSample(const SkeletonAssetCreateServices& services,
                                const AssetEditorSampleArgs& args) noexcept {
    return args.skeletalMesh.IsNull()
               ? Result<AssetId>::Failure(ErrorCode::InvalidArgument)
               : CreateIkRigFromMesh(services, {.path = args.path}, args.skeletalMesh);
}

bool RunIkRigSelfCheck(Allocator& allocator, IkRigWindow& window,
                       const PanelSelfCheckContext& context) noexcept {
    return ik_rig_self_check::WindowCheck(allocator, window, context).Run();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
