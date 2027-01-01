// navmesh 입력 형상 수집(Docs/Design/Navigation 4.6절 NV2d — UE ExportRigidBodySetup,
// RecastNavMeshGenerator.cpp:787–1021).
#include <Navigation/NavGeometryExport.h>

#include "NavigationLog.h"

#include <Base/NumericLimits.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Navigation/NavMeshBoundsVolume.generated.h>
#include <Navigation/NavMeshBoundsVolume.h>
#include <Navigation/NavModifierVolume.generated.h>
#include <Navigation/NavModifierVolume.h>
#include <Navigation/NavCollectWarnings.h>
#include <Navigation/NavModifierAreas.h>
#include <Navigation/NavModifierCollectContext.h>
#include <Navigation/NavRelevantComponent.generated.h>
#include <Navigation/NavRelevantComponent.h>
#include <Navigation/NavigationAllocator.h>
#include <Physics/PhysicsElementSurface.h>
#include <Physics/PhysicsSettings.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/Level.h>
#include <World/Physics/BodyGeometry.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/Primitives/ShapeComponent.generated.h>
#include <World/Primitives/ShapeComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <string.h>

namespace rocks {

namespace {

// 상자 꼭짓점 수다.
constexpr uint32 NavExportBoxVertices = 8;
// 구·캡슐 arc 점 수(고리 + 1)와 arc를 돌린 수(변 + 1 — 처음과 끝이 겹친다, UE와 같다)다.
constexpr uint32 NavExportArcVertices = NavExportRoundRings + 1;
constexpr uint32 NavExportArcCopies = NavExportRoundSides + 1;
// 원기둥 꼭짓점 수다(위·아래 고리와 두 뚜껑 중심).
constexpr uint32 NavExportCylinderVertices = NavExportRoundSides * 2 + 2;

// UE 상자 꼭짓점 부호(x, y, z)와 삼각형이다(RecastNavMeshGenerator.cpp:832–861 — 감김은 UE 규약).
constexpr double BoxCornerSigns[NavExportBoxVertices][3] = {
    {-1.0, -1.0, 1.0}, {1.0, -1.0, 1.0}, {-1.0, -1.0, -1.0}, {1.0, -1.0, -1.0},
    {-1.0, 1.0, 1.0},  {1.0, 1.0, 1.0},  {-1.0, 1.0, -1.0},  {1.0, 1.0, -1.0}};
constexpr uint32 BoxTriangles[NavExportBoxTriangles][3] = {
    {3, 2, 0}, {3, 0, 1}, {7, 3, 1}, {7, 1, 5}, {6, 7, 5}, {6, 5, 4},
    {2, 6, 4}, {2, 4, 0}, {1, 0, 4}, {1, 4, 5}, {7, 6, 2}, {7, 2, 3}};

// 수집 Warning의 대상이다(4.10절 NV4a3b). handle이 비면 대상 없음(공개 원소 도우미), warnings가
// 있으면 대상·종류마다 처음 한 번만 남긴다.
struct NavWarnTarget {
    ObjectHandle handle;
    NavCollectWarnings* warnings = nullptr;
};

// 수집 Warning을 남긴다.
void WarnCollect(const NavWarnTarget& target, NavCollectWarningKind kind, const char* reason,
                 ErrorCode error) noexcept {
    const char* what =
        kind == NavCollectWarningKind::Geometry ? "geometry element" : "area modifier";
    const StringView whatView(what, strlen(what));
    const StringView reasonView(reason, strlen(reason));
    if (target.handle.IsNull()) {
        Log::Warning(navigation::LogNavigation, "Navigation {What} skipped: {Reason} ({Error})",
                     whatView, reasonView, ErrorCodeName(error));
        return;
    }

    if (target.warnings == nullptr) {
        Log::Warning(navigation::LogNavigation,
                     "Navigation {What} of component #{Slot} skipped: {Reason} ({Error})", whatView,
                     target.handle.slot, reasonView, ErrorCodeName(error));
        return;
    }

    if (!target.warnings->MarkWarned(target.handle, kind)) {
        return;
    }

    Log::Warning(navigation::LogNavigation,
                 "Navigation {What} of component #{Slot} skipped: {Reason} ({Error}); later "
                 "{Kind} warnings for this component are not reported until the next full "
                 "navmesh build",
                 whatView, target.handle.slot, reasonView, ErrorCodeName(error), whatView);
}

// 원소를 월드로 옮기며 out 뒤에 더한다. 실패하면 부르기 전 크기로 되돌린다.
class NavElementWriter {
public:
    NavElementWriter(NavGeometry& out, const Transform& toWorld, const Vec3d& center,
                     const Quatd& rotation, bool fills, const NavWarnTarget& target) noexcept
        : out_(out), toWorld_(toWorld), target_(target), center_(center), rotation_(rotation),
          vertexCount_(out.vertices.Size()), indexCount_(out.indices.Size()),
          mirrored_(toWorld.scale.x * toWorld.scale.y * toWorld.scale.z < 0.0), fills_(fills) {
    }

    ~NavElementWriter() {
        if (!kept_) {
            (void)out_.vertices.TryResize(vertexCount_);
            (void)out_.indices.TryResize(indexCount_);
        }
    }

    NavElementWriter(const NavElementWriter&) = delete;
    NavElementWriter& operator=(const NavElementWriter&) = delete;

    // vertices·triangles개를 더할 자리를 잡는다. index가 uint32를 넘으면 InvalidArgument다.
    Result<void> Reserve(usize vertices, usize triangles) noexcept {
        const usize limit = static_cast<usize>(NumericLimits<uint32>::Max());
        if (out_.vertices.Size() > limit || vertices > limit - out_.vertices.Size()) {
            WarnCollect(target_, NavCollectWarningKind::Geometry,
                        "the geometry does not fit 32-bit indices", ErrorCode::InvalidArgument);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (!out_.vertices.TryEnsureCapacity(out_.vertices.Size() + vertices) ||
            !out_.indices.TryEnsureCapacity(out_.indices.Size() + triangles * 3) ||
            (fills_ && !out_.fillUnderneath.TryEnsureCapacity(out_.TriangleCount() + triangles))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        base_ = static_cast<uint32>(out_.vertices.Size());
        return Result<void>::Success();
    }

    // 원소 공간 점이다(center·rotation 뒤 컴포넌트 transform).
    void Point(const Vec3d& local) noexcept {
        (void)out_.vertices.TryPushBack(
            toWorld_.TransformPoint(center_ + rotation_.RotateVector(local)));
    }

    // 원소 transform을 이미 적용한 점이다(물리 표면).
    void PlacedPoint(const Vec3d& placed) noexcept {
        (void)out_.vertices.TryPushBack(toWorld_.TransformPoint(placed));
    }

    // Reserve 뒤 상대 번호 삼각형이다. ueWinding이면 UE 규약(대수 cross 안쪽)이라 뒤집는다. 거울
    // transform이면 한 번 더 뒤집는다.
    void Triangle(uint32 a, uint32 b, uint32 c, bool ueWinding) noexcept {
        const bool flip = ueWinding != mirrored_;
        (void)out_.indices.TryPushBack(base_ + a);
        (void)out_.indices.TryPushBack(base_ + (flip ? c : b));
        (void)out_.indices.TryPushBack(base_ + (flip ? b : c));
    }

    // 더한 점이 모두 유한한지다(비유한 컴포넌트 transform — 그 원소만 뺀다).
    bool WrittenFinite() const noexcept {
        for (usize i = vertexCount_; i < out_.vertices.Size(); ++i) {
            const Vec3d& point = out_.vertices[i];
            if (!math::IsFinite(point.x) || !math::IsFinite(point.y) || !math::IsFinite(point.z)) {
                return false;
            }
        }

        return true;
    }

    void Keep() noexcept {
        kept_ = true;
        if (!fills_) {
            return;
        }

        // Reserve가 자리를 잡았다.
        (void)out_.fillUnderneath.TryResize(out_.TriangleCount());
        for (usize triangle = indexCount_ / 3; triangle < out_.TriangleCount(); ++triangle) {
            out_.fillUnderneath[triangle] = 1;
        }
    }

    const NavWarnTarget& Target() const noexcept {
        return target_;
    }

private:
    NavGeometry& out_;
    const Transform& toWorld_;
    const NavWarnTarget& target_;
    Vec3d center_;
    Quatd rotation_;
    usize vertexCount_;
    usize indexCount_;
    uint32 base_ = 0;
    bool mirrored_;
    bool fills_;
    bool kept_ = false;
};

// 크기는 절댓값을 쓴다(물리 body와 같다 — JoltBodyBuild 원소 형상). 비유한이면 거부한다.
bool FiniteSize(double value) noexcept {
    return math::IsFinite(value);
}

Result<void> RejectElement(const NavWarnTarget& target, const char* reason) noexcept {
    WarnCollect(target, NavCollectWarningKind::Geometry, reason, ErrorCode::InvalidArgument);
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> WriteBox(const BodyShapeElement& element, NavElementWriter& writer) noexcept {
    if (!FiniteSize(element.halfExtent.x) || !FiniteSize(element.halfExtent.y) ||
        !FiniteSize(element.halfExtent.z)) {
        return RejectElement(writer.Target(), "a box size is not finite");
    }

    const Vec3d extent(math::Abs(element.halfExtent.x), math::Abs(element.halfExtent.y),
                       math::Abs(element.halfExtent.z));

    if (auto reserved = writer.Reserve(NavExportBoxVertices, NavExportBoxTriangles); !reserved) {
        return reserved;
    }

    for (const auto& sign : BoxCornerSigns) {
        writer.Point(Vec3d(sign[0] * extent.x, sign[1] * extent.y, sign[2] * extent.z));
    }

    for (const auto& triangle : BoxTriangles) {
        writer.Triangle(triangle[0], triangle[1], triangle[2], true);
    }

    return Result<void>::Success();
}

// UE 구·캡슐 arc(x = 0 평면)를 Z축으로 돌려 더한다(RecastNavMeshGenerator.cpp:863–1003).
// capsule이면 위 반구 고리(번호 ≤ 변 / 4)는 +length/2, 나머지는 −length/2로 옮긴다.
Result<void> WriteRound(double radius, double length, bool capsule,
                        NavElementWriter& writer) noexcept {
    if (auto reserved =
            writer.Reserve(NavExportArcVertices * NavExportArcCopies, NavExportRoundTriangles);
        !reserved) {
        return reserved;
    }

    Vec3d arc[NavExportArcVertices];
    for (uint32 ring = 0; ring < NavExportArcVertices; ++ring) {
        double angle = 0.0;
        double offset = 0.0;
        if (!capsule) {
            angle = static_cast<double>(ring) / NavExportRoundRings * math::Pi<double>;
        } else if (ring <= NavExportRoundSides / 4) {
            angle = static_cast<double>(ring) / (NavExportRoundRings - 1) * math::Pi<double>;
            offset = 0.5 * length;
        } else {
            angle = static_cast<double>(ring - 1) / (NavExportRoundRings - 1) * math::Pi<double>;
            offset = -0.5 * length;
        }

        arc[ring] = Vec3d(0.0, radius * math::Sin(angle), radius * math::Cos(angle) + offset);
    }

    // UE FRotator(0, yaw, 0) 행렬로 (0, y, z) → (−y sin, y cos, z)다.
    for (uint32 side = 0; side < NavExportArcCopies; ++side) {
        const double yaw = math::TwoPi<double> * static_cast<double>(side) / NavExportRoundSides;
        const double sine = math::Sin(yaw);
        const double cosine = math::Cos(yaw);
        for (const Vec3d& point : arc) {
            writer.Point(Vec3d(-point.y * sine, point.y * cosine, point.z));
        }
    }

    for (uint32 side = 0; side < NavExportRoundSides; ++side) {
        const uint32 a0 = side * NavExportArcVertices;
        const uint32 a1 = (side + 1) * NavExportArcVertices;
        for (uint32 ring = 0; ring < NavExportRoundRings; ++ring) {
            writer.Triangle(a0 + ring, a1 + ring, a0 + ring + 1, true);
            writer.Triangle(a1 + ring, a1 + ring + 1, a0 + ring + 1, true);
        }
    }

    return Result<void>::Success();
}

// 16변 원기둥이다(Rocks 추가 — UE 형상 원소에 없다). 꼭짓점: 아래 고리 16, 위 고리 16, 아래 중심,
// 위 중심. 감김은 처음부터 바깥이다.
Result<void> WriteCylinder(const BodyShapeElement& element, NavElementWriter& writer) noexcept {
    if (!FiniteSize(element.radius) || !FiniteSize(element.halfHeight)) {
        return RejectElement(writer.Target(), "a cylinder size is not finite");
    }

    const double radius = math::Abs(element.radius);
    const double halfHeight = math::Abs(element.halfHeight);

    if (auto reserved = writer.Reserve(NavExportCylinderVertices, NavExportCylinderTriangles);
        !reserved) {
        return reserved;
    }

    for (uint32 level = 0; level < 2; ++level) {
        const double z = level == 0 ? -halfHeight : halfHeight;
        for (uint32 side = 0; side < NavExportRoundSides; ++side) {
            const double angle =
                math::TwoPi<double> * static_cast<double>(side) / NavExportRoundSides;
            writer.Point(Vec3d(radius * math::Cos(angle), radius * math::Sin(angle), z));
        }
    }

    writer.Point(Vec3d(0.0, 0.0, -halfHeight));
    writer.Point(Vec3d(0.0, 0.0, halfHeight));
    const uint32 top = NavExportRoundSides;
    const uint32 bottomCenter = NavExportRoundSides * 2;
    const uint32 topCenter = bottomCenter + 1;
    for (uint32 side = 0; side < NavExportRoundSides; ++side) {
        const uint32 next = (side + 1) % NavExportRoundSides;
        writer.Triangle(side, next, top + next, false);
        writer.Triangle(side, top + next, top + side, false);
        writer.Triangle(topCenter, top + side, top + next, false);
        writer.Triangle(bottomCenter, next, side, false);
    }

    return Result<void>::Success();
}

// 물리 표면(원소 공간 — center·rotation 적용, 바깥 감김)을 월드로 옮겨 더한다.
Result<void> WriteSurface(const BodyShapeElement& element, const PhysicsSettings& physics,
                          NavElementWriter& writer) noexcept {
    Array<Vec3d> vertices(NavigationAllocator());
    Array<uint32> indices(NavigationAllocator());
    if (auto extracted = ExtractBodyElementSurface(element, physics, vertices, indices);
        !extracted) {
        return extracted;
    }

    if (auto reserved = writer.Reserve(vertices.Size(), indices.Size() / 3); !reserved) {
        return reserved;
    }

    for (const Vec3d& vertex : vertices) {
        writer.PlacedPoint(vertex);
    }

    for (usize i = 0; i + 2 < indices.Size(); i += 3) {
        writer.Triangle(indices[i], indices[i + 1], indices[i + 2], false);
    }

    return Result<void>::Success();
}

bool ExportsElement(const BodyShapeElement& element) noexcept {
    if (!CollisionEnabledHasQuery(element.collisionEnabled)) {
        return false;
    }

    switch (element.kind) {
    case BodyGeometryKind::Box:
    case BodyGeometryKind::Sphere:
    case BodyGeometryKind::Capsule:
    case BodyGeometryKind::Cylinder:
    case BodyGeometryKind::Convex:
        return true;
    // 삼각형 메시·heightfield는 단순 역할일 때 낸다(UE가 단순 형상을 먼저 쓴다 — 지형은 단순 mip이
    // 다르면 원소 둘을 내고 단순 쪽이 내비에 든다, PhysicsModule 12.5절).
    case BodyGeometryKind::TriangleMesh:
    case BodyGeometryKind::Heightfield:
        return element.simpleQuery;
    case BodyGeometryKind::None:
    case BodyGeometryKind::TaperedCapsule:
        return false;
    }

    return false;
}

// UE FTransform 곱(first 먼저 — shear 버림)이다.
Transform ComposeTransforms(const Transform& first, const Transform& second) noexcept {
    return Transform3d::MultiplyDiscardShear(first.ToTransform3d(), second.ToTransform3d())
        .ToTransform();
}

// 원소 transform(center·rotation)이다.
Transform ElementTransform(const BodyShapeElement& element, const Quatd& rotation) noexcept {
    return Transform(rotation, element.center, Vec3d::One());
}

Result<void> SkipModifier(const NavWarnTarget& target, const char* reason,
                          ErrorCode error) noexcept {
    WarnCollect(target, NavCollectWarningKind::Modifier, reason, error);
    return Result<void>::Failure(error);
}

// 모양 도우미 결과를 수집 규칙으로 바꾼다(거부는 Warning).
Result<void> ModifierAdded(const NavWarnTarget& target, Result<void> added,
                           const char* shape) noexcept {
    if (added || added.Error() == ErrorCode::OutOfMemory) {
        return added;
    }

    return SkipModifier(target, shape, added.Error());
}

// 원소 하나를 월드 삼각형으로 더한다(AppendBodyElementTriangles — Warning 대상 target).
Result<void> AppendTriangles(const BodyShapeElement& element, const Transform& toWorld,
                             const PhysicsSettings& physics, bool fills, NavGeometry& out,
                             const NavWarnTarget& target) noexcept {
    if (!ExportsElement(element)) {
        return Result<void>::Success();
    }

    auto rotation = element.rotation.TryNormalize();
    if (!rotation || !math::IsFinite(element.center.x) || !math::IsFinite(element.center.y) ||
        !math::IsFinite(element.center.z)) {
        return RejectElement(target, "the element center or rotation is not finite");
    }

    NavElementWriter writer(out, toWorld, element.center, rotation.Value(), fills, target);
    Result<void> written = Result<void>::Success();
    switch (element.kind) {
    case BodyGeometryKind::Box:
        written = WriteBox(element, writer);
        break;
    case BodyGeometryKind::Sphere:
        written = FiniteSize(element.radius)
                      ? WriteRound(math::Abs(element.radius), 0.0, false, writer)
                      : RejectElement(target, "a sphere size is not finite");
        break;
    case BodyGeometryKind::Capsule: {
        // Rocks halfHeight는 반구를 포함한다(UE Length = 2(halfHeight − radius)). 반경은 반높이를
        // 넘지 않는다(물리 body와 같다).
        if (!FiniteSize(element.radius) || !FiniteSize(element.halfHeight)) {
            written = RejectElement(target, "a capsule size is not finite");
            break;
        }

        const double halfHeight = math::Abs(element.halfHeight);
        const double radius = math::Min(math::Abs(element.radius), halfHeight);
        written = WriteRound(radius, 2.0 * (halfHeight - radius), true, writer);
        break;
    }
    case BodyGeometryKind::Cylinder:
        written = WriteCylinder(element, writer);
        break;
    default:
        written = WriteSurface(element, physics, writer);
        break;
    }

    if (written && !writer.WrittenFinite()) {
        WarnCollect(target, NavCollectWarningKind::Geometry,
                    "the component transform gives non-finite points", ErrorCode::InvalidArgument);
        written = Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (written) {
        writer.Keep();
    }

    return written;
}

// 원소 하나의 표면을 더한다. 샘플이 있는 heightfield는 삼각형으로 펴지 않는다(11.2절).
Result<void> AppendSurface(const BodyShapeElement& element, const Transform& toWorld,
                           const PhysicsSettings& physics, bool fills, NavGeometry& out,
                           const NavWarnTarget& target) noexcept {
    if (element.kind != BodyGeometryKind::Heightfield || !element.heightfield ||
        !ExportsElement(element)) {
        return AppendTriangles(element, toWorld, physics, fills, out, target);
    }

    auto rotation = element.rotation.TryNormalize();
    if (!rotation) {
        return RejectElement(target, "the element center or rotation is not finite");
    }

    auto added = out.AddHeightfield(element.heightfield,
                                    ElementTransform(element, rotation.Value()), toWorld, fills);
    if (!added && added.Error() != ErrorCode::OutOfMemory) {
        WarnCollect(target, NavCollectWarningKind::Geometry,
                    "the heightfield samples or the component transform are not valid",
                    added.Error());
    }

    return added;
}

// 원소 하나를 area modifier로 더한다(AppendBodyElementModifier — Warning 대상 target).
Result<void> AppendModifier(const BodyShapeElement& element, const Transform& toWorld,
                            const PhysicsSettings& physics, uint8 area, NavGeometry& out,
                            const NavWarnTarget& target) noexcept {
    switch (element.kind) {
    case BodyGeometryKind::Box:
    case BodyGeometryKind::Sphere:
    case BodyGeometryKind::Capsule:
    case BodyGeometryKind::Cylinder:
    case BodyGeometryKind::Convex:
        break;
    default:
        return Result<void>::Success();
    }

    auto rotation = element.rotation.TryNormalize();
    if (!rotation || !math::IsFinite(element.center.x) || !math::IsFinite(element.center.y) ||
        !math::IsFinite(element.center.z)) {
        return SkipModifier(target, "the element center or rotation is not finite",
                            ErrorCode::InvalidArgument);
    }

    const Transform elementToComponent = ElementTransform(element, rotation.Value());
    switch (element.kind) {
    case BodyGeometryKind::Box: {
        if (!FiniteSize(element.halfExtent.x) || !FiniteSize(element.halfExtent.y) ||
            !FiniteSize(element.halfExtent.z)) {
            return SkipModifier(target, "the box size is not finite", ErrorCode::InvalidArgument);
        }

        const Vec3d half(math::Abs(element.halfExtent.x), math::Abs(element.halfExtent.y),
                         math::Abs(element.halfExtent.z));
        Vec3d minimum;
        Vec3d maximum;
        for (uint32 corner = 0; corner < NavExportBoxVertices; ++corner) {
            const Vec3d point = elementToComponent.TransformPoint(
                Vec3d(BoxCornerSigns[corner][0] * half.x, BoxCornerSigns[corner][1] * half.y,
                      BoxCornerSigns[corner][2] * half.z));
            minimum = corner == 0
                          ? point
                          : Vec3d(math::Min(minimum.x, point.x), math::Min(minimum.y, point.y),
                                  math::Min(minimum.z, point.z));
            maximum = corner == 0
                          ? point
                          : Vec3d(math::Max(maximum.x, point.x), math::Max(maximum.y, point.y),
                                  math::Max(maximum.z, point.z));
        }

        return ModifierAdded(target,
                             out.AddBoxModifier(Box<double>(minimum, maximum), toWorld, area),
                             "the obstacle box was rejected");
    }
    case BodyGeometryKind::Sphere: {
        if (!FiniteSize(element.radius)) {
            return SkipModifier(target, "the sphere size is not finite",
                                ErrorCode::InvalidArgument);
        }

        const double radius = math::Abs(element.radius);
        const Transform offset(Quatd::Identity(), element.center - Vec3d(0.0, 0.0, radius),
                               Vec3d::One());
        return ModifierAdded(
            target,
            out.AddCylinderModifier(radius, 2.0 * radius, ComposeTransforms(offset, toWorld), area),
            "the obstacle sphere was rejected");
    }
    case BodyGeometryKind::Capsule:
    case BodyGeometryKind::Cylinder: {
        if (!FiniteSize(element.radius) || !FiniteSize(element.halfHeight)) {
            return SkipModifier(target, "the capsule or cylinder size is not finite",
                                ErrorCode::InvalidArgument);
        }

        const double halfHeight = math::Abs(element.halfHeight);
        const double radius = element.kind == BodyGeometryKind::Capsule
                                  ? math::Min(math::Abs(element.radius), halfHeight)
                                  : math::Abs(element.radius);
        const Transform down(Quatd::Identity(), Vec3d(0.0, 0.0, -halfHeight), Vec3d::One());
        const Transform placed =
            ComposeTransforms(ComposeTransforms(down, elementToComponent), toWorld);
        return ModifierAdded(target,
                             out.AddCylinderModifier(radius, 2.0 * halfHeight, placed, area),
                             "the obstacle capsule or cylinder was rejected");
    }
    default:
        break;
    }

    // Convex: 원소 공간 점(center·rotation 적용) → 컴포넌트 transform.
    Array<Vec3d> points(NavigationAllocator());
    if (element.convex && !element.convex->points.IsEmpty()) {
        if (!points.TryEnsureCapacity(element.convex->points.Size())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (const Vec3d& point : element.convex->points) {
            (void)points.TryPushBack(elementToComponent.TransformPoint(point));
        }
    } else {
        Array<uint32> indices(NavigationAllocator());
        if (auto extracted = ExtractBodyElementSurface(element, physics, points, indices);
            !extracted) {
            if (extracted.Error() == ErrorCode::OutOfMemory) {
                return extracted;
            }

            return SkipModifier(target, "the obstacle convex has no points", extracted.Error());
        }

        // 표면은 삼각형마다 꼭짓점 셋이라 같은 점이 여러 번이다 — hull의 점 합치기 전에 지운다.
        algo::Sort(points.View(), [](const Vec3d& a, const Vec3d& b) noexcept {
            return a.x != b.x ? a.x < b.x : (a.y != b.y ? a.y < b.y : a.z < b.z);
        });
        usize unique = 0;
        for (usize i = 0; i < points.Size(); ++i) {
            if (unique == 0 || points[i] != points[unique - 1]) {
                points[unique++] = points[i];
            }
        }

        (void)points.TryResize(unique);
    }

    return ModifierAdded(target, out.AddConvexModifier(points.View(), toWorld, area),
                         "the obstacle convex was rejected");
}

// 형상을 인스턴스마다 놓는 Primitive다(13.2절). geometry의 원소를 형상 공간 삼각형으로 펴고
// 인스턴스 transform과 함께 표면 하나로 더한다. 할당 실패만 돌려준다.
Result<void> CollectInstances(const PrimitiveComponent& primitive, const PhysicsSettings& physics,
                              const BodyGeometry& geometry, NavGeometry& out,
                              const NavWarnTarget& target) noexcept {
    const Transform identity = Transform::Identity();
    NavGeometry shape;
    for (const BodyShapeElement& element : geometry.View()) {
        Result<void> appended = AppendTriangles(element, identity, physics, false, shape, target);
        if (!appended && appended.Error() == ErrorCode::OutOfMemory) {
            return appended;
        }
    }

    // 형상이 없으면(메시를 아직 읽지 못함 등) 인스턴스를 훑지 않는다.
    if (shape.indices.IsEmpty()) {
        return Result<void>::Success();
    }

    Array<Transform> instances(NavigationAllocator());
    if (Result<void> listed = primitive.AppendNavigationInstances(instances); !listed) {
        return listed;
    }

    usize skipped = 0;
    auto surface =
        NavInstancedSurface::Create(Move(shape.vertices), Move(shape.indices), Move(instances),
                                    primitive.FillsCollisionUnderneathForNavigation(), &skipped);
    if (!surface) {
        if (surface.Error() == ErrorCode::OutOfMemory) {
            return Result<void>::Failure(surface.Error());
        }

        WarnCollect(target, NavCollectWarningKind::Geometry, "the instanced shape was rejected",
                    surface.Error());
        return Result<void>::Success();
    }

    if (skipped != 0) {
        WarnCollect(target, NavCollectWarningKind::Geometry,
                    "some instances have transforms that are not finite or too large",
                    ErrorCode::InvalidArgument);
    }

    return surface.Value() ? out.AddInstancedSurface(surface.Value()) : Result<void>::Success();
}

// 등록된 내비 관여 Primitive 하나의 원소를 더한다. 할당 실패만 돌려주고, 원소 오류는 Warning 뒤
// 건너뛴다.
Result<void> CollectPrimitive(const PrimitiveComponent& primitive, const PhysicsSettings& physics,
                              BodyGeometry& geometry, NavGeometry& out,
                              const NavWarnTarget& target) noexcept {
    if (!primitive.IsRegistered() || !primitive.IsNavigationRelevant()) {
        return Result<void>::Success();
    }

    geometry.Clear();
    if (auto built = primitive.BuildNavigationGeometry(geometry); !built) {
        return built;
    }

    if (primitive.HasNavigationInstances()) {
        return CollectInstances(primitive, physics, geometry, out, target);
    }

    const Transform toWorld(primitive.WorldQuaternion(), primitive.WorldLocation(),
                            primitive.WorldScale3D());
    const bool fills = primitive.FillsCollisionUnderneathForNavigation();
    for (const BodyShapeElement& element : geometry.View()) {
        Result<void> appended = AppendSurface(element, toWorld, physics, fills, out, target);
        if (!appended && appended.Error() == ErrorCode::OutOfMemory) {
            return appended;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> AppendBodyElementTriangles(const BodyShapeElement& element, const Transform& toWorld,
                                        const PhysicsSettings& physics, NavGeometry& out) noexcept {
    return AppendTriangles(element, toWorld, physics, false, out, NavWarnTarget{});
}

Result<void> AppendBodyElementModifier(const BodyShapeElement& element, const Transform& toWorld,
                                       const PhysicsSettings& physics, uint8 area,
                                       NavGeometry& out) noexcept {
    return AppendModifier(element, toWorld, physics, area, out, NavWarnTarget{});
}

namespace {

// 동적 장애물 Shape 하나의 원소마다 modifier를 더한다. 할당 실패만 돌려준다.
Result<void> CollectObstacle(const ShapeComponent& shape, const PhysicsSettings& physics,
                             const NavAreaTable& areas, BodyGeometry& geometry, NavGeometry& out,
                             const NavWarnTarget& target) noexcept {
    if (!shape.IsRegistered() || !shape.IsNavigationRelevant()) {
        return Result<void>::Success();
    }

    const Name areaName = shape.DynamicObstacleArea();
    const int area = areaName.IsNone() ? static_cast<int>(NavAreaObstacle) : areas.Find(areaName);
    if (area < 0) {
        (void)SkipModifier(target,
                           "the dynamic obstacle area name is not in the navigation area table",
                           ErrorCode::NotFound);
        return Result<void>::Success();
    }

    geometry.Clear();
    if (auto built = shape.BuildBodyGeometry(geometry); !built) {
        return built;
    }

    const Transform toWorld(shape.WorldQuaternion(), shape.WorldLocation(), shape.WorldScale3D());
    for (const BodyShapeElement& element : geometry.View()) {
        Result<void> added =
            AppendModifier(element, toWorld, physics, static_cast<uint8>(area), out, target);
        if (!added && added.Error() == ErrorCode::OutOfMemory) {
            return added;
        }
    }

    return Result<void>::Success();
}

// volume 상자의 자리에서 표면 아래 채우기를 막는다(11.3절). 할당 실패만 돌려준다.
Result<void> CollectFillMask(World& world, const NavModifierVolume& volume, NavGeometry& out,
                             const NavWarnTarget& target) noexcept {
    if (!volume.MasksFillCollisionUnderneath()) {
        return Result<void>::Success();
    }

    Result<void> added = Result<void>::Success();
    (void)world.With<BoxComponent>(volume.VolumeComponentHandle(), [&](BoxComponent& box) noexcept {
        if (!box.IsRegistered()) {
            return;
        }

        const Vec3d& extent = box.UnscaledBoxExtent();
        const Transform toWorld(box.WorldQuaternion(), box.WorldLocation(), box.WorldScale3D());
        added = ModifierAdded(target, out.AddFillMask(Box<double>(-extent, extent), toWorld),
                              "the modifier volume box was rejected");
    });
    if (!added && added.Error() == ErrorCode::OutOfMemory) {
        return added;
    }

    return Result<void>::Success();
}

// NavModifierVolume 하나를 더한다(UE ANavModifierVolume::GetNavigationData). 할당 실패만 돌려준다.
Result<void> CollectModifierVolume(World& world, const NavModifierVolume& volume,
                                   const NavAreaTable& areas, NavGeometry& out,
                                   const NavWarnTarget& target) noexcept {
    if (auto masked = CollectFillMask(world, volume, out, target); !masked) {
        return masked;
    }

    Result<NavModifierAreas> resolved =
        ResolveNavModifierAreas(areas, volume.Area(), volume.AreaToReplace());
    if (!resolved) {
        (void)SkipModifier(target,
                           resolved.Error() == ErrorCode::NotFound
                               ? "the modifier volume names an area that is not in the navigation "
                                 "area table"
                               : "the modifier volume replaces Null or LowHeight",
                           resolved.Error());
        return Result<void>::Success();
    }

    if (!resolved.Value().emits) {
        return Result<void>::Success();
    }

    const uint8 area = resolved.Value().area;
    const int replace = resolved.Value().replaceArea;

    Result<void> added = Result<void>::Success();
    (void)world.With<BoxComponent>(volume.VolumeComponentHandle(), [&](BoxComponent& box) noexcept {
        if (!box.IsRegistered()) {
            return;
        }

        const Vec3d& extent = box.UnscaledBoxExtent();
        Vec3d corners[NavExportBoxVertices];
        for (uint32 corner = 0; corner < NavExportBoxVertices; ++corner) {
            corners[corner] =
                Vec3d(BoxCornerSigns[corner][0] * extent.x, BoxCornerSigns[corner][1] * extent.y,
                      BoxCornerSigns[corner][2] * extent.z);
        }

        const Transform toWorld(box.WorldQuaternion(), box.WorldLocation(), box.WorldScale3D());
        added =
            ModifierAdded(target,
                          out.AddConvexModifier(Span<const Vec3d>(corners, NavExportBoxVertices),
                                                toWorld, area, replace),
                          "the modifier volume box was rejected");
    });
    if (!added && added.Error() == ErrorCode::OutOfMemory) {
        return added;
    }

    return Result<void>::Success();
}

// nav 관여 컴포넌트 하나의 modifier를 더한다(2.7.1절). OutOfMemory가 아닌 오류면 낸 것을 되돌리고
// 그 컴포넌트를 뺀다(Warning). 할당 실패만 돌려준다.
Result<void> CollectRelevant(World& world, const NavRelevantComponent& component,
                             const PhysicsSettings& physics, const NavAreaTable& areas,
                             NavGeometry& out, const NavWarnTarget& target) noexcept {
    if (!component.IsRegistered() || !component.navigationRelevant) {
        return Result<void>::Success();
    }

    const usize modifiers = out.modifiers.Size();
    const usize points = out.modifierPoints.Size();
    const NavModifierCollectContext context{world, areas, physics, target.warnings};
    Result<void> appended = component.AppendNavigationModifiers(context, out);
    if (appended) {
        return appended;
    }

    (void)out.modifiers.TryResize(modifiers);
    (void)out.modifierPoints.TryResize(points);
    if (appended.Error() == ErrorCode::OutOfMemory) {
        return appended;
    }

    // 원인은 오류 이름이다(area 이름·바꾸기 규칙·failsafe 크기·파생 규칙 — 2.7.1절).
    (void)SkipModifier(target, "the nav relevant component's modifiers were rejected",
                       appended.Error());
    return Result<void>::Success();
}

} // namespace

Result<void> CollectNavElements(World& world, const PhysicsSettings& physics,
                                const NavAreaTable& areas, Span<const ObjectHandle> components,
                                NavGeometry& out, NavCollectWarnings* warnings) noexcept {
    BodyGeometry geometry(NavigationAllocator());
    for (const ObjectHandle component : components) {
        const NavWarnTarget target{component, warnings};
        // 파괴 요청된 컴포넌트는 정리 단계 전에도 빠진다(UE는 Destroy 때 등록을 푼다).
        if (world.IsPendingDestroy(component)) {
            continue;
        }

        // NavModifierVolume의 선언 root 상자는 volume modifier를 낸다(NV3c).
        auto owner = world.With<Component>(
            component, [](Component& value) noexcept { return value.GetOwner(); });
        if (!owner) {
            continue;
        }

        // nav 관여 컴포넌트는 스스로 낸 area modifier다(2.7.1절).
        bool relevant = false;
        Result<void> relevantAdded = Result<void>::Success();
        (void)world.With<NavRelevantComponent>(
            component, [&](NavRelevantComponent& value) noexcept {
                relevant = true;
                relevantAdded = CollectRelevant(world, value, physics, areas, out, target);
            });
        if (!relevantAdded) {
            return relevantAdded;
        }

        if (relevant) {
            continue;
        }

        bool volumeRoot = false;
        Result<void> volumeAdded = Result<void>::Success();
        (void)world.With<NavModifierVolume>(owner.Value(), [&](NavModifierVolume& volume) noexcept {
            if (volume.VolumeComponentHandle() == component) {
                volumeRoot = true;
                volumeAdded = CollectModifierVolume(world, volume, areas, out, target);
            }
        });
        if (!volumeAdded) {
            return volumeAdded;
        }

        if (volumeRoot) {
            continue;
        }

        // 동적 장애물 Shape는 형상 대신 area modifier다(NV3c).
        bool obstacle = false;
        Result<void> modified = Result<void>::Success();
        (void)world.With<ShapeComponent>(component, [&](ShapeComponent& shape) noexcept {
            obstacle = shape.IsDynamicObstacle();
            if (obstacle) {
                modified = CollectObstacle(shape, physics, areas, geometry, out, target);
            }
        });
        if (!modified) {
            return modified;
        }

        if (obstacle) {
            continue;
        }

        Result<void> collected = Result<void>::Success();
        (void)world.With<PrimitiveComponent>(
            component, [&](PrimitiveComponent& primitive) noexcept {
                collected = CollectPrimitive(primitive, physics, geometry, out, target);
            });
        if (!collected) {
            return collected;
        }
    }

    return Result<void>::Success();
}

namespace {

// actor가 levels에 든 레벨의 것인지다.
bool IsInLevels(World& world, ObjectHandle actor, const HashSet<ObjectHandle>* levels) noexcept {
    if (levels == nullptr) {
        return false;
    }

    const Result<ObjectHandle> level = world.GetActorLevel(actor);
    return level && levels->Contains(level.Value());
}

} // namespace

Result<void> CollectNavComponentHandles(World& world, Array<ObjectHandle>& out,
                                        const HashSet<ObjectHandle>* skippedLevels) noexcept {
    Array<ObjectHandle> actors(NavigationAllocator());
    bool listed = true;
    world.ForEachActor(
        [&](ObjectHandle actor) noexcept { listed = listed && actors.TryPushBack(actor).IsOk(); });
    if (!listed) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // 파괴 요청 아닌 Actor의 컴포넌트를 handle 순서로 낸다(4.10절 NV4a2 — tile 다시 짓기의 색인
    // 질의와 같은 순서라 증분 tile = 전체 빌드 tile).
    const usize start = out.Size();
    for (const ObjectHandle actor : actors) {
        if (world.IsPendingDestroy(actor) || IsInLevels(world, actor, skippedLevels)) {
            continue;
        }

        auto count = world.GetComponents(actor, Span<ObjectHandle>());
        if (!count || count.Value() == 0) {
            continue;
        }

        const usize first = out.Size();
        if (!out.TryResize(first + count.Value())) {
            (void)out.TryResize(start);
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        (void)world.GetComponents(actor, Span<ObjectHandle>(out.Data() + first, count.Value()));
    }

    algo::Sort(Span<ObjectHandle>(out.Data() + start, out.Size() - start), &ObjectHandleLess);
    return Result<void>::Success();
}

Result<void> CollectNavGeometry(World& world, const PhysicsSettings& physics,
                                const NavAreaTable& areas, NavGeometry& out) noexcept {
    Array<ObjectHandle> components(NavigationAllocator());
    if (Result<void> listed = CollectNavComponentHandles(world, components); !listed) {
        return listed;
    }

    return CollectNavElements(world, physics, areas, components.View(), out);
}

namespace {

// actor가 NavMeshBoundsVolume이면 그 상자 component를 boxes 뒤에 더한다(파괴 요청된 volume은
// 정리 단계 전에도 빠진다 — 형상 수집과 같다). 할당 실패면 거짓이다.
bool ListBoundsBox(World& world, ObjectHandle actor, Array<ObjectHandle>& boxes) noexcept {
    if (world.IsPendingDestroy(actor)) {
        return true;
    }

    bool listed = true;
    (void)world.With<NavMeshBoundsVolume>(actor, [&](NavMeshBoundsVolume& volume) noexcept {
        listed = boxes.TryPushBack(volume.BoundsComponentHandle()).IsOk();
    });
    return listed;
}

Result<void> AppendBoundsBoxes(World& world, Span<const ObjectHandle> boxes,
                               Array<Box<double>>& out) noexcept {
    for (const ObjectHandle handle : boxes) {
        Result<void> added = Result<void>::Success();
        (void)world.With<BoxComponent>(handle, [&](BoxComponent& box) noexcept {
            if (!box.IsRegistered()) {
                return;
            }

            const Transform toWorld(box.WorldQuaternion(), box.WorldLocation(), box.WorldScale3D());
            const Vec3d& extent = box.UnscaledBoxExtent();
            Vec3d minimum;
            Vec3d maximum;
            for (uint32 corner = 0; corner < NavExportBoxVertices; ++corner) {
                const Vec3d point = toWorld.TransformPoint(Vec3d(
                    BoxCornerSigns[corner][0] * extent.x, BoxCornerSigns[corner][1] * extent.y,
                    BoxCornerSigns[corner][2] * extent.z));
                minimum = corner == 0
                              ? point
                              : Vec3d(math::Min(minimum.x, point.x), math::Min(minimum.y, point.y),
                                      math::Min(minimum.z, point.z));
                maximum = corner == 0
                              ? point
                              : Vec3d(math::Max(maximum.x, point.x), math::Max(maximum.y, point.y),
                                      math::Max(maximum.z, point.z));
            }

            added = out.TryPushBack(Box<double>(minimum, maximum));
        });
        if (!added) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> CollectNavBounds(World& world, Array<Box<double>>& out,
                              const HashSet<ObjectHandle>* skippedLevels) noexcept {
    Array<ObjectHandle> boxes(NavigationAllocator());
    bool listed = true;
    world.ForEachActor([&](ObjectHandle actor) noexcept {
        listed = listed &&
                 (IsInLevels(world, actor, skippedLevels) || ListBoundsBox(world, actor, boxes));
    });
    if (!listed) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return AppendBoundsBoxes(world, boxes.View(), out);
}

Result<void> CollectLevelNavBounds(World& world, ObjectHandle level,
                                   Array<Box<double>>& out) noexcept {
    Array<ObjectHandle> actors(NavigationAllocator());
    auto copied = world.With<Level>(
        level, [&](Level& value) noexcept { return actors.TryAppend(value.Actors()).IsOk(); });
    if (!copied) {
        return Result<void>::Failure(
            copied.Error() == ErrorCode::TypeMismatch ? ErrorCode::StaleHandle : copied.Error());
    }

    if (!copied.Value()) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    Array<ObjectHandle> boxes(NavigationAllocator());
    for (const ObjectHandle actor : actors) {
        if (!ListBoundsBox(world, actor, boxes)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return AppendBoundsBoxes(world, boxes.View(), out);
}

} // namespace rocks
