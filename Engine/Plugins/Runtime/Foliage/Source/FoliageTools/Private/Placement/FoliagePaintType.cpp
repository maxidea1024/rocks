#include <FoliageTools/Placement/FoliagePaintType.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <AssetRuntime/AssetManager.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <World/Actor.generated.h>
#include <Core/Optional.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Foliage/FoliageAllocator.h>
#include <Foliage/FoliageTypeActor.h>
#include <Foliage/FoliageTypeStaticMesh.generated.h>
#include <Foliage/FoliageTypeStaticMesh.h>
#include <Mesh/StaticMesh/WithStaticMeshLodVertices.h>
#include <Object/ObjectRegistry.h>
#include <World/World.h>
#include <WorldIntegration/Components/StaticMeshLoadInfo.h>

namespace rocks {

namespace {

constexpr LogCategory LogFoliagePaint{"FoliagePaint"};

// 메시의 상자와 밑동을 읽는다.
Result<void> ReadFoliageShape(ObjectRegistry& registry, ObjectHandle mesh, const AssetId& type,
                              FoliageFitShape& out) noexcept {
    auto pointer = registry.Resolve<StaticMesh>(registry.OwnerAccess(), mesh);
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    {
        auto borrowed = pointer.Value().Get();
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        const StaticMeshRenderData& data = borrowed.Value()->renderData;
        out.bounds = StaticMeshComponentBounds(data.box, data.sphereRadius);
    }

    auto read = WithStaticMeshLodVertices(
        registry, mesh, 0, [&out](const StaticMeshLodVertices& vertices) noexcept -> Result<void> {
            out.footprint = MeasureFoliageFootprint(vertices);
            return Result<void>::Success();
        });
    if (read || (read.Error() != ErrorCode::Unsupported && read.Error() != ErrorCode::NotFound)) {
        return read;
    }

    Log::Warning(
        LogFoliagePaint,
        "The LOD 0 vertices of the mesh of foliage type {Type} are not in memory; the size "
        "of its base is taken from the bounds of the mesh",
        type);
    const Vec3d& center = out.bounds.origin;
    const Vec3d& half = out.bounds.boxExtent;
    out.footprint.center = Vec2d(center.x, center.y);
    out.footprint.radius = Vec3d(half.x, half.y, 0.0).Length();
    return Result<void>::Success();
}

} // namespace

FoliagePaintType::FoliagePaintType(FoliagePlacementRules&& rules) noexcept
    : type_(FoliageAllocator()), rules_(Move(rules)) {
}

Result<FoliagePaintType>
FoliagePaintType::CaptureWithoutShape(const SoftObjectRef<FoliageType>& type,
                                      const FoliageType& source) noexcept {
    using Out = Result<FoliagePaintType>;
    if (type.asset.IsNull()) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    auto rules = FoliagePlacementRules::Capture(source);
    if (!rules) {
        return Out::Failure(rules.Error());
    }

    FoliagePaintType made(Move(rules.Value()));
    if (auto copied = made.type_.TryAssign(type.asset, type.objectPath.View()); !copied) {
        return Out::Failure(copied.Error());
    }

    made.reapply_ = FoliageReapplyRules::Of(source);
    made.checksCollision_ = source.collisionWithWorld;
    made.averagesNormal_ = source.averageNormal;
    made.normalSampling_.sampleCount = source.averageNormalSampleCount;
    made.normalSampling_.singleComponent = source.averageNormalSingleComponent;
    return Out::Success(Move(made));
}

void FoliagePaintType::SetShape(const FoliageFitShape& shape, const FoliageType& source) noexcept {
    shape_ = shape;
    shape_.collisionScale = Vec3d(source.collisionScale);
    normalSampling_.radius = shape.footprint.radius;
}

Result<FoliagePaintType> FoliagePaintType::CaptureActor(World& world,
                                                        const SoftObjectRef<FoliageType>& type,
                                                        const FoliageTypeActor& source,
                                                        const FoliageFitShape& shape) noexcept {
    using Out = Result<FoliagePaintType>;
    if (auto known = source.actorClass.Resolve(world.Objects().Types()); !known) {
        return Out::Failure(known.Error());
    }

    auto made = CaptureWithoutShape(type, source);
    if (made) {
        made.Value().SetShape(shape, source);
        // staticMeshOnly면 정적 메시 식생처럼 칸에 인스턴스만 놓는다.
        made.Value().actorClass_ = source.PlacesActors() ? source.actorClass.Id() : TypeId{};
        made.Value().keepsBase_ = source.attachToBase;
    }

    return made;
}

Result<FoliagePaintType> FoliagePaintType::Capture(World& world,
                                                   const SoftObjectRef<FoliageType>& type,
                                                   const FoliageType& source) noexcept {
    using Out = Result<FoliagePaintType>;
    auto made = CaptureWithoutShape(type, source);
    if (!made) {
        return made;
    }

    ComponentAssetLoader* loader = world.GetSubsystem<ComponentAssetLoader>();
    AssetManager* manager = loader != nullptr ? loader->Manager() : nullptr;
    if (manager == nullptr) {
        return Out::Failure(ErrorCode::DependencyFailed);
    }

    auto lease = manager->AcquireResidentLease(type.asset);
    if (!lease) {
        return Out::Failure(lease.Error());
    }

    FoliageFitShape shape;
    auto read = Result<void>::Success();
    auto opened = manager->With(lease.Value(), [&](ObjectHandle object) noexcept {
        ObjectRegistry& registry = manager->Registry();
        ObjectHandle mesh;
        {
            auto pointer = registry.Resolve<FoliageTypeStaticMesh>(registry.OwnerAccess(), object);
            if (!pointer) {
                read = Result<void>::Failure(pointer.Error());
                return;
            }

            auto borrowed = pointer.Value().Get();
            if (!borrowed) {
                read = Result<void>::Failure(borrowed.Error());
                return;
            }

            mesh = borrowed.Value()->mesh.Handle();
        }

        read = mesh.IsNull() ? Result<void>::Failure(ErrorCode::NotFound)
                             : ReadFoliageShape(registry, mesh, type.asset, shape);
    });
    if (!opened || !read) {
        return Out::Failure(opened ? read.Error() : opened.Error());
    }

    made.Value().SetShape(shape, source);
    return made;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
