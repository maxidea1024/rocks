// 절차 메시 컴포넌트의 충돌이다(Docs/Design/DynamicMesh 4.3절).
#include "ProceduralCollisionShape.h"
#include "ProceduralMeshCookSubsystem.h"
#include "ProceduralMeshLog.h"
#include "SolidShapeChecks.h"

#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Physics/WorldPhysicsSettings.h>
#include <ProceduralMesh/ProceduralMeshComponent.generated.h>
#include <ProceduralMesh/ProceduralMeshComponent.h>
#include <World/Physics/BodyShapeElement.h>
#include <World/Physics/ConvexHullPoints.h>
#include <World/Physics/PhysicsScene.h>
#include <World/Physics/TriangleMeshData.h>
#include <World/Physics/TriangleUvData.h>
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

bool ProceduralMeshComponent::IsCollisionConvexUsable(usize index) const noexcept {
    return index < collisionConvexes_.Size() &&
           detail::IsSolidConvex(collisionConvexes_[index].points.View());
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

void ProceduralMeshComponent::SetUseAsyncCooking(bool enabled) noexcept {
    if (useAsyncCooking_ == enabled) {
        return;
    }

    ChangeFieldNow(EditEffect::Rebuild, &ProceduralMeshComponent::AssignUseAsyncCooking, enabled);
    if (!useAsyncCooking_) {
        BuildPendingCollision();
    }
}

void ProceduralMeshComponent::BuildPendingCollision() noexcept {
    if (IsCollisionPending()) {
        BuildCollisionNow();
    }
}

int32 ProceduralMeshComponent::SectionFromCollisionFace(int32 face) const noexcept {
    // body가 쓰는 형상에서 찾는다. 구간을 바꾼 뒤 새 형상을 기다리는 동안에도 맞는다.
    if (face < 0 || !EnsureCollisionShape() || !collisionShape_) {
        return -1;
    }

    const TriangleMeshData* triangles = collisionShape_->Triangles();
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
ProceduralMeshComponent::AppendCollisionTriangles(detail::ProceduralCollisionShape& shape,
                                                  Allocator& allocator) const noexcept {
    usize indexCount = 0;
    for (usize index = 0; index < sections_.Size(); ++index) {
        indexCount += IsCollisionSection(index) ? sections_[index].indices.Size() : 0;
    }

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

Result<void> ProceduralMeshComponent::AppendCollisionUvs(detail::ProceduralCollisionShape& shape,
                                                         Allocator& allocator) const noexcept {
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

Result<void> ProceduralMeshComponent::AppendCollisionHulls(detail::ProceduralCollisionShape& shape,
                                                           Allocator& allocator) const noexcept {
    const bool complexAsSimple = useComplexAsSimpleCollision_ && HasCollisionTriangles();
    for (const ProceduralCollisionConvex& convex : collisionConvexes_) {
        // 읽어 온 값이 온전하지 않으면 뺀다(MeasureSections가 알렸다).
        if (!detail::IsSolidConvex(convex.points.View())) {
            continue;
        }

        auto hull = MakeHullPoints(convex.points.View(), allocator);
        if (!hull) {
            return Result<void>::Failure(hull.Error());
        }

        BodyShapeElement element = BodyShapeElement::RuntimeConvex(Move(hull.Value()));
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

Result<SharedPtr<detail::ProceduralCollisionShape>>
ProceduralMeshComponent::MakeCollisionShape(Allocator& allocator) const noexcept {
    using ShapeResult = Result<SharedPtr<detail::ProceduralCollisionShape>>;
    auto made = SharedPtr<detail::ProceduralCollisionShape>::TryMake(allocator, allocator);
    if (!made) {
        return made;
    }

    made.Value()->sectionCount = sections_.Size();
    if (auto added = AppendCollisionHulls(*made.Value(), allocator); !added) {
        return ShapeResult::Failure(added.Error());
    }
    if (HasCollisionTriangles()) {
        if (auto added = AppendCollisionTriangles(*made.Value(), allocator); !added) {
            return ShapeResult::Failure(added.Error());
        }
        // 등록하는 중에도 body를 만든다. 그때는 아직 IsRegistered()가 거짓이다.
        if (HasWorld() && WorldPhysicsSettings(GetWorld()).supportUvFromHitResults) {
            if (auto added = AppendCollisionUvs(*made.Value(), allocator); !added) {
                return ShapeResult::Failure(added.Error());
            }
        }
    }

    return made;
}

Result<void> ProceduralMeshComponent::EnsureCollisionShape() const noexcept {
    if (collisionShape_ || IsCollisionPending()) {
        return Result<void>::Success();
    }

    auto made = MakeCollisionShape(sections_.GetAllocator());
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    collisionShape_ = Move(made.Value());
    return Result<void>::Success();
}

Result<void> ProceduralMeshComponent::BuildBodyGeometry(BodyGeometry& geometry) const noexcept {
    if (auto ready = EnsureCollisionShape(); !ready) {
        return ready;
    }
    if (!collisionShape_) {
        return Result<void>::Success();
    }
    if (!collisionShape_->movedVertices.IsEmpty()) {
        auto moved = detail::WithVertices(*collisionShape_, collisionShape_->movedVertices.View(),
                                          sections_.GetAllocator());
        if (!moved) {
            return Result<void>::Failure(moved.Error());
        }

        collisionShape_ = Move(moved.Value());
    }

    for (const BodyShapeElement& element : collisionShape_->elements) {
        if (auto added = geometry.Add(element); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void>
ProceduralMeshComponent::BuildTriangleMaterials(Array<BodyMaterial>& out) const noexcept {
    // 새 형상을 기다리는 동안 body의 삼각형은 지운 구간의 번호도 쓴다.
    const usize slots =
        math::Max(sections_.Size(), collisionShape_ ? collisionShape_->sectionCount : 0);
    if (slots == 0 || HasOverrideBodyMaterial()) {
        return Result<void>::Success();
    }
    if (auto reserved = out.TryEnsureCapacity(out.Size() + slots); !reserved) {
        return reserved;
    }

    for (usize slot = 0; slot < slots; ++slot) {
        const BodyMaterial* material = OverrideSlotBodyMaterial(slot);
        // 자리를 앞에서 잡았으므로 실패하지 않는다.
        (void)out.TryPushBack(material != nullptr ? *material : BodyMaterial{});
    }

    return Result<void>::Success();
}

void ProceduralMeshComponent::RefreshCollision() noexcept {
    if (!QueueCook()) {
        BuildCollisionNow();
    }
}

void ProceduralMeshComponent::BuildCollisionNow() noexcept {
    SharedPtr<detail::ProceduralCollisionShape> previous = Move(collisionShape_);
    DropCollisionShape();
    ApplyCollisionShape(Move(previous));
}

void ProceduralMeshComponent::DropCollisionShape() noexcept {
    if (cookState_ == CookState::Running) {
        ProceduralMeshCookSubsystem* cooks = GetWorld().GetSubsystem<ProceduralMeshCookSubsystem>();
        if (cooks != nullptr) {
            cooks->Cancel(Handle(), cookTicket_);
        }
    }

    cookState_ = CookState::Idle;
    cookChange_ = CollisionChange::None;
    ++cookTicket_;
    collisionShape_.Reset();
}

bool ProceduralMeshComponent::QueueCook() noexcept {
    ProceduralMeshCookSubsystem* cooks =
        useAsyncCooking_ && IsRegistered() ? GetWorld().GetSubsystem<ProceduralMeshCookSubsystem>()
                                           : nullptr;
    if (cooks == nullptr || !cooks->CanCook()) {
        return false;
    }
    if (cookState_ == CookState::Running) {
        cookChange_ = CollisionChange::Shape;
        return true;
    }
    if (cookState_ == CookState::Idle) {
        if (!cooks->Queue(Handle())) {
            return false;
        }

        cookState_ = CookState::Queued;
    }

    return true;
}

uint32 ProceduralMeshComponent::StartCook() noexcept {
    cookState_ = CookState::Running;
    cookChange_ = CollisionChange::None;
    return ++cookTicket_;
}

void ProceduralMeshComponent::FinishCook(
    uint32 ticket, ErrorCode error, SharedPtr<detail::ProceduralCollisionShape>&& shape) noexcept {
    if (cookState_ != CookState::Running || ticket != cookTicket_) {
        return;
    }
    // 스케줄러가 작업을 돌리지 않고 끝냈다.
    if (error == ErrorCode::Cancelled) {
        BuildCollisionNow();
        return;
    }

    const CollisionChange change = cookChange_;
    cookState_ = CookState::Idle;
    cookChange_ = CollisionChange::None;
    if (error == ErrorCode::None) {
        cookFailed_ = false;
        SharedPtr<detail::ProceduralCollisionShape> previous = Move(collisionShape_);
        collisionShape_ = Move(shape);
        ApplyCollisionShape(Move(previous));
    } else {
        ReportCookFailure(error);
        // body의 삼각형이 지금 구간과 다르다. 다음에 위치만 바꿔도 형상을 통째로 다시 만든다.
        bodyShapeStale_ = true;
        if (!collisionShape_) {
            // 거부된 값으로 body를 다시 만들어 보지 않게 빈 형상을 둔다.
            shape->elements.Clear();
            collisionShape_ = Move(shape);
        }
    }

    // 형상을 바꾸는 동안 난 이벤트가 등록을 풀 수 있다.
    if (!IsRegistered() || change == CollisionChange::None) {
        return;
    }
    if (change == CollisionChange::Shape) {
        RefreshCollision();
    } else {
        MoveCollisionVertices();
    }
}

void ProceduralMeshComponent::ReportCookFailure(ErrorCode error) noexcept {
    if (cookFailed_) {
        return;
    }

    cookFailed_ = true;
    LogContextScope context("World", GetWorld().Name());
    Log::Warning(LogProceduralMesh,
                 "Procedural mesh component #{Slot} could not build its collision on a worker "
                 "thread: {Error}; keeping the previous shape until its sections or convexes "
                 "change",
                 Handle().slot, ErrorCodeName(error));
}

void ProceduralMeshComponent::ApplyCollisionShape(
    SharedPtr<detail::ProceduralCollisionShape>&& previous) noexcept {
    vertexMoveFailed_ = false;
    // 형상을 바꾸는 동안 겹침 이벤트를 받은 코드가 이 메시를 다시 바꿀 수 있다. 나중 것의 결과가
    // 지금 형상이다.
    const uint32 refresh = ++bodyRefreshes_;
    const bool refreshed = RefreshBodyGeometry();
    if (refresh == bodyRefreshes_) {
        bodyShapeStale_ = !refreshed;
        // body가 앞 형상을 그대로 쓴다. 면의 구간과 재질도 그 형상에서 찾는다.
        if (!refreshed && previous && !BodyHandle().IsNull()) {
            collisionShape_ = Move(previous);
        }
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

Result<void> ProceduralMeshComponent::SendCollisionVertices(PhysicsScene& scene) noexcept {
    Array<Vec3d> vertices(sections_.GetAllocator());
    if (auto gathered = AppendCollisionVertices(vertices); !gathered) {
        return gathered;
    }

    if (auto sent = scene.ReplaceDeformableVertices(BodyHandle(), vertices.View()); !sent) {
        return sent;
    }

    // body를 다른 까닭으로 다시 만들 때도 새 정점을 쓴다.
    collisionShape_->movedVertices = Move(vertices);
    return Result<void>::Success();
}

void ProceduralMeshComponent::MoveCollisionVertices() noexcept {
    // 만드는 중인 형상은 앞 위치다. 끝난 뒤에 새 위치를 보낸다. 아직 보내지 않은 작업은 보낼 때의
    // 값을 쓴다.
    if (IsCollisionPending()) {
        if (cookState_ == CookState::Running && cookChange_ == CollisionChange::None) {
            cookChange_ = CollisionChange::Vertices;
        }
        return;
    }
    if (!IsRegistered()) {
        collisionShape_.Reset();
        return;
    }

    PhysicsScene* scene = GetWorld().GetPhysicsScene();
    // 정점만 보내는 것은 혼자 쓰는 body가 지금과 같은 삼각형을 가지고 있을 때다.
    if (scene == nullptr || BodyHandle().IsNull() || IsWelded() || bodyShapeStale_ ||
        !collisionShape_ || collisionShape_->Triangles() == nullptr || HasWeldedParts()) {
        RefreshCollision();
        return;
    }

    const Result<void> moved = SendCollisionVertices(*scene);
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
