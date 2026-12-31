#include <FoliageTools/Actors/FoliageActorProbe.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Math/BoxSphereBounds.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Foliage/FoliageAllocator.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

namespace rocks {

namespace {

// 밑동으로 보는 상자의 넓이를 원으로 바꾼다. UE도 상자의 대각선을 쓴다.
FoliageFootprint FoliageFootprintOf(const ComponentBounds& bounds) noexcept {
    FoliageFootprint footprint;
    footprint.center = Vec2d(bounds.origin.x, bounds.origin.y);
    footprint.radius = Vec3d(bounds.boxExtent.x, bounds.boxExtent.y, 0.0).Length();
    return footprint;
}

bool IsEditorOnlyFoliagePart(World& world, ObjectHandle component) noexcept {
    auto type = world.Objects().AcquireType(world.Access(), component);
    return !type || HasFlag(type.Value().Schema().flags, TypeFlags::EditorOnly);
}

// 미리보기 Actor는 뿌리가 원점에 있어, 컴포넌트의 월드 변환이 뿌리에 대한 변환이다. 그릴 것이
// 없으면 piece는 빈 채다. 미리보기 Actor는 편집기에서 숨겨 두므로 IsVisible()을 보지 않는다.
Result<void> ReadFoliageMesh(const StaticMeshComponent& component,
                             CapturedFoliagePiece& piece) noexcept {
    const Transform place = component.WorldTransformOrComponents();
    if (component.GetStaticMesh().IsNull() || component.IsHiddenInGame() ||
        !component.GetVisibleFlag() || !place.IsValid()) {
        return Result<void>::Success();
    }

    if (auto copied = piece.mesh.TryAssign(component.GetStaticMesh()); !copied) {
        return copied;
    }

    // 뒤쪽의 빈 칸은 메시의 재질과 같다.
    usize count = component.NumOverrideMaterials();
    while (count > 0 && component.OverrideMaterial(static_cast<int32>(count - 1))->IsNull()) {
        --count;
    }

    for (usize slot = 0; slot < count; ++slot) {
        SoftObjectRef<MaterialBase> material(FoliageAllocator());
        auto copied = material.TryAssign(*component.OverrideMaterial(static_cast<int32>(slot)));
        if (copied) {
            copied = piece.materials.TryPushBack(Move(material));
        }

        if (!copied) {
            return copied;
        }
    }

    return piece.transforms.TryPushBack(place);
}

// ReadFoliageMesh가 읽은 piece의 변환을 인스턴스마다의 것으로 바꾼다.
Result<void> ReadFoliageMeshInstances(const InstancedStaticMeshComponent& component,
                                      CapturedFoliagePiece& piece) noexcept {
    if (piece.mesh.IsNull()) {
        return Result<void>::Success();
    }

    piece.transforms.Clear();
    for (int32 index = 0; index < component.GetInstanceCount(); ++index) {
        auto place = component.GetInstanceTransform(index, true);
        if (!place) {
            return Result<void>::Failure(place.Error());
        }

        if (!place.Value().IsValid()) {
            continue;
        }

        if (auto pushed = piece.transforms.TryPushBack(place.Value()); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

bool HasSameFoliageMesh(const CapturedFoliagePiece& left,
                        const CapturedFoliagePiece& right) noexcept {
    if (left.mesh != right.mesh || left.materials.Size() != right.materials.Size()) {
        return false;
    }

    for (usize slot = 0; slot < left.materials.Size(); ++slot) {
        if (left.materials[slot] != right.materials[slot]) {
            return false;
        }
    }

    return true;
}

Result<void> MergeFoliagePiece(CapturedFoliagePiece&& piece,
                               Array<CapturedFoliagePiece>& pieces) noexcept {
    if (piece.transforms.IsEmpty()) {
        return Result<void>::Success();
    }

    for (CapturedFoliagePiece& kept : pieces) {
        if (HasSameFoliageMesh(kept, piece)) {
            return kept.transforms.TryAppend(piece.transforms.View());
        }
    }

    return pieces.TryPushBack(Move(piece));
}

} // namespace

FoliageActorProbe::FoliageActorProbe(World& world, ObjectHandle actor) noexcept
    : world_(&world), actor_(actor) {
}

FoliageActorProbe::FoliageActorProbe(FoliageActorProbe&& other) noexcept
    : world_(other.world_), actor_(other.actor_) {
    other.actor_ = ObjectHandle{};
}

FoliageActorProbe::~FoliageActorProbe() noexcept {
    if (!actor_.IsNull()) {
        // World가 먼저 지웠으면 이미 없다.
        (void)world_->DestroyActor(actor_);
    }
}

Result<FoliageActorProbe> FoliageActorProbe::Begin(World& world,
                                                   const ClassRef<Actor>& actorClass) noexcept {
    using Out = Result<FoliageActorProbe>;
    if (actorClass.IsNull()) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    SpawnParams params = SpawnParams::At(Transform{});
    params.replacesRootTransform = true;
    params.editorPreview = true;
    auto actor = world.SpawnActorDeferred(actorClass.Id(), params);
    if (!actor) {
        return Out::Failure(actor.Error());
    }

    FoliageActorProbe probe(world, actor.Value());
    // 한 프레임도 보이지 않게 끝내기 전에 숨긴다.
    auto hidden = world.With<Actor>(
        actor.Value(), [](Actor& value) noexcept { value.SetTemporarilyHiddenInEditor(true); });
    if (hidden) {
        hidden = world.FinishSpawning(actor.Value());
    }

    return hidden ? Out::Success(Move(probe)) : Out::Failure(hidden.Error());
}

// 뿌리에 붙지 않은 컴포넌트도 Actor와 함께 그려지므로 붙은 나무를 따라가지 않는다(UE
// GetComponents).
Result<Array<ObjectHandle>> FoliageActorProbe::CollectParts() const noexcept {
    using Out = Result<Array<ObjectHandle>>;
    Array<ObjectHandle> components(FoliageAllocator());
    auto copied = world_->With<Actor>(actor_, [&components](const Actor& value) noexcept {
        return components.TryAppend(value.Components());
    });
    if (!copied) {
        return Out::Failure(copied.Error());
    }

    Array<ObjectHandle> parts(FoliageAllocator());
    for (const ObjectHandle component : components) {
        auto added = world_->With<SceneComponent>(component, [&](const SceneComponent&) noexcept {
            return parts.TryPushBack(component);
        });
        if (!added && added.Error() != ErrorCode::TypeMismatch) {
            return Out::Failure(added.Error());
        }
    }

    return Out::Success(Move(parts));
}

Result<FoliageFitShape> FoliageActorProbe::Measure() const noexcept {
    using Out = Result<FoliageFitShape>;
    const ComponentAssetLoader* loader = world_->GetSubsystem<ComponentAssetLoader>();
    if (loader != nullptr && loader->HasPendingAssets()) {
        return Out::Failure(ErrorCode::NotReady);
    }

    auto parts = CollectParts();
    if (!parts) {
        return Out::Failure(parts.Error());
    }

    FoliageFitShape shape;
    bool isMeasured = false;
    for (const ObjectHandle part : parts.Value()) {
        if (IsEditorOnlyFoliagePart(*world_, part)) {
            continue;
        }

        auto read = world_->With<SceneComponent>(part, [&](const SceneComponent& value) noexcept {
            if (!value.IsHiddenInGame()) {
                shape.bounds = isMeasured ? UnionBoxSphereBounds(shape.bounds, value.Bounds())
                                          : value.Bounds();
                isMeasured = true;
            }
        });
        if (!read) {
            return Out::Failure(read.Error());
        }
    }

    shape.footprint = FoliageFootprintOf(shape.bounds);
    return Out::Success(shape);
}

Result<Array<CapturedFoliagePiece>> FoliageActorProbe::CapturePieces() const noexcept {
    using Out = Result<Array<CapturedFoliagePiece>>;
    auto parts = CollectParts();
    if (!parts) {
        return Out::Failure(parts.Error());
    }

    Array<CapturedFoliagePiece> pieces(FoliageAllocator());
    for (const ObjectHandle part : parts.Value()) {
        if (IsEditorOnlyFoliagePart(*world_, part)) {
            continue;
        }

        CapturedFoliagePiece piece;
        auto read = world_->With<StaticMeshComponent>(
            part, [&piece](const StaticMeshComponent& value) noexcept {
                return ReadFoliageMesh(value, piece);
            });
        if (read) {
            // 인스턴스 컴포넌트는 자신의 자리에 그리지 않는다.
            read = world_->With<InstancedStaticMeshComponent>(
                part, [&piece](const InstancedStaticMeshComponent& value) noexcept {
                    return ReadFoliageMeshInstances(value, piece);
                });
        }

        if (!read && read.Error() != ErrorCode::TypeMismatch) {
            return Out::Failure(read.Error());
        }

        if (auto merged = MergeFoliagePiece(Move(piece), pieces); !merged) {
            return Out::Failure(merged.Error());
        }
    }

    return Out::Success(Move(pieces));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
