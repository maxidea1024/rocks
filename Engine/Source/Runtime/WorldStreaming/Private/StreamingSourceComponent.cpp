#include <Base/Compiler.h>
#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <Core/Move.h>
#include <Object/NameField.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Primitives/ShapeLineList.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/Streaming/StreamingSource.h>
#include <World/World.h>
#include <WorldStreaming/StreamingSourceComponent.generated.h>
#include <WorldStreaming/StreamingSourceComponent.h>
#include <WorldStreaming/StreamingVolume.h>
#include <WorldStreaming/WorldStreamingSubsystem.h>

// Actor에 붙이는 스트리밍 소스다(Docs/Design/WorldStreaming 2.6.4절).
namespace rocks {

namespace {

bool IsFiniteShape(const StreamingSourceShape& shape) noexcept {
    return math::IsFinite(shape.loadingRangeScale) && math::IsFinite(shape.radius) &&
           math::IsFinite(shape.sectorAngle) && shape.location.IsFinite() &&
           shape.rotation.IsFinite();
}

} // namespace

StreamingSourceComponent::StreamingSourceComponent(Allocator& allocator) noexcept
    : Component(allocator), targetGrids_(allocator), shapes_(allocator) {
}

void StreamingSourceComponent::SetStreamingSourceEnabled(bool enabled) noexcept {
    ChangeField(&StreamingSourceComponent::AssignStreamingSourceEnabled, enabled);
}

void StreamingSourceComponent::SetTargetState(StreamingSourceTargetState state) noexcept {
    ChangeField(&StreamingSourceComponent::AssignTargetState, state);
}

void StreamingSourceComponent::SetPriority(uint8 priority) noexcept {
    ChangeField(&StreamingSourceComponent::AssignPriority, priority);
}

void StreamingSourceComponent::SetTargetBehavior(StreamingSourceTargetBehavior behavior) noexcept {
    ChangeField(&StreamingSourceComponent::AssignTargetBehavior, behavior);
}

Result<void> StreamingSourceComponent::SetTargetGrids(Span<const Name> grids) noexcept {
    if (HasWorld()) {
        NamePool* const names = GetWorld().Objects().Names();
        for (const Name grid : grids) {
            if (auto valid = ValidateNameFieldToken(names, grid, targetGrids_.GetAllocator());
                !valid) {
                return valid;
            }
        }
    }

    Array<Name> copied(targetGrids_.GetAllocator());
    if (auto added = copied.TryAppend(grids); !added) {
        return added;
    }

    return AssignTargetGrids(copied);
}

Result<void> StreamingSourceComponent::SetShapes(Span<const StreamingSourceShape> shapes) noexcept {
    for (const StreamingSourceShape& shape : shapes) {
        if (!IsFiniteShape(shape)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    Array<StreamingSourceShape> copied(shapes_.GetAllocator());
    if (auto added = copied.TryAppend(shapes); !added) {
        return added;
    }

    return AssignShapes(copied);
}

Result<bool> StreamingSourceComponent::IsStreamingCompleted() const noexcept {
    const auto* const streaming =
        HasWorld() ? GetWorld().GetSubsystem<WorldStreamingSubsystem>() : nullptr;
    if (streaming == nullptr || !streamingSourceEnabled_) {
        return Result<bool>::Success(true);
    }

    Array<StreamingSource> sources(GetWorld().Objects().ObjectAllocator());
    if (auto added = AppendStreamingSources(sources); !added) {
        return Result<bool>::Failure(added.Error());
    }

    return streaming->IsStreamingCompleted(sources.View());
}

Result<void>
StreamingSourceComponent::AppendStreamingSources(Array<StreamingSource>& out) const noexcept {
    if (!streamingSourceEnabled_ || !HasWorld()) {
        return Result<void>::Success();
    }

    StreamingSource source(out.GetAllocator());
    if (auto placed = ReadPlacement(source.location, source.rotation); !placed) {
        return placed;
    }

    source.targetState = targetState_;
    source.priority = priority_;
    source.targetBehavior = targetBehavior_;
    if (auto copied = source.targetGrids.TryAppend(targetGrids_.View()); !copied) {
        return copied;
    }

    if (auto copied = source.shapes.TryAppend(shapes_.View()); !copied) {
        return copied;
    }

    return out.TryPushBack(Move(source)) ? Result<void>::Success()
                                         : Result<void>::Failure(ErrorCode::OutOfMemory);
}

Result<void> StreamingSourceComponent::ReadPlacement(Vec3d& location,
                                                     Quatd& rotation) const noexcept {
    World& world = GetWorld();
    ObjectHandle root;
    auto placed = world.With<Actor>(GetOwner(), [&](const Actor& actor) noexcept {
        location = actor.ActorLocation();
        root = actor.RootComponent();
    });
    if (!placed || root.IsNull()) {
        return placed;
    }

    return world.With<SceneComponent>(
        root, [&](const SceneComponent& scene) noexcept { rotation = scene.WorldQuaternion(); });
}

#if ROCKS_WITH_EDITOR_DATA
void StreamingSourceComponent::AppendEditorSelectionLines(ShapeLineList& lines) const noexcept {
    Vec3d location;
    Quatd rotation = Quatd::Identity();
    if (!HasWorld() || !ReadPlacement(location, rotation) || !location.IsFinite() ||
        !rotation.IsFinite()) {
        return;
    }

    // 실제 격자가 2D여도 3D로 그린다(UE bInProjectIn2D = false).
    const auto append = [&](const StreamingSourceShape& shape) noexcept {
        const auto volume =
            MakeStreamingVolume(location, rotation, false, shape, defaultVisualizerLoadingRange_);
        if (!volume) {
            return;
        }

        const StreamingVolume& value = volume.Value();
        const ShapeAxes axes =
            ShapeAxes::FromRotation(Rotator<double>::FromDirection(value.axis).ToQuaternion());
        if (value.angle >= 360.0) {
            lines.AddSphere(value.center, axes, value.radius, Color::White());
        } else {
            lines.AddCappedCone(value.center, axes, value.radius, value.angle * 0.5,
                                Color::White());
        }
    };

    if (shapes_.IsEmpty()) {
        append(StreamingSourceShape());
        return;
    }

    for (const StreamingSourceShape& shape : shapes_) {
        append(shape);
    }
}
#endif

Result<void> StreamingSourceComponent::OnRegister() noexcept {
    if (auto registered = Component::OnRegister(); !registered) {
        return registered;
    }

    return WorldSubsystemGameOnly(&GetWorld()) ? GetWorld().AddStreamingSourceProvider(*this)
                                               : Result<void>::Success();
}

void StreamingSourceComponent::OnUnregister() noexcept {
    if (WorldSubsystemGameOnly(&GetWorld())) {
        // 등록할 때 넣었으므로 목록에 있다. 소스를 모으는 중에는 객체를 끝내지 않는다.
        (void)GetWorld().RemoveStreamingSourceProvider(*this);
    }

    Component::OnUnregister();
}

} // namespace rocks
