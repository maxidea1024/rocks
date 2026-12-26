// 정적 메시 컴포넌트를 절차 메시 컴포넌트로 복사하기다(Docs/Design/DynamicMesh 4.5절).
#include "ProceduralMeshLog.h"
#include "SolidShapeChecks.h"

#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Material/MaterialBase.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Mesh/StaticMesh/StaticMeshCollisionSource.h>
#include <Mesh/StaticMesh/StaticMeshLodVertices.h>
#include <Object/ObjectRegistry.h>
#include <Object/SoftObjectRef.h>
#include <PhysicsAssets/SimpleCollision.h>
#include <ProceduralMesh/ProceduralMeshComponent.generated.h>
#include <ProceduralMesh/ProceduralMeshComponent.h>
#include <ProceduralMesh/StaticMeshSections.h>
#include <World/World.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

namespace rocks {
namespace {

constexpr uint32 BoxCornerCount = 8;

// 메시에서 읽은 값이다. 에셋을 연 동안 모두 복사한다.
struct StaticMeshCopy {
    explicit StaticMeshCopy(Allocator& allocator) noexcept
        : sections(allocator), convexes(allocator), slots(allocator), materials(allocator) {
    }

    Array<ProceduralMeshSection> sections;
    Array<ProceduralCollisionConvex> convexes;
    // 구간마다 메시의 머티리얼 슬롯과, source가 그 슬롯에 실제로 쓰는 머티리얼이다.
    Array<uint32> slots;
    Array<SoftObjectRef<MaterialBase>> materials;
    // 볼록체로 옮길 수 없는 단순 충돌 형상의 수다.
    usize skippedShapes = 0;
    // 고른 LOD의 정점이 메모리에 없어 읽지 못했다.
    bool verticesMissing = false;
};

Result<void> CopySections(const StaticMeshLodVertices& lod, bool collision,
                          StaticMeshCopy& out) noexcept {
    const Span<const MeshRenderSection> sections = lod.Sections();
    for (uint32 index = 0; index < sections.Size(); ++index) {
        ProceduralMeshSection section(out.sections.GetAllocator());
        if (auto read = SectionFromStaticMesh(lod, index, section); !read) {
            return read;
        }

        section.collisionEnabled = collision && sections[index].enableCollision;
        if (auto pushed = out.sections.TryPushBack(Move(section)); !pushed) {
            return pushed;
        }
        if (auto pushed = out.slots.TryPushBack(sections[index].materialIndex); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> PushConvex(Span<const Vec3d> points, StaticMeshCopy& out) noexcept {
    ProceduralCollisionConvex convex(out.convexes.GetAllocator());
    if (auto reserved = convex.points.TryReserve(points.Size()); !reserved) {
        return reserved;
    }
    for (const Vec3d& point : points) {
        // 자리를 앞에서 잡았으므로 실패하지 않는다.
        (void)convex.points.TryPushBack(Vec3(point));
    }
    // 두께가 없는 상자와 껍질은 부딪치는 볼록체가 되지 못한다.
    if (!detail::IsSolidConvex(convex.points.View())) {
        ++out.skippedShapes;
        return Result<void>::Success();
    }
    return out.convexes.TryPushBack(Move(convex));
}

Result<void> CopyBox(const CollisionBox& box, StaticMeshCopy& out) noexcept {
    const Quatd rotation = box.rotation.ToQuaternion();
    const Vec3d half = box.size * 0.5;
    Vec3d corners[BoxCornerCount];
    for (uint32 corner = 0; corner < BoxCornerCount; ++corner) {
        const Vec3d local((corner & 1u) != 0 ? half.x : -half.x,
                          (corner & 2u) != 0 ? half.y : -half.y,
                          (corner & 4u) != 0 ? half.z : -half.z);
        corners[corner] = box.center + rotation.RotateVector(local);
    }
    return PushConvex(Span<const Vec3d>(corners), out);
}

// 충돌을 끈 형상은 원본에서도 부딪치지 않으므로 뺀다.
Result<void> CopyCollision(const SimpleCollision& collision, const Package& package,
                           StaticMeshCopy& out) noexcept {
    Allocator& allocator = out.convexes.GetAllocator();
    for (const CollisionBox& box : collision.boxes) {
        if (box.collisionEnabled == CollisionEnabled::NoCollision) {
            continue;
        }
        if (auto copied = CopyBox(box, out); !copied) {
            return copied;
        }
    }

    for (const CollisionConvex& convex : collision.convexes) {
        if (convex.collisionEnabled == CollisionEnabled::NoCollision) {
            continue;
        }

        ConvexGeometry geometry(allocator);
        if (auto loaded = LoadConvexGeometry(convex, package, geometry); !loaded) {
            return loaded;
        }

        // 쓸 수 없는 변환은 메시를 로드할 때 이미 알렸다.
        bool identityUsed = false;
        Array<Vec3d> points(allocator);
        if (auto baked = BakeConvexPoints(convex, geometry, points, identityUsed); !baked) {
            return baked;
        }
        if (auto pushed = PushConvex(points.View(), out); !pushed) {
            return pushed;
        }
    }

    out.skippedShapes +=
        collision.ElementCount() - collision.boxes.Size() - collision.convexes.Size();
    return Result<void>::Success();
}

Result<void> ReadStaticMesh(ObjectRegistry& registry, ObjectHandle object, uint32 lod,
                            bool collision, StaticMeshCopy& out) noexcept {
    const ObjectAccessContext access = registry.OwnerAccess();
    auto meshRef = registry.Resolve<StaticMesh>(access, object);
    if (!meshRef) {
        return Result<void>::Failure(meshRef.Error());
    }

    auto mesh = meshRef.Value().Get();
    if (!mesh) {
        return Result<void>::Failure(mesh.Error());
    }

    auto outermost = registry.GetOutermost(access, object);
    if (!outermost) {
        return Result<void>::Failure(outermost.Error());
    }

    auto packageRef = registry.Resolve<Package>(access, outermost.Value());
    if (!packageRef) {
        return Result<void>::Failure(packageRef.Error());
    }

    auto package = packageRef.Value().Get();
    if (!package) {
        return Result<void>::Failure(package.Error());
    }

    auto vertices = StaticMeshLodVertices::Open(*mesh.Value(), *package.Value(), lod);
    if (!vertices) {
        out.verticesMissing = vertices.Error() == ErrorCode::Unsupported;
        return Result<void>::Failure(vertices.Error());
    }
    if (auto copied = CopySections(vertices.Value(), collision, out); !copied || !collision) {
        return copied;
    }
    return CopyCollision(mesh.Value()->simpleCollision, *package.Value(), out);
}

// source가 메시 슬롯에 실제로 쓰는 머티리얼이다: override가 먼저이고 없으면 메시의 것이다.
Result<void> CopyMaterials(const StaticMeshComponent& source, StaticMeshCopy& out) noexcept {
    for (const uint32 slot : out.slots) {
        SoftObjectRef<MaterialBase> material(out.materials.GetAllocator());
        const SoftObjectRef<MaterialBase>* overridden =
            slot < source.NumOverrideMaterials() ? source.OverrideMaterial(static_cast<int32>(slot))
                                                 : nullptr;
        auto copied = overridden != nullptr && !overridden->IsNull()
                          ? material.TryAssign(*overridden)
                          : material.TryAssign(source.RenderMaterial(slot).asset, {});
        if (!copied) {
            return copied;
        }
        if (auto pushed = out.materials.TryPushBack(Move(material)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> WriteCopy(ProceduralMeshComponent& target, StaticMeshCopy& copy) noexcept {
    // 앞 내용의 남는 슬롯은 비운다. 나중에 만든 구간이 옛 머티리얼을 쓰지 않는다.
    const SoftObjectRef<MaterialBase> none(copy.materials.GetAllocator());
    const usize kept = target.NumOverrideMaterials();
    for (usize slot = 0; slot < copy.materials.Size() || slot < kept; ++slot) {
        const SoftObjectRef<MaterialBase>& material =
            slot < copy.materials.Size() ? copy.materials[slot] : none;
        if (slot >= kept && material.IsNull()) {
            continue;
        }
        if (auto set = target.SetMaterial(static_cast<int32>(slot), material); !set) {
            return set;
        }
    }

    return target.ReplaceContents(Move(copy.sections), Move(copy.convexes));
}

} // namespace

Result<void> CopyFromStaticMeshComponent(World& world, ObjectHandle source, uint32 lod,
                                         ObjectHandle target, bool collision) noexcept {
    // 메시를 읽기 전에 두 컴포넌트가 있는지 본다.
    if (auto found =
            world.With<ProceduralMeshComponent>(target, [](ProceduralMeshComponent&) noexcept {});
        !found) {
        return found;
    }

    AssetId asset;
    auto loaded = world.With<StaticMeshComponent>(
        source, [&](const StaticMeshComponent& mesh) noexcept -> Result<void> {
            asset = mesh.GetStaticMesh().asset;
            if (asset.IsNull()) {
                return Result<void>::Failure(ErrorCode::NotFound);
            }
            return mesh.HasLoadedMeshInfo() ? Result<void>::Success()
                                            : Result<void>::Failure(ErrorCode::NotReady);
        });
    if (!loaded) {
        return loaded;
    }

    ComponentAssetLoader* loader = world.GetSubsystem<ComponentAssetLoader>();
    AssetManager* manager = loader != nullptr ? loader->Manager() : nullptr;
    const AssetLease* lease =
        loader != nullptr ? loader->FindLease(source, StaticMeshComponent::StaticMeshAssetSlot)
                          : nullptr;
    if (manager == nullptr || lease == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    StaticMeshCopy copy(world.Objects().ObjectAllocator());
    auto read = Result<void>::Success();
    auto opened = manager->With(*lease, [&](ObjectHandle object) noexcept {
        read = ReadStaticMesh(manager->Registry(), object, lod, collision, copy);
    });
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }
    if (!read) {
        if (copy.verticesMissing) {
            Log::Warning(LogProceduralMesh,
                         "Static mesh {Asset} LOD {Lod} cannot be copied to a procedural mesh: its "
                         "vertices are not in memory. Cook the mesh with zero streamed LODs, for a "
                         "target that has rendering",
                         asset, lod);
        }
        return read;
    }
    if (copy.sections.Size() > static_cast<usize>(MeshComponent::MaxMaterialSlots)) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    if (auto materials = world.With<StaticMeshComponent>(
            source,
            [&](const StaticMeshComponent& mesh) noexcept { return CopyMaterials(mesh, copy); });
        !materials) {
        return materials;
    }

    auto written = world.With<ProceduralMeshComponent>(
        target, [&](ProceduralMeshComponent& mesh) noexcept { return WriteCopy(mesh, copy); });
    if (written && copy.skippedShapes != 0) {
        Log::Warning(LogProceduralMesh,
                     "{Count} simple collision shapes of static mesh {Asset} were not copied to "
                     "the procedural mesh: only boxes and convexes with a volume can be copied",
                     static_cast<uint64>(copy.skippedShapes), asset);
    }
    return written;
}

} // namespace rocks
