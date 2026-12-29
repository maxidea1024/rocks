// 지형 패치의 기반(Docs/Design/Terrain 15.4절 — UE LandscapePatchComponent.cpp).
#include <Base/Compiler.h>
#include <ContentHashing/DeriveGuid.h>
#include <Core/Containers/Span.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Object/ObjectRegistry.h>
#include <Terrain/Patches/TerrainPatchComponent.generated.h>
#include <Terrain/Patches/TerrainPatchComponent.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <World/Actor.generated.h>
#include <World/World.h>

#include "../TerrainDuplicateLayer.h"

namespace rocks {

namespace {

constexpr StringView PatchKeyDomain = "rocks.terrain.patch";

} // namespace

TerrainPatchComponent::TerrainPatchComponent(Allocator& allocator) noexcept
    : SceneComponent(allocator), terrain_(allocator) {
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> TerrainPatchComponent::OnDuplicated(ActorDuplicateContext& context) noexcept {
    if (auto done = SceneComponent::OnDuplicated(context); !done) {
        return done;
    }

    // 아직 등록하지 않아 바뀐 것을 알릴 곳이 없다.
    return FollowDuplicatedTerrain(GetWorld(), context, GetOwner(), terrain_, editLayer_);
}
#endif

Result<void> TerrainPatchComponent::SetPatchEnabled(bool enabled) noexcept {
    return patchEnabled_ == enabled ? Result<void>::Success() : AssignPatchEnabled(enabled);
}

Result<void> TerrainPatchComponent::SetPriority(double priority) noexcept {
    if (!math::IsFinite(priority)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return priority_ == priority ? Result<void>::Success() : AssignPriority(priority);
}

Result<void> TerrainPatchComponent::SetPriorityInitialization(
    TerrainPatchPriorityInitialization value) noexcept {
    return priorityInitialization_ == value ? Result<void>::Success()
                                            : AssignPriorityInitialization(value);
}

Result<void> TerrainPatchComponent::SetTerrain(const EntityRef& terrain) noexcept {
    if (terrain_.entity == terrain.entity && terrain_.subPath.View() == terrain.subPath.View()) {
        return Result<void>::Success();
    }

    SoftEntityId value(TerrainAllocator());
    if (auto assigned = value.Assign(terrain); !assigned) {
        return assigned;
    }

    return AssignTerrain(value);
}

Result<void> TerrainPatchComponent::SetEditLayer(const Guid& layer) noexcept {
    return editLayer_ == layer ? Result<void>::Success() : AssignEditLayer(layer);
}

Result<void> TerrainPatchComponent::MarkPlaced() noexcept {
    return isPlaced_ ? Result<void>::Success() : AssignIsPlaced(true);
}

Result<Guid> TerrainPatchComponent::PatchKey() const noexcept {
    if (!HasWorld()) {
        return Result<Guid>::Failure(ErrorCode::InvalidArgument);
    }

    World& world = GetWorld();
    String name(TerrainAllocator());
    if (auto read = world.Objects().GetName(world.Access(), Handle(), name); !read) {
        return Result<Guid>::Failure(read.Error());
    }

    Guid entity;
    if (auto read = world.With<Actor>(
            GetOwner(), [&](Actor& actor) noexcept { entity = actor.GetEntityGuid(); });
        !read) {
        return Result<Guid>::Failure(read.Error());
    }

    const GuidByteArray actor = GuidBytes(entity);
    const StringView text = name.View();
    const Span<const uint8> parts[] = {
        actor.View(),
        Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount())};
    return Result<Guid>::Success(DeriveGuid(PatchKeyDomain, Span<const Span<const uint8>>(parts)));
}

Result<void> TerrainPatchComponent::OnRegister() noexcept {
    auto registered = SceneComponent::OnRegister();
#if ROCKS_WITH_EDITOR_DATA
    if (registered) {
        if (auto* subsystem = GetWorld().GetSubsystem<TerrainWorldSubsystem>()) {
            subsystem->RegisterPatch(*this);
        }
    }
#endif

    return registered;
}

void TerrainPatchComponent::OnUnregister() noexcept {
#if ROCKS_WITH_EDITOR_DATA
    if (HasWorld()) {
        if (auto* subsystem = GetWorld().GetSubsystem<TerrainWorldSubsystem>()) {
            subsystem->UnregisterPatch(*this);
        }
    }
#endif

    SceneComponent::OnUnregister();
}

void TerrainPatchComponent::OnTransformUpdated() noexcept {
    SceneComponent::OnTransformUpdated();
    OnPatchValueAssigned();
}

void TerrainPatchComponent::OnPatchValueAssigned() noexcept {
#if ROCKS_WITH_EDITOR_DATA
    if (HasWorld()) {
        if (auto* subsystem = GetWorld().GetSubsystem<TerrainWorldSubsystem>()) {
            subsystem->NotePatchChanged();
        }
    }
#endif
}

} // namespace rocks
