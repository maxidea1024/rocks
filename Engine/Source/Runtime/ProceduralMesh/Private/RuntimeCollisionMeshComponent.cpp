// 실행 중에 바뀌는 메시의 충돌이다(Docs/Design/DynamicMesh 4.3·4.6절).
#include "ProceduralMeshLog.h"
#include "RuntimeCollisionCookSubsystem.h"
#include "RuntimeCollisionVertices.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Physics/WorldPhysicsSettings.h>
#include <ProceduralMesh/RuntimeCollisionMeshComponent.generated.h>
#include <ProceduralMesh/RuntimeCollisionMeshComponent.h>
#include <ProceduralMesh/RuntimeCollisionShape.h>
#include <World/Physics/PhysicsScene.h>
#include <World/World.h>

namespace rocks {

Result<void> RuntimeCollisionMeshComponent::OnRegister() noexcept {
    ResetCollision();
    return MeshComponent::OnRegister();
}

void RuntimeCollisionMeshComponent::OnUnregister() noexcept {
    DropCollisionShape();
    MeshComponent::OnUnregister();
    // 물리 상태를 지우는 동안 겹침 이벤트를 받은 코드가 메시를 바꾸면 작업을 다시 부탁할 수 있다.
    DropCollisionShape();
}

void RuntimeCollisionMeshComponent::ApplyEditEffects(uint16 effects) noexcept {
    if ((effects & EditEffectBit(EditEffect::Rebuild)) != 0) {
        // 편집과 되돌리기는 작업을 기다리지 않고 바로 만든다.
        ResetCollision();
    }

    // 기반이 body를 새 형상으로 다시 만든다.
    MeshComponent::ApplyEditEffects(effects);
}

void RuntimeCollisionMeshComponent::ResetCollision() noexcept {
    DropCollisionShape();
    bodyShapeStale_ = false;
    vertexMoveFailed_ = false;
}

void RuntimeCollisionMeshComponent::UpdateCollisionShape(CollisionChange change) noexcept {
    if (change == CollisionChange::Shape) {
        RefreshCollision();
    } else if (change == CollisionChange::Vertices) {
        MoveCollisionVertices();
    }
}

RuntimeCollisionMeshComponent::CollisionChange
RuntimeCollisionMeshComponent::WithdrawCollisionUpdate() noexcept {
    if (cookState_ == CookState::Queued) {
        // 하위 시스템의 차례에는 남지만, 기다리지 않는 컴포넌트는 지나친다.
        cookState_ = CookState::Idle;
        cookChange_ = CollisionChange::None;
        return CollisionChange::Shape;
    }

    const CollisionChange change = cookChange_;
    cookChange_ = CollisionChange::None;
    return change;
}

bool RuntimeCollisionMeshComponent::SupportsHitUvs() const noexcept {
    // 등록하는 중에도 body를 만든다. 그때는 아직 IsRegistered()가 거짓이다.
    return HasWorld() && WorldPhysicsSettings(GetWorld()).supportUvFromHitResults;
}

const RuntimeCollisionShape* RuntimeCollisionMeshComponent::BodyCollisionShape() const noexcept {
    return EnsureCollisionShape() ? collisionShape_.Get() : nullptr;
}

void RuntimeCollisionMeshComponent::SetUseAsyncCooking(bool enabled) noexcept {
    if (useAsyncCooking_ == enabled) {
        return;
    }

    ChangeFieldNow(EditEffect::Rebuild, &RuntimeCollisionMeshComponent::AssignUseAsyncCooking,
                   enabled);
    if (!useAsyncCooking_) {
        BuildPendingCollision();
    }
}

void RuntimeCollisionMeshComponent::BuildPendingCollision() noexcept {
    if (IsCollisionPending()) {
        BuildCollisionNow();
    }
}

Result<SharedPtr<RuntimeCollisionShape>>
RuntimeCollisionMeshComponent::MakeCollisionShape(Allocator& allocator) const noexcept {
    using ShapeResult = Result<SharedPtr<RuntimeCollisionShape>>;
    auto made = SharedPtr<RuntimeCollisionShape>::TryMake(allocator, allocator);
    if (!made) {
        return made;
    }

    made.Value()->slotCount = NumMaterials();
    if (auto built = BuildCollisionShape(*made.Value()); !built) {
        return ShapeResult::Failure(built.Error());
    }

    return made;
}

Result<void> RuntimeCollisionMeshComponent::EnsureCollisionShape() const noexcept {
    if (collisionShape_ || IsCollisionPending()) {
        return Result<void>::Success();
    }

    auto made = MakeCollisionShape(*allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    collisionShape_ = Move(made.Value());
    return Result<void>::Success();
}

Result<void>
RuntimeCollisionMeshComponent::BuildBodyGeometry(BodyGeometry& geometry) const noexcept {
    if (auto ready = EnsureCollisionShape(); !ready) {
        return ready;
    }
    if (!collisionShape_) {
        return Result<void>::Success();
    }
    if (!collisionShape_->movedVertices.IsEmpty()) {
        auto moved = detail::WithVertices(*collisionShape_, collisionShape_->movedVertices.View(),
                                          *allocator_);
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
RuntimeCollisionMeshComponent::BuildTriangleMaterials(Array<BodyMaterial>& out) const noexcept {
    // 새 형상을 기다리는 동안 body의 삼각형은 없어진 슬롯의 번호도 쓴다.
    const usize slots = math::Max(NumMaterials(), collisionShape_ ? collisionShape_->slotCount : 0);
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

void RuntimeCollisionMeshComponent::RefreshCollision() noexcept {
    if (!QueueCook()) {
        BuildCollisionNow();
    }
}

void RuntimeCollisionMeshComponent::BuildCollisionNow() noexcept {
    SharedPtr<RuntimeCollisionShape> previous = Move(collisionShape_);
    DropCollisionShape();
    ApplyCollisionShape(Move(previous));
}

void RuntimeCollisionMeshComponent::DropCollisionShape() noexcept {
    if (cookState_ == CookState::Running) {
        RuntimeCollisionCookSubsystem* cooks =
            GetWorld().GetSubsystem<RuntimeCollisionCookSubsystem>();
        if (cooks != nullptr) {
            cooks->Cancel(Handle(), cookTicket_);
        }
    }

    cookState_ = CookState::Idle;
    cookChange_ = CollisionChange::None;
    ++cookTicket_;
    collisionShape_.Reset();
}

bool RuntimeCollisionMeshComponent::QueueCook() noexcept {
    RuntimeCollisionCookSubsystem* cooks =
        useAsyncCooking_ && IsRegistered()
            ? GetWorld().GetSubsystem<RuntimeCollisionCookSubsystem>()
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

uint32 RuntimeCollisionMeshComponent::StartCook() noexcept {
    cookState_ = CookState::Running;
    cookChange_ = CollisionChange::None;
    return ++cookTicket_;
}

void RuntimeCollisionMeshComponent::FinishCook(uint32 ticket, ErrorCode error,
                                               SharedPtr<RuntimeCollisionShape>&& shape) noexcept {
    if (cookState_ != CookState::Running || ticket != cookTicket_) {
        return;
    }
    // 스케줄러가 작업을 돌리지 않고 끝냈다.
    if (error == ErrorCode::Cancelled) {
        BuildCollisionNow();
        return;
    }

    cookState_ = CookState::Idle;
    if (error == ErrorCode::None) {
        cookFailed_ = false;
        SharedPtr<RuntimeCollisionShape> previous = Move(collisionShape_);
        collisionShape_ = Move(shape);
        ApplyCollisionShape(Move(previous));
    } else {
        ReportCookFailure(error);
        // body의 삼각형이 지금 메시와 다르다. 다음에 위치만 바꿔도 형상을 통째로 다시 만든다.
        bodyShapeStale_ = true;
        if (!collisionShape_) {
            // 거부된 값으로 body를 다시 만들어 보지 않게 빈 형상을 둔다.
            shape->elements.Clear();
            collisionShape_ = Move(shape);
        }
    }

    // 형상을 바꾸는 동안 이벤트를 받은 코드가 밀린 변경을 거두거나 등록을 풀 수 있다.
    const CollisionChange change = cookChange_;
    cookChange_ = CollisionChange::None;
    if (IsRegistered()) {
        UpdateCollisionShape(change);
    }

    // 위에서 난 이벤트도 등록을 풀 수 있다.
    if (IsRegistered()) {
        OnCollisionCookFinished();
    }
}

void RuntimeCollisionMeshComponent::ReportCookFailure(ErrorCode error) noexcept {
    if (cookFailed_) {
        return;
    }

    cookFailed_ = true;
    LogContextScope context("World", GetWorld().Name());
    Log::Warning(LogProceduralMesh,
                 "Runtime mesh component #{Slot} could not build its collision on a worker thread: "
                 "{Error}; keeping the previous shape until its mesh changes",
                 Handle().slot, ErrorCodeName(error));
}

void RuntimeCollisionMeshComponent::ApplyCollisionShape(
    SharedPtr<RuntimeCollisionShape>&& previous) noexcept {
    vertexMoveFailed_ = false;
    // 형상을 바꾸는 동안 겹침 이벤트를 받은 코드가 이 메시를 다시 바꿀 수 있다. 나중 것의 결과가
    // 지금 형상이다.
    const uint32 refresh = ++bodyRefreshes_;
    const bool refreshed = RefreshBodyGeometry();
    if (refresh == bodyRefreshes_) {
        bodyShapeStale_ = !refreshed;
        // body가 앞 형상을 그대로 쓴다. 맞은 면과 재질도 그 형상에서 찾는다.
        if (!refreshed && previous && !BodyHandle().IsNull()) {
            collisionShape_ = Move(previous);
        }
    }
    if (IsRegistered()) {
        // 슬롯 수가 바뀌면 삼각형 재질 테이블의 길이도 바뀐다. 형상만 바꾼 body는 앞 테이블을 쓴다.
        RefreshBodyContactMaterial();
    }
}

Result<void> RuntimeCollisionMeshComponent::CreateSystemState(SystemStateKind kind) noexcept {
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
    // 여기서 실패를 돌려주면 등록이 실패하고 컴포넌트가 지워져, 읽어 온 메시까지 잃는다. body 없이
    // 두면 다음에 형상을 바꿀 때 다시 만든다.
    LogContextScope context("World", GetWorld().Name());
    Log::Error(LogProceduralMesh,
               "Runtime mesh component #{Slot} has no collision: its shape was rejected ({Error}). "
               "Changing its mesh tries again",
               Handle().slot, ErrorCodeName(created.Error()));
    return Result<void>::Success();
}

bool RuntimeCollisionMeshComponent::HasWeldedParts() noexcept {
    Array<ObjectHandle> parts(*allocator_);
    // 셀 수 없으면 있는 것으로 보고 형상을 통째로 바꾼다.
    return !CollectWeldedParts(BodyHandle(), parts) || !parts.IsEmpty();
}

Result<void> RuntimeCollisionMeshComponent::SendCollisionVertices(PhysicsScene& scene) noexcept {
    Array<Vec3d> vertices(*allocator_);
    if (auto gathered = AppendCollisionVertices(vertices); !gathered) {
        return gathered;
    }

    // 파생 클래스의 면이 body의 것과 다르다. 정점만 보내면 그 뒤로도 앞 형상이 남는다.
    if (vertices.Size() != collisionShape_->Triangles()->vertices.Size()) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    if (auto sent = scene.ReplaceDeformableVertices(BodyHandle(), vertices.View()); !sent) {
        return sent;
    }

    // body를 다른 까닭으로 다시 만들 때도 새 정점을 쓴다.
    collisionShape_->movedVertices = Move(vertices);
    return Result<void>::Success();
}

void RuntimeCollisionMeshComponent::MoveCollisionVertices() noexcept {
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
    if (!moved && moved.Error() == ErrorCode::TypeMismatch) {
        RefreshCollision();
        return;
    }

    if (moved) {
        vertexMoveFailed_ = false;
    } else if (!vertexMoveFailed_) {
        vertexMoveFailed_ = true;
        LogContextScope context("World", GetWorld().Name());
        Log::Warning(LogProceduralMesh,
                     "Runtime mesh component #{Slot} could not move its collision mesh: {Error}; "
                     "keeping the previous shape until an update succeeds",
                     Handle().slot, ErrorCodeName(moved.Error()));
    }

    UpdateOverlaps();
    NotifyNavigationDataChanged();
}

BodyMaterial RuntimeCollisionMeshComponent::FallbackBodyMaterial() const noexcept {
    const BodyMaterial* material = OverrideSlotBodyMaterial(0);
    return material != nullptr ? *material : BodyMaterial{};
}

void RuntimeCollisionMeshComponent::OnAsyncCookingAssigned() noexcept {
    // setter가 부르면 setter가 스스로 다시 만든다. 쥔 것을 남기면 알림을 받은 코드의 편집이 그것을
    // 쓴다.
    if (ConsumeEditEffectHold(EditEffect::Rebuild) || useAsyncCooking_ || !IsCollisionPending()) {
        return;
    }

    DropCollisionShape();
    (void)DeferEditEffect(EditEffect::Rebuild);
}

} // namespace rocks
