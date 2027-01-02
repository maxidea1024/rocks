#include "LevelViewportVertexSnap.h"

#include "../LevelEditorLog.h"
#include "LevelViewportSceneSnap.h"

#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/SkeletalMesh/SkinnedMeshLodVertices.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Mesh/StaticMesh/StaticMeshLodVertices.h>
#include <Mesh/StaticMesh/WithStaticMeshLodVertices.h>
#include <Object/ObjectRegistry.h>
#include <World/Actor.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Components/SplineMeshComponent.generated.h>
#include <WorldIntegration/Components/SplineMeshComponent.h>
#include <WorldIntegration/Components/SplineMeshCurve.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

namespace rocks::editor {

namespace {

// UE VertexSnappingConstants다: 맞출 수 있는 거리, 카메라에서의 거리(cm), 점이 사라지는 시간(초),
// 점의 색과 크기.
constexpr double SnapReach = 300.0;
constexpr double CameraReach = 5000.0;
constexpr double FadeSeconds = 0.15;
constexpr uint32 PointColor = render::RenderSimpleColor(17, 105, 238);
constexpr float PerspectivePointSize = 4.0f;
constexpr float OrthoPointSize = 5.0f;
// 움직이지 않았다고 보는 거리(cm — UE KINDA_SMALL_NUMBER)다.
constexpr double StillDistance = 1.0e-4;

bool IsStill(const Vec3d& value) noexcept {
    return math::Abs(value.x) <= StillDistance && math::Abs(value.y) <= StillDistance &&
           math::Abs(value.z) <= StillDistance;
}

LevelSnapBox BoxOf(const ComponentBounds& bounds) noexcept {
    LevelSnapBox box;
    box.Include(bounds.origin - bounds.boxExtent);
    box.Include(bounds.origin + bounds.boxExtent);
    return box;
}

// 상자의 여덟 꼭짓점이 화면의 한 모서리 바깥에 모두 있으면 거짓이다.
bool IsInView(const EditorViewportProjection& projection, const LevelSnapBox& box) noexcept {
    const Mat4d clip = projection.ViewProjection();
    constexpr usize CornerCount = 8;
    constexpr usize EdgeCount = 5;
    usize outside[EdgeCount] = {};
    for (usize corner = 0; corner < CornerCount; ++corner) {
        const Vec4d at = clip.TransformVector4(Vec4d(
            (corner & 1) != 0 ? box.high.x : box.low.x, (corner & 2) != 0 ? box.high.y : box.low.y,
            (corner & 4) != 0 ? box.high.z : box.low.z, 1.0));
        outside[0] += at.x < -at.w ? 1 : 0;
        outside[1] += at.x > at.w ? 1 : 0;
        outside[2] += at.y < -at.w ? 1 : 0;
        outside[3] += at.y > at.w ? 1 : 0;
        outside[4] += at.w <= 0.0 ? 1 : 0;
    }

    for (const usize count : outside) {
        if (count == CornerCount) {
            return false;
        }
    }

    return true;
}

// 법선을 옮기는 행렬의 세 행이다(역행렬의 전치에 행렬식의 크기를 곱한 것 — 방향만 쓴다).
struct NormalRows {
    explicit NormalRows(const Mat4d& matrix) noexcept {
        const Vec3d origin = matrix.TransformPoint(Vec3d());
        const Vec3d axisX = matrix.TransformPoint(Vec3d::UnitX()) - origin;
        const Vec3d axisY = matrix.TransformPoint(Vec3d::UnitY()) - origin;
        const Vec3d axisZ = matrix.TransformPoint(Vec3d::UnitZ()) - origin;
        const double side = Dot(Cross(axisX, axisY), axisZ) < 0.0 ? -1.0 : 1.0;
        x = Cross(axisY, axisZ) * side;
        y = Cross(axisZ, axisX) * side;
        z = Cross(axisX, axisY) * side;
    }

    Vec3d Transform(const Vec3& normal) const noexcept {
        return x * static_cast<double>(normal.x) + y * static_cast<double>(normal.y) +
               z * static_cast<double>(normal.z);
    }

    Vec3d x;
    Vec3d y;
    Vec3d z;
};

// lod의 정점을 옮긴다. curve가 있으면 휜 자리이고 법선은 비운다.
template <class Lod>
Result<void> CopyVertices(const Lod& lod, const SplineMeshCurve* curve, Array<Vec3>& positions,
                          Array<Vec3>& normals) noexcept {
    const uint32 count = lod.VertexCount();
    auto reserved = positions.TryReserve(count);
    if (reserved && curve == nullptr) {
        reserved = normals.TryReserve(count);
    }

    // 자리를 앞에서 잡았으므로 더하기는 실패하지 않는다.
    for (uint32 vertex = 0; reserved && vertex < count; ++vertex) {
        const Vec3 position = lod.Position(vertex);
        if (curve != nullptr) {
            (void)positions.TryPushBack(Vec3(curve->DeformPoint(Vec3d(position))));
        } else {
            (void)positions.TryPushBack(position);
            (void)normals.TryPushBack(lod.Normal(vertex));
        }
    }

    return reserved;
}

// 정적 메시와 스킨 메시의 LOD 수 한도 가운데 큰 쪽이다.
constexpr uint32 MaxLods = math::Max(StaticMeshMaxLods, SkeletalMeshMaxLods);

// 메모리에 있는 가장 자세한 LOD를 read(lod)로 읽는다. 스트리밍하는 앞의 LOD는 지나간다. LOD가
// 하나도 없는 메시는 모든 번호가 Unsupported다.
template <class Read>
Result<void> ReadFirstLod(Read&& read) noexcept {
    auto done = read(0);
    for (uint32 lod = 1; lod < MaxLods && !done && done.Error() == ErrorCode::Unsupported; ++lod) {
        done = read(lod);
    }

    return done;
}

Result<void> ReadSkinned(ObjectRegistry& registry, ObjectHandle object, uint32 lod,
                         Array<Vec3>& positions, Array<Vec3>& normals) noexcept {
    using Out = Result<void>;
    const ObjectAccessContext access = registry.OwnerAccess();
    auto mesh = registry.Resolve<SkeletalMesh>(access, object);
    auto outermost = registry.GetOutermost(access, object);
    if (!mesh || !outermost) {
        return Out::Failure(mesh ? outermost.Error() : mesh.Error());
    }

    auto package = registry.Resolve<Package>(access, outermost.Value());
    if (!package) {
        return Out::Failure(package.Error());
    }

    const auto value = mesh.Value().Get();
    const auto bulk = package.Value().Get();
    if (!value || !bulk) {
        return Out::Failure(value ? bulk.Error() : value.Error());
    }

    auto vertices = SkinnedMeshLodVertices::Open(*value.Value(), *bulk.Value(), lod);
    return vertices ? CopyVertices(vertices.Value(), nullptr, positions, normals)
                    : Out::Failure(vertices.Error());
}

} // namespace

LevelSnapBox LevelSnapBoxOf(World& world, ObjectHandle actor) noexcept {
    LevelSnapBox box;
    (void)world.With<Actor>(actor, [&](const Actor& value) noexcept {
        for (const ObjectHandle component : value.Components()) {
            (void)world.With<PrimitiveComponent>(
                component, [&box](const PrimitiveComponent& primitive) noexcept {
                    box.Include(BoxOf(primitive.Bounds()));
                });
        }
    });
    return box;
}

void LevelSnapBox::Include(const Vec3d& point) noexcept {
    low = isEmpty ? point
                  : Vec3d(math::Min(low.x, point.x), math::Min(low.y, point.y),
                          math::Min(low.z, point.z));
    high = isEmpty ? point
                   : Vec3d(math::Max(high.x, point.x), math::Max(high.y, point.y),
                           math::Max(high.z, point.z));
    isEmpty = false;
}

void LevelSnapBox::Include(const LevelSnapBox& other) noexcept {
    if (!other.isEmpty) {
        Include(other.low);
        Include(other.high);
    }
}

bool LevelSnapBox::Contains(const Vec3d& point) const noexcept {
    return !isEmpty && point.x >= low.x && point.x <= high.x && point.y >= low.y &&
           point.y <= high.y && point.z >= low.z && point.z <= high.z;
}

bool LevelSnapBox::Intersects(const LevelSnapBox& other) const noexcept {
    return !isEmpty && !other.isEmpty && low.x <= other.high.x && high.x >= other.low.x &&
           low.y <= other.high.y && high.y >= other.low.y && low.z <= other.high.z &&
           high.z >= other.low.z;
}

LevelViewportVertexSnap::LevelViewportVertexSnap(Allocator& allocator) noexcept
    : allocator_(allocator), meshes_(allocator), matrices_(allocator), candidates_(allocator),
      fading_(allocator) {
}

LevelViewportVertexSnap::~LevelViewportVertexSnap() noexcept = default;

void LevelViewportVertexSnap::ReportOnce(ErrorCode error) noexcept {
    // 걸음마다 되풀이되므로 끌기 하나에 한 번만 남긴다.
    if (!reported_) {
        Log::Warning(LogLevelEditor, "Some meshes are left out of vertex snapping ({Error})",
                     ErrorCodeName(error));
    }

    reported_ = true;
}

const LevelSnapVertices* LevelViewportVertexSnap::ReadVertices(World& world,
                                                               ObjectHandle component) noexcept {
    const bool isStatic =
        world.With<StaticMeshComponent>(component, [](const auto&) noexcept {}).IsOk();
    if (!isStatic &&
        !world.With<SkinnedMeshComponent>(component, [](const auto&) noexcept {}).IsOk()) {
        return nullptr;
    }

    ComponentAssetLoader* const loader = world.GetSubsystem<ComponentAssetLoader>();
    AssetManager* const manager = loader != nullptr ? loader->Manager() : nullptr;
    const AssetLease* const lease =
        manager != nullptr ? loader->FindLease(component, ComponentMeshAssetSlot) : nullptr;
    if (lease == nullptr) {
        return nullptr;
    }

    // 스플라인 메시만 curve가 있다.
    Optional<SplineMeshCurve> curve;
    (void)world.With<SplineMeshComponent>(
        component, [&curve](const SplineMeshComponent& bent) noexcept { curve = bent.Curve(); });
    const ObjectHandle key = curve ? component : lease->Object();
    for (const LevelSnapVertices& known : meshes_) {
        if (known.key == key) {
            return known.isUnreadable ? nullptr : &known;
        }
    }

    LevelSnapVertices mesh(allocator_);
    mesh.key = key;
    auto read = Result<void>::Success();
    const auto opened = manager->With(*lease, [&](ObjectHandle object) noexcept {
        ObjectRegistry& registry = manager->Registry();
        read = ReadFirstLod([&](uint32 lod) noexcept {
            return isStatic ? WithStaticMeshLodVertices(
                                  registry, object, lod,
                                  [&](const StaticMeshLodVertices& vertices) noexcept {
                                      return CopyVertices(vertices, curve ? &*curve : nullptr,
                                                          mesh.positions, mesh.normals);
                                  })
                            : ReadSkinned(registry, object, lod, mesh.positions, mesh.normals);
        });
    });
    if (!opened || !read) {
        ReportOnce(opened ? read.Error() : opened.Error());
        mesh.isUnreadable = true;
    }

    mesh.isUnreadable = mesh.isUnreadable || mesh.positions.IsEmpty();
    LevelSnapBox box;
    for (const Vec3& position : mesh.positions) {
        box.Include(Vec3d(position));
    }

    mesh.center = (box.low + box.high) * 0.5;
    mesh.radius = (box.high - box.low).Length() * 0.5;
    if (auto kept = meshes_.TryPushBack(Move(mesh)); !kept) {
        ReportOnce(kept.Error());
        return nullptr;
    }

    const LevelSnapVertices& kept = meshes_[meshes_.Size() - 1];
    return kept.isUnreadable ? nullptr : &kept;
}

void LevelViewportVertexSnap::ReadPlacements(World& world, ObjectHandle component,
                                             const LevelSnapVertices& mesh,
                                             const LevelSnapBox& area) noexcept {
    matrices_.Clear();
    auto added = Result<void>::Success();
    const auto instanced = world.With<InstancedStaticMeshComponent>(
        component, [&](const InstancedStaticMeshComponent& value) noexcept {
            for (int32 index = 0; added && index < value.GetInstanceCount(); ++index) {
                const auto at = value.GetInstanceTransform(index, true);
                if (!at) {
                    continue;
                }

                const Vec3d scale = at.Value().scale;
                const double reach =
                    mesh.radius * math::Max(math::Max(math::Abs(scale.x), math::Abs(scale.y)),
                                            math::Abs(scale.z));
                const Vec3d center = at.Value().TransformPoint(mesh.center);
                LevelSnapBox box;
                box.Include(center - Vec3d(reach, reach, reach));
                box.Include(center + Vec3d(reach, reach, reach));
                if (area.IsEmpty() || area.Intersects(box)) {
                    added = matrices_.TryPushBack(at.Value().ToMatrix());
                }
            }
        });
    if (!instanced) {
        const auto matrix = world.With<SceneComponent>(
            component, [](const SceneComponent& value) noexcept { return value.WorldMatrix(); });
        if (matrix) {
            added = matrices_.TryPushBack(matrix.Value());
        }
    }

    if (!added) {
        ReportOnce(added.Error());
    }
}

template <class Visit>
void LevelViewportVertexSnap::VisitVertices(World& world, ObjectHandle actor,
                                            const LevelSnapBox& area,
                                            const LevelViewportSceneSnap* scene,
                                            Visit&& visit) noexcept {
    (void)world.With<Actor>(actor, [&](const Actor& value) noexcept {
        for (const ObjectHandle component : value.Components()) {
            const bool isPrimitive =
                world.With<PrimitiveComponent>(component, [](const auto&) noexcept {}).IsOk();
            if (!isPrimitive || (scene != nullptr && scene->IsIgnored(actor, component))) {
                continue;
            }

            const LevelSnapVertices* const mesh = ReadVertices(world, component);
            if (mesh == nullptr) {
                visit(value.ActorLocation(), Vec3d());
                continue;
            }

            ReadPlacements(world, component, *mesh, area);
            for (const Mat4d& matrix : matrices_) {
                const NormalRows rows(matrix);
                for (usize vertex = 0; vertex < mesh->positions.Size(); ++vertex) {
                    visit(matrix.TransformPoint(Vec3d(mesh->positions[vertex])),
                          mesh->normals.IsEmpty() ? Vec3d()
                                                  : rows.Transform(mesh->normals[vertex]));
                }
            }
        }
    });
}

void LevelViewportVertexSnap::CollectCandidates(World& world,
                                                const EditorViewportProjection& projection,
                                                const LevelVertexDrag& drag,
                                                LevelViewportSceneSnap& scene) noexcept {
    candidates_.Clear();
    auto added = Result<void>::Success();
    if (drag.part == EditorViewportGizmoPart::TranslateScreen && projection.IsPerspective()) {
        // 커서 아래의 Actor가 먼저다.
        if (const Optional<LevelSurfaceHit> hit = scene.TraceView(world, projection, drag.pixel)) {
            added = candidates_.TryPushBack({hit->actor, {}});
        }
    }

    if (added && candidates_.IsEmpty()) {
        LevelSnapBox area = drag.moved;
        const Vec3d reach(SnapReach, SnapReach, SnapReach);
        area.Include(drag.desired - reach);
        area.Include(drag.desired + reach);
        world.ForEachActor([&](ObjectHandle actor) noexcept {
            if (!added || scene.IsIgnored(actor, {}) ||
                world.IsActorTemporarilyHiddenInEditor(actor) || world.IsPendingDestroy(actor)) {
                return;
            }

            const LevelSnapBox box = LevelSnapBoxOf(world, actor);
            if (area.Intersects(box) && IsInView(projection, box)) {
                added = candidates_.TryPushBack({actor, area});
            }
        });
    }

    if (!added) {
        ReportOnce(added.Error());
    }
}

Vec3d LevelViewportVertexSnap::Snap(World& world, const EditorViewportProjection& projection,
                                    const LevelVertexDrag& drag,
                                    LevelViewportSceneSnap& scene) noexcept {
    const Vec3d wanted = drag.desired - drag.current;
    if (IsStill(wanted)) {
        return drag.current;
    }

    CollectCandidates(world, projection, drag, scene);
    if (candidates_.IsEmpty()) {
        Show({});
        return drag.desired;
    }

    const Vec3d direction = wanted.NormalizedOr(Vec3d::UnitX());
    const bool onScreen = drag.part == EditorViewportGizmoPart::TranslateScreen;
    const bool perspective = projection.IsPerspective();
    const Vec2d size(static_cast<double>(projection.PixelSize().x),
                     static_cast<double>(projection.PixelSize().y));
    Optional<Vec3d> nearest;
    double nearestDistance = 0.0;
    ShownActor found;
    for (const Candidate& candidate : candidates_) {
        VisitVertices(
            world, candidate.actor, candidate.area, &scene,
            [&](const Vec3d& position, const Vec3d& normal) noexcept {
                double distance = 0.0;
                if (!onScreen) {
                    // 옮길 자리보다 뒤에 있는 정점은 보지 않는다.
                    distance = Dot(position - drag.desired, direction);
                    if (distance <= StillDistance) {
                        return;
                    }
                } else {
                    const Vec3d toEye = projection.ViewLocation() - position;
                    if (perspective &&
                        ((!candidate.area.IsEmpty() && !candidate.area.Contains(position)) ||
                         Dot(toEye, normal) < 0.0 || toEye.Length() > CameraReach)) {
                        return;
                    }

                    const Optional<Vec2d> pixel = projection.WorldToPixel(position);
                    if (!pixel || pixel->x < 0.0 || pixel->y < 0.0 || pixel->x > size.x ||
                        pixel->y > size.y) {
                        return;
                    }

                    distance = (*pixel - drag.pixel).Length();
                }

                if (!nearest || distance < nearestDistance) {
                    nearest = position;
                    nearestDistance = distance;
                    found = {.actor = candidate.actor, .area = candidate.area};
                }
            });
    }

    Show(found);
    if (!nearest) {
        return drag.current;
    }

    const Vec3d snapped =
        onScreen ? *nearest : drag.current + direction * Dot(*nearest - drag.current, direction);
    // 정점까지보다 덜 끌었으면 기다린다. 그래서 마우스를 천천히 옮기면 정점마다 멈춘다.
    bool isClose = true;
    if (!perspective) {
        const Optional<Vec2d> from = projection.WorldToPixel(drag.current);
        const Optional<Vec2d> to = projection.WorldToPixel(snapped);
        isClose = from && to && (*to - drag.pixel).Length() < (drag.pixel - *from).Length();
    } else if (!onScreen) {
        isClose = (snapped - drag.desired).Length() < wanted.Length();
    }

    return isClose ? snapped : drag.current;
}

void LevelViewportVertexSnap::Show(const ShownActor& next) noexcept {
    if (shown_.actor == next.actor) {
        shown_.area = next.area;
        return;
    }

    for (usize index = 0; index < fading_.Size();) {
        if (fading_[index].actor == next.actor) {
            (void)fading_.TryRemoveAt(index);
        } else {
            ++index;
        }
    }

    if (!shown_.actor.IsNull()) {
        // 자리가 없으면 줄이지 않고 바로 지운다.
        (void)fading_.TryPushBack(shown_);
    }

    shown_ = next;
}

void LevelViewportVertexSnap::End() noexcept {
    Show({});
    reported_ = false;
    if (fading_.IsEmpty()) {
        meshes_.Reset();
    }
}

void LevelViewportVertexSnap::Clear() noexcept {
    shown_ = {};
    fading_.Clear();
    meshes_.Reset();
    reported_ = false;
}

void LevelViewportVertexSnap::Advance(double seconds) noexcept {
    for (usize index = 0; index < fading_.Size();) {
        fading_[index].elapsed += seconds;
        if (fading_[index].elapsed >= FadeSeconds) {
            (void)fading_.TryRemoveAt(index);
        } else {
            ++index;
        }
    }

    if (fading_.IsEmpty() && shown_.actor.IsNull()) {
        meshes_.Reset();
    }
}

Result<void> LevelViewportVertexSnap::AppendPoints(World& world, const ShownActor& shown,
                                                   float size, SceneViewElements& out) noexcept {
    auto added = Result<void>::Success();
    VisitVertices(
        world, shown.actor, shown.area, nullptr, [&](const Vec3d& position, const Vec3d&) noexcept {
            if (added) {
                added = out.AddPoint(render::RenderDepthGroup::World,
                                     {.position = position, .color = PointColor, .size = size});
            }
        });
    return added;
}

Result<void> LevelViewportVertexSnap::Append(World& world,
                                             const EditorViewportProjection& projection,
                                             SceneViewElements& out) noexcept {
    const float size = projection.IsPerspective() ? PerspectivePointSize : OrthoPointSize;
    auto added =
        shown_.actor.IsNull() ? Result<void>::Success() : AppendPoints(world, shown_, size, out);
    for (usize index = 0; added && index < fading_.Size(); ++index) {
        const auto left = static_cast<float>(1.0 - fading_[index].elapsed / FadeSeconds);
        added = AppendPoints(world, fading_[index], size * left, out);
    }

    return added;
}

} // namespace rocks::editor
