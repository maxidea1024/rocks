#include "PoseRetargetDebugSubsystem.h"

#include "PoseRetargetAnimationLog.h"
#include "PoseRetargetAnimationSettings.h"
#include "PoseRetargetDebugView.h"

#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <IkRig/IkHierarchy.h>
#include <IkRig/IkPose.h>
#include <PoseRetarget/RetargetBindIssue.h>
#include <PoseRetarget/RetargetBinding.h>
#include <PoseRetarget/RetargetRunner.h>
#include <PoseRetargetAnimation/PoseRetargetComponent.generated.h>
#include <PoseRetargetAnimation/PoseRetargetComponent.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Debug/DebugTextBatch.h>
#include <World/Debug/DebugTextSubsystem.h>
#include <World/Debug/LineBatchSubsystem.h>
#include <World/Debug/LineBatcher.h>
#include <World/ObjectName.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkeletalMeshGraphRole.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::PoseRetargetDebugView)

namespace rocks {

namespace pose_retarget_debug {

constexpr Color SourceColor(160, 160, 160, 255);
constexpr Color TargetColor(255, 255, 0, 255);
constexpr Color GoalColor(0, 255, 255, 255);
constexpr Color DisabledGoalColor(128, 128, 128, 255);
constexpr Color PlantedGoalColor(255, 0, 0, 255);
// 상자의 반 크기, 축의 길이, 머리 위에서 글자까지의 높이다(cm). 축은 상자 밖으로 나오게 길다.
constexpr double GoalExtent = 6.0;
constexpr double GoalAxisLength = 14.0;
constexpr double TextLift = 20.0;
constexpr usize NameBytes = 256;
constexpr usize TextBytes = 1024;
// 메시 안에 있는 것이라 가려지지 않게 그린다.
constexpr DebugDepthGroup Depth = DebugDepthGroup::Foreground;

constexpr SkeletalMeshGraphRole Roles[] = {SkeletalMeshGraphRole::Main,
                                           SkeletalMeshGraphRole::PostProcess};

bool WantsDebug(const void*) noexcept {
    return ROCKS_DEBUG_DRAWING != 0;
}

template <class Function>
void ForEachNode(const SkeletalMeshComponent& mesh, Function&& function) noexcept {
    for (const SkeletalMeshGraphRole role : Roles) {
        mesh.ForEachAnimationDebugView<PoseRetargetDebugView>(role, function);
    }
}

Transform3d PlaceOf(const SkeletalMeshComponent& mesh) noexcept {
    return mesh.WorldTransformOrComponents().ToTransform3d();
}

// 본에서 부모까지의 선이다. hasPlace가 거짓인 본은 뺀다. 본의 부모는 본보다 먼저 자리가 생긴다.
template <class HasPlace, class Place>
void DrawBones(const IkHierarchy& bones, const Transform3d& toWorld, Color color,
               HasPlace&& hasPlace, Place&& placeOf, LineBatcher& out) noexcept {
    for (uint32 bone = 0; bone < bones.BoneCount(); ++bone) {
        const int32 parent = bones.ParentIndex(bone);
        if (parent < 0 || !hasPlace(bone)) {
            continue;
        }

        out.DrawLine(toWorld.TransformPoint(placeOf(static_cast<uint32>(parent))),
                     toWorld.TransformPoint(placeOf(bone)), color, Depth);
    }
}

Color ColorOf(const RetargetRunInfo::Goal& goal) noexcept {
    if (!goal.isEnabled) {
        return DisabledGoalColor;
    }

    return goal.isPlanted ? PlantedGoalColor : GoalColor;
}

void DrawGoal(const RetargetRunInfo::Goal& goal, const Transform3d& toWorld,
              LineBatcher& out) noexcept {
    const Vec3d place = toWorld.TransformPoint(goal.position);
    const Quatd rotation = toWorld.rotation * goal.rotation;
    out.DrawBox(place, Vec3d(GoalExtent, GoalExtent, GoalExtent), rotation, ColorOf(goal), 0.0f,
                Depth, 0.0f);
    const struct {
        Vec3d direction;
        Color color;
    } axes[] = {{Vec3d(1.0, 0.0, 0.0), Color::Red()},
                {Vec3d(0.0, 1.0, 0.0), Color::Green()},
                {Vec3d(0.0, 0.0, 1.0), Color::Blue()}};
    for (const auto& axis : axes) {
        out.DrawLine(place, place + rotation.RotateVector(axis.direction) * GoalAxisLength,
                     axis.color, Depth);
    }
}

const char* DescribeRest(RetargetRunInfo::RestReason reason) noexcept {
    switch (reason) {
    case RetargetRunInfo::RestReason::PastLod:
        return "past its LOD limit";
    case RetargetRunInfo::RestReason::TurnedOff:
        return "turned off by a curve or game value";
    case RetargetRunInfo::RestReason::IkOff:
        return "IK is past the LOD limit of the node";
    }

    return "";
}

void AppendStep(uint32 step, uint32 goalStep, StringBuilderBase& out) noexcept {
    out.AppendFormat("\nStep {}", step);
    if (goalStep != RetargetRunInfo::NoGoalStep) {
        out.AppendFormat(", goal step {}", goalStep);
    }
}

// 글자를 놓을 자리다. 화면에 보이는 자세의 가장 높은 본 위다.
Vec3d PlaceAbove(const SkeletalMeshComponent& mesh) noexcept {
    const Transform3d toWorld = PlaceOf(mesh);
    const SkeletalMeshPoseView pose = mesh.PoseView();
    Vec3d place = toWorld.translation;
    const auto raise = [&](usize bone) noexcept {
        const Vec3d at = toWorld.TransformPoint(Vec3d(pose.component[bone].translation));
        place.z = math::Max(place.z, at.z);
    };
    if (pose.evaluated.IsEmpty()) {
        for (usize bone = 0; bone < pose.component.Size(); ++bone) {
            raise(bone);
        }
    } else {
        for (const uint16 bone : pose.evaluated) {
            raise(bone);
        }
    }

    place.z += TextLift;
    return place;
}

} // namespace pose_retarget_debug

PoseRetargetDebugSubsystem::PoseRetargetDebugSubsystem(Allocator& allocator) noexcept
    : components_(allocator), meshes_(allocator), info_(allocator) {
}

WorldSubsystemType PoseRetargetDebugSubsystem::Type() noexcept {
    static const SubsystemKey displays[] = {SubsystemKeyOf<LineBatchSubsystem>(),
                                            SubsystemKeyOf<DebugTextSubsystem>()};
    WorldSubsystemType type;
    type.key = SubsystemKeyOf<PoseRetargetDebugSubsystem>();
    type.name = "PoseRetargetDebug";
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
        auto created = UniquePtr<PoseRetargetDebugSubsystem>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<WorldSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<WorldSubsystem>>::Success(
            UniquePtr<WorldSubsystem>(Move(created.Value())));
    };
    type.optionalDependencies = Span<const SubsystemKey>(displays);
    type.shouldCreate = &pose_retarget_debug::WantsDebug;
    return type;
}

void PoseRetargetDebugSubsystem::PostInitialize(World& world) noexcept {
    world_ = &world;
    Result<void> added = Result<void>::Success();
    if (auto* const lines = world.GetSubsystem<LineBatchSubsystem>()) {
        added = lines->AddSource(*this);
    }

    if (auto* const texts = world.GetSubsystem<DebugTextSubsystem>(); texts != nullptr && added) {
        added = texts->AddSource(*this);
    }

    if (!added) {
        Log::Warning(LogPoseRetargetAnimation, "Pose retargets will not be drawn: {Error}",
                     ErrorCodeName(added.Error()));
    }
}

void PoseRetargetDebugSubsystem::PreDeinitialize(World& world) noexcept {
    if (auto* const texts = world.GetSubsystem<DebugTextSubsystem>()) {
        (void)texts->RemoveSource(*this);
    }

    if (auto* const lines = world.GetSubsystem<LineBatchSubsystem>()) {
        (void)lines->RemoveSource(*this);
    }

    components_.Clear();
    world_ = nullptr;
}

void PoseRetargetDebugSubsystem::Add(ObjectHandle component) noexcept {
    if (auto added = components_.TryPushBack(component); !added) {
        Log::Warning(LogPoseRetargetAnimation,
                     "Pose retarget component #{Component} will not be drawn: {Error}",
                     component.slot, ErrorCodeName(added.Error()));
    }
}

void PoseRetargetDebugSubsystem::Remove(ObjectHandle component) noexcept {
    for (usize index = 0; index < components_.Size(); ++index) {
        if (components_[index] == component) {
            (void)components_.TryRemoveAtSwap(index);
            return;
        }
    }
}

template <class Function>
void PoseRetargetDebugSubsystem::ForEachShownMesh(Function&& function) noexcept {
    if (world_ == nullptr) {
        return;
    }

    meshes_.Clear();
    if (DrawsAllPoseRetargets()) {
        world_->ForEachActorWithPreviews(
            [&](ObjectHandle actor) noexcept { AddMeshes(actor, nullptr); });
    } else {
        for (const ObjectHandle component : components_) {
            (void)world_->With<PoseRetargetComponent>(
                component, [&](const PoseRetargetComponent& giver) noexcept {
                    if (giver.drawsRetarget) {
                        AddMeshes(giver.GetOwner(), &giver);
                    }
                });
        }
    }

    for (const ObjectHandle mesh : meshes_) {
        (void)world_->With<SkeletalMeshComponent>(
            mesh, [&](const SkeletalMeshComponent& shown) noexcept { function(shown); });
    }
}

void PoseRetargetDebugSubsystem::AddMeshes(ObjectHandle actor,
                                           const PoseRetargetComponent* giver) noexcept {
    (void)world_->With<Actor>(actor, [&](const Actor& owner) noexcept {
        for (const ObjectHandle component : owner.Components()) {
            bool isShown = false;
            (void)world_->With<SkeletalMeshComponent>(
                component, [&](const SkeletalMeshComponent& mesh) noexcept {
                    isShown = giver == nullptr || giver->GivesTo(mesh);
                });
            // 컴포넌트 둘이 한 메시를 그리려 할 수 있다. 모두 그릴 때는 메시마다 한 번만 온다.
            for (usize index = 0; isShown && giver != nullptr && index < meshes_.Size(); ++index) {
                isShown = meshes_[index] != component;
            }

            if (isShown) {
                (void)meshes_.TryPushBack(component);
            }
        }
    });
}

void PoseRetargetDebugSubsystem::DrawDebug(const DebugDrawView&, LineBatcher& out) noexcept {
    ForEachShownMesh([&](const SkeletalMeshComponent& mesh) noexcept {
        pose_retarget_debug::ForEachNode(
            mesh, [&](const PoseRetargetDebugView& node) noexcept { DrawNode(mesh, node, out); });
    });
}

void PoseRetargetDebugSubsystem::DrawNode(const SkeletalMeshComponent& mesh,
                                          const PoseRetargetDebugView& node,
                                          LineBatcher& out) noexcept {
    using namespace pose_retarget_debug;
    if (node.restReason != nullptr || !node.runner->Describe(info_) || !info_.hasRun) {
        return;
    }

    const Transform3d toWorld = PlaceOf(mesh);
    const RetargetBinding& binding = *node.runner->Binding();
    const Span<const Transform3d> source = node.runner->SourcePose();
    DrawBones(
        binding.Source().Hierarchy(), toWorld, SourceColor, [](uint32) noexcept { return true; },
        [&](uint32 bone) noexcept { return source[bone].translation; }, out);
    const IkPose& target = node.runner->TargetPose();
    DrawBones(
        binding.Target().Hierarchy(), toWorld, TargetColor,
        [&](uint32 bone) noexcept { return target.IsEvaluated(bone); },
        [&](uint32 bone) noexcept { return target.Component(bone).translation; }, out);
    for (const RetargetRunInfo::Goal& goal : info_.goals) {
        if (goal.position.IsFinite()) {
            DrawGoal(goal, toWorld, out);
        }
    }
}

void PoseRetargetDebugSubsystem::DrawDebugText(const DebugDrawView&, DebugTextBatch& out) noexcept {
    ForEachShownMesh([&](const SkeletalMeshComponent& mesh) noexcept {
        // 노드가 여럿이면 한 글에 이어 적는다.
        StringBuilder<pose_retarget_debug::TextBytes> text(meshes_.GetAllocator());
        pose_retarget_debug::ForEachNode(mesh, [&](const PoseRetargetDebugView& node) noexcept {
            AppendNode(node, text);
            DrawNames(mesh, node, out);
        });
        if (!text.View().IsEmpty()) {
            out.AddLabel(pose_retarget_debug::PlaceAbove(mesh), text.View(), Color::White(),
                         DebugTextAnchor::BottomCenter);
        }
    });
}

void PoseRetargetDebugSubsystem::DrawNames(const SkeletalMeshComponent& mesh,
                                           const PoseRetargetDebugView& node,
                                           DebugTextBatch& out) noexcept {
    // AppendNode가 info_를 채웠다.
    if (node.restReason != nullptr || !info_.hasRun) {
        return;
    }

    const Transform3d toWorld = pose_retarget_debug::PlaceOf(mesh);
    const auto addName = [&](const Vec3d& place, Name name, Color color) noexcept {
        char buffer[pose_retarget_debug::NameBytes];
        FixedStringBuilder label(buffer);
        AppendNameText(*world_, name, label);
        out.AddLabel(toWorld.TransformPoint(place), label.View(), color);
    };
    const RetargetBinding& binding = *node.runner->Binding();
    const IkPose& target = node.runner->TargetPose();
    for (const RetargetChainPair& pair : binding.ChainPairs()) {
        const RetargetChain& chain = binding.Target().Chains()[pair.target];
        const uint32 middle = chain.Bones()[chain.Bones().Size() / 2];
        if (target.IsEvaluated(middle)) {
            addName(target.Component(middle).translation, chain.ChainName(), Color::White());
        }
    }

    for (const RetargetRunInfo::Goal& goal : info_.goals) {
        if (goal.position.IsFinite()) {
            addName(goal.position, goal.name, pose_retarget_debug::ColorOf(goal));
        }
    }
}

void PoseRetargetDebugSubsystem::AppendNode(const PoseRetargetDebugView& node,
                                            StringBuilderBase& out) noexcept {
    if (!out.View().IsEmpty()) {
        out.Append("\n");
    }

    out.Append(node.retarget != nullptr ? node.retarget->name.View() : StringView("Pose Retarget"));
    const Span<const Name> profiles =
        node.retarget != nullptr ? node.retarget->profiles.View() : Span<const Name>();
    for (usize index = 0; index < profiles.Size(); ++index) {
        out.Append(index == 0 ? " with " : ", ");
        AppendNameText(*world_, profiles[index], out);
    }

    if (node.restReason != nullptr) {
        out.AppendFormat("\nNot running: {}", node.restReason);
        return;
    }

    if (node.runner->Describe(info_) && info_.hasRun) {
        AppendRun(node, out);
    }
}

void PoseRetargetDebugSubsystem::AppendRun(const PoseRetargetDebugView& node,
                                           StringBuilderBase& out) const noexcept {
    using namespace pose_retarget_debug;
    if (info_.result.missingCurve != Name{}) {
        out.Append("\nMissing curve: ");
        AppendNameText(*world_, info_.result.missingCurve, out);
    }

    if (info_.result.missingGameValue != Name{}) {
        out.Append("\nMissing game value: ");
        AppendNameText(*world_, info_.result.missingGameValue, out);
    }

    if (info_.result.rejectedStep != RetargetResult::None) {
        AppendStep(info_.result.rejectedStep, RetargetRunInfo::NoGoalStep, out);
        out.Append(" gives a pose that is not finite");
    }

    for (const RetargetRunInfo::RestingStep& resting : info_.resting) {
        AppendStep(resting.step, resting.goalStep, out);
        out.AppendFormat(" rests: {}", DescribeRest(resting.reason));
    }

    for (const RetargetBindIssue& issue : node.runner->Binding()->Issues()) {
        // 솔버 하나만 쉬는 것과 step이 아닌 것은 연결할 때 로그에 적었다.
        if (!issue.isResting || issue.step == RetargetBindIssue::NoStep ||
            issue.ikSolver != RetargetBindIssue::NoStep) {
            continue;
        }

        AppendStep(issue.step, issue.goalStep, out);
        out.AppendFormat(" rests: {}", DescribeRetargetBindIssue(issue.kind));
        if (issue.name != Name{}) {
            out.Append(" (");
            AppendNameText(*world_, issue.name, out);
            out.Append(")");
        }
    }
}

} // namespace rocks
