#include "ControlRigDebugSubsystem.h"

#include "ControlRigAnimationLog.h"
#include "ControlRigAnimationSettings.h"
#include "ControlRigDebugRecorder.h"
#include "ControlRigDebugView.h"
#include "ControlRigDriverSubsystem.h"

#include <Base/Compiler.h>
#include <ControlRig/ControlRigData.h>
#include <ControlRigAnimation/ControlRigComponent.generated.h>
#include <ControlRigAnimation/ControlRigComponent.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Debug/DebugTextBatch.h>
#include <World/Debug/DebugTextSubsystem.h>
#include <World/Debug/LineBatchSubsystem.h>
#include <World/Debug/LineBatcher.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkeletalMeshGraphRole.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::ControlRigDebugView)

namespace rocks {

namespace control_rig_debug {

// 머리 위에서 글자까지의 높이다(cm).
constexpr double TextLift = 20.0;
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
        mesh.ForEachAnimationDebugView<ControlRigDebugView>(role, function);
    }
}

Transform3d PlaceOf(const SceneComponent& scene) noexcept {
    return scene.WorldTransformOrComponents().ToTransform3d();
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

} // namespace control_rig_debug

WorldSubsystemType ControlRigDebugSubsystem::Type() noexcept {
    static const SubsystemKey displays[] = {SubsystemKeyOf<LineBatchSubsystem>(),
                                            SubsystemKeyOf<DebugTextSubsystem>()};
    WorldSubsystemType type;
    type.key = SubsystemKeyOf<ControlRigDebugSubsystem>();
    type.name = "ControlRigDebug";
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
        auto created = UniquePtr<ControlRigDebugSubsystem>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<WorldSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<WorldSubsystem>>::Success(
            UniquePtr<WorldSubsystem>(Move(created.Value())));
    };
    type.optionalDependencies = Span<const SubsystemKey>(displays);
    type.shouldCreate = &control_rig_debug::WantsDebug;
    return type;
}

void ControlRigDebugSubsystem::PostInitialize(World& world) noexcept {
    world_ = &world;
    Result<void> added = Result<void>::Success();
    if (auto* const lines = world.GetSubsystem<LineBatchSubsystem>()) {
        added = lines->AddSource(*this);
    }

    if (auto* const texts = world.GetSubsystem<DebugTextSubsystem>(); texts != nullptr && added) {
        added = texts->AddSource(*this);
    }

    if (!added) {
        Log::Warning(LogControlRigAnimation, "Control rigs will not be drawn: {Error}",
                     ErrorCodeName(added.Error()));
    }
}

void ControlRigDebugSubsystem::PreDeinitialize(World& world) noexcept {
    if (auto* const texts = world.GetSubsystem<DebugTextSubsystem>()) {
        (void)texts->RemoveSource(*this);
    }

    if (auto* const lines = world.GetSubsystem<LineBatchSubsystem>()) {
        (void)lines->RemoveSource(*this);
    }

    world_ = nullptr;
}

template <class Function>
void ControlRigDebugSubsystem::ForEachShownMesh(Function&& function) noexcept {
    if (world_ == nullptr || !DrawsControlRigs()) {
        return;
    }

    world_->ForEachActorWithPreviews([&](ObjectHandle actor) noexcept {
        (void)world_->With<Actor>(actor, [&](const Actor& owner) noexcept {
            for (const ObjectHandle component : owner.Components()) {
                (void)world_->With<SkeletalMeshComponent>(
                    component, [&](const SkeletalMeshComponent& mesh) noexcept { function(mesh); });
            }
        });
    });
}

template <class Function>
void ControlRigDebugSubsystem::ForEachRig(Function&& function) noexcept {
    auto* const rigs =
        world_ != nullptr ? world_->GetSubsystem<ControlRigDriverSubsystem>() : nullptr;
    if (rigs == nullptr) {
        return;
    }

    for (const ObjectHandle rig : rigs->Rigs()) {
        (void)world_->With<ControlRigComponent>(
            rig, [&](const ControlRigComponent& component) noexcept { function(component); });
    }
}

void ControlRigDebugSubsystem::DrawDebug(const DebugDrawView&, LineBatcher& out) noexcept {
    ForEachShownMesh([&](const SkeletalMeshComponent& mesh) noexcept {
        control_rig_debug::ForEachNode(mesh, [&](const ControlRigDebugView& node) noexcept {
            DrawShapes(control_rig_debug::PlaceOf(mesh), *node.recorder, out);
        });
    });
    ForEachRig([&](const ControlRigComponent& rig) noexcept {
        if (const ControlRigDebugRecorder* const recorder = rig.ShownDebug()) {
            DrawShapes(control_rig_debug::PlaceOf(rig), *recorder, out);
        }
    });
}

void ControlRigDebugSubsystem::DrawShapes(const Transform3d& toWorld,
                                          const ControlRigDebugRecorder& recorder,
                                          LineBatcher& out) noexcept {
    for (const ControlRigDebugRecorder::Shape& shape : recorder.Shapes()) {
        const Span<const Vec3d> points = recorder.PointsOf(shape);
        if (!shape.isLines) {
            for (const Vec3d& point : points) {
                out.DrawPoint(toWorld.TransformPoint(point), shape.color, shape.size,
                              control_rig_debug::Depth);
            }

            continue;
        }

        for (usize index = 0; index + 1 < points.Size(); index += 2) {
            out.DrawLine(toWorld.TransformPoint(points[index]),
                         toWorld.TransformPoint(points[index + 1]), shape.color,
                         control_rig_debug::Depth, shape.size);
        }
    }
}

void ControlRigDebugSubsystem::DrawDebugText(const DebugDrawView&, DebugTextBatch& out) noexcept {
    ForEachShownMesh([&](const SkeletalMeshComponent& mesh) noexcept {
        // 노드가 여럿이면 한 글에 이어 적는다.
        StringBuilder<control_rig_debug::TextBytes> text(*allocator_);
        control_rig_debug::ForEachNode(
            mesh, [&](const ControlRigDebugView& node) noexcept { AppendNode(node, text); });
        if (!text.View().IsEmpty()) {
            out.AddLabel(control_rig_debug::PlaceAbove(mesh), text.View(), Color::White(),
                         DebugTextAnchor::BottomCenter);
        }
    });
    ForEachRig([&](const ControlRigComponent& rig) noexcept {
        StringBuilder<control_rig_debug::TextBytes> text(*allocator_);
        rig.DescribeDebug(text);
        if (!text.View().IsEmpty()) {
            const Vec3d place = control_rig_debug::PlaceOf(rig).translation;
            out.AddLabel(place + Vec3d(0.0, 0.0, control_rig_debug::TextLift), text.View(),
                         Color::White(), DebugTextAnchor::BottomCenter);
        }
    });
}

void ControlRigDebugSubsystem::AppendNode(const ControlRigDebugView& node,
                                          StringBuilderBase& out) noexcept {
    if (!out.View().IsEmpty()) {
        out.Append("\n");
    }

    out.Append("Control Rig");
    if (node.rig != nullptr) {
        out.AppendFormat(" {}", node.rig->asset);
    }

    if (node.restReason != nullptr) {
        out.AppendFormat(": input passed through, {}", node.restReason);
    } else {
        out.AppendFormat(": {} bones changed", node.changedBoneCount);
        if (node.failureCount > 0) {
            out.AppendFormat(", {} node errors", node.failureCount);
        }
    }

    for (const ControlRigDebugRecorder::Text& text : node.recorder->Texts()) {
        out.AppendFormat("\n{}", node.recorder->TextOf(text));
    }
}

} // namespace rocks
