// 절차 메시 컴포넌트의 충돌이다(Docs/Design/DynamicMesh 4.3절).
#include "ProceduralMeshLog.h"
#include "SolidShapeChecks.h"

#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <ProceduralMesh/ProceduralMeshComponent.generated.h>
#include <ProceduralMesh/ProceduralMeshComponent.h>
#include <World/Physics/BodyShapeElement.h>
#include <World/Physics/ConvexHullPoints.h>
#include <World/Physics/PhysicsScene.h>
#include <World/World.h>

namespace rocks {
namespace {

static_assert(detail::MinConvexPoints == ConvexHullMinPoints,
              "the convex check must use the smallest hull of the physics scene");

// 삼각형 메시가 원소 하나를 쓴다.
static_assert(ProceduralMeshComponent::MaxCollisionConvexes == BodyGeometryMaxElements - 1,
              "the convex limit must leave one body element for the triangles");

Result<void> AppendConvexCopy(Span<const Vec3> points,
                              Array<ProceduralCollisionConvex>& convexes) noexcept {
    ProceduralCollisionConvex convex(convexes.GetAllocator());
    if (auto appended = convex.points.TryAppend(points); !appended) {
        return appended;
    }
    return convexes.TryPushBack(Move(convex));
}

Result<SharedPtr<ConvexHullPoints>> MakeHullPoints(Span<const Vec3> points,
                                                   Allocator& allocator) noexcept {
    auto hull = SharedPtr<ConvexHullPoints>::TryMake(allocator, allocator);
    if (!hull) {
        return hull;
    }
    if (auto reserved = hull.Value()->points.TryReserve(points.Size()); !reserved) {
        return Result<SharedPtr<ConvexHullPoints>>::Failure(reserved.Error());
    }
    for (const Vec3& point : points) {
        // 자리를 앞에서 잡았으므로 실패하지 않는다.
        (void)hull.Value()->points.TryPushBack(Vec3d(point));
    }

    return hull;
}

} // namespace

Result<void> ProceduralMeshComponent::AddCollisionConvexMesh(Span<const Vec3> points) noexcept {
    if (!detail::IsSolidConvex(points)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }
    if (collisionConvexes_.Size() >= MaxCollisionConvexes) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }
    if (auto ready = CheckNotifyAccess(); !ready) {
        return ready;
    }
    if (auto appended = AppendConvexCopy(points, collisionConvexes_); !appended) {
        return appended;
    }

    CommitConvexes();
    return Result<void>::Success();
}

Result<void> ProceduralMeshComponent::ClearCollisionConvexMeshes() noexcept {
    if (collisionConvexes_.IsEmpty()) {
        return Result<void>::Success();
    }
    if (auto ready = CheckNotifyAccess(); !ready) {
        return ready;
    }

    collisionConvexes_.Clear();
    CommitConvexes();
    return Result<void>::Success();
}

Result<void> ProceduralMeshComponent::SetCollisionConvexMeshes(
    Span<const ProceduralCollisionConvex> convexes) noexcept {
    if (convexes.Size() > MaxCollisionConvexes) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }
    for (const ProceduralCollisionConvex& convex : convexes) {
        if (!detail::IsSolidConvex(convex.points.View())) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }
    if (auto ready = CheckNotifyAccess(); !ready) {
        return ready;
    }

    Array<ProceduralCollisionConvex> copies(collisionConvexes_.GetAllocator());
    for (const ProceduralCollisionConvex& convex : convexes) {
        if (auto appended = AppendConvexCopy(convex.points.View(), copies); !appended) {
            return appended;
        }
    }

    collisionConvexes_ = Move(copies);
    CommitConvexes();
    return Result<void>::Success();
}

void ProceduralMeshComponent::CommitConvexes() noexcept {
    ++contentRevision_;
    RefreshCollision();
    if (auto notified = NotifyChanged<&ProceduralMeshComponent::collisionConvexes_>(); !notified) {
        WarnFieldNotify(notified.Error());
    }
}

void ProceduralMeshComponent::SetUseComplexAsSimpleCollision(bool enabled) noexcept {
    if (useComplexAsSimpleCollision_ == enabled) {
        return;
    }

    ChangeFieldNow(EditEffect::Rebuild, &ProceduralMeshComponent::AssignUseComplexAsSimpleCollision,
                   enabled);
    RefreshCollision();
}

int32 ProceduralMeshComponent::SectionFromCollisionFace(int32 face) const noexcept {
    if (face < 0) {
        return -1;
    }

    auto left = static_cast<usize>(face);
    for (usize index = 0; index < sections_.Size(); ++index) {
        if (!IsCollisionSection(index)) {
            continue;
        }

        const usize triangleCount = sections_[index].indices.Size() / 3;
        if (left < triangleCount) {
            return static_cast<int32>(index);
        }
        left -= triangleCount;
    }

    return -1;
}

bool ProceduralMeshComponent::IsCollisionSection(usize index) const noexcept {
    return IsSectionUsable(index) && sectionStates_[index].hasSurface &&
           sections_[index].collisionEnabled;
}

Result<void>
ProceduralMeshComponent::AppendCollisionVertices(Array<Vec3d>& vertices) const noexcept {
    usize count = vertices.Size();
    for (usize index = 0; index < sections_.Size(); ++index) {
        count += IsCollisionSection(index) ? sections_[index].vertices.Size() : 0;
    }

    if (count > NumericLimits<uint32>::Max()) {
        return Result<void>::Failure(ErrorCode::Overflow);
    }
    if (auto reserved = vertices.TryReserve(count); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < sections_.Size(); ++index) {
        if (!IsCollisionSection(index)) {
            continue;
        }
        for (const ProceduralMeshVertex& vertex : sections_[index].vertices) {
            // 자리를 앞에서 잡았으므로 실패하지 않는다.
            (void)vertices.TryPushBack(Vec3d(vertex.position));
        }
    }

    return Result<void>::Success();
}

Result<SharedPtr<TriangleMeshData>> ProceduralMeshComponent::CollisionTriangles() const noexcept {
    using MeshResult = Result<SharedPtr<TriangleMeshData>>;
    if (collisionTriangles_) {
        return MeshResult::Success(SharedPtr<TriangleMeshData>(collisionTriangles_));
    }

    usize indexCount = 0;
    for (usize index = 0; index < sections_.Size(); ++index) {
        indexCount += IsCollisionSection(index) ? sections_[index].indices.Size() : 0;
    }
    if (indexCount == 0) {
        return MeshResult::Success(SharedPtr<TriangleMeshData>());
    }

    Allocator& allocator = sections_.GetAllocator();
    auto made = SharedPtr<TriangleMeshData>::TryMake(allocator, allocator);
    if (!made) {
        return made;
    }

    TriangleMeshData& mesh = *made.Value();
    if (auto appended = AppendCollisionVertices(mesh.vertices); !appended) {
        return MeshResult::Failure(appended.Error());
    }
    if (auto reserved = mesh.indices.TryReserve(indexCount); !reserved) {
        return MeshResult::Failure(reserved.Error());
    }
    if (auto reserved = mesh.materialSlots.TryReserve(indexCount / 3); !reserved) {
        return MeshResult::Failure(reserved.Error());
    }

    uint32 firstVertex = 0;
    for (usize section = 0; section < sections_.Size(); ++section) {
        if (!IsCollisionSection(section)) {
            continue;
        }

        const Span<const uint32> indices = sections_[section].indices.View();
        for (usize first = 0; first < indices.Size(); first += 3) {
            // 물리는 렌더와 앞면 차례가 반대다(TriangleMeshData 설명). 자리를 앞에서 잡았으므로
            // 실패하지 않는다.
            const uint32 triangle[] = {firstVertex + indices[first],
                                       firstVertex + indices[first + 2],
                                       firstVertex + indices[first + 1]};
            (void)mesh.indices.TryAppend(Span<const uint32>(triangle));
            (void)mesh.materialSlots.TryPushBack(static_cast<uint16>(section));
        }
        firstVertex += static_cast<uint32>(sections_[section].vertices.Size());
    }

    collisionTriangles_ = Move(made.Value());
    return MeshResult::Success(SharedPtr<TriangleMeshData>(collisionTriangles_));
}

Result<void> ProceduralMeshComponent::BuildBodyGeometry(BodyGeometry& geometry) const noexcept {
    auto triangles = CollisionTriangles();
    if (!triangles) {
        return Result<void>::Failure(triangles.Error());
    }

    const bool complexAsSimple =
        useComplexAsSimpleCollision_ && static_cast<bool>(triangles.Value());
    for (const ProceduralCollisionConvex& convex : collisionConvexes_) {
        // 읽어 온 값이 온전하지 않으면 뺀다(MeasureSections가 알렸다).
        if (!detail::IsSolidConvex(convex.points.View())) {
            continue;
        }

        auto hull = MakeHullPoints(convex.points.View(), collisionConvexes_.GetAllocator());
        if (!hull) {
            return Result<void>::Failure(hull.Error());
        }

        BodyShapeElement element = BodyShapeElement::RuntimeConvex(Move(hull.Value()));
        element.complexQuery = false;
        // 삼각형은 움직이는 body에서 부딪치지 못하므로 그때만 볼록체가 대신한다(정적 메시와 같다).
        element.motionRule =
            complexAsSimple ? BodyElementMotionRule::DynamicOnly : BodyElementMotionRule::None;
        if (auto added = geometry.Add(element); !added) {
            return added;
        }
    }

    if (!triangles.Value()) {
        return Result<void>::Success();
    }

    BodyShapeElement element = BodyShapeElement::DeformableTriangleMesh(Move(triangles.Value()));
    element.doubleSided = true;
    element.simpleQuery = complexAsSimple;
    element.motionRule =
        complexAsSimple ? BodyElementMotionRule::NoSimpleWhenDynamic : BodyElementMotionRule::None;
    return geometry.Add(element);
}

Result<void>
ProceduralMeshComponent::BuildTriangleMaterials(Array<BodyMaterial>& out) const noexcept {
    if (sections_.IsEmpty() || HasOverrideBodyMaterial()) {
        return Result<void>::Success();
    }
    if (auto reserved = out.TryEnsureCapacity(out.Size() + sections_.Size()); !reserved) {
        return reserved;
    }

    for (usize slot = 0; slot < sections_.Size(); ++slot) {
        const BodyMaterial* material = OverrideSlotBodyMaterial(slot);
        // 자리를 앞에서 잡았으므로 실패하지 않는다.
        (void)out.TryPushBack(material != nullptr ? *material : BodyMaterial{});
    }

    return Result<void>::Success();
}

void ProceduralMeshComponent::RefreshCollision() noexcept {
    collisionTriangles_.Reset();
    vertexMoveFailed_ = false;
    // 형상을 바꾸는 동안 겹침 이벤트를 받은 코드가 이 메시를 다시 바꿀 수 있다. 나중 것의 결과가
    // 지금 형상이다.
    const uint32 refresh = ++bodyRefreshes_;
    const bool refreshed = RefreshBodyGeometry();
    if (refresh == bodyRefreshes_) {
        bodyShapeStale_ = !refreshed;
    }
    if (IsRegistered()) {
        // 구간 수가 바뀌면 삼각형 슬롯 재질 표의 길이도 바뀐다. 형상만 바꾼 body는 앞 표를 쓴다.
        RefreshBodyContactMaterial();
    }
}

Result<void> ProceduralMeshComponent::CreateSystemState(SystemStateKind kind) noexcept {
    auto created = MeshComponent::CreateSystemState(kind);
    if (kind != SystemStateKind::Physics) {
        return created;
    }
    if (created || created.Error() == ErrorCode::OutOfMemory) {
        bodyRejected_ = false;
        return created;
    }

    // 매 프레임 바꾸는 메시가 같은 것을 되풀이해 알리지 않는다.
    if (bodyRejected_) {
        return Result<void>::Success();
    }

    bodyRejected_ = true;
    // 여기서 실패를 돌려주면 등록이 실패하고 컴포넌트가 지워져, 읽어 온 구간까지 잃는다. body 없이
    // 두면 다음에 형상을 바꿀 때 다시 만든다.
    LogContextScope context("World", GetWorld().Name());
    Log::Error(LogProceduralMesh,
               "Procedural mesh component #{Slot} has no collision: its shape was rejected "
               "({Error}). Changing its sections or convexes tries again",
               Handle().slot, ErrorCodeName(created.Error()));
    return Result<void>::Success();
}

bool ProceduralMeshComponent::HasWeldedParts() noexcept {
    Array<ObjectHandle> parts(sections_.GetAllocator());
    // 셀 수 없으면 있는 것으로 보고 형상을 통째로 바꾼다.
    return !CollectWeldedParts(BodyHandle(), parts) || !parts.IsEmpty();
}

void ProceduralMeshComponent::MoveCollisionVertices() noexcept {
    collisionTriangles_.Reset();
    if (!IsRegistered()) {
        return;
    }

    PhysicsScene* scene = GetWorld().GetPhysicsScene();
    // 정점만 보내는 것은 혼자 쓰는 body가 지금과 같은 삼각형을 가지고 있을 때다.
    if (scene == nullptr || BodyHandle().IsNull() || IsWelded() || bodyShapeStale_ ||
        HasWeldedParts()) {
        RefreshCollision();
        return;
    }

    Array<Vec3d> vertices(sections_.GetAllocator());
    auto gathered = AppendCollisionVertices(vertices);
    const Result<void> moved =
        gathered ? scene->ReplaceDeformableVertices(BodyHandle(), vertices.View()) : Move(gathered);
    if (moved) {
        vertexMoveFailed_ = false;
    } else if (!vertexMoveFailed_) {
        vertexMoveFailed_ = true;
        LogContextScope context("World", GetWorld().Name());
        Log::Warning(
            LogProceduralMesh,
            "Procedural mesh component #{Slot} could not move its collision mesh: {Error}; "
            "keeping the previous shape until an update succeeds",
            Handle().slot, ErrorCodeName(moved.Error()));
    }

    UpdateOverlaps();
    NotifyNavigationDataChanged();
}

} // namespace rocks
