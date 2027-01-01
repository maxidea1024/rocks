// 식생을 놓을 면 찾기(Docs/Design/Foliage 9.5절). UE의 규칙은 InstancedFoliage.cpp의
// FoliageTrace와 FoliageEdMode.cpp의 FFoliagePaintingGeometryFilter에 있다.
#include <FoliageTools/Surface/FoliageSurfaceTracer.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FoliagePlantMatch.h"

#include <AssetRuntime/AssetManager.h>
#include <Collision/CollisionProfileTable.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <Foliage/Display/FoliageInstancedStaticMeshComponent.generated.h>
#include <Foliage/Display/FoliageInstancedStaticMeshComponent.h>
#include <Foliage/Display/FoliageWorldSubsystem.h>
#include <Foliage/FoliageAllocator.h>
#include <Material/MaterialSurfaceSidesResolution.h>
#include <Object/ObjectRegistry.h>
#include <ProceduralMesh/RuntimeCollisionMeshComponent.generated.h>
#include <ProceduralMesh/RuntimeCollisionMeshComponent.h>
#include <Terrain/Components/TerrainCollisionComponent.generated.h>
#include <Terrain/Components/TerrainCollisionComponent.h>
#include <Terrain/Grass/GrassInstancedStaticMeshComponent.generated.h>
#include <Terrain/Grass/GrassInstancedStaticMeshComponent.h>
#include <Terrain/Polyte/TerrainPolyteComponent.generated.h>
#include <Terrain/Polyte/TerrainPolyteComponent.h>
#include <World/Component.generated.h>
#include <World/Component.h>
#include <World/Materials/RenderMaterialScene.h>
#include <World/Physics/WorldCollision.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/Volume.generated.h>
#include <World/Volume.h>
#include <World/World.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/MeshComponent.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

namespace rocks {

namespace {

// 이보다 큰 좌표는 난수를 고를 때 반올림하지 않고 자른다(cm).
constexpr double FoliageSeedLimit = 9.0e15;

template <class T>
bool IsFoliageObject(World& world, ObjectHandle object) noexcept {
    return world.With<T>(object, [](T&) noexcept {}).IsOk();
}

FoliageSurfaceKind FoliageKindOf(World& world, ObjectHandle component) noexcept {
    if (IsFoliageObject<FoliageInstancedStaticMeshComponent>(world, component)) {
        return FoliageSurfaceKind::Foliage;
    }

    if (IsFoliageObject<TerrainCollisionComponent>(world, component)) {
        return FoliageSurfaceKind::Terrain;
    }

    // 지형이 만든 메시는 지형의 충돌이 대신한다.
    if (IsFoliageObject<GrassInstancedStaticMeshComponent>(world, component) ||
        IsFoliageObject<TerrainPolyteComponent>(world, component)) {
        return FoliageSurfaceKind::Other;
    }

    return IsFoliageObject<StaticMeshComponent>(world, component) ||
                   IsFoliageObject<RuntimeCollisionMeshComponent>(world, component)
               ? FoliageSurfaceKind::Mesh
               : FoliageSurfaceKind::Other;
}

// 0번 머티리얼이 Opaque도 Masked도 아닌지다. 아직 읽지 않은 머티리얼은 화면에도 기본 머티리얼로
// 보이므로 불투명으로 본다.
bool IsFoliageSurfaceTranslucent(World& world, ObjectHandle component) noexcept {
    auto slot = world.With<MeshComponent>(
        component, [](const MeshComponent& mesh) noexcept { return mesh.RenderMaterial(0); });
    if (!slot || slot.Value().IsNull()) {
        return false;
    }

    AssetId material = slot.Value().asset;
    if (slot.Value().IsRuntime()) {
        const RenderMaterialScene* scene = world.GetRenderMaterialScene();
        material =
            scene != nullptr ? scene->RuntimeMaterialParent(slot.Value().runtime) : AssetId{};
    }

    ComponentAssetLoader* loader = world.GetSubsystem<ComponentAssetLoader>();
    AssetManager* manager = loader != nullptr ? loader->Manager() : nullptr;
    if (manager == nullptr || material.IsNull()) {
        return false;
    }

    auto lease = manager->AcquireResidentLease(material);
    if (!lease) {
        return false;
    }

    bool translucent = false;
    (void)manager->With(lease.Value(), [&](ObjectHandle object) noexcept {
        ObjectRegistry& registry = manager->Registry();
        auto sides = ResolveMaterialSurfaceSides(registry, registry.OwnerAccess(), object);
        translucent = sides && sides.Value().blendMode != BlendMode::Opaque &&
                      sides.Value().blendMode != BlendMode::Masked;
    });
    return translucent;
}

// 식생으로 놓은 Actor인지다.
bool IsFoliageActor(World& world, ObjectHandle actor) noexcept {
    const auto* foliage = world.GetSubsystem<FoliageWorldSubsystem>();
    return foliage != nullptr && foliage->FindActorInstance(actor).HasValue();
}

bool IsFoliageObjectSaved(World& world, ObjectHandle object) noexcept {
    auto origin = world.Objects().GetOrigin(world.Access(), object);
    return origin && origin.Value() != ObjectOrigin::Runtime;
}

bool PassesFoliageFilter(const FoliageSurfaceFilter& filter, FoliageSurfaceKind kind,
                         bool translucent) noexcept {
    switch (kind) {
    case FoliageSurfaceKind::Foliage:
        return filter.foliage && (filter.translucent || !translucent);
    case FoliageSurfaceKind::Terrain:
        return filter.terrain;
    case FoliageSurfaceKind::Mesh:
        return filter.staticMeshes && (filter.translucent || !translucent);
    case FoliageSurfaceKind::Other:
        break;
    }

    return false;
}

uint64 FoliageSeedPart(double value) noexcept {
    const double rounded = math::Floor(value + 0.5);
    return static_cast<uint64>(
        static_cast<int64>(math::Clamp(rounded, -FoliageSeedLimit, FoliageSeedLimit)));
}

// 한 컴포넌트의 면만 받는다.
class SingleComponentVisitor final : public FoliageSurfaceVisitor {
public:
    explicit SingleComponentVisitor(ObjectHandle component) noexcept : component_(component) {
    }

    FoliageSurfaceVerdict Visit(const FoliageSurfaceHit& hit) noexcept override {
        return hit.surface.component == component_ ? FoliageSurfaceVerdict::Accept
                                                   : FoliageSurfaceVerdict::Skip;
    }

private:
    ObjectHandle component_;
};

} // namespace

FoliageSurfaceTracer::FoliageSurfaceTracer(World& world) noexcept
    : world_(&world), hits_(FoliageAllocator()), surfaces_(FoliageAllocator()) {
}

Result<Optional<FoliageSurfaceHit>>
FoliageSurfaceTracer::Trace(const FoliageSurfaceQuery& query,
                            FoliageSurfaceVisitor* visitor) noexcept {
    using Out = Result<Optional<FoliageSurfaceHit>>;
    QueryParams params;
    params.traceComplex = true;
    params.ignoreActors = query.ignoredActors;
    const QueryFilter bodies =
        QueryFilter::ByObjectTypes(CollisionObjectTypeBit(CollisionChannel::WorldStatic));
    Vec3d start = query.segment.start;
    const Vec3d end = query.segment.end;
    auto traced = Result<bool>::Success(false);
    if (query.radius > 0.0) {
        // 시작부터 겹치면 닿은 자리가 볼륨의 꼭대기가 된다. 반지름만큼 물러나 시작한다.
        const double length = (end - start).Length();
        if (length > 0.0) {
            start = start - (end - start) * (query.radius / length);
        }

        traced = ShapeTraceAll(*world_, start, end, Quatd::Identity(),
                               CollisionShape::Sphere(query.radius), bodies, params, hits_);
    } else {
        traced = LineTraceAll(*world_, start, end, bodies, params, hits_);
    }

    if (!traced) {
        return Out::Failure(traced.Error());
    }

    const auto* foliage = world_->GetSubsystem<FoliageWorldSubsystem>();
    for (const HitResult& found : hits_) {
        FoliageSurfaceHit hit;
        hit.surface.component = found.component;
        hit.surface.item = found.item;
        if (!query.self.cell.IsNull() || query.ignoredPlants != nullptr) {
            const Optional<FoliageInstanceKey> plant = FoliagePlantAt(foliage, hit.surface);
            if (plant && (*plant == query.self || (query.ignoredPlants != nullptr &&
                                                   query.ignoredPlants->Contains(*plant)))) {
                continue;
            }
        }

        auto surface = SurfaceOf(found.component, found.actor);
        if (!surface) {
            return Out::Failure(surface.Error());
        }

        if (surface.Value().rejected ||
            (query.filter != nullptr && !PassesFoliageFilter(*query.filter, surface.Value().kind,
                                                             surface.Value().translucent))) {
            continue;
        }

        hit.position = found.impactPoint;
        hit.normal = found.impactNormal;
        hit.actor = found.actor;
        hit.kind = surface.Value().kind;
        if (!FindBase(surface.Value(), hit)) {
            continue;
        }

        const FoliageSurfaceVerdict verdict =
            visitor != nullptr ? visitor->Visit(hit) : FoliageSurfaceVerdict::Accept;
        if (verdict == FoliageSurfaceVerdict::Accept) {
            return Out::Success(Optional<FoliageSurfaceHit>(hit));
        }

        if (verdict == FoliageSurfaceVerdict::Stop) {
            break;
        }
    }

    return Out::Success(NullOpt);
}

Result<FoliageSurfaceTracer::Surface>
FoliageSurfaceTracer::SurfaceOfBase(ObjectHandle component) noexcept {
    auto owner = world_->With<Component>(
        component, [](const Component& value) noexcept { return value.GetOwner(); });
    return SurfaceOf(component, owner ? owner.Value() : ObjectHandle{});
}

Result<FoliageSurfaceKind> FoliageSurfaceTracer::KindOf(ObjectHandle component) noexcept {
    auto surface = SurfaceOfBase(component);
    return surface ? Result<FoliageSurfaceKind>::Success(surface.Value().kind)
                   : Result<FoliageSurfaceKind>::Failure(surface.Error());
}

Result<bool> FoliageSurfaceTracer::Accepts(ObjectHandle component,
                                           const FoliageSurfaceFilter& filter) noexcept {
    auto surface = SurfaceOfBase(component);
    return surface ? Result<bool>::Success(PassesFoliageFilter(filter, surface.Value().kind,
                                                               surface.Value().translucent))
                   : Result<bool>::Failure(surface.Error());
}

Result<FoliageSurfaceHit> FoliageSurfaceTracer::Describe(const FoliageSurfaceItem& item) noexcept {
    using Out = Result<FoliageSurfaceHit>;
    auto surface = SurfaceOfBase(item.component);
    if (!surface) {
        return Out::Failure(surface.Error());
    }

    FoliageSurfaceHit hit;
    hit.surface = item;
    hit.kind = surface.Value().kind;
    auto owner = world_->With<Component>(
        item.component, [](const Component& value) noexcept { return value.GetOwner(); });
    hit.actor = owner ? owner.Value() : ObjectHandle{};
    (void)FindBase(surface.Value(), hit);
    return Out::Success(hit);
}

Result<Vec3d> FoliageSurfaceTracer::AverageNormal(const FoliageSurfaceQuery& query,
                                                  const FoliageSurfaceHit& hit,
                                                  const FoliageNormalSampling& sampling,
                                                  FoliageSurfaceVisitor* visitor) noexcept {
    using Out = Result<Vec3d>;
    // 자리를 1 cm로 반올림한 값이 seed다. 같은 자리를 다시 칠해도 법선이 떨리지 않는다.
    RandomStream random(
        HashCombine(FoliageSeedPart(hit.position.x), FoliageSeedPart(hit.position.y)));
    FoliageSurfaceQuery around = query;
    const Vec3d along = query.segment.end - query.segment.start;
    const double length = along.Length();
    const Vec3d reach = length > 0.0 ? along * (sampling.extension / length) : Vec3d::Zero();
    SingleComponentVisitor sameComponent(hit.surface.component);
    Vec3d sum = hit.normal;
    for (int32 index = 0; index < sampling.sampleCount; ++index) {
        const double angle = random.NextDouble01() * math::TwoPi<double>;
        const double distance = math::Sqrt(random.NextDouble01()) * sampling.radius;
        const Vec3d offset(distance * math::Cos(angle), distance * math::Sin(angle), 0.0);
        around.segment.start = query.segment.start + offset - reach;
        around.segment.end = query.segment.end + offset + reach;
        auto found = Trace(around, sampling.singleComponent ? &sameComponent : visitor);
        if (!found) {
            return Out::Failure(found.Error());
        }

        if (found.Value()) {
            sum = sum + found.Value()->normal;
        }
    }

    // 서로 반대인 법선은 방향이 남지 않는다. 처음 것을 쓴다.
    const double size = sum.Length();
    return Out::Success(size > math::KindaSmallNumber<double> ? sum * (1.0 / size) : hit.normal);
}

Result<FoliageSurfaceTracer::Surface> FoliageSurfaceTracer::SurfaceOf(ObjectHandle component,
                                                                      ObjectHandle actor) noexcept {
    using Out = Result<Surface>;
    if (const Surface* known = surfaces_.Find(component)) {
        return Out::Success(*known);
    }

    const Surface surface = Classify(component, actor);
    if (auto added = surfaces_.Insert(component, surface); !added) {
        return Out::Failure(added.Error());
    }

    return Out::Success(surface);
}

FoliageSurfaceTracer::Surface FoliageSurfaceTracer::Classify(ObjectHandle component,
                                                             ObjectHandle actor) noexcept {
    World& world = *world_;
    Surface surface;
    auto blocks = world.With<PrimitiveComponent>(
        component, [&surface](const PrimitiveComponent& primitive) noexcept {
            surface.worldTransform = primitive.WorldTransformOrComponents();
            auto collision = primitive.TryResolveCollision();
            return collision && CollisionEnabledHasQuery(collision.Value().collisionEnabled) &&
                   collision.Value().responses.Get(CollisionChannel::WorldStatic) ==
                       CollisionResponse::Block;
        });
    // 미리보기 Actor는 저장되지 않아 바닥이 될 수 없다. 획이 놓은 액터 식생도 끝날 때까지 이것이다.
    surface.rejected = !blocks || !blocks.Value() || IsFoliageObject<Volume>(world, actor) ||
                       world.IsActorTemporarilyHiddenInEditor(actor) ||
                       world.IsEditorPreviewActor(actor);
    surface.kind = IsFoliageActor(world, actor) ? FoliageSurfaceKind::Foliage
                                                : FoliageKindOf(world, component);
    surface.translucent =
        (surface.kind == FoliageSurfaceKind::Mesh || surface.kind == FoliageSurfaceKind::Foliage) &&
        IsFoliageSurfaceTranslucent(world, component);
    // 저장하지 않는 것을 바닥으로 적으면 다음에 열 때 찾을 수 없다.
    surface.saved = !world.IsTransientActor(actor) && !world.IsEditorPreviewActor(actor) &&
                    IsFoliageObjectSaved(world, actor) && IsFoliageObjectSaved(world, component);
    return surface;
}

bool FoliageSurfaceTracer::FindBase(const Surface& surface, FoliageSurfaceHit& hit) noexcept {
    World& world = *world_;
    if (surface.kind != FoliageSurfaceKind::Foliage) {
        if (surface.saved) {
            hit.base.component = hit.surface.component;
            hit.base.worldTransform = surface.worldTransform;
        }

        return true;
    }

    // 식생의 인스턴스 컴포넌트는 저장되지 않는다. 그 식생의 바닥을 물려받는다.
    const FoliageWorldSubsystem* foliage = world.GetSubsystem<FoliageWorldSubsystem>();
    const Optional<FoliageInstancePlace> place =
        foliage != nullptr ? foliage->FindInstance(hit.surface.component, hit.surface.item)
                           : NullOpt;
    if (!place) {
        return false;
    }

    EntityRef entity(FoliageAllocator());
    auto level = ObjectHandle{};
    auto copied = world.With<FoliageCellComponent>(
        place->cell, [&](const FoliageCellComponent& cell) noexcept -> Result<void> {
            using Copied = Result<void>;
            if (place->block >= cell.Blocks().Size() ||
                place->index >= cell.Blocks()[place->block].instances.Size()) {
                return Copied::Failure(ErrorCode::NotFound);
            }

            const uint32 number = cell.Blocks()[place->block].instances[place->index].base;
            if (number >= cell.Bases().Size()) {
                return Copied::Failure(ErrorCode::NotFound);
            }

            const FoliageBaseRef& base = cell.Bases()[number];
            auto ref = base.component.ToRef(FoliageAllocator());
            if (!ref) {
                return Copied::Failure(ref.Error());
            }

            auto owner = world.GetActorLevel(cell.GetOwner());
            if (!owner) {
                return Copied::Failure(owner.Error());
            }

            entity = Move(ref.Value());
            level = owner.Value();
            hit.base.worldTransform = base.worldTransform;
            return Copied::Success();
        });
    if (!copied) {
        return false;
    }

    hit.base.component = world.Resolve(entity, level);
    return !hit.base.component.IsNull();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
