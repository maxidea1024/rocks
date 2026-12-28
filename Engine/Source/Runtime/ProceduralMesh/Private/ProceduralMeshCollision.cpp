// 절차 메시 컴포넌트의 충돌이다(Docs/Design/DynamicMesh 4.3절).
#include "SolidShapeChecks.h"

#include <Base/NumericLimits.h>
#include <Core/Move.h>
#include <Physics/WorldPhysicsSettings.h>
#include <ProceduralMesh/ProceduralMeshComponent.generated.h>
#include <ProceduralMesh/ProceduralMeshComponent.h>
#include <ProceduralMesh/RuntimeCollisionConvex.h>
#include <ProceduralMesh/RuntimeCollisionShape.h>
#include <World/Physics/BodyShapeElement.h>
#include <World/Physics/TriangleMeshData.h>
#include <World/Physics/TriangleUvData.h>
#include <World/World.h>

namespace rocks {
namespace {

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

bool ProceduralMeshComponent::IsCollisionConvexUsable(usize index) const noexcept {
    return index < collisionConvexes_.Size() &&
           detail::IsSolidConvex(collisionConvexes_[index].points.View());
}

void ProceduralMeshComponent::CommitConvexes() noexcept {
    ++contentRevision_;
    UpdateCollisionShape(CollisionChange::Shape);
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
    UpdateCollisionShape(CollisionChange::Shape);
}

int32 ProceduralMeshComponent::SectionFromCollisionFace(int32 face) const noexcept {
    // body가 쓰는 형상에서 찾는다. 구간을 바꾼 뒤 새 형상을 기다리는 동안에도 맞는다.
    const RuntimeCollisionShape* shape = face < 0 ? nullptr : BodyCollisionShape();
    const TriangleMeshData* triangles = shape != nullptr ? shape->Triangles() : nullptr;
    const auto at = static_cast<usize>(face);
    return triangles != nullptr && at < triangles->materialSlots.Size()
               ? static_cast<int32>(triangles->materialSlots[at])
               : -1;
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

bool ProceduralMeshComponent::HasCollisionTriangles() const noexcept {
    for (usize index = 0; index < sections_.Size(); ++index) {
        if (IsCollisionSection(index)) {
            return true;
        }
    }

    return false;
}

Result<void>
ProceduralMeshComponent::AppendCollisionTriangles(RuntimeCollisionShape& shape) const noexcept {
    usize indexCount = 0;
    for (usize index = 0; index < sections_.Size(); ++index) {
        indexCount += IsCollisionSection(index) ? sections_[index].indices.Size() : 0;
    }

    Allocator& allocator = shape.elements.GetAllocator();
    auto made = SharedPtr<TriangleMeshData>::TryMake(allocator, allocator);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    TriangleMeshData& mesh = *made.Value();
    if (auto appended = AppendCollisionVertices(mesh.vertices); !appended) {
        return appended;
    }
    if (auto reserved = mesh.indices.TryReserve(indexCount); !reserved) {
        return reserved;
    }
    if (auto reserved = mesh.materialSlots.TryReserve(indexCount / 3); !reserved) {
        return reserved;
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

    BodyShapeElement element = BodyShapeElement::DeformableTriangleMesh(Move(made.Value()));
    element.doubleSided = true;
    element.simpleQuery = useComplexAsSimpleCollision_;
    element.motionRule = useComplexAsSimpleCollision_ ? BodyElementMotionRule::NoSimpleWhenDynamic
                                                      : BodyElementMotionRule::None;
    return shape.elements.TryPushBack(element);
}

Result<void>
ProceduralMeshComponent::AppendCollisionUvs(RuntimeCollisionShape& shape) const noexcept {
    Allocator& allocator = shape.elements.GetAllocator();
    auto made = SharedPtr<TriangleUvData>::TryMake(allocator, allocator);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    BodyShapeElement& element = shape.elements.Last();
    TriangleUvData& data = *made.Value();
    // UE처럼 UV 채널 0만 둔다.
    data.channelCount = 1;
    data.triangleCount =
        static_cast<uint32>(element.triangles->indices.Size() / TriangleMeshIndicesPerTriangle);
    if (auto reserved = data.uvs.TryReserve(element.triangles->indices.Size()); !reserved) {
        return reserved;
    }

    for (usize section = 0; section < sections_.Size(); ++section) {
        if (!IsCollisionSection(section)) {
            continue;
        }

        const Array<ProceduralMeshVertex>& vertices = sections_[section].vertices;
        const Span<const uint32> indices = sections_[section].indices.View();
        for (usize first = 0; first < indices.Size(); first += 3) {
            // 모서리 차례는 AppendCollisionTriangles와 같다. 자리를 앞에서 잡았으므로 실패하지
            // 않는다.
            const Vec2 corners[] = {vertices[indices[first]].uv0, vertices[indices[first + 2]].uv0,
                                    vertices[indices[first + 1]].uv0};
            (void)data.uvs.TryAppend(Span<const Vec2>(corners));
        }
    }

    element.triangleUvs = SharedPtr<const TriangleUvData>(Move(made.Value()));
    return Result<void>::Success();
}

Result<void>
ProceduralMeshComponent::AppendCollisionHulls(RuntimeCollisionShape& shape) const noexcept {
    const bool complexAsSimple = useComplexAsSimpleCollision_ && HasCollisionTriangles();
    for (const ProceduralCollisionConvex& convex : collisionConvexes_) {
        // 읽어 온 값이 온전하지 않으면 뺀다(MeasureSections가 알렸다).
        if (!detail::IsSolidConvex(convex.points.View())) {
            continue;
        }

        auto hull = MakeCollisionConvexElement(convex.points.View(), shape.elements.GetAllocator());
        if (!hull) {
            return Result<void>::Failure(hull.Error());
        }

        BodyShapeElement element = Move(hull.Value());
        element.complexQuery = false;
        // 삼각형은 움직이는 body에서 부딪치지 못하므로 그때만 볼록체가 대신한다(정적 메시와 같다).
        element.motionRule =
            complexAsSimple ? BodyElementMotionRule::DynamicOnly : BodyElementMotionRule::None;
        if (auto added = shape.elements.TryPushBack(element); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void>
ProceduralMeshComponent::BuildCollisionShape(RuntimeCollisionShape& shape) const noexcept {
    if (auto added = AppendCollisionHulls(shape); !added) {
        return added;
    }
    if (!HasCollisionTriangles()) {
        return Result<void>::Success();
    }
    if (auto added = AppendCollisionTriangles(shape); !added) {
        return added;
    }
    // 등록하는 중에도 body를 만든다. 그때는 아직 IsRegistered()가 거짓이다.
    return HasWorld() && WorldPhysicsSettings(GetWorld()).supportUvFromHitResults
               ? AppendCollisionUvs(shape)
               : Result<void>::Success();
}

} // namespace rocks
