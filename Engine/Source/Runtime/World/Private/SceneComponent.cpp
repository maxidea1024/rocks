#include <Base/Compiler.h>
#include <Core/Math/MathUtility.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/Physics/PhysicsVolume.generated.h>
#include <World/Physics/PhysicsVolume.h>
#include <World/World.h>
#include <World/WorldLog.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogContext.h>

#include "EnginePlacementScope.h"
#include "MoveTeleportScope.h"

namespace rocks {

namespace {

// 월드 변환이 바란 대로인지 볼 때 축 길이에 곱하는 허용치다.
constexpr double WorldTransformAxisTolerance = 1.0e-6;

bool HasZeroComponent(const Vec3d& scale) noexcept {
    return scale.x == 0.0 || scale.y == 0.0 || scale.z == 0.0;
}

// UE FTransform A * B(child 먼저, parent 나중)의 성분별 합성이다(shear를 버린다 — ERD31): 회전
// Qp·Qc, scale Sc·Sp, 위치 Qp(Sp·Tc) + Tp.
Transform ComposeTrs(const Transform& child, const Transform& parent) noexcept {
    Transform world;
    world.rotation = parent.rotation * child.rotation;
    world.scale = child.scale * parent.scale;
    world.translation =
        parent.rotation.RotateVector(parent.scale * child.translation) + parent.translation;
    return world;
}

// UE FTransform::GetRelativeTransform의 성분별 식이다: 회전 Qp⁻¹·Qc, scale Sc ÷ Sp, 위치
// Qp⁻¹(Tc − Tp) ÷ Sp. 부모 scale에 0이 있으면 InvalidArgument다.
Result<Transform> RelativeTrs(const Transform& world, const Transform& parent) noexcept {
    if (HasZeroComponent(parent.scale)) {
        return Result<Transform>::Failure(ErrorCode::InvalidArgument);
    }

    Transform local;
    local.rotation = parent.rotation.Conjugate() * world.rotation;
    local.scale = world.scale / parent.scale;
    local.translation =
        parent.rotation.UnrotateVector(world.translation - parent.translation) / parent.scale;
    return Result<Transform>::Success(local);
}

} // namespace

Result<void> SceneComponent::SetRelativeTransform(const Transform& transform) noexcept {
    if (!transform.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto movable = CheckMovable("move"); !movable) {
        return movable;
    }

    // 생성 setter(같은 값이면 끝 → 대입 → Apply → 통지)를 지나고, 실행 중 API는 전파를 바로
    // 끝낸다(Docs/Design/WorldEditing.ko.md 3.1절 2·3항).
    // setter가 대입 뒤 통지에서 실패해도(Busy) 값이 쓰였으면 전파하고 그 오류를 돌려준다. 쓰이지
    // 않았으면 편집이 미뤄 둔 전파를 지우지 않는다.
    HoldEditEffect(EditEffect::Transform);
    auto assigned = AssignRelativeTransform(transform);
    if (!assigned && !detail::ValueSame<Transform>::Same(relative_, transform)) {
        ReleaseEditEffect(EditEffect::Transform);
        return assigned;
    }

    (void)TakeEditEffect(EditEffect::Transform);
    // 이동마다 지나므로 가상 호출을 피한다(변환 비트는 이 클래스 몫이다).
    SceneComponent::ApplyEditEffects(EditEffectBit(EditEffect::Transform));
    return assigned;
}

Result<void> SceneComponent::SetRelativeTransform(const Transform& transform,
                                                  TeleportMode teleport) noexcept {
    const detail::MoveTeleportScope scope(teleport);
    return SetRelativeTransform(transform);
}

void SceneComponent::OnRelativeTransformAssigned() noexcept {
    // 편집 경로는 무효 값을 받는다(UE SceneComponent.cpp SetRelativeLocationAndRotation의
    // NaN·비정규 회전 진단과 같다 — Docs/Design/WorldEditing.ko.md WE-D8). 경고는 미룬 효과를
    // 적용할 때 낸다(멤버 경로를 잇달아 쓰는 편집의 중간 값은 경고하지 않는다 — 개정 9).
    DeferEditEffect(EditEffect::Transform);
}

void SceneComponent::OnAbsoluteAssigned() noexcept {
    DeferEditEffect(EditEffect::AbsoluteFlags);
    // 전파는 미뤄도 붙은 곳을 찾는 쪽은 새 값을 바로 읽는다. 아래에 붙은 것은 이것을 거쳐 위의
    // Actor를 따라갈 수도, 아닐 수도 있게 됐다.
    MarkRelinked();
    if (HasWorld()) {
        GetWorld().MarkAttachedMoved(Handle());
    }
}

void SceneComponent::OnVisibilityAssigned() noexcept {
    DeferEditEffect(EditEffect::Visibility);
    NoteStateChanged();
}

void SceneComponent::OnMobilityAssigned() noexcept {
    DeferEditEffect(EditEffect::Mobility);
}

void SceneComponent::ApplyEditEffects(uint16 effects) noexcept {
    Component::ApplyEditEffects(effects);
    // 아래의 효과들이 새로 만든 상태에 닿도록 먼저 한다.
    if ((effects & EditEffectBit(EditEffect::Mobility)) != 0) {
        RecreateForMobility();
    }

    constexpr uint16 TransformEffects =
        EditEffectBit(EditEffect::Transform) | EditEffectBit(EditEffect::AbsoluteFlags);
    if ((effects & TransformEffects) != 0) {
        // 편집 경로가 받은 무효 값을 알린다(WE-D8 — 적용 때 값 하나로 한 번).
        if ((effects & EditEffectBit(EditEffect::Transform)) != 0 && !relative_.IsValid()) {
            Log::Warning(LogWorld,
                         "Scene component #{Slot} was assigned an invalid relative transform "
                         "(non-finite component or unnormalized rotation)",
                         Handle().slot);
        }

        // 절대 플래그가 바뀌면 부모를 무시하는 성분이 달라지므로 깨끗한 표시를 지워 자손까지 다시
        // dirty로 만든다.
        if ((effects & EditEffectBit(EditEffect::AbsoluteFlags)) != 0) {
            worldDirty_ = false;
        }

        MarkDirty();
        NotifyTransformUpdated();
    }

    if ((effects & EditEffectBit(EditEffect::Visibility)) != 0) {
        NotifyVisibilityChanged();
    }

    if ((effects & EditEffectBit(EditEffect::Geometry)) != 0) {
        OnGeometryEdited();
    }

    if ((effects & EditEffectBit(EditEffect::Render)) != 0) {
        MarkRenderStateDirtyIfPresent();
    }
}

void SceneComponent::NotifyVisibilityChanged() noexcept {
    if (HasSystemState(SystemStateKind::Render)) {
        auto marked = MarkSystemStateDirty(SystemStateKind::Render);
        (void)marked;
    }

    OnVisibilityChanged();
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> SceneComponent::BeforeEdit(const EditChange& change) noexcept {
    if (auto base = Component::BeforeEdit(change); !base) {
        return base;
    }

    using Type = GeneratedType<SceneComponent>;
    const Guid field = change.memberField;
    if (field == Type::NotifyId<&SceneComponent::relative_>()) {
        return CheckMovable("move");
    }

    if (field == Type::NotifyId<&SceneComponent::absoluteLocation_>() ||
        field == Type::NotifyId<&SceneComponent::absoluteRotation_>() ||
        field == Type::NotifyId<&SceneComponent::absoluteScale_>()) {
        return CheckMovable("change absolute flags");
    }

    return Result<void>::Success();
}
#endif

bool SceneComponent::IsPastGameInitialization() const noexcept {
    // 등록된 게임 World Component이고 소유 Actor가 초기화된 뒤다(Spawn·OnAwake 안은 아니다).
    if (!HasWorld() || !IsRegistered()) {
        return false;
    }

    World& world = GetWorld();
    if (world.Kind() != WorldKind::Game && world.Kind() != WorldKind::Tryout) {
        return false;
    }

    auto state = world.GetActorState(GetOwner());
    return state &&
           (state.Value() == ActorState::Initialized || state.Value() == ActorState::Playing);
}

Result<void> SceneComponent::CheckDynamicDataChange(const char* property,
                                                    bool blockStationary) const noexcept {
    // UE AreDynamicDataChangesAllowed(SceneComponent.h:1363): Static은 늘, Stationary는
    // blockStationary일 때 막는다.
    const bool blocked = mobility_ == ComponentMobility::Static ||
                         (blockStationary && mobility_ == ComponentMobility::Stationary);
    if (!blocked || !IsPastGameInitialization()) {
        return Result<void>::Success();
    }

    LogContextScope context("World", GetWorld().Name());
    Log::Warning(LogWorld,
                 "Scene component #{Slot} cannot change {Property} at runtime; mobility is "
                 "{Mobility} ({Code})",
                 Handle().slot, StringView(property),
                 mobility_ == ComponentMobility::Static ? "Static" : "Stationary",
                 DiagStaticComponentDataChanged);
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void>
SceneComponent::CheckChangeBeforeGameInitialization(const char* property) const noexcept {
    if (!IsPastGameInitialization()) {
        return Result<void>::Success();
    }

    LogContextScope context("World", GetWorld().Name());
    Log::Warning(LogWorld,
                 "Scene component #{Slot} cannot change {Property} after initialization ({Code})",
                 Handle().slot, StringView(property), DiagComponentDataLockedInGame);
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

void SceneComponent::MarkRenderStateDirtyIfPresent() noexcept {
    if (HasSystemState(SystemStateKind::Render)) {
        auto marked = MarkSystemStateDirty(SystemStateKind::Render);
        (void)marked;
    }
}

Result<void> SceneComponent::CheckMovable(const char* action) const noexcept {
    // UE CheckStaticMobilityAndWarn(SceneComponent.cpp:3383): 등록된 게임 World Component이고 소유
    // Actor가 초기화된 뒤에만 막는다(Spawn·OnAwake 안의 배치는 된다).
    if (mobility_ == ComponentMobility::Movable || !IsPastGameInitialization()) {
        return Result<void>::Success();
    }

    World& world = GetWorld();
    LogContextScope context("World", world.Name());
    Log::Warning(LogWorld,
                 "Scene component #{Slot} must be Movable to {Action}; mobility is {Mobility} "
                 "({Code})",
                 Handle().slot, StringView(action),
                 mobility_ == ComponentMobility::Static ? "Static" : "Stationary",
                 DiagStaticComponentMoved);
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

void SceneComponent::NotifyTransformUpdated() noexcept {
    PropagateTransformUpdated();
    // 루트 통지 끝에 overlap을 갱신한다(UE는 transform setter가 MoveComponent를 거쳐 갱신한다 —
    // PhysicsModule 7.1.11절). 자식 전파 중에는 부르지 않는다(루트의 갱신이 자식으로 내려간다).
    if (overlapUpdateDeferred_) {
        overlapUpdateSkipped_ = true;
        return;
    }

    UpdateOverlaps();
}

World* SceneComponent::PhysicsVolumeWorld() const noexcept {
    if (!shouldUpdatePhysicsVolume_ || !HasWorld()) {
        return nullptr;
    }

    World& world = GetWorld();
    auto state = world.GetActorState(GetOwner());
    return state && state.Value() == ActorState::Playing ? &world : nullptr;
}

Result<void> SceneComponent::SetPhysicsVolume(ObjectHandle volume, bool notify) noexcept {
    // UE SetPhysicsVolume(SceneComponent.cpp:3224).
    if (!volume.IsNull()) {
        if (!HasWorld()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto isVolume = GetWorld().With<PhysicsVolume>(volume, [](PhysicsVolume&) noexcept {});
        if (!isVolume) {
            return Result<void>::Failure(isVolume.Error());
        }
    }

    if (!notify || volume == physicsVolume_ || !HasWorld()) {
        physicsVolume_ = volume;
        return Result<void>::Success();
    }

    World& world = GetWorld();
    const ObjectHandle previous = physicsVolume_;
    const ObjectHandle owner = GetOwner();
    if (!previous.IsNull()) {
        (void)world.With<PhysicsVolume>(
            previous, [owner](PhysicsVolume& old) noexcept { old.OnActorLeavingVolume(owner); });
    }

    physicsVolumeChanged.Broadcast({world.Objects(), world.Access(), Handle()},
                                   WeakObjectRef<Actor>(volume));
    physicsVolume_ = volume;
    if (!volume.IsNull()) {
        (void)world.With<PhysicsVolume>(volume, [owner](PhysicsVolume& entered) noexcept {
            entered.OnActorEnteredVolume(owner);
        });
    }

    return Result<void>::Success();
}

void SceneComponent::UpdatePhysicsVolume(bool notify) noexcept {
    // UE USceneComponent::UpdatePhysicsVolume(SceneComponent.cpp:3142): Primitive가 아닌 컴포넌트는
    // 위치의 반지름 0 구로 질의(채널 WorldDynamic — UE USceneComponent::GetCollisionObjectType,
    // 자기 Actor 제외, 막음 무시)하고 겹친 볼륨을 모두 받는다 — 볼륨마다 같은 판정을 한다.
    World* world = PhysicsVolumeWorld();
    if (world == nullptr) {
        return;
    }

    ObjectHandle best;
    int32 bestPriority = DefaultPhysicsVolumePriority;
    const Vec3d location = WorldLocation();
    const ObjectHandle owner = GetOwner();
    for (const ObjectHandle volume : world->PhysicsVolumes()) {
        if (volume == owner) {
            continue;
        }

        (void)world->With<PhysicsVolume>(volume, [&](PhysicsVolume& candidate) noexcept {
            if (!candidate.IsLeavingWorld() && candidate.Priority() > bestPriority &&
                candidate.OverlapsPointQuery(location, CollisionChannel::WorldDynamic)) {
                best = volume;
                bestPriority = candidate.Priority();
            }
        });
    }

    (void)SetPhysicsVolume(best, notify);
}

void SceneComponent::UpdateOverlaps() noexcept {
    // 미루는 범위 안이면 범위 끝으로 미룬다(UE UpdateOverlaps의 ForceOverlapUpdate — PhysicsModule
    // 11.3.3절 2).
    if (IsDeferringMovementUpdates()) {
        MarkScopedMovementMoved();
        return;
    }

    // 자식도 볼륨 갱신도 없으면 Actor 상태를 볼 일이 없다(transform 갱신마다 불린다).
    if ((children_.Size() == 0 && !shouldUpdatePhysicsVolume_) || !HasWorld()) {
        return;
    }

    World& world = GetWorld();
    if (world.HoldOverlaps(Handle())) {
        return;
    }

    auto state = world.GetActorState(GetOwner());
    if (!state || state.Value() != ActorState::Playing) {
        return;
    }

    UpdateChildOverlaps(world);
    // 자식 갱신 뒤 물리 볼륨을 고른다(UE UpdateOverlapsImpl 끝 — 35.14절).
    if (shouldUpdatePhysicsVolume_) {
        UpdatePhysicsVolume(true);
    }
}

bool SceneComponent::IsAttachedTo(ObjectHandle other) const noexcept {
    // UE USceneComponent::IsAttachedTo(SceneComponent.cpp:2794): 부모 사슬을 올라가며 같은지 본다.
    // 부착은 순환을 막으므로(AttachTo InvalidArgument) 사슬은 끝난다.
    if (other.IsNull() || !HasWorld()) {
        return false;
    }

    World& world = GetWorld();
    ObjectHandle ancestor = parent_;
    while (!ancestor.IsNull()) {
        if (ancestor == other) {
            return true;
        }

        auto next = world.With<SceneComponent>(
            ancestor, [](SceneComponent& scene) noexcept { return scene.Parent(); });
        if (!next) {
            Log::Error(LogWorld,
                       "Scene component #{Slot} could not walk its attach chain at ancestor "
                       "#{Ancestor} ({Error}; {Code})",
                       Handle().slot, ancestor.slot, next.Error(), DiagAttachChainBroken);
            return false;
        }

        ancestor = next.Value();
    }

    return false;
}

void SceneComponent::UpdateChildOverlaps(World& world) noexcept {
    if (children_.Size() == 0) {
        return;
    }

    // overlap 알림이 자식 목록을 바꿀 수 있으므로 복사본으로 돈다(UE AttachedChildren 복사). 복사
    // 할당이 실패하면 handle을 하나씩 다시 읽는다(발행 중 목록이 줄면 일부를 건너뛸 수 있다).
    Array<ObjectHandle> children(children_.GetAllocator());
    if (children.TryAppend(children_.View())) {
        for (const ObjectHandle child : children) {
            (void)world.With<SceneComponent>(
                child, [](SceneComponent& scene) noexcept { scene.UpdateOverlaps(); });
        }

        return;
    }

    for (usize index = 0; index < children_.Size(); ++index) {
        const ObjectHandle child = children_[index];
        (void)world.With<SceneComponent>(
            child, [](SceneComponent& scene) noexcept { scene.UpdateOverlaps(); });
    }
}

void SceneComponent::PropagateTransformUpdated() noexcept {
    boundsDirty_ = true;
    // 미루는 범위 안이면 자기·자손 통지를 범위 끝으로 미루고 이동 방식만 올린다(UE
    // PropagateTransformUpdate의 IsDeferringMovementUpdates 갈래 — PhysicsModule 11.3.3절 1). 자손
    // 월드 행렬·bounds는 MarkDirty가 이미 표시했다.
    if (IsDeferringMovementUpdates()) {
        RecordScopedMovementTeleport();
        return;
    }

    // Render 상태는 다시 만들지 않는다 — 변환은 OnTransformUpdated가 보낸다(UE
    // UpdateComponentToWorld → MarkRenderTransformDirty, Docs/Design/Renderer 23.7절 RS0b4b).
    OnTransformUpdated();
    // 구독이 있으면 바뀐 자기를 알린다(UE TransformUpdated.Broadcast — 자손도 각자).
    if (transformUpdated.IsBound() && HasWorld()) {
        World& world = GetWorld();
        transformUpdated.Broadcast({world.Objects(), world.Access(), Handle()},
                                   WeakObjectRef<SceneComponent>(Handle()));
    }

    if (children_.Size() == 0 || !HasWorld()) {
        return;
    }

    World& world = GetWorld();
    for (usize index = 0; index < children_.Size(); ++index) {
        const ObjectHandle child = children_[index];
        auto notified = world.With<SceneComponent>(child, [](SceneComponent& component) noexcept {
            component.transformFromParent_ = true;
            component.PropagateTransformUpdated();
            component.transformFromParent_ = false;
        });
        (void)notified;
    }
}

Result<void> SceneComponent::SetRelativeLocation(const Vec3d& location) noexcept {
    Transform transform = relative_;
    transform.translation = location;
    return SetRelativeTransform(transform);
}

Result<void> SceneComponent::SetRelativeRotation(const Quatd& rotation) noexcept {
    Transform transform = relative_;
    transform.rotation = rotation;
    return SetRelativeTransform(transform);
}

Rotator<double> SceneComponent::RelativeRotator() const noexcept {
    auto rotator = Rotator<double>::TryFromQuaternion(relative_.rotation);
    return rotator ? rotator.Value() : Rotator<double>();
}

Result<void> SceneComponent::SetRelativeRotator(const Rotator<double>& rotation) noexcept {
    if (!rotation.IsFinite()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return SetRelativeRotation(rotation.ToQuaternion());
}

Result<void> SceneComponent::SetRelativeScale(const Vec3d& scale) noexcept {
    Transform transform = relative_;
    transform.scale = scale;
    return SetRelativeTransform(transform);
}

void SceneComponent::InvalidateWorld() noexcept {
    boundsDirty_ = true;
    teleportCount_ += detail::t_moveTeleport != TeleportMode::None ? 1 : 0;
    // 깨끗한 노드의 조상은 모두 깨끗하다(계산이 부모부터 이뤄지므로). 따라서 이미 dirty인 노드의
    // 자손은 모두 dirty이며 더 내려갈 필요가 없다. 순간이동은 앞의 이동으로 이미 dirty인 자손에도
    // 적는다.
    if (worldDirty_ && detail::t_moveTeleport == TeleportMode::None) {
        return;
    }

    worldDirty_ = true;
    if (placementTracking_ == ActorTransformTracking::WithParent ||
        TransformTracking() == ComponentTransformTracking::WithParent) {
        OnPlacementMarked(true);
    }

    // 자식은 World가 붙인 경우에만 있다(장부 밖 객체는 children이 비어 있다).
    if (children_.Size() == 0 || !HasWorld()) {
        return;
    }

    World& world = GetWorld();
    for (ObjectHandle child : children_) {
        auto marked = world.With<SceneComponent>(
            child, [](SceneComponent& component) noexcept { component.InvalidateWorld(); });
        (void)marked;
    }
}

Mat4d SceneComponent::ParentFrameMatrix() const noexcept {
    // 부모·앵커는 World가 붙인 경우에만 있다(장부 밖 객체는 루트로 계산한다).
    if (!HasParentFrame()) {
        return Mat4d();
    }

    Mat4d matrix;
    if (!parent_.IsNull()) {
        const StringView socket = attachSocket_.View();
        auto frame =
            GetWorld().With<SceneComponent>(parent_, [socket](SceneComponent& parent) noexcept {
                Mat4d parentMatrix = parent.WorldMatrix();
                auto local = parent.GetSocketTransform(socket, TransformSpace::Component);
                if (local) {
                    parentMatrix = local.Value().ToMatrix() * parentMatrix;
                }

                return parentMatrix;
            });
        if (frame) {
            matrix = frame.Value();
        }
    }

    // 앵커는 부모 frame 앞이고 앵커 frame은 그 앞이다(Docs/Design/Prefab 14.6절·15.27절 — 상대 ×
    // 앵커 frame × 앵커 × 부모 frame, 앵커 frame은 행렬이라 shear도 정확하다).
    if (anchored_) {
        matrix = AnchorTransform().ToMatrix() * matrix;
        if (const ComponentAnchorFrame* frame = GetWorld().FindComponentAnchorFrame(Handle())) {
            matrix = frame->matrix * matrix;
        }
    }

    return matrix;
}

Transform SceneComponent::AnchorTransform() const noexcept {
    if (!anchored_ || !HasWorld()) {
        return Transform::Identity();
    }

    const Transform* anchor = GetWorld().FindComponentAnchor(Handle());
    return anchor != nullptr ? *anchor : Transform::Identity();
}

Transform SceneComponent::AnchorFrameComponents() const noexcept {
    if (!anchored_ || !HasWorld()) {
        return Transform::Identity();
    }

    const ComponentAnchorFrame* frame = GetWorld().FindComponentAnchorFrame(Handle());
    return frame != nullptr ? frame->components : Transform::Identity();
}

void SceneComponent::DropAnchor() noexcept {
    // 표지가 아직 서지 않은 항목(SetComponentAnchors 3단계 전 — 통지 hook이 부착을 바꾼 경우)도
    // 지운다. Erase는 할당하지 않는다.
    if (HasWorld()) {
        GetWorld().EraseComponentAnchor(Handle().slot);
    }

    anchored_ = false;
}

Result<void> SceneComponent::SetWorldLocationAndRotation(const Vec3d& location,
                                                         const Quatd& rotation) noexcept {
    auto relative = TryRelativeTransformForWorld(location, rotation);
    if (!relative) {
        return Result<void>::Failure(relative.Error());
    }

    return SetRelativeTransform(relative.Value());
}

Result<Transform>
SceneComponent::TryRelativeTransformForWorld(const Vec3d& location,
                                             const Quatd& rotation) const noexcept {
    // UE InternalSetWorldLocationAndRotation(SceneComponent.cpp:3265): 월드 값을 부모 frame 기준
    // 상대 값으로 바꾼다. 위치는 부모 frame 행렬의 역(Rocks 월드 행렬과 짝), 회전은 (부모 회전 ×
    // socket 회전)⁻¹ × 회전이다. 절대 성분은 월드 값을 그대로 둔다.
    auto unit = rotation.TryNormalize();
    if (!unit || !math::IsFinite(location.x) || !math::IsFinite(location.y) ||
        !math::IsFinite(location.z)) {
        return Result<Transform>::Failure(ErrorCode::InvalidArgument);
    }

    Transform relative = relative_;
    relative.translation = location;
    relative.rotation = unit.Value();
    if (HasParentFrame()) {
        if (!absoluteLocation_) {
            auto inverse = ParentFrameMatrix().TryInverse();
            if (!inverse) {
                return Result<Transform>::Failure(ErrorCode::InvalidArgument);
            }

            relative.translation = inverse.Value().TransformPoint(location);
        }

        if (!absoluteRotation_) {
            // 부모 frame 회전 = 부모 회전 × socket 회전 × 앵커 회전(WorldQuaternion과 짝).
            const Quatd frameRotation = FrameQuaternion();
            auto normalized = (frameRotation.Conjugate() * unit.Value()).TryNormalize();
            relative.rotation = normalized ? normalized.Value() : unit.Value();
        }
    }

    return Result<Transform>::Success(relative);
}

Result<void> SceneComponent::SetWorldTransform(const Transform& world,
                                               TeleportMode teleport) noexcept {
    auto relative = TryRelativeComponentsForWorld(world);
    if (!relative) {
        return Result<void>::Failure(relative.Error());
    }

    return SetRelativeTransform(relative.Value(), teleport);
}

Result<Transform>
SceneComponent::TryRelativeComponentsForWorld(const Transform& world) const noexcept {
    auto relative = TryRelativeTransformForWorld(world.translation, world.rotation);
    if (!relative) {
        return relative;
    }

    // UE FTransform::GetRelativeTransform의 scale 몫이다. UE는 0인 축을 0으로 두지만, 그러면
    // 컴포넌트가 납작해진 채 성공이므로 위치와 같이 거부한다.
    Vec3d scale = world.scale;
    if (!absoluteScale_ && HasParentFrame()) {
        const Vec3d frame = FrameScale();
        if (frame.x == 0.0 || frame.y == 0.0 || frame.z == 0.0) {
            return Result<Transform>::Failure(ErrorCode::InvalidArgument);
        }

        scale = Vec3d(scale.x / frame.x, scale.y / frame.y, scale.z / frame.z);
    }

    if (!math::IsFinite(scale.x) || !math::IsFinite(scale.y) || !math::IsFinite(scale.z)) {
        return Result<Transform>::Failure(ErrorCode::InvalidArgument);
    }

    relative.Value().scale = scale;
    return relative;
}

Result<Transform>
SceneComponent::TryRelativeTransformForWorld(const Transform& world) const noexcept {
    if (!world.scale.IsFinite()) {
        return Result<Transform>::Failure(ErrorCode::InvalidArgument);
    }

    auto made = TryRelativeTransformForWorld(world.translation, world.rotation);
    if (!made) {
        return made;
    }

    // 크기 1로 둔 축이 월드에서 얼마나 길어지는지 보고 나눈다. 뒤집힌 부모면 부호도 바꾼다.
    Transform relative = made.Value();
    relative.scale = Vec3d::One();
    const Mat4d frame = ParentFrameMatrix();
    const Mat4d unit = ComposeWorldMatrix(relative, frame);
    const Mat4d wanted = world.ToMatrix();
    const Quatd rotation = world.rotation.TryNormalize().Value();
    const Vec3d directions[] = {rotation.RotateVector(Vec3d::UnitX()),
                                rotation.RotateVector(Vec3d::UnitY()),
                                rotation.RotateVector(Vec3d::UnitZ())};
    const double sizes[] = {world.scale.x, world.scale.y, world.scale.z};
    double scales[] = {0.0, 0.0, 0.0};
    for (int axis = 0; axis < 3; ++axis) {
        const double stretch = Dot(unit.GetScaledAxis(axis), directions[axis]);
        if (stretch == 0.0 || !math::IsFinite(sizes[axis] / stretch)) {
            return Result<Transform>::Failure(ErrorCode::Unsupported);
        }

        scales[axis] = sizes[axis] / stretch;
    }

    relative.scale = Vec3d(scales[0], scales[1], scales[2]);

    // 부모 아래에서 기울어지는 변환은 여기서 드러난다.
    const Mat4d actual = ComposeWorldMatrix(relative, frame);
    for (int axis = 0; axis < 3; ++axis) {
        const double allowed = math::Abs(sizes[axis]) * WorldTransformAxisTolerance;
        if (!((actual.GetScaledAxis(axis) - wanted.GetScaledAxis(axis)).Length() <= allowed)) {
            return Result<Transform>::Failure(ErrorCode::Unsupported);
        }
    }

    return Result<Transform>::Success(relative);
}

void SceneComponent::NotifyChildrenShapeChanged() noexcept {
    if (children_.Size() == 0 || !HasWorld()) {
        return;
    }

    World& world = GetWorld();
    for (usize index = 0; index < children_.Size(); ++index) {
        (void)world.With<SceneComponent>(children_[index], [](SceneComponent& component) noexcept {
            component.OnParentShapeChanged();
        });
    }
}

void SceneComponent::NotifyChildSocketsChanged() noexcept {
    // UE UpdateChildTransforms: 자식의 월드 행렬을 무효로 하고 Transform 통지를 보낸다.
    if (children_.Size() == 0 || !HasWorld()) {
        return;
    }

    World& world = GetWorld();
    for (usize index = 0; index < children_.Size(); ++index) {
        auto notified =
            world.With<SceneComponent>(children_[index], [](SceneComponent& component) noexcept {
                component.InvalidateWorld();
                component.transformFromParent_ = true;
                component.NotifyTransformUpdated();
                component.transformFromParent_ = false;
            });
        (void)notified;
    }
}

Mat4d SceneComponent::WorldMatrix() const noexcept {
    if (!worldDirty_) {
        return worldMatrix_;
    }

    // 부모 frame = 부모 기준 socket Transform × 부모 월드다. socket 이름이 비어도 부모에게
    // 묻는다(UE — SpringArm은 이름 없는 자식도 팔 끝에 둔다, Docs/Design/EngineRuntime 26.2절).
    worldMatrix_ = ComposeWorldMatrix(relative_, ParentFrameMatrix());
    worldDirty_ = false;
    return worldMatrix_;
}

Mat4d SceneComponent::ComposeWorldMatrix(const Transform& relative,
                                         const Mat4d& parentFrame) const noexcept {
    // 행 벡터 규약: 상대 변환을 먼저, 부모 월드 변환을 나중에 적용한다(UE NewRelativeTransform *
    // ParentToWorld). 절대 성분이 있으면 TRS로 합성해 그 성분만 상대 값으로 바꾼다(23.3절 ERD31 —
    // 부모 행렬이 TRS로 분해되지 않으면 절대 성분 없이 행렬 곱이다).
    Mat4d matrix = relative.ToMatrix() * parentFrame;
    if ((absoluteLocation_ || absoluteRotation_ || absoluteScale_) &&
        (!parent_.IsNull() || anchored_)) {
        // 곱을 TRS로 분해하고, shear로 실패하면 부모 TRS와 성분별로 합성한다(UE ComposeTransforms —
        // 절대 성분은 shear 없는 TRS 의미다). 부모도 분해되지 않으면 절대 성분 없이 행렬 곱이다.
        auto composed = Transform::TryFromMatrix(matrix);
        if (!composed) {
            auto parentTrs = Transform::TryFromMatrix(parentFrame);
            if (parentTrs) {
                composed = Result<Transform>::Success(ComposeTrs(relative, parentTrs.Value()));
            }
        }

        if (composed) {
            Transform world = composed.Value();
            if (absoluteLocation_) {
                world.translation = relative.translation;
            }

            if (absoluteRotation_) {
                world.rotation = relative.rotation;
            }

            if (absoluteScale_) {
                world.scale = relative.scale;
            }

            matrix = world.ToMatrix();
        }
    }

    return matrix;
}

Result<Transform> SceneComponent::GetSocketTransform(StringView,
                                                     TransformSpace space) const noexcept {
    // 기본 Component에는 socket이 없다: 자신의 Transform이다(UE 없는 socket 처리와 같다).
    if (space == TransformSpace::Component) {
        return Result<Transform>::Success(Transform::Identity());
    }

    return TryWorldTransform();
}

Result<void> SceneComponent::SetAbsolute(bool location, bool rotation, bool scale) noexcept {
    // 월드 Transform이 바뀌므로 이동과 같은 Mobility 검사를 한다.
    if (auto movable = CheckMovable("change absolute flags"); !movable) {
        return movable;
    }

    // 생성 setter를 지나고 전파를 바로 한다(Docs/Design/WorldEditing.ko.md 3.1절 2·3항).
    HoldEditEffect(EditEffect::AbsoluteFlags);
    auto assigned = AssignAbsoluteLocation(location);
    if (assigned) {
        HoldEditEffect(EditEffect::AbsoluteFlags);
        assigned = AssignAbsoluteRotation(rotation);
    }

    if (assigned) {
        HoldEditEffect(EditEffect::AbsoluteFlags);
        assigned = AssignAbsoluteScale(scale);
    }

    (void)TakeEditEffect(EditEffect::AbsoluteFlags);
    // 미뤄 둔 상대 변환 전파도 이 전파가 함께 끝낸다.
    const bool transformPending = TakeEditEffect(EditEffect::Transform);
    // 일부만 바뀌었거나 통지에서 실패했어도 지금 값으로 전파한다(같은 값이어도 전파 — 지금 동작).
    ApplyEditEffects(
        static_cast<uint16>(EditEffectBit(EditEffect::AbsoluteFlags) |
                            (transformPending ? EditEffectBit(EditEffect::Transform) : 0u)));
    return assigned;
}

bool SceneComponent::IsVisible() const noexcept {
    if (!visible_) {
        return false;
    }

#if ROCKS_WITH_EDITOR_DATA
    // 편집 World는 소유 Actor의 편집기 숨김을 본다(UE ShouldRender — IsTemporarilyHiddenInEditor,
    // Docs/Design/RocksStrata 44.4.2절 2).
    if (HasWorld() && GetWorld().Kind() == WorldKind::Editor &&
        GetWorld().IsActorTemporarilyHiddenInEditor(GetOwner())) {
        return false;
    }
#endif

    const bool gameWorld = HasWorld() && (GetWorld().Kind() == WorldKind::Game ||
                                          GetWorld().Kind() == WorldKind::Tryout);
    // 게임 World는 소유 Actor의 숨김도 본다(UE ShouldRender — IsVisible && !Owner->IsHidden).
    if (gameWorld && (hiddenInGame_ || GetWorld().IsActorHiddenInGame(GetOwner()))) {
        return false;
    }

    // 자식 Actor는 부모 컴포넌트가 보일 때만 보인다(UE ShouldRender — 47.5절).
    const ObjectHandle parent =
        HasWorld() ? GetWorld().ParentComponentOf(GetOwner()) : ObjectHandle{};
    if (parent.IsNull()) {
        return true;
    }

    auto shown = GetWorld().With<SceneComponent>(
        parent, [](SceneComponent& scene) noexcept { return scene.IsVisible(); });
    return !shown || shown.Value();
}

#if ROCKS_WITH_EDITOR_DATA
AssetId SceneComponent::DisplayedEditorSprite() const noexcept {
    const AssetId own = EditorSprite();
    if (!own.IsNull()) {
        const AssetId replaced = EditorSpriteOverride();
        return replaced.IsNull() ? own : replaced;
    }

    if (!HasWorld()) {
        return own;
    }

    const ObjectHandle self = Handle();
    const auto fromActor = GetWorld().With<Actor>(GetOwner(), [self](Actor& actor) noexcept {
        return actor.RootComponent() == self ? actor.RootEditorSprite() : AssetId{};
    });
    // 소유 Actor가 없거나 파괴 중이면 아이콘도 없다.
    return fromActor ? fromActor.Value() : AssetId{};
}

Optional<Color> SceneComponent::DisplayedEditorArrowColor() const noexcept {
    const Optional<Color> own = EditorArrowColor();
    if (own.HasValue() || !HasWorld()) {
        return own;
    }

    const ObjectHandle self = Handle();
    const auto fromActor = GetWorld().With<Actor>(GetOwner(), [self](Actor& actor) noexcept {
        return actor.RootComponent() == self ? actor.RootEditorArrowColor() : Optional<Color>{};
    });
    return fromActor ? fromActor.Value() : Optional<Color>{};
}

bool SceneComponent::ShowsEditorSelectionLines() const noexcept {
    return HasEditorSelectionLines() || !DisplayedEditorSprite().IsNull();
}

bool SceneComponent::WantsSystemState(SystemStateKind kind) const noexcept {
    if (kind != SystemStateKind::EditorSprite) {
        return Component::WantsSystemState(kind);
    }

    return HasWorld() && GetWorld().Kind() == WorldKind::Editor && ShowsEditorSelectionLines();
}

Result<void> SceneComponent::CreateSystemState(SystemStateKind kind) noexcept {
    if (kind != SystemStateKind::EditorSprite) {
        return Component::CreateSystemState(kind);
    }

    return editorSprite_.Create(GetWorld(), Handle(), RenderVisualizerKind::EditorSprite);
}

void SceneComponent::DestroySystemState(SystemStateKind kind) noexcept {
    if (kind != SystemStateKind::EditorSprite) {
        Component::DestroySystemState(kind);
        return;
    }

    editorSprite_.Destroy(HasWorld() ? &GetWorld() : nullptr);
}
#endif

void SceneComponent::SetMobility(ComponentMobility mobility) noexcept {
    if (mobility_ == mobility) {
        return;
    }

    // 생성 setter를 지나고 효과를 바로 한다(Docs/Design/WorldEditing.ko.md 3.1절 2·3항).
    HoldEditEffect(EditEffect::Mobility);
    auto assigned = AssignMobility(mobility);
    if (!assigned) {
        Log::Warning(LogWorld, "Scene component #{Slot} could not change its mobility ({Error})",
                     Handle().slot, ErrorCodeName(assigned.Error()));
    }

    if (mobility_ != mobility) {
        ReleaseEditEffect(EditEffect::Mobility);
        return;
    }

    (void)TakeEditEffect(EditEffect::Mobility);
    RecreateForMobility();

    // 자식의 다시 만들기 hook이 이 목록을 바꿀 수 있으므로 handle 사본을 색인으로 돈다(UE도
    // GetAttachChildren 사본을 돈다).
    if (mobility == ComponentMobility::Movable && HasWorld()) {
        for (usize index = 0; index < children_.Size(); ++index) {
            const ObjectHandle child = children_[index];
            (void)GetWorld().With<SceneComponent>(child, [](SceneComponent& scene) noexcept {
                scene.SetMobility(ComponentMobility::Movable);
            });
        }
    }
}

void SceneComponent::RecreateForMobility() noexcept {
    if (!IsRegistered()) {
        return;
    }

    for (uint32 index = 0; index < SystemStateKindCount; ++index) {
        // 실패는 RecreateSystemStateNow가 Warning으로 남긴다(값 변경은 유지 — ERD25).
        (void)RecreateSystemStateNow(static_cast<SystemStateKind>(index));
    }
}

void SceneComponent::SetVisibility(bool visible, bool propagateToChildren) noexcept {
    ApplyVisibility(visible, hiddenInGame_, true, propagateToChildren);
}

void SceneComponent::SetHiddenInGame(bool hidden, bool propagateToChildren) noexcept {
    ApplyVisibility(visible_, hidden, false, propagateToChildren);
}

void SceneComponent::ApplyVisibility(bool visible, bool hidden, bool setVisible,
                                     bool propagate) noexcept {
    // 생성 setter를 지나고 효과를 바로 한다(Docs/Design/WorldEditing.ko.md 3.1절 2·3항).
    // 값이 쓰였으면(통지 실패 포함) 바뀌었거나 편집이 미뤄 둔 효과를 지금 한다.
    const bool changed = setVisible ? visible_ != visible : hiddenInGame_ != hidden;
    HoldEditEffect(EditEffect::Visibility);
    auto assigned = setVisible ? AssignVisible(visible) : AssignHiddenInGame(hidden);
    const bool written = setVisible ? visible_ == visible : hiddenInGame_ == hidden;
    if (!assigned) {
        Log::Warning(LogWorld, "Scene component #{Slot} could not change its visibility ({Error})",
                     Handle().slot, ErrorCodeName(assigned.Error()));
    }

    if (written) {
        const bool pending = TakeEditEffect(EditEffect::Visibility);
        if (changed || pending) {
            NotifyVisibilityChanged();
        }
    } else {
        ReleaseEditEffect(EditEffect::Visibility);
    }

    if (!propagate || !HasWorld()) {
        return;
    }

    World& world = GetWorld();
    for (usize index = 0; index < children_.Size(); ++index) {
        auto applied =
            world.With<SceneComponent>(children_[index], [&](SceneComponent& child) noexcept {
                child.ApplyVisibility(visible, hidden, setVisible, true);
            });
        (void)applied;
    }
}

void SceneComponent::CalcBoundingCylinder(double& radius, double& halfHeight) const noexcept {
    // UE CalcBoundingCylinder(SceneComponent.cpp:1679).
    const Vec3d& extent = Bounds().boxExtent;
    radius = math::Sqrt(extent.x * extent.x + extent.y * extent.y);
    halfHeight = extent.z;
}

const ComponentBounds& SceneComponent::Bounds() const noexcept {
    if (boundsDirty_) {
        ComponentBounds local;
        if (TryLocalBounds(local)) {
            bounds_ = TransformComponentBounds(local, WorldMatrix(), LocalBoundsSphereRule());
            boundsDirty_ = false;
            return bounds_;
        }

        bounds_ = CalcBounds(BoundsTransform());
        boundsDirty_ = false;
    }

    return bounds_;
}

ComponentBounds SceneComponent::CalcBounds(const Transform& world) const noexcept {
    ComponentBounds bounds;
    if (TryLocalBounds(bounds)) {
        return TransformComponentBounds(bounds, world.ToMatrix(), LocalBoundsSphereRule());
    }

    bounds.origin = world.translation;
    return bounds;
}

bool SceneComponent::TryBoundsFromAssets(const Transform& world, ComponentAssetBoundsSource& source,
                                         ComponentBounds& bounds) const noexcept {
    ComponentBounds local;
    if (!TryLocalBoundsFromAssets(source, local)) {
        return false;
    }

    bounds = TransformComponentBounds(local, world.ToMatrix(), LocalBoundsSphereRule());
    return true;
}

bool SceneComponent::TryWorldBoundsFromAssets(ComponentAssetBoundsSource& source,
                                              ComponentBounds& bounds) const noexcept {
    ComponentBounds local;
    if (TryLocalBoundsFromAssets(source, local)) {
        bounds = TransformComponentBounds(local, WorldMatrix(), LocalBoundsSphereRule());
        return true;
    }

    return TryBoundsFromAssets(BoundsTransform(), source, bounds);
}

ComponentBounds SceneComponent::BoundsUnder(const Mat4d& world,
                                            ComponentAssetBoundsSource& source) const noexcept {
    ComponentBounds bounds;
    if (TryLocalBoundsFromAssets(source, bounds) || TryLocalBounds(bounds)) {
        return TransformComponentBounds(bounds, world, LocalBoundsSphereRule());
    }

    if (auto placed = Transform::TryFromMatrix(world)) {
        return TryBoundsFromAssets(placed.Value(), source, bounds) ? bounds
                                                                   : CalcBounds(placed.Value());
    }

    if (!TryWorldBoundsFromAssets(source, bounds)) {
        bounds = Bounds();
    }

    if (auto inverse = WorldMatrix().TryInverse()) {
        return TransformComponentBounds(bounds, inverse.Value() * world);
    }

    // 크기가 0인 축이 있으면 옮길 수 없다. 자리만 준다.
    ComponentBounds point;
    point.origin = world.GetTranslation();
    return point;
}

Transform SceneComponent::BoundsTransform() const noexcept {
    auto world = TryWorldTransform();
    if (world) {
        return world.Value();
    }

    Transform at = Transform::Identity();
    at.translation = WorldLocation();
    return at;
}

TeleportMode SceneComponent::CurrentMoveTeleport() noexcept {
    return detail::t_moveTeleport;
}

Vec3d SceneComponent::WorldScale3D() const noexcept {
    if (absoluteScale_ || !HasParentFrame()) {
        return relative_.scale;
    }

    return relative_.scale * FrameScale();
}

Vec3d SceneComponent::FrameScale() const noexcept {
    // UE Relative * Socket * Parent: scale은 성분별 곱이다(socket은 이름이 비어도 묻는다 — 한 번의
    // 빌림으로 부모 월드 scale과 socket scale을 함께 얻는다). 앵커 scale도 성분별로 곱한다(앵커는
    // 부모 frame 앞 — Docs/Design/Prefab 14.6절).
    Vec3d frame = AnchorTransform().scale * AnchorFrameComponents().scale;
    if (!parent_.IsNull() && HasWorld()) {
        const StringView socket = attachSocket_.View();
        auto parentScale =
            GetWorld().With<SceneComponent>(parent_, [socket](SceneComponent& parent) noexcept {
                Vec3d scale = parent.WorldScale3D();
                if (auto local = parent.GetSocketTransform(socket, TransformSpace::Component)) {
                    scale = local.Value().scale * scale;
                }

                return scale;
            });
        if (parentScale) {
            frame = frame * parentScale.Value();
        }
    }

    return frame;
}

Quatd SceneComponent::FrameQuaternion() const noexcept {
    // UE Parent.rot × Socket.rot에 앵커 회전을 뒤에 곱한다(상대 × 앵커 × 부모 frame의 회전 몫).
    Quatd rotation = Quatd::Identity();
    if (!parent_.IsNull() && HasWorld()) {
        const StringView socket = attachSocket_.View();
        auto frame =
            GetWorld().With<SceneComponent>(parent_, [socket](SceneComponent& parent) noexcept {
                Quatd parentRotation = parent.WorldQuaternion();
                if (auto local = parent.GetSocketTransform(socket, TransformSpace::Component)) {
                    parentRotation = parentRotation * local.Value().rotation;
                }

                return parentRotation;
            });
        if (frame) {
            rotation = frame.Value();
        }
    }

    return anchored_ ? rotation * AnchorTransform().rotation * AnchorFrameComponents().rotation
                     : rotation;
}

Quatd SceneComponent::WorldQuaternion() const noexcept {
    if (absoluteRotation_ || !HasParentFrame()) {
        return relative_.rotation;
    }

    // UE Relative * Socket * Parent: 회전은 Parent.rot × Socket.rot × (앵커.rot) × Relative.rot이다
    // (socket은 이름이 비어도 묻는다).
    return FrameQuaternion() * relative_.rotation;
}

Rotator<double> SceneComponent::WorldRotation() const noexcept {
    auto rotator = Rotator<double>::TryFromQuaternion(WorldQuaternion());
    return rotator ? rotator.Value() : Rotator<double>();
}

Result<Transform> SceneComponent::TryWorldTransform() const noexcept {
    return Transform::TryFromMatrix(WorldMatrix());
}

Vec3d SceneComponent::WorldLocation() const noexcept {
    return WorldMatrix().GetTranslation();
}

Transform SceneComponent::WorldTransformOrComponents() const noexcept {
    auto exact = TryWorldTransform();
    return exact ? exact.Value() : WorldTransformComponents();
}

Result<void> SceneComponent::AddChild(ObjectHandle child) noexcept {
    return children_.TryPushBack(child);
}

void SceneComponent::RemoveChild(ObjectHandle child) noexcept {
    for (usize index = 0; index < children_.Size(); ++index) {
        if (children_[index] == child) {
            auto removed = children_.TryRemoveAt(index);
            (void)removed;
            return;
        }
    }
}

Result<Transform> SceneComponent::KeepWorldRelative(const Transform& current,
                                                    const Transform& target,
                                                    const AttachmentRules& rules) const noexcept {
    // 정확한 역변환(Rocks 월드 행렬과 짝 — 월드 Transform을 그대로 지킨다)을 먼저 쓰고, 상대 값이
    // TRS로 표현되지 않으면(축에 맞지 않은 비균일 부모 — shear) UE GetRelativeTransform 식으로
    // 계산한다(23.3절).
    Result<Transform> exact = Result<Transform>::Failure(ErrorCode::InvalidArgument);
    if (auto inverse = target.TryInverse()) {
        exact = Transform::TryMultiply(current, inverse.Value());
    }

    const bool useExact = exact.IsOk();
    auto local = useExact ? Move(exact) : RelativeTrs(current, target);
    if (!local) {
        return Result<Transform>::Failure(ErrorCode::InvalidArgument);
    }

    // 절대 성분은 부모를 보지 않으므로 현재 월드 값이 곧 상대 값이다(UE rule switch).
    Transform relative = relative_;
    if (rules.location == AttachmentRule::KeepWorld) {
        relative.translation = absoluteLocation_ ? current.translation : local.Value().translation;
    }

    if (rules.rotation == AttachmentRule::KeepWorld) {
        relative.rotation = absoluteRotation_ ? current.rotation : local.Value().rotation;
    }

    // 분해한 상대 scale은 그 분해의 회전과 짝일 때만 월드 scale을 지킨다. 회전도 KeepWorld이고
    // 정확한 역변환이면 그 값을, 아니면 성분별로 월드 scale ÷ 부모 scale이다(UE).
    if (rules.scale == AttachmentRule::KeepWorld) {
        if (absoluteScale_) {
            relative.scale = current.scale;
        } else if (useExact && rules.rotation == AttachmentRule::KeepWorld) {
            relative.scale = local.Value().scale;
        } else {
            if (HasZeroComponent(target.scale)) {
                return Result<Transform>::Failure(ErrorCode::InvalidArgument);
            }

            relative.scale = current.scale / target.scale;
        }
    }

    return Result<Transform>::Success(relative);
}

Result<void> SceneComponent::AttachTo(ObjectHandle parent) noexcept {
    return AttachTo(parent, AttachmentRules::KeepRelativeTransform(), StringView());
}

Result<void> SceneComponent::AttachTo(ObjectHandle parent, const AttachmentRules& rules,
                                      StringView socket) noexcept {
    if (!HasWorld() || parent.IsNull() || parent == Handle()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 이미 같은 부모·socket에 붙어 있으면 아무것도 하지 않는다(UE AttachToComponent "already
    // attached" — 규칙을 다시 적용하지 않고 앵커도 지킨다).
    if (parent == parent_ && socket == attachSocket_.View()) {
        return Result<void>::Success();
    }

    if (auto movable = CheckMovable("attach"); !movable) {
        return movable;
    }

    // 성분마다 새 상대 값을 정한다(UE AttachToComponent — KeepWorld는 새 부모 socket 기준으로 다시
    // 계산한다). 링크 전에 계산하고 실패하면 아무것도 바꾸지 않는다.
    // Static은 Static 부모에만 붙는다(UE AttachToComponent — SceneComponent.cpp:2381).
    if (mobility_ == ComponentMobility::Static && IsRegistered()) {
        auto parentMobility = GetWorld().With<SceneComponent>(
            parent, [](SceneComponent& component) noexcept { return component.Mobility(); });
        if (parentMobility && parentMobility.Value() != ComponentMobility::Static) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    Transform relative = relative_;
    const bool keepWorld = rules.location == AttachmentRule::KeepWorld ||
                           rules.rotation == AttachmentRule::KeepWorld ||
                           rules.scale == AttachmentRule::KeepWorld;
    if (keepWorld) {
        auto current = TryWorldTransform();
        auto target =
            GetWorld().With<SceneComponent>(parent, [socket](SceneComponent& component) noexcept {
                return component.GetSocketTransform(socket, TransformSpace::World);
            });
        if (!current || !target) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto kept = KeepWorldRelative(current.Value(), target.Value(), rules);
        if (!kept) {
            return Result<void>::Failure(kept.Error());
        }

        relative = kept.Value();
    }

    if (rules.location == AttachmentRule::SnapToTarget) {
        relative.translation = Vec3d();
    }

    if (rules.rotation == AttachmentRule::SnapToTarget) {
        relative.rotation = Quatd::Identity();
    }

    if (rules.scale == AttachmentRule::SnapToTarget) {
        relative.scale = Vec3d::One();
    }

    if (!relative.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto linked = LinkParent(parent, socket); !linked) {
        return linked;
    }

    // 앵커는 앞 부모 frame 앞의 값이다 — KeepWorld 상대 값은 앵커 없는 새 부모 frame 기준으로
    // 계산했다(Docs/Design/Prefab 14.6절).
    DropAnchor();

    relative_ = relative;
    worldDirty_ = false;
    MarkDirty();
    NotifyTransformUpdated();
    OnAttachedToParent(rules);
    return Result<void>::Success();
}

Result<void> SceneComponent::LinkParent(ObjectHandle parent, StringView socket) noexcept {
    const ObjectHandle self = Handle();
    // World 장부 밖 객체(그래프 로드 등)는 계층을 관리할 World가 없다.
    if (!HasWorld() || parent.IsNull() || parent == self) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (parent == parent_ && socket == attachSocket_.View()) {
        return Result<void>::Success();
    }

    // socket 이름을 먼저 복사한다(할당 실패 시 기존 계층 유지).
    String socketName(attachSocket_.GetAllocator());
    if (auto copied = socketName.TryAssign(socket); !copied) {
        return copied;
    }

    World& world = GetWorld();
    // 새 부모의 조상 사슬에 자신이 있으면 순환이다. 부모가 SceneComponent가 아니거나 다른 World면
    // With가 TypeMismatch·StaleHandle을 돌려준다. 같은 registry에 있어도 World 장부 밖 객체(직접
    // 생성 등)는 부모가 될 수 없다(그 객체의 자식 목록을 World가 정리하지 못한다).
    ObjectHandle current = parent;
    for (uint32 depth = 0; !current.IsNull(); ++depth) {
        if (current == self || depth >= MaxHierarchyDepth) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto next = world.With<SceneComponent>(current, [](SceneComponent& component) noexcept {
            return component.HasWorld() ? Result<ObjectHandle>::Success(component.parent_)
                                        : Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
        });
        if (!next) {
            return Result<void>::Failure(next.Error());
        }

        current = next.Value();
    }

    // 같은 부모의 다른 socket으로 옮기면 자식 목록은 그대로다. 떼기 알림은 검증이 끝난 뒤다(UE
    // AttachToComponent → DetachFromComponent — 같은 부모·socket이면 부르지 않는다, 7.1.23절).
    if (parent == parent_) {
        OnDetachingFromParent();
        attachSocket_ = Move(socketName);
        worldDirty_ = false;
        MarkRelinked();
        MarkDirty();
        // 아래에 붙은 것이 이 socket을 자기 자리로 쓸 수 있다(이쪽을 가리킬 이름이 없을 때).
        world.MarkAttachedMoved(self);
        return Result<void>::Success();
    }

    // 새 부모의 자식 목록에 먼저 넣는다(할당 실패 시 기존 계층 유지). 정리가 시작된 부모에 붙으면
    // 옮겨 줄 때가 지났으므로 거부한다.
    auto added = world.With<SceneComponent>(parent, [self](SceneComponent& component) noexcept {
        return component.closedToChildren_ ? Result<void>::Failure(ErrorCode::Destroyed)
                                           : component.AddChild(self);
    });
    if (!added) {
        return added;
    }

    if (!parent_.IsNull()) {
        OnDetachingFromParent();
        auto removed = world.With<SceneComponent>(
            parent_, [self](SceneComponent& component) noexcept { component.RemoveChild(self); });
        (void)removed;
    }

    // 자식 hook이 부모의 같은 hook 뒤에 실행되게 한다(UE AttachToComponent의 tick 선행).
    const ObjectHandle oldParent = parent_;
    world.UpdateAttachmentTicks(self, oldParent, parent);
    parent_ = parent;
    attachParent_ = WeakObjectRef<SceneComponent>(parent);
    attachSocket_ = Move(socketName);
    // 부모가 바뀌면 이미 dirty였더라도 새 부모 기준으로 다시 계산하도록 자손까지 표시한다.
    worldDirty_ = false;
    MarkRelinked();
    MarkDirty();
    // 이미 dirty인 자손과 부모의 이동을 따로 적지 않는 것에는 위의 표시가 닿지 않는다.
    world.MarkAttachedMoved(self);
    NoteParentChanged();
    return Result<void>::Success();
}

Result<void> SceneComponent::Detach() noexcept {
    return Detach(AttachmentRule::KeepRelative);
}

Result<void> SceneComponent::Detach(AttachmentRule rule) noexcept {
    if (!HasWorld()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // UE EDetachmentRule은 KeepRelative·KeepWorld 둘이다.
    if (rule == AttachmentRule::SnapToTarget) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (parent_.IsNull()) {
        // 로드한 영속 필드만 남은 경우도 비운다.
        attachParent_ = {};
        attachSocket_.Clear();
        return Result<void>::Success();
    }

    if (auto movable = CheckMovable("detach"); !movable) {
        return movable;
    }

    // KeepWorld는 뗀 뒤 상대 값 = 지금 월드 값이다. SnapToTarget은 원점·단위다(UE와 같다).
    Transform relative = relative_;
    if (rule == AttachmentRule::KeepWorld) {
        auto current = TryWorldTransform();
        if (!current) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        relative = current.Value();
    }

    // 앵커는 앞 부모 frame 앞의 값이다(KeepWorld 상대 값 = 앵커를 포함한 지금 월드 값).
    UnlinkParent();
    WritePlacement(relative);
    return Result<void>::Success();
}

Result<void> SceneComponent::RestoreAttachment(ObjectHandle parent, StringView socket,
                                               const Transform& relative, usize index) noexcept {
    if (!HasWorld() || parent == Handle() || !relative.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 엔진이 제자리로 돌려놓는 것이다. 게임 코드의 이동으로 치지 않는다.
    const detail::EnginePlacementScope placing(placedByEngine_);
    const ObjectHandle self = Handle();
    if (parent.IsNull()) {
        if (!parent_.IsNull()) {
            UnlinkParent();
        }

        attachParent_ = {};
        attachSocket_.Clear();
    } else {
        // 검증·연결은 AttachTo와 같은 LinkParent다(실패하면 바뀌지 않는다). 자리 옮기기는 같은
        // 목록 안이라 할당하지 않는다.
        if (auto linked = LinkParent(parent, socket); !linked) {
            return linked;
        }

        auto placed = GetWorld().With<SceneComponent>(
            parent, [self, index](SceneComponent& component) noexcept {
                return component.ReorderChild(self, index);
            });
        if (!placed) {
            return placed;
        }
    }

    relative_ = relative;
    worldDirty_ = false;
    MarkDirty();
    if (IsMovedByServer()) {
        // 다시 붙이며 서버의 용접을 잃었다. 받은 배치를 다시 써야 한다.
        GetWorld().NoteRerooted(GetOwner());
    }

    NotifyTransformUpdated();
    if (!parent.IsNull()) {
        OnAttachedToParent(AttachmentRules::KeepRelativeTransform());
    }

    return Result<void>::Success();
}

Result<void> SceneComponent::ReorderChild(ObjectHandle child, usize index) noexcept {
    usize from = children_.Size();
    for (usize position = 0; position < children_.Size(); ++position) {
        if (children_[position] == child) {
            from = position;
            break;
        }
    }

    if (from == children_.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize to = index < children_.Size() ? index : children_.Size() - 1;
    // 같은 목록 안 회전이다(할당 없음).
    for (; from < to; ++from) {
        children_[from] = children_[from + 1];
    }

    for (; from > to; --from) {
        children_[from] = children_[from - 1];
    }

    children_[to] = child;
    return Result<void>::Success();
}

void SceneComponent::DetachForDestroy() noexcept {
    // 묶은 이동 갱신 범위 기록을 비운다(UE OnComponentDestroyed의 ScopedMovementStack.Reset —
    // PhysicsModule 11.3.2절). 끝나는 범위는 기록이 없어 아무것도 하지 않는다.
    scopedMovements_.Clear();
    TruncateScopedMovementLists(0, 0);

    // World가 정리하는 Component만 부른다(장부 밖 객체는 DestroyComponent가 거부한다).
    if (!HasWorld()) {
        return;
    }

    const detail::EnginePlacementScope placing(placedByEngine_);
    // 파괴 정리는 Mobility와 무관하게 뗀다(상대 값 유지).
    if (!parent_.IsNull()) {
        UnlinkParent();
        worldDirty_ = false;
        MarkDirty();
    }

    // 자식은 루트가 된다(상대 Transform 유지). 이미 계산된 월드 행렬은 죽은 부모를 포함하므로 다시
    // 계산하도록 자손까지 dirty로 표시한다.
    // 통지(overlap 알림 포함 — PhysicsModule 7.1.11절)가 다른 부착을 바꿀 수 있으므로 목록을 떼어
    // 낸 뒤 모두 고아로 만들고 나서 통지한다.
    World& world = GetWorld();
    const ObjectHandle self = Handle();
    // 자식이 고아가 되기 전 떼기 알림이다(weld가 루트를 잃지 않게 — PhysicsModule 7.1.23절).
    for (usize index = 0; index < children_.Size(); ++index) {
        (void)world.With<SceneComponent>(children_[index], [](SceneComponent& component) noexcept {
            component.OnDetachingFromParent();
        });
    }

    Array<ObjectHandle> orphans(Move(children_));
    children_ = Array<ObjectHandle>(orphans.GetAllocator());
    for (const ObjectHandle child : orphans) {
        world.UpdateAttachmentTicks(child, self, {});
        auto orphaned = world.With<SceneComponent>(child, [](SceneComponent& component) noexcept {
            const detail::EnginePlacementScope leaving(component.placedByEngine_);
            component.parent_ = {};
            component.attachParent_ = {};
            component.attachSocket_.Clear();
            component.worldDirty_ = false;
            component.MarkRelinked();
            component.MarkDirty();
        });
        (void)orphaned;
        world.MarkAttachedMoved(child);
    }

    // 루트가 되어 월드 Transform이 바뀌었다(23.3절 통지).
    for (const ObjectHandle child : orphans) {
        (void)world.With<SceneComponent>(child, [](SceneComponent& component) noexcept {
            component.NoteParentChanged();
            component.NotifyTransformUpdated();
        });
    }
}

uint32 SceneComponent::RemapRegenerationHandles(ActorRegenerationRemap remap, void* user) noexcept {
    // 부모·자식은 부착 기록 되쓰기가 맡는다. 볼륨은 같은 자리의 새 볼륨이다(통지 없음).
    const uint32 changed = RemapRegenerationHandle(physicsVolume_, remap, user);
    return changed + Component::RemapRegenerationHandles(remap, user);
}

} // namespace rocks
