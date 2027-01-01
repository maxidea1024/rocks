// 편집 메시 컴포넌트의 충돌이다(Docs/Design/DynamicMesh 6.5절).
#include "DynamicMeshCollisionFaces.h"
#include "DynamicMeshConfig.h"
#include "DynamicMeshLog.h"
#include "DynamicMeshSimpleShapes.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <DynamicMeshFramework/DynamicMeshComponent.generated.h>
#include <DynamicMeshFramework/DynamicMeshComponent.h>
#include <Mesh/StaticMesh/StaticMeshCollisionSource.h>
#include <ProceduralMesh/RuntimeCollisionShape.h>
#include <World/Physics/TriangleUvData.h>
#include <World/World.h>

namespace rocks {
namespace {

Result<SharedPtr<const TriangleUvData>> MakeCollisionUvs(const DynamicMesh& mesh,
                                                         Span<const uint32> faceIds,
                                                         Allocator& allocator) noexcept {
    using UvResult = Result<SharedPtr<const TriangleUvData>>;
    auto made = SharedPtr<TriangleUvData>::TryMake(allocator, allocator);
    if (!made) {
        return UvResult::Failure(made.Error());
    }

    if (auto built = detail::BuildCollisionUvs(mesh, faceIds, *made.Value()); !built) {
        return UvResult::Failure(built.Error());
    }

    return UvResult::Success(SharedPtr<const TriangleUvData>(Move(made.Value())));
}

} // namespace

void DynamicMeshComponent::SetComplexCollision(bool enabled) noexcept {
    if (complexCollision_ == enabled) {
        return;
    }

    ChangeFieldNow(EditEffect::Rebuild, &DynamicMeshComponent::AssignComplexCollision, enabled);
    NoteCollisionChange(CollisionDue::Settings);
}

void DynamicMeshComponent::SetCollisionComplexity(CollisionComplexity complexity) noexcept {
    if (collisionComplexity_ == complexity) {
        return;
    }

    ChangeFieldNow(EditEffect::Rebuild, &DynamicMeshComponent::AssignCollisionComplexity,
                   complexity);
    NoteCollisionChange(CollisionDue::Settings);
}

void DynamicMeshComponent::SetDisableUvHitResults(bool disabled) noexcept {
    if (disableUvHitResults_ == disabled) {
        return;
    }

    ChangeFieldNow(EditEffect::Rebuild, &DynamicMeshComponent::AssignDisableUvHitResults, disabled);
    // 견주어 보고, UV를 두지 않던 형상이면 그대로 쓴다. 앞에서 만들지 못했으면 다른 설정처럼 다시
    // 만들어 본다.
    NoteCollisionChange(IsBodyShapeStale() ? CollisionDue::Settings : CollisionDue::Attributes);
}

void DynamicMeshComponent::SetComplexAsSimpleCollision(bool enabled) noexcept {
    if (enabled) {
        // 삼각형을 두 번 만들지 않게 종류부터 정한다.
        SetCollisionComplexity(CollisionComplexity::ComplexAsSimple);
        SetComplexCollision(true);
        return;
    }

    SetComplexCollision(false);
    if (collisionComplexity_ == CollisionComplexity::ComplexAsSimple) {
        SetCollisionComplexity(CollisionComplexity::Default);
    }
}

Result<void>
DynamicMeshComponent::SetSimpleCollision(const DynamicMeshSimpleCollision& shapes) noexcept {
    if (auto usable = detail::CheckSimpleShapes(shapes); !usable) {
        return usable;
    }

    if (auto ready = CheckNotifyAccess(); !ready) {
        return ready;
    }

    if (auto copied = detail::CopySimpleShapes(shapes, simpleCollision_); !copied) {
        return copied;
    }

    CommitSimpleCollision();
    return Result<void>::Success();
}

Result<void> DynamicMeshComponent::ClearSimpleCollision() noexcept {
    if (simpleCollision_.ShapeCount() == 0) {
        return Result<void>::Success();
    }

    if (auto ready = CheckNotifyAccess(); !ready) {
        return ready;
    }

    simpleCollision_ = DynamicMeshSimpleCollision(simpleCollision_.spheres.GetAllocator());
    CommitSimpleCollision();
    return Result<void>::Success();
}

void DynamicMeshComponent::CommitSimpleCollision() noexcept {
    badShapesReported_ = false;
    NoteCollisionChange(CollisionDue::Settings);
    if (auto notified = NotifyChanged<&DynamicMeshComponent::simpleCollision_>(); !notified) {
        WarnFieldNotify(notified.Error());
    }
}

void DynamicMeshComponent::SetDeferCollisionUpdates(bool enabled) noexcept {
    if (deferCollisionUpdates_ == enabled) {
        return;
    }

    ChangeFieldNow(EditEffect::Rebuild, &DynamicMeshComponent::AssignDeferCollisionUpdates,
                   enabled);
    if (!HoldsCollision()) {
        UpdateCollision();
    }
}

void DynamicMeshComponent::HoldCollisionUpdates(bool hold) noexcept {
    if (holdCollisionUpdates_ == hold) {
        return;
    }

    // 이미 미루는 중이면 기다리는 작업은 UpdateCollision으로 부탁한 것이다. 거두지 않는다.
    const bool held = HoldsCollision();
    holdCollisionUpdates_ = hold;
    if (hold) {
        if (!held) {
            PostponeCook();
        }
    } else if (!HoldsCollision()) {
        UpdateCollision();
    }
}

void DynamicMeshComponent::PostponeCook() noexcept {
    // 기다리던 것이 위치뿐이어도 body의 형상은 작업 앞의 것이다. 통째로 다시 만든다.
    if (WithdrawCollisionUpdate() != CollisionChange::None) {
        collisionDue_ = CollisionDue::Settings;
    }
}

void DynamicMeshComponent::NoteCollisionChange(CollisionDue due) noexcept {
    if (due > collisionDue_) {
        collisionDue_ = due;
    }

    if (HoldsCollision()) {
        return;
    }

    // 속성은 만드는 중인 형상과 견줄 수 없다. 작업이 끝나면 견준다. 바로 다시 부탁하면 매 프레임
    // 색을 바꾸는 메시가 작업을 끝없이 보낸다.
    if (collisionDue_ == CollisionDue::Attributes && IsCollisionCooking()) {
        return;
    }

    ApplyCollisionDue();
}

void DynamicMeshComponent::OnCollisionCookFinished() noexcept {
    if (!HoldsCollision()) {
        ApplyCollisionDue();
    }
}

void DynamicMeshComponent::UpdateCollision() noexcept {
    if (IsBodyShapeStale() && !IsCollisionPending()) {
        collisionDue_ = CollisionDue::Settings;
    }

    ApplyCollisionDue();
}

void DynamicMeshComponent::ApplyCollisionDue() noexcept {
    // 형상을 바꾸는 동안 겹침 이벤트를 받은 코드가 메시를 다시 바꾸면 그 편집이 새로 적는다.
    const CollisionDue due = collisionDue_;
    collisionDue_ = CollisionDue::None;
    UpdateCollisionShape(CollisionChangeFor(due));
}

RuntimeCollisionMeshComponent::CollisionChange
DynamicMeshComponent::CollisionChangeFor(CollisionDue due) const noexcept {
    if (due == CollisionDue::None) {
        return CollisionChange::None;
    }

    if (due == CollisionDue::Settings) {
        return CollisionChange::Shape;
    }

    if (due == CollisionDue::Attributes && !IsCollisionCooking() &&
        (IsCollisionPending() || IsBodyShapeStale())) {
        // 시작하지 않은 작업은 시작할 때의 메시로 만든다. 만들지 못한 형상은 모양이 바뀔 때 다시
        // 만든다. 색을 바꿀 때마다 실패를 되풀이하지 않는다.
        return CollisionChange::None;
    }

    const RuntimeCollisionShape* const current = CurrentCollisionShape();
    const TriangleMeshData* const faces = current != nullptr ? current->Triangles() : nullptr;
    if (!WantsCollisionFaces() && faces == nullptr && !IsCollisionPending()) {
        // 메시가 충돌에 들지 않는다. 상한을 넘어서면 형상을 만들지 않아도 알린다.
        ReportCollisionLimit();
        return CollisionChange::None;
    }

    // 만드는 중인 형상은 견줄 수 없다. 끝나면 지금 값으로 다시 만든다.
    if (due == CollisionDue::Topology || !WantsCollisionFaces() || faces == nullptr ||
        IsCollisionPending() || !MatchesCollisionFaces(*current)) {
        return CollisionChange::Shape;
    }

    return due == CollisionDue::Positions ? CollisionChange::Vertices : CollisionChange::None;
}

bool DynamicMeshComponent::MatchesCollisionFaces(
    const RuntimeCollisionShape& shape) const noexcept {
    const Span<const uint32> faceIds = shape.faceIds.View();
    if (!detail::HasSameCollisionFaces(GetMesh(), *shape.Triangles(), faceIds)) {
        return false;
    }

    const TriangleUvData* const uvs = shape.elements.Last().triangleUvs.Get();
    return WantsCollisionUvs()
               ? uvs != nullptr && detail::HasSameCollisionUvs(GetMesh(), faceIds, *uvs)
               : uvs == nullptr;
}

bool DynamicMeshComponent::WantsCollisionUvs() const noexcept {
    return !disableUvHitResults_ && GetMesh().Attributes().UvLayerCount() != 0 && SupportsHitUvs();
}

bool DynamicMeshComponent::UsesCollisionFaces() const noexcept {
    if (!complexCollision_ || GetMesh().TriangleCount() == 0) {
        return false;
    }

    // 단순 형상이 complex 질의도 받으면 삼각형을 만들지 않는다(정적 메시와 같다).
    return ResolveCollisionComplexity(collisionComplexity_) !=
               CollisionComplexity::SimpleAsComplex ||
           !detail::HasUsableShape(simpleCollision_);
}

bool DynamicMeshComponent::WantsCollisionFaces() const noexcept {
    return UsesCollisionFaces() && FitsCollisionLimit(GetMesh().TriangleCount());
}

bool DynamicMeshComponent::FitsCollisionLimit(usize triangles) const noexcept {
    // World 밖의 컴포넌트는 body를 만들지 않으므로 상한을 볼 것이 없다.
    return !HasWorld() || detail::FitsCollisionLimit(GetWorld(), triangles);
}

void DynamicMeshComponent::ReportCollisionLimit() const noexcept {
    const usize triangles = UsesCollisionFaces() ? GetMesh().TriangleCount() : 0;
    if (FitsCollisionLimit(triangles)) {
        collisionLimitReported_ = false;
        return;
    }

    if (collisionLimitReported_) {
        return;
    }

    // 충돌이 꺼져 있으면 body가 없다. 켜면 body를 만들 때 알린다. navmesh에 늘 형상을 내면 충돌이
    // 꺼져 있어도 삼각형이 빠진다.
    const bool exportsNavigation =
        CanEverAffectNavigation() && NavigationGeometryExport() == NavigationGeometryExport::Always;
    const auto collision = ResolveOwnCollision();
    if (!exportsNavigation &&
        (!collision || !WantsBodyForCollision(collision.Value().collisionEnabled))) {
        return;
    }

    collisionLimitReported_ = true;
    LogContextScope context("World", GetWorld().Name());
    Log::Warning(LogDynamicMesh,
                 "Dynamic mesh component #{Slot} has no triangle collision: it has {Triangles} "
                 "triangles, more than dynamic_mesh.max_collision_triangles allows",
                 Handle().slot, static_cast<uint64>(triangles));
}

Result<void>
DynamicMeshComponent::AppendCollisionShapes(RuntimeCollisionShape& shape,
                                            CollisionComplexity complexity) const noexcept {
    auto skipped = detail::AppendSimpleShapes(simpleCollision_, shape.elements);
    if (!skipped) {
        return Result<void>::Failure(skipped.Error());
    }

    if (skipped.Value() != 0 && !badShapesReported_) {
        badShapesReported_ = true;
        LogContextScope context("World", GetWorld().Name());
        Log::Error(LogDynamicMesh,
                   "Dynamic mesh component #{Slot} has {Count} simple collision shapes that cannot "
                   "be used; they are left out",
                   Handle().slot, static_cast<uint64>(skipped.Value()));
    }

    for (BodyShapeElement& element : shape.elements) {
        element.complexQuery = complexity == CollisionComplexity::SimpleAsComplex;
    }

    return Result<void>::Success();
}

Result<void>
DynamicMeshComponent::BuildCollisionShape(RuntimeCollisionShape& shape) const noexcept {
    (void)GetMesh();
    if (complexCollision_ && meshStale_) {
        // 읽을 메모리가 없었다. 메시가 빈 것으로 치면 삼각형이 소리 없이 빠진다.
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const CollisionComplexity complexity = ResolveCollisionComplexity(collisionComplexity_);
    if (auto added = AppendCollisionShapes(shape, complexity); !added) {
        return added;
    }

    if (!WantsCollisionFaces()) {
        return Result<void>::Success();
    }

    Allocator& allocator = shape.elements.GetAllocator();
    auto faces = SharedPtr<TriangleMeshData>::TryMake(allocator, allocator);
    if (!faces) {
        return Result<void>::Failure(faces.Error());
    }

    if (auto built = detail::BuildCollisionFaces(GetMesh(), *faces.Value(), shape.faceIds);
        !built) {
        return built;
    }

    if (shape.faceIds.IsEmpty()) {
        return Result<void>::Success();
    }

    shape.faceVersion = GetMesh().TopologyVersion();
    // 삼각형은 움직이는 body에서 부딪치지 못하므로 그때만 단순 형상이 대신한다(정적 메시와 같다).
    const bool complexAsSimple = complexity == CollisionComplexity::ComplexAsSimple;
    if (complexAsSimple) {
        for (BodyShapeElement& element : shape.elements) {
            element.motionRule = BodyElementMotionRule::DynamicOnly;
        }
    }

    BodyShapeElement element = BodyShapeElement::DeformableTriangleMesh(Move(faces.Value()));
    element.doubleSided = true;
    element.simpleQuery = complexAsSimple;
    element.motionRule =
        complexAsSimple ? BodyElementMotionRule::NoSimpleWhenDynamic : BodyElementMotionRule::None;
    if (WantsCollisionUvs()) {
        auto uvs = MakeCollisionUvs(GetMesh(), shape.faceIds.View(), allocator);
        if (!uvs) {
            return Result<void>::Failure(uvs.Error());
        }

        element.triangleUvs = Move(uvs.Value());
    }

    return shape.elements.TryPushBack(element);
}

Result<void> DynamicMeshComponent::BuildBodyGeometry(BodyGeometry& geometry) const noexcept {
    ReportCollisionLimit();
    return RuntimeCollisionMeshComponent::BuildBodyGeometry(geometry);
}

Result<void> DynamicMeshComponent::AppendCollisionVertices(Array<Vec3d>& vertices) const noexcept {
    return detail::AppendCollisionPoints(GetMesh(), vertices);
}

int32 DynamicMeshComponent::TriangleFromCollisionFace(int32 face) const noexcept {
    const RuntimeCollisionShape* const shape = face < 0 ? nullptr : CurrentCollisionShape();
    const auto at = static_cast<usize>(face);
    if (shape == nullptr || at >= shape->faceIds.Size()) {
        return -1;
    }

    // 앞 형상으로 부딪치는 동안 지웠거나, 그 번호를 다른 삼각형이 다시 쓸 수 있다.
    const DynamicMesh& mesh = GetMesh();
    const uint32 triangle = shape->faceIds[at];
    const bool same = mesh.IsTriangle(triangle) && (shape->faceVersion == mesh.TopologyVersion() ||
                                                    detail::IsFaceInPlace(mesh, *shape, at));
    return same ? static_cast<int32>(triangle) : -1;
}

void DynamicMeshComponent::OnCollisionSettingAssigned() noexcept {
    badShapesReported_ = false;
    // setter가 부르면 setter가 스스로 다시 만든다.
    if (DeferEditEffect(EditEffect::Rebuild)) {
        DropCollisionShape();
    }
}

void DynamicMeshComponent::OnDeferCollisionAssigned() noexcept {
    if (!deferCollisionUpdates_ && collisionDue_ != CollisionDue::None) {
        OnCollisionSettingAssigned();
        return;
    }

    (void)ConsumeEditEffectHold(EditEffect::Rebuild);
    // HoldCollisionUpdates로 이미 미루는 중이면 기다리는 작업은 UpdateCollision으로 부탁한 것이다.
    if (deferCollisionUpdates_ && !holdCollisionUpdates_) {
        PostponeCook();
    }
}

} // namespace rocks
