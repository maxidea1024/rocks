#pragma once

#include "../Private/Preview/AnimationPreviewCommands.h"
#include "../Private/Preview/AnimationSkeletonPreferences.h"
#include "../Private/Rig/IkRigRegistration.h"
#include "../Private/Rig/IkRigWindow.h"
#include "../Private/Rig/Preview/IkRigPreview.h"
#include "AnimationPreviewWindowTestBench.h"
#include "IkRigEditsTestBench.h"

#include <Animation/Blend/AnimationBlend.generated.h>
#include <Animation/Blend/AnimationBlend.h>
#include <Animation/Composition/AnimationComposition.generated.h>
#include <Animation/Composition/AnimationComposition.h>
#include <AnimationRuntime/Blend/AnimationBlendLayout.h>
#include <AnimationRuntime/Blend/AnimationBlendMarkers.h>
#include <EditorAnimation/IkRigEditorIds.h>
#include <EditorBackend/GraphEditing/GraphEditing.h>
#include <IkRig/SetTransformIkSolverDefinition.generated.h>
#include <IkRig/SetTransformIkSolverDefinition.h>
#include <UiFramework/Application/Commands.h>
#include <WorldIntegration/Components/AnimationBlendShared.h>
#include <WorldIntegration/Components/AnimationCompositionShared.h>

// IK Rig 창의 미리 보기 시험이 함께 쓰는 장면이다(Docs/Design/IkRig 6.8절).
namespace rocks::editor::ik_rig_preview_test_support {

using namespace animation_preview_window_test_support;
using namespace ik_rig_edits_test_support;

inline constexpr uint64 RigBlendId = 0x9231;
inline constexpr uint64 RigCompositionId = 0x9232;
inline constexpr uint64 HorseClipId = 0x9233;

// 본이 root와 arm뿐인 메시다. 재생할 클립 Walk는 1초에 arm을 ArmSpeed만큼 옮긴다.
struct RigPreviewBench : PreviewWindowBench<EditorShellBench<RigBench, RigId>> {
    RigPreviewBench() noexcept
        : PreviewWindowBench(RigId), graphs(screen.allocator, *assets.editing, assets.documents),
          registration(screen.allocator) {
        ready = ready && AddMeshBones(assets, AntId) && AddMeshBones(assets, BearId) &&
                AddMeshBones(assets, HorseId) && MakeAnimations() && Register();
    }

    ~RigPreviewBench() noexcept override {
        (void)screen.app.SetCommands({}, {});
        CloseContent();
        registration.Release();
    }

    bool Open() noexcept {
        AssetEditorArgs args = PreviewArgs();
        args.graphs = &graphs;
        auto made = extensions.MakeAssetEditor(ObjectTypeIdOf<IkRig>(), args);
        if (!made) {
            return false;
        }

        content = Move(made.Value());
        window = registration.FindWindow(content.docks.Get());
        return root->TryAddChild(content.element) && screen.Paint() && window &&
               StartWindow(*window);
    }

    // mesh를 미리 보기 메시로 고르고 로드까지 끝낸다.
    bool UseMesh(uint64 mesh) noexcept {
        Preview().Panel()->ChooseMesh(FixedId(mesh));
        return Settle() && LoadMesh() && LoadShown() && Step(0.0);
    }

    // 푼 자세를 보이는 캐릭터다. 재생하는 캐릭터의 메시가 로드된 다음 프레임에 메시를 받는다.
    template <class Body>
    bool WithShown(Body&& body) noexcept {
        bool passed = false;
        const auto entered = Shown().Scene()->GetWorld().template With<SkeletalMeshComponent>(
            Shown().ShownCharacter(),
            [&](SkeletalMeshComponent& mesh) noexcept { passed = body(mesh); });
        return entered && passed;
    }

    bool LoadShown() noexcept {
        const auto shared = MakeLoadedMesh();
        return shared && WithShown([&](SkeletalMeshComponent& mesh) noexcept {
                   return mesh.ApplyLoadedSkinnedMesh(mesh.GetSkinnedAsset().asset, shared).IsOk();
               });
    }

    // 푼 arm의 자리다. 자세가 없으면 -1이다.
    double SolvedArm() noexcept {
        double arm = -1.0;
        CHECK(WithShown([&](SkeletalMeshComponent& mesh) noexcept {
            const Span<const Transform3f> pose = mesh.ComponentSpaceTransforms();
            arm = pose.Size() > ArmBone ? pose[ArmBone].translation.x : arm;
            return true;
        }));
        return arm;
    }

    // 목표 arm_goal이 arm 본을 옮기는 솔버가 있는 rig다.
    bool AddArmSolver() noexcept {
        const ObjectHandle solver = assets.template AddSolver<SetTransformIkSolverDefinition>();
        const Name arm = assets.Intern("arm");
        const Name goal = assets.AddGoal("arm_goal", "arm");
        return !goal.IsNone() &&
               assets.template Change<SetTransformIkSolverDefinition>(
                   solver,
                   [&](SetTransformIkSolverDefinition& value) noexcept {
                       value.settings.bone = arm;
                       value.settings.goal = goal;
                       return true;
                   }) &&
               Settle();
    }

    // 메시와 솔버가 있는 창이다.
    bool OpenSolving() noexcept {
        return ready && Open() && UseMesh(AntId) && AddArmSolver();
    }

    // 목표를 에셋의 값 대신 position만큼 옮긴다.
    bool HoldArm(const Vec3d& position) noexcept {
        IkRigGoalOffset offset;
        offset.goal = assets.Intern("arm_goal");
        offset.position = position;
        return Preview().Solver().HoldGoals(Span<const IkRigGoalOffset>(&offset, 1)).IsOk() &&
               Step(0.0);
    }

    // clip을 재생하고 로드까지 끝낸다. 처음에 있다.
    bool PlayClip(uint64 clip = WalkId, bool hasRootMotion = false) noexcept {
        const auto shared = MakePlayedClip(false, hasRootMotion, 0.0);
        return shared && Preview().PlayAsset(FixedId(clip)) && Step(0.0) &&
               With([&](SkeletalMeshComponent& mesh) noexcept {
                   return mesh.ApplyLoadedClip(FixedId(clip), shared).IsOk();
               }) &&
               Step(0.0);
    }

    bool PlayBlend() noexcept {
        const auto shared = MakeBlend();
        return shared && Preview().PlayAsset(FixedId(RigBlendId)) && Step(0.0) &&
               With([&](SkeletalMeshComponent& mesh) noexcept {
                   return mesh.ApplyLoadedAnimationBlend(FixedId(RigBlendId), shared).IsOk();
               }) &&
               Step(0.0);
    }

    bool PlayComposition() noexcept {
        const auto shared = MakeComposition();
        return shared && Preview().PlayAsset(FixedId(RigCompositionId)) && Step(0.0) &&
               With([&](SkeletalMeshComponent& mesh) noexcept {
                   return mesh.ApplyLoadedAnimationComposition(FixedId(RigCompositionId), shared)
                       .IsOk();
               }) &&
               Step(0.0) && Step(0.0);
    }

    // 자리와 자세가 모두 1초짜리 애니메이션의 seconds인지다.
    bool IsAt(double seconds) noexcept {
        return IsNear(Preview().Position(), seconds) &&
               IsNear(Arm(), ArmStart + ArmSpeed * seconds);
    }

    bool SeekTo(double position) noexcept {
        Preview().Seek(position);
        return Step(0.0);
    }

    bool Run(AnimationPreviewCommand command) noexcept {
        const Guid id = AnimationPreviewCommandId(IkRigEditorCommandDomain, command);
        return content.commands->IsEnabled(id) && content.commands->Execute(id);
    }

    void CloseContent() noexcept {
        ReleaseContent();
        window.Reset();
    }

    IkRigPreview& Preview() const noexcept {
        return *window->Preview();
    }

    AnimationPreview& Shown() const noexcept override {
        return *Preview().Preview();
    }

    AnimationSkeletonPreferences preferences;
    GraphEditing graphs;
    IkRigRegistration registration;
    SharedPtr<IkRigWindow> window;

private:
    bool Register() noexcept {
        return registration
            .Register({.extensions = extensions,
                       .kinds = kinds,
                       .commands = shell.commands,
                       .menus = menus,
                       .notifications = notifications,
                       .skeletons = preferences,
                       .platform = BlendWindowBench::Clipboard(),
                       .viewports = &viewports},
                      {})
            .IsOk();
    }

    template <class T>
    bool MakeAnimation(StringView path, uint64 id) noexcept {
        EditorPackageSet& packages = assets.Packages();
        return assets.template Create<T>(path, id) &&
               assets.template Change<T>(assets.Asset(id),
                                         [&](T& value) noexcept {
                                             return packages.Registry()
                                                 .SetReference(packages.Access(), assets.Asset(id),
                                                               value.skeleton,
                                                               assets.Asset(SkeletonId))
                                                 .IsOk();
                                         }) &&
               assets.Save(id);
    }

    bool MakeAnimations() noexcept {
        return MakeAnimation<AnimationBlend>("/Game/RigBlend", RigBlendId) &&
               MakeAnimation<AnimationComposition>("/Game/RigComposition", RigCompositionId) &&
               assets.MakeClip("/Game/HorseWalk", HorseClipId, OtherSkeletonId);
    }

    SharedPtr<const AnimationBlendShared> MakeBlend() noexcept {
        auto made = SharedPtr<AnimationBlendShared>::TryMake(host.allocator, host.allocator);
        const auto clip = MakePlayedClip(false, false, 0.0);
        if (!made || !clip) {
            return {};
        }

        AnimationBlendShared& blend = *made.Value();
        blend.skeleton = FixedId(SkeletonId);
        AnimationBlendAxis axis;
        axis.max = 100.0f;
        const AnimationBlendSample sample;
        const bool filled =
            blend.axes.TryPushBack(axis) && blend.samples.TryPushBack(sample) &&
            blend.clips.TryPushBack(SharedAnimationClip{
                .data = SharedPtr<const AnimationClipData>(clip, clip.Get())}) &&
            BuildAnimationBlendLayout(blend.axes.View(), blend.samples.View(), false,
                                      AnimationBlendDiagonal::Tangential, blend.layout) &&
            BuildAnimationBlendMarkers(blend.samples.View(), blend.clips.View(), blend.markers);
        return filled ? SharedPtr<const AnimationBlendShared>(made.Value())
                      : SharedPtr<const AnimationBlendShared>();
    }

    // 첫 트랙의 슬롯이 기본 슬롯이 아닌 1초짜리 컴포지션이다.
    SharedPtr<const AnimationCompositionShared> MakeComposition() noexcept {
        auto made = SharedPtr<AnimationCompositionShared>::TryMake(host.allocator, host.allocator);
        const auto clip = MakePlayedClip(false, false, 0.0);
        if (!made || !clip) {
            return {};
        }

        AnimationCompositionShared& data = *made.Value();
        data.skeleton = FixedId(SkeletonId);
        data.slotGroup = meshes.Intern("DefaultGroup");
        data.length = 1.0f;
        AnimationCompositionSection section;
        section.name = meshes.Intern("Default");
        AnimationCompositionTrack track(host.allocator);
        track.slot = meshes.Intern("UpperBody");
        track.length = 1.0;
        AnimationCompositionPlacedSegment segment;
        segment.length = 1.0;
        segment.clipEndTime = 1.0f;
        const bool filled = data.sections.TryPushBack(section) &&
                            data.clips.TryPushBack(SharedAnimationClip{
                                .data = SharedPtr<const AnimationClipData>(clip, clip.Get())}) &&
                            track.segments.TryPushBack(segment) &&
                            data.tracks.TryPushBack(Move(track));
        return filled ? SharedPtr<const AnimationCompositionShared>(made.Value())
                      : SharedPtr<const AnimationCompositionShared>();
    }
};

} // namespace rocks::editor::ik_rig_preview_test_support
