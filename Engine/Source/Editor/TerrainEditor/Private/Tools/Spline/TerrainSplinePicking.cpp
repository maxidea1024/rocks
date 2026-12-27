// 화면에서 지형 spline을 고르기(Docs/Design/Terrain 8.12.5절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../TerrainEditorLog.h"
#include "TerrainSplinePicking.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/NameComponent.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <Object/ObjectRegistry.h>
#include <Terrain/Splines/TerrainSplineMeshesActor.generated.h>
#include <Terrain/Splines/TerrainSplineMeshesActor.h>
#include <Terrain/Splines/TerrainSplinesComponent.generated.h>
#include <Terrain/Splines/TerrainSplinesComponent.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <World/World.h>

namespace rocks {

namespace {

// 눈에서 이 앞 거리(cm)보다 가까운 선은 자른다. 투영은 0.01 cm까지 된다.
constexpr double SplinePickNear = 0.1;

// 지형이 면보다 이만큼 앞에 있으면 가린 것이다. spline은 지형 위에 꼭 붙어 있다. 원근에서는 cm와 눈
// 거리의 비율 가운데 큰 쪽이다. 직교 화면의 ray는 아주 먼 데서 시작하므로 비율 대신 화면 픽셀을
// 쓴다.
constexpr double SplinePickOcclusion = 1.0;
constexpr double SplinePickOcclusionRatio = 0.005;
constexpr double SplinePickOcclusionPixels = 2.0;

// 고르는 차례다. 작은 것이 먼저다.
enum class SplinePickKind : uint8 {
    Point,
    Line,
    Face,
    None
};

struct SplinePickBest {
    TerrainSplineHit hit;
    SplinePickKind kind = SplinePickKind::None;
    // 카메라 앞쪽의 거리다.
    double depth = 0.0;

    void Offer(SplinePickKind offered, double at, const Guid& terrain, ObjectHandle object,
               bool isSegment) noexcept {
        if (offered < kind || (offered == kind && at < depth)) {
            hit = {.terrain = terrain, .object = object, .isSegment = isSegment};
            kind = offered;
            depth = at;
        }
    }
};

struct SplinePicker {
    const editor::EditorViewportProjection& projection;
    Vec2d pixel;
    Ray<double> ray;
    const TerrainSplineIconStyle& icon;
    SplinePickBest best;

    double DepthOf(const Vec3d& world) const noexcept {
        return Dot(world - projection.ViewLocation(), projection.Axes().forward);
    }

    // world가 pixel에서 radius(물리 픽셀) 안에 보이는지다.
    bool IsNear(const Vec3d& world, double radius) const noexcept {
        const Optional<Vec2d> at = projection.WorldToPixel(world);
        return at && (*at - pixel).Length() <= radius;
    }

    void PickPoint(const Vec3d& center, const Guid& terrain, ObjectHandle point) noexcept {
        const Vec3d sprite = center + Vec3d(0.0, 0.0, icon.height);
        const double size = projection.WorldPerPixel(sprite);
        if (size > 0.0 && icon.halfSize > 0.0 && IsNear(sprite, icon.halfSize / size)) {
            best.Offer(SplinePickKind::Point, DepthOf(sprite), terrain, point, false);
        }

        if (IsNear(center, TerrainSplinePicking::PointPixels)) {
            best.Offer(SplinePickKind::Point, DepthOf(center), terrain, point, false);
        }
    }

    void PickLine(Vec3d from, Vec3d to, const Guid& terrain, ObjectHandle segment) noexcept {
        double fromDepth = DepthOf(from);
        double toDepth = DepthOf(to);
        if (projection.IsPerspective()) {
            if (!(fromDepth > SplinePickNear) && !(toDepth > SplinePickNear)) {
                return;
            }

            // 눈 뒤로 넘어간 쪽을 눈 앞에서 자른다.
            if (!(fromDepth > SplinePickNear)) {
                from = to + (from - to) * ((toDepth - SplinePickNear) / (toDepth - fromDepth));
                fromDepth = SplinePickNear;
            } else if (!(toDepth > SplinePickNear)) {
                to = from + (to - from) * ((fromDepth - SplinePickNear) / (fromDepth - toDepth));
                toDepth = SplinePickNear;
            }
        }

        const Optional<Vec2d> start = projection.WorldToPixel(from);
        const Optional<Vec2d> end = projection.WorldToPixel(to);
        if (!start || !end) {
            return;
        }

        const Vec2d line = *end - *start;
        const double length = Dot(line, line);
        const double t =
            length > 0.0 ? math::Clamp(Dot(pixel - *start, line) / length, 0.0, 1.0) : 0.0;
        if (!((*start + line * t - pixel).Length() <= TerrainSplinePicking::LinePixels)) {
            return;
        }

        // 원근에서는 화면의 비율이 깊이의 역수에 비례한다.
        const double depth = projection.IsPerspective()
                                 ? 1.0 / math::Lerp(1.0 / fromDepth, 1.0 / toDepth, t)
                                 : math::Lerp(fromDepth, toDepth, t);
        best.Offer(SplinePickKind::Line, depth, terrain, segment, true);
    }

    // 삼각형과 ray의 교차다(양면). 거리가 없으면 비어 있다.
    Optional<double> HitTriangle(const Vec3d& a, const Vec3d& b, const Vec3d& c) const noexcept {
        const Vec3d sideB = b - a;
        const Vec3d sideC = c - a;
        const Vec3d across = Cross(ray.direction, sideC);
        const double determinant = Dot(sideB, across);
        if (determinant == 0.0) {
            return {};
        }

        const Vec3d offset = ray.origin - a;
        const double u = Dot(offset, across) / determinant;
        const Vec3d around = Cross(offset, sideB);
        const double v = Dot(ray.direction, around) / determinant;
        const double t = Dot(sideC, around) / determinant;
        const bool isHit = u >= 0.0 && v >= 0.0 && u + v <= 1.0 && t >= 0.0;
        return isHit ? Optional<double>(t) : Optional<double>();
    }

    bool IsOccluded(World& world, double distance) const noexcept {
        auto* subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
        const double allowed =
            projection.IsPerspective()
                ? distance * SplinePickOcclusionRatio
                : projection.WorldPerPixel(ray.origin + ray.direction * distance) *
                      SplinePickOcclusionPixels;
        const double tolerance = math::Max(SplinePickOcclusion, allowed);
        for (usize index = 0; index < subsystem->InfoCount(); ++index) {
            const Optional<TerrainWorldRayHit> hit = subsystem->RayCast(
                subsystem->InfoAt(index).TerrainGuid(), ray.origin, ray.direction, distance);
            if (hit && hit->distance < distance - tolerance) {
                return true;
            }
        }

        return false;
    }

    void PickFace(World& world, const Vec3d (&corners)[4], const Guid& terrain,
                  ObjectHandle segment) noexcept {
        if (best.kind < SplinePickKind::Face) {
            return;
        }

        for (const Optional<double>& hit : {HitTriangle(corners[0], corners[1], corners[2]),
                                            HitTriangle(corners[2], corners[1], corners[3])}) {
            const double depth = hit ? DepthOf(ray.origin + ray.direction * *hit) : 0.0;
            const bool isNearer = hit && (best.kind == SplinePickKind::None || depth < best.depth);
            if (isNearer && !IsOccluded(world, *hit)) {
                best.Offer(SplinePickKind::Face, depth, terrain, segment, true);
            }
        }
    }

    Result<void> Pick(World& world, const Guid& terrain,
                      TerrainSplinesComponent& component) noexcept {
        if (!component.IsVisible()) {
            return Result<void>::Success();
        }

        auto built = component.Shape();
        if (!built) {
            return Result<void>::Failure(built.Error());
        }

        const TerrainSplineShape& shape = *built.Value();
        const Mat4d toWorld = component.WorldMatrix();
        for (usize point = 0; point < shape.PointCount(); ++point) {
            if (const TerrainSplineCurvePoint* const at = shape.Point(point); at != nullptr) {
                PickPoint(toWorld.TransformPoint(at->center), terrain, component.points[point]);
            }
        }

        if (best.kind == SplinePickKind::Point) {
            return Result<void>::Success();
        }

        for (usize segment = 0; segment < shape.SegmentCount(); ++segment) {
            const Span<const TerrainSplineCurvePoint> line = shape.SegmentPoints(segment);
            const ObjectHandle object = component.segments[segment];
            for (usize index = 1; index < line.Size(); ++index) {
                const TerrainSplineCurvePoint& from = line[index - 1];
                const TerrainSplineCurvePoint& to = line[index];
                const Vec3d corners[] = {
                    toWorld.TransformPoint(from.left), toWorld.TransformPoint(from.right),
                    toWorld.TransformPoint(to.left), toWorld.TransformPoint(to.right)};
                PickLine(toWorld.TransformPoint(from.center), toWorld.TransformPoint(to.center),
                         terrain, object);
                PickLine(corners[0], corners[2], terrain, object);
                PickLine(corners[1], corners[3], terrain, object);
                PickFace(world, corners, terrain, object);
            }
        }

        return Result<void>::Success();
    }
};

} // namespace

Optional<TerrainSplineHit>
TerrainSplinePicking::Find(World& world, const editor::EditorViewportProjection& projection,
                           const Vec2d& pixel, const TerrainSplineIconStyle& icon) noexcept {
    const auto* subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    SplinePicker picker{.projection = projection,
                        .pixel = pixel,
                        .ray = projection.PixelToRay(pixel),
                        .icon = icon,
                        .best = {}};
    for (usize index = 0; subsystem != nullptr && index < subsystem->InfoCount(); ++index) {
        const TerrainInfo& info = subsystem->InfoAt(index);
        const ObjectHandle component = info.Owner().IsNull()
                                           ? ObjectHandle{}
                                           : TerrainSplinesComponent::Find(world, info.Owner());
        if (component.IsNull()) {
            continue;
        }

        const Result<void> picked = world.With<TerrainSplinesComponent>(
            component, [&](TerrainSplinesComponent& splines) noexcept {
                return picker.Pick(world, info.TerrainGuid(), splines);
            });
        if (!picked) {
            Log::Warning(LogTerrainEditor,
                         "The splines of terrain {Terrain} could not be picked: {Error}",
                         info.TerrainGuid(), ErrorCodeName(picked.Error()));
        }
    }

    return picker.best.kind == SplinePickKind::None ? Optional<TerrainSplineHit>()
                                                    : Optional<TerrainSplineHit>(picker.best.hit);
}

Optional<TerrainSplineHit> TerrainSplinePicking::FindOfMesh(World& world,
                                                            ObjectHandle component) noexcept {
    const ObjectHandle holder =
        component.IsNull() ? ObjectHandle{} : world.GetOwningActor(component);
    TerrainSplineHit hit;
    Name source;
    ObjectHandle owner;
    // 만든 메시가 아니면 With가 TypeMismatch로 실패한다.
    const auto read = world.With<TerrainSplineMeshesActor>(
        holder, [&](const TerrainSplineMeshesActor& meshes) noexcept {
            hit.terrain = meshes.terrainGuid;
            owner = meshes.PickTarget();
            for (const TerrainSplineMeshRecord& record : meshes.meshes) {
                source = record.component.Handle() == component ? record.source : source;
            }
        });
    if (!read || source.IsNone()) {
        return {};
    }

    ObjectRegistry& registry = world.Objects();
    const auto named = registry.Names()->Acquire(source);
    if (!named) {
        return {};
    }

    const auto find = [&](const auto& objects) noexcept {
        for (usize index = 0; index < objects.Size(); ++index) {
            const ObjectHandle object = objects[index];
            StringBuilder<MaxNameComponentBytes + 1> name(TerrainAllocator());
            if (!object.IsNull() && registry.GetName(world.Access(), object, name) &&
                name.View() == named.Value().View()) {
                return object;
            }
        }

        return ObjectHandle{};
    };
    const auto found =
        world.With<TerrainSplinesComponent>(TerrainSplinesComponent::Find(world, owner),
                                            [&](TerrainSplinesComponent& splines) noexcept {
                                                hit.object = find(splines.points);
                                                if (hit.object.IsNull()) {
                                                    hit.object = find(splines.segments);
                                                    hit.isSegment = true;
                                                }
                                            });
    return found && !hit.object.IsNull() ? Optional<TerrainSplineHit>(hit)
                                         : Optional<TerrainSplineHit>();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
