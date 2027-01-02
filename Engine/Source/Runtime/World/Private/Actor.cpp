#include "ActorLabelEdit.h"
#include "MoveTeleportScope.h"
#include "WorldTags.h"

#include <Base/Compiler.h>

#include <Core/Math/MathUtility.h>
#include <Object/NameField.h>
#include <Platform/Fatal.h>
#include <World/Editor/EditorSpriteIds.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/Movement/PathFollowingAgentComponent.generated.h>
#include <World/Movement/PathFollowingAgentComponent.h>
#include <World/Physics/Encroachment.h>
#include <World/Physics/MoveOptions.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <World/WorldLog.h>
#include <World/WorldSettingsValues.h>
#include <Core/Diagnostics/Log.h>

namespace rocks {

World& Actor::GetWorld() const noexcept {
    if (world_ == nullptr) {
        platform::Fatal("Actor::GetWorld called before the actor was spawned into a world");
    }

    return *world_;
}

ActorState Actor::GetState() const noexcept {
    if (world_ == nullptr) {
        return ActorState::Constructed;
    }

    auto state = world_->GetActorState(Handle());
    // 레코드가 이미 정리되었으면 파괴 대기 이후 단계로 본다.
    return state ? state.Value() : ActorState::PendingDestroy;
}

Result<void> Actor::SetOwner(ObjectHandle owner) noexcept {
    if (world_ == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return world_->SetActorOwner(Handle(), owner);
}

Result<void> Actor::SetInstigator(ObjectHandle instigator) noexcept {
    if (world_ == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return world_->SetActorInstigator(Handle(), instigator);
}

Result<void> Actor::SetLifeSpan(double seconds) noexcept {
    // World에 들기 전(생성자 — 클래스 기본값)에는 initialLifeSpan만 쓴다(UE SetLifeSpan은
    // InitialLifeSpan을 먼저 쓰고 시작 전이면 타이머를 걸지 않는다).
    if (world_ == nullptr) {
        if (!math::IsFinite(seconds)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        return AssignInitialLifeSpan(seconds);
    }

    return world_->SetActorLifeSpan(Handle(), seconds);
}

Result<void> Actor::MakeNoise(float loudness, ObjectHandle instigator, Optional<Vec3d> location,
                              float maxRange, Name tag) noexcept {
    // UE는 값을 그대로 넘긴다. 음수는 듣는 쪽이 다룬다(hearing은 loudness를 0으로, maxRange 0
    // 이하를 제한 없음으로 본다). 비유한 값만 계약 위반이다.
    if (world_ == nullptr || !math::IsFinite(loudness) || !math::IsFinite(maxRange)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // UE AActor::MakeNoise: instigator가 없으면 GetInstigator(), 그래도 없으면 보내지 않는다.
    ActorNoise noise;
    noise.noiseMaker = Handle();
    noise.instigator = instigator.IsNull() ? Instigator() : instigator;
    if (noise.instigator.IsNull()) {
        Log::Warning(LogWorld, "Noise from actor #{Slot} ignored: no instigator", Handle().slot);
        return Result<void>::Success();
    }

    noise.location = location.HasValue() ? location.Value() : ActorLocation();
    noise.loudness = loudness;
    noise.maxRange = maxRange;
    noise.tag = tag;
    world_->ReportNoise(noise);
    return Result<void>::Success();
}

Result<void> Actor::SetEnabled(bool enabled) noexcept {
    // 실행 중 API는 생성 setter를 지나고(통지 지점 하나) 활성 전환을 바로 한다(Docs/Design/
    // WorldEditing.ko.md 3.1절 2·3항).
    // setter가 대입 뒤 통지에서 실패해도(Busy) 값이 쓰였으면 전환을 하고 그 오류를 돌려준다. 쓰이지
    // 않았으면 편집이 미뤄 둔 전환을 지우지 않는다.
    HoldEditEffect(EditEffect::Enabled);
    auto assigned = AssignEnabled(enabled);
    if (!assigned && enabled_ != enabled) {
        ReleaseEditEffect(EditEffect::Enabled);
        return assigned;
    }

    TakeEditEffect(EditEffect::Enabled);
    if (world_ == nullptr) {
        return assigned;
    }

    auto applied = world_->SetActorEnabled(Handle(), enabled);
    if (!assigned) {
        return assigned;
    }

    return applied;
}

void Actor::DeferEditEffect(EditEffect effect) noexcept {
    if ((heldEditEffects_ & EditEffectBit(effect)) != 0) {
        ReleaseEditEffect(effect);
        return;
    }

    if (world_ == nullptr || (pendingEditEffects_ & EditEffectBit(effect)) != 0) {
        return;
    }

    pendingEditEffects_ |= EditEffectBit(effect);
    world_->QueueEditEffect(Handle());
}

uint32 Actor::RemapRegenerationHandles(ActorRegenerationRemap remap, void* user) noexcept {
    // 리플렉션 필드라 참조 교체(ReplaceReferences)가 이미 옮겼을 수 있다. 그때는 바꿀 것이 없다.
    uint32 changed = 0;
    if (ObjectHandle owner = Owner(); RemapRegenerationHandle(owner, remap, user) != 0) {
        changed += AssignOwner(WeakObjectRef<Actor>(owner)) ? 1 : 0;
    }

    if (ObjectHandle instigator = Instigator();
        RemapRegenerationHandle(instigator, remap, user) != 0) {
        changed += AssignInstigator(WeakObjectRef<Actor>(instigator)) ? 1 : 0;
    }

    return changed;
}

void Actor::OnOwnerAssigned() noexcept {
    if (world_ != nullptr) {
        world_->NoticeAnnouncedActor(ActorNoticeKind::OwnerChanged, Handle(), ObjectHandle{});
    }
}

void Actor::OnReplicationAssigned() noexcept {
    if (world_ != nullptr) {
        world_->OnActorReplicationAssigned(Handle(), replication_.enabled);
    }
}

Result<void> Actor::SetReplicated(bool replicated) noexcept {
    if (world_ != nullptr) {
        return world_->SetActorReplicated(Handle(), replicated);
    }

    ActorReplication next = replication_;
    next.enabled = replicated;
    return AssignReplication(next);
}

Result<void> Actor::SetReplicateTransform(bool replicated) noexcept {
    if (world_ != nullptr) {
        if (auto allowed = world_->CheckActorReplicationChange(Handle()); !allowed) {
            return allowed;
        }
    }

    ActorReplication next = replication_;
    next.replicateTransform = replicated;
    return AssignReplication(next);
}

Result<void> Actor::SetReplicationFilter(NetFilterKind filter, Name filterName) noexcept {
    if (world_ != nullptr) {
        if (auto allowed = world_->CheckActorReplicationChange(Handle()); !allowed) {
            return allowed;
        }
    }

    ActorReplication next = replication_;
    next.filter = filter;
    next.filterName = filterName;
    return AssignReplication(next);
}

Result<void> Actor::SetReplicationFilterData(uint32 filterData) noexcept {
    if (world_ != nullptr) {
        if (auto allowed = world_->CheckActorReplicationChange(Handle()); !allowed) {
            return allowed;
        }
    }

    if (replication_.filterData == filterData) {
        // setter는 같은 값을 알리지 않는다.
        if (world_ != nullptr) {
            world_->NoticeAnnouncedActor(ActorNoticeKind::ReplicationFilterRepeated, Handle(),
                                         ObjectHandle{});
        }

        return Result<void>::Success();
    }

    ActorReplication next = replication_;
    next.filterData = filterData;
    return AssignReplication(next);
}

Result<void> Actor::StopReplication(bool keepOnClients) noexcept {
    if (world_ == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return world_->StopActorReplication(Handle(), keepOnClients);
}

Result<void> Actor::AddReplicatedSubobject(ObjectHandle object) noexcept {
    if (world_ == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return world_->AddReplicatedSubobject(Handle(), object);
}

Result<void> Actor::RemoveReplicatedSubobject(ObjectHandle object) noexcept {
    if (world_ == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return world_->RemoveReplicatedSubobject(Handle(), object);
}

void Actor::LinkOwnership(ObjectHandle owner, ObjectHandle instigator) noexcept {
    owner_ = WeakObjectRef<Actor>(owner);
    ROCKS_NET_DIRTY(owner_);
    instigator_ = WeakObjectRef<Actor>(instigator);
    ROCKS_NET_DIRTY(instigator_);
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> Actor::BeforeEdit(const EditChange&) noexcept {
    if (GetState() == ActorState::PendingDestroy) {
        return Result<void>::Failure(ErrorCode::Destroyed);
    }

    return Result<void>::Success();
}
#endif

void Actor::OnEnabledAssigned() noexcept {
    DeferEditEffect(EditEffect::Enabled);
}

void Actor::OnTickSettingsAssigned() noexcept {
    DeferEditEffect(EditEffect::Ticks);
}

void Actor::OnHiddenAssigned() noexcept {
    DeferEditEffect(EditEffect::Visibility);
}

void Actor::OnActorEnableCollisionAssigned() noexcept {
    DeferEditEffect(EditEffect::ActorCollision);
}

void Actor::OnNavigationValueAssigned() noexcept {
    DeferEditEffect(EditEffect::Navigation);
}

void Actor::OnInitialLifeSpanAssigned() noexcept {
    // 효과는 없고(시작이 건다) 장부 사본만 맞춘다.
    if (world_ != nullptr) {
        world_->SyncActorFlags(Handle());
    }
}

Result<void> Actor::SetActorHiddenInGame(bool hidden) noexcept {
    // 실행 중 API는 생성 setter를 지나고 효과를 바로 한다(Docs/Design/WorldEditing.ko.md 3.1절
    // 2·3항, SetEnabled와 같은 규칙). 같은 값이면 아무것도 하지 않는다(UE와 같다 — 편집이 미뤄 둔
    // 효과는 flush가 한다).
    if (hidden_ == hidden) {
        return Result<void>::Success();
    }

    HoldEditEffect(EditEffect::Visibility);
    auto assigned = AssignHidden(hidden);
    if (hidden_ != hidden) {
        ReleaseEditEffect(EditEffect::Visibility);
        return assigned;
    }

    TakeEditEffect(EditEffect::Visibility);
    if (world_ != nullptr) {
        world_->ApplyActorVisibility(Handle());
    }

    return assigned;
}

#if ROCKS_WITH_EDITOR_DATA
void Actor::SetTemporarilyHiddenInEditor(bool hidden) noexcept {
    if (temporarilyHiddenInEditor_ == hidden) {
        return;
    }

    temporarilyHiddenInEditor_ = hidden;
    if (world_ != nullptr) {
        world_->ApplyActorVisibility(Handle());
    }
}

void Actor::SetListedInOutliner(bool listed) noexcept {
    if (listedInOutliner_ == listed) {
        return;
    }

    listedInOutliner_ = listed;
    if (world_ != nullptr) {
        ++world_->outlinerListRevision_;
    }
}
#endif

Result<void> Actor::SetActorEnableCollision(bool enable) noexcept {
    // SetActorHiddenInGame과 같은 규칙이다.
    if (actorEnableCollision_ == enable) {
        return Result<void>::Success();
    }

    HoldEditEffect(EditEffect::ActorCollision);
    auto assigned = AssignActorEnableCollision(enable);
    if (actorEnableCollision_ != enable) {
        ReleaseEditEffect(EditEffect::ActorCollision);
        return assigned;
    }

    TakeEditEffect(EditEffect::ActorCollision);
    if (world_ != nullptr) {
        world_->ApplyActorCollision(Handle());
    }

    return assigned;
}

void Actor::DisableComponentsSimulatePhysics() noexcept {
    if (world_ == nullptr) {
        return;
    }

    // 끄기가 목록을 바꾸지 않지만 Component 통지를 지나므로 handle을 하나씩 다시 읽는다.
    World& world = *world_;
    for (usize index = 0; index < components_.Size(); ++index) {
        const ObjectHandle component = components_[index];
        (void)world.With<PrimitiveComponent>(component, [](PrimitiveComponent& primitive) noexcept {
            primitive.SetSimulatePhysics(false);
        });
    }
}

bool Actor::IsChildActor() const noexcept {
    return !ParentComponent().IsNull();
}

ObjectHandle Actor::ParentComponent() const noexcept {
    return world_ != nullptr ? world_->ParentComponentOf(Handle()) : ObjectHandle{};
}

ObjectHandle Actor::ParentActor() const noexcept {
    return world_ != nullptr ? world_->ParentActorOf(Handle()) : ObjectHandle{};
}

#if ROCKS_WITH_EDITOR_DATA
ObjectHandle Actor::PickTarget() const noexcept {
    ObjectHandle target = Handle();
    if (world_ == nullptr) {
        return target;
    }

    for (ObjectHandle parent = ParentActor(); !parent.IsNull();
         parent = world_->ParentActorOf(target)) {
        target = parent;
    }

    return target;
}
#endif

WeakObjectRef<SceneComponent> Actor::ScriptParentComponent() const noexcept {
    return WeakObjectRef<SceneComponent>(ParentComponent());
}

WeakObjectRef<Actor> Actor::ScriptParentActor() const noexcept {
    return WeakObjectRef<Actor>(ParentActor());
}

bool Actor::CheckStillInWorld() noexcept {
    // UE AActor::CheckStillInWorld(Actor.cpp:2300–2350).
    if (world_ == nullptr || world_->IsPendingDestroy(Handle())) {
        return false;
    }

    // 예측이 틀려 벗어났을 수 있다. 서버가 살려 둔 Actor는 서버가 없앤다(UE :2312 권한 검사).
    if (world_->IsActorHeldByServer(Handle())) {
        return true;
    }

    World& world = *world_;
    if (!world.AreWorldBoundsChecksEnabled()) {
        return true;
    }

    // root가 없으면 위치가 없어 판정하지 않는다(UE는 원점을 위치로 본다 — WorldSettings 6.2절).
    const ObjectHandle root = RootComponent();
    if (root.IsNull()) {
        return true;
    }

    struct RootView {
        double z = 0.0;
        ComponentBounds bounds;
    };

    auto view = world.With<SceneComponent>(root, [](SceneComponent& scene) noexcept {
        return RootView{scene.WorldLocation().z, scene.Bounds()};
    });
    if (!view) {
        return true;
    }

    if (view.Value().z < world.SettingsValues().killZ) {
        FellOutOfWorld();
        return false;
    }

    if (IsOutsideWorldBounds(view.Value().bounds)) {
        Log::Warning(LogWorld, "Actor #{Actor} is outside the world bounds", Handle().slot);
        OutsideWorldBounds();
        // 이 뒤로는 물리·충돌을 쓰지 않는다(UE와 같이 파괴 요청 뒤에도 끈다).
        (void)SetActorEnableCollision(false);
        DisableComponentsSimulatePhysics();
        return false;
    }

    return true;
}

void Actor::FellOutOfWorld() noexcept {
    // UE AActor::FellOutOfWorld(Actor.cpp:3373–3383).
    DisableComponentsSimulatePhysics();
    (void)SetActorHiddenInGame(true);
    (void)SetActorEnableCollision(false);
    (void)Destroy();
}

void Actor::OutsideWorldBounds() noexcept {
    // UE AActor::OutsideWorldBounds(Actor.cpp:3658–3661).
    (void)Destroy();
}

Result<void> Actor::Destroy() noexcept {
    if (world_ == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return world_->DestroyActor(Handle());
}

void Actor::RequestDestroy() noexcept {
    // 이미 파괴 대기면 World가 성공을 돌려준다. 사라진 대상도 할 일이 없다.
    const Result<void> requested = Destroy();
    if (requested || requested.Error() == ErrorCode::StaleHandle ||
        requested.Error() == ErrorCode::Destroyed) {
        return;
    }

    // 레벨 스크립트 거부는 World가 instance마다 한 번 알렸다(LevelScriptDestroyRejected — Docs/
    // Design/LevelScript 11.4절). 매 요청마다 다시 알리지 않는다.
    if (IsLevelScript() && requested.Error() == ErrorCode::InvalidArgument) {
        return;
    }

    Log::Warning(LogWorld, "Actor #{Slot} could not be destroyed on request ({Error}, {Code})",
                 Handle().slot, ErrorCodeName(requested.Error()), DiagRequestDestroyFailed);
}

void Actor::SimpleCollisionCylinder(double& radius, double& halfHeight) const noexcept {
    // UE GetSimpleCollisionCylinder(Actor.cpp:2176–2186)·GetComponentsBoundingCylinder(:2135–2174).
    radius = 0.0;
    halfHeight = 0.0;
    if (world_ == nullptr) {
        return;
    }

    World& world = *world_;
    const ObjectHandle root = RootComponent();
    bool usedRoot = false;
    if (!root.IsNull()) {
        auto measured = world.With<SceneComponent>(root, [&](SceneComponent& scene) noexcept {
            if (scene.IsRegistered() && scene.IsCollisionEnabled()) {
                scene.CalcBoundingCylinder(radius, halfHeight);
                usedRoot = true;
            }
        });
        (void)measured;
    }

    if (usedRoot) {
        return;
    }

    for (const ObjectHandle component : Components()) {
        auto measured =
            world.With<PrimitiveComponent>(component, [&](PrimitiveComponent& primitive) noexcept {
                if (!primitive.IsRegistered() || !primitive.IsCollisionEnabled()) {
                    return;
                }

                double testRadius = 0.0;
                double testHalfHeight = 0.0;
                primitive.CalcBoundingCylinder(testRadius, testHalfHeight);
                radius = math::Max(radius, testRadius);
                halfHeight = math::Max(halfHeight, testHalfHeight);
            });
        (void)measured;
    }
}

Vec3d Actor::ActorLocation() const noexcept {
    // UE TemplateGetActorLocation: 뿌리가 없으면 0 벡터.
    const ObjectHandle root = RootComponent();
    if (world_ == nullptr || root.IsNull()) {
        return Vec3d();
    }

    auto location = world_->With<SceneComponent>(
        root, [](SceneComponent& scene) noexcept { return scene.WorldLocation(); });
    return location ? location.Value() : Vec3d();
}

Result<void> Actor::SetActorLocation(const Vec3d& location) noexcept {
    if (world_ == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const ObjectHandle root = RootComponent();
    if (root.IsNull()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return world_->With<SceneComponent>(root, [&](SceneComponent& scene) noexcept {
        return scene.SetWorldLocationAndRotation(location, scene.WorldQuaternion());
    });
}

Rotator<double> Actor::ActorRotation() const noexcept {
    auto rotator = Rotator<double>::TryFromQuaternion(RootQuaternion());
    return rotator ? rotator.Value() : Rotator<double>();
}

Result<void> Actor::SetActorRotation(const Rotator<double>& rotation) noexcept {
    if (world_ == nullptr || !rotation.IsFinite()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const ObjectHandle root = RootComponent();
    if (root.IsNull()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return world_->With<SceneComponent>(root, [&](SceneComponent& scene) noexcept {
        return scene.SetWorldLocationAndRotation(scene.WorldLocation(), rotation.ToQuaternion());
    });
}

Result<bool> Actor::TeleportTo(const Vec3d& location, const Quatd& rotation) noexcept {
    if (world_ == nullptr) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    World& world = *world_;
    const ObjectHandle root = RootComponent();
    const auto spot = FindTeleportSpot(world, Handle(), location, rotation);
    if (!spot) {
        return Result<bool>::Failure(spot.Error());
    }

    if (root.IsNull() || !spot.Value().HasValue()) {
        return Result<bool>::Success(false);
    }

    // 겹침의 알림이 이 Actor를 없앨 수 있다. 아래로는 멤버를 보지 않는다.
    const Vec3d target = spot.Value().Value();
    auto moved = world.With<PrimitiveComponent>(root, [&](PrimitiveComponent& primitive) noexcept {
        return primitive.MoveComponent(target - primitive.WorldLocation(), rotation, false, nullptr,
                                       {.teleport = TeleportMode::TeleportPhysics});
    });
    if (moved) {
        // MoveComponent의 거짓은 이미 그 자리라 바꿀 것이 없었다는 뜻이다.
        return Result<bool>::Success(true);
    }

    if (moved.Error() != ErrorCode::TypeMismatch) {
        return moved;
    }

    // 아래에 붙은 kinematic 몸이 옮긴 거리를 속도로 얻지 않게 한다.
    const detail::MoveTeleportScope teleport(TeleportMode::TeleportPhysics);
    return world.With<SceneComponent>(root, [&](SceneComponent& scene) noexcept -> Result<bool> {
        const auto placed = scene.SetWorldLocationAndRotation(target, rotation);
        return placed ? Result<bool>::Success(true) : Result<bool>::Failure(placed.Error());
    });
}

Quatd Actor::RootQuaternion() const noexcept {
    const ObjectHandle root = RootComponent();
    if (world_ == nullptr || root.IsNull()) {
        return Quatd::Identity();
    }

    auto quaternion = world_->With<SceneComponent>(
        root, [](SceneComponent& scene) noexcept { return scene.WorldQuaternion(); });
    return quaternion ? quaternion.Value() : Quatd::Identity();
}

Vec3d Actor::ActorForwardVector() const noexcept {
    return RootQuaternion().GetForwardVector();
}

Vec3d Actor::ActorRightVector() const noexcept {
    return RootQuaternion().GetRightVector();
}

Vec3d Actor::ActorUpVector() const noexcept {
    return RootQuaternion().GetUpVector();
}

bool Actor::HasAuthority() const noexcept {
    return world_ == nullptr || world_->HasActorAuthority(Handle());
}

WeakObjectRef<Component> Actor::FindComponentByClass(ClassRef<Component> type) const noexcept {
    if (world_ == nullptr) {
        return WeakObjectRef<Component>();
    }

    return WeakObjectRef<Component>(world_->FindComponent(Handle(), type.Id()));
}

bool Actor::ActorEyesViewPoint(Vec3d& location, Rotator<double>& rotation) const noexcept {
    // UE AActor::GetActorEyesViewPoint: Actor 위치·회전.
    location = ActorLocation();
    rotation = ActorRotation();
    return true;
}

Vec3d Actor::Velocity() const noexcept {
    // UE AActor::GetVelocity: 뿌리의 GetComponentVelocity. 시뮬레이션하면 body의 선속도다.
    const ObjectHandle root = RootComponent();
    if (world_ == nullptr || root.IsNull()) {
        return Vec3d();
    }

    auto velocity = world_->With<SceneComponent>(
        root, [](SceneComponent& scene) noexcept { return scene.CurrentVelocity(); });
    return velocity ? velocity.Value() : Vec3d();
}

ObjectHandle Actor::PathFollowingAgent() const noexcept {
    // UE FindComponentByClass<UPathFollowingComponent>.
    if (world_ == nullptr) {
        return {};
    }

    return world_->FindComponent<PathFollowingAgentComponent>(Handle());
}

bool Actor::IsAttachedTo(ObjectHandle other) const noexcept {
    // UE AActor::IsAttachedTo(Actor.cpp:2193): 두 root가 모두 있으면 root 부모 사슬을 본다.
    const ObjectHandle root = RootComponent();
    if (world_ == nullptr || root.IsNull() || other.IsNull()) {
        return false;
    }

    auto otherRoot =
        world_->With<Actor>(other, [](Actor& actor) noexcept { return actor.RootComponent(); });
    if (!otherRoot || otherRoot.Value().IsNull()) {
        return false;
    }

    const ObjectHandle target = otherRoot.Value();
    auto attached = world_->With<SceneComponent>(
        root, [target](SceneComponent& scene) noexcept { return scene.IsAttachedTo(target); });
    return attached && attached.Value();
}

bool Actor::IsBasedOnActor(ObjectHandle other) const noexcept {
    // UE AActor::IsBasedOnActor(Actor.cpp:2198).
    return IsAttachedTo(other);
}

Result<void> Actor::SetRootComponent(ObjectHandle component) noexcept {
    // World 장부 밖 Actor(그래프 로드 등)는 대표 간선을 바꿀 Registry 문맥이 없다.
    if (world_ == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 이 Actor가 소유한 SceneComponent만 대표가 될 수 있다(null은 대표를 비운다).
    if (!component.IsNull() && !components_.Contains(component)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 강한 참조 필드는 Registry로만 쓴다: 대상 생존·타입(SceneComponent) 검사와 Marking 중 삽입
    // 장벽을 거친다. root는 늘 components_ 안의 객체라 새 생존 경로를 만들지 않는다.
    World& world = *world_;
    const ObjectHandle previous = rootComponent_.Handle();
    auto set = world.Objects().SetReference(world.Access(), Handle(), rootComponent_, component);
    if (!set) {
        return Result<void>::Failure(
            set.Error() == ErrorCode::TypeMismatch ? ErrorCode::InvalidArgument : set.Error());
    }

    world.OnActorRootChanged(Handle(), previous, component);

#if ROCKS_WITH_EDITOR_DATA
    // Actor가 준 아이콘은 루트를 따라간다(45.3절). 실패는 RecreateSystemStateNow가 Warning으로
    // 남긴다(루트 변경은 유지 — SetMobility와 같다).
    if (previous != component && world.Kind() == WorldKind::Editor) {
        const ObjectHandle changedRoots[] = {previous, component};
        for (const ObjectHandle changed : changedRoots) {
            (void)world.With<SceneComponent>(changed, [](SceneComponent& scene) noexcept {
                (void)scene.RecreateSystemStateNow(SystemStateKind::EditorSprite);
            });
        }
    }
#endif

    return Result<void>::Success();
}

#if ROCKS_WITH_EDITOR_DATA
namespace {

// 등록이 기본 뿌리를 넣은 스크립트 클래스(파생 포함)인지다(ScriptRuntime 08장 f9-D2).
bool HasDefaultRoot(const TypeSchema& schema) noexcept {
    for (const SubobjectSchema& entry : schema.subobjects) {
        if (entry.id == DefaultSceneRootId) {
            return true;
        }
    }

    return false;
}

} // namespace

AssetId Actor::RootEditorSprite() const noexcept {
    if (world_ == nullptr) {
        return AssetId{};
    }

    // 파괴 요청된 객체는 타입을 조회할 수 없다 — 아이콘도 없다. 스크립트 클래스의 기본 뿌리도 빈
    // Actor처럼 보인다(UE DefaultSceneRoot의 bVisualizeComponent).
    const auto type = TryGetType();
    if (!type ||
        (type.Value().Id() != ObjectTypeIdOf<Actor>() && !HasDefaultRoot(type.Value().Schema()))) {
        return AssetId{};
    }

    const auto plain =
        world_->With<SceneComponent>(RootComponent(), [](SceneComponent& root) noexcept {
            const auto rootType = root.TryGetType();
            return rootType && rootType.Value().Id() == ObjectTypeIdOf<SceneComponent>();
        });
    return plain && plain.Value() ? editor_sprites::Actor : AssetId{};
}
#endif

Result<void> Actor::SetTickEnabled(bool enabled) noexcept {
    tickEnabled_ = enabled;
    if (world_ == nullptr) {
        return Result<void>::Success();
    }

    return world_->SetActorTickEnabled(Handle(), enabled);
}

// 태그(Docs/Design/EngineRuntime 31.4절).

bool Actor::HasTag(Name tag) const noexcept {
    return world_tags::Contains(tags_.View(), tag);
}

Result<void> Actor::AddTag(Name tag) noexcept {
    if (!HasWorld()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (GetState() == ActorState::PendingDestroy) {
        return Result<void>::Failure(ErrorCode::Destroyed);
    }

    // 제자리에서 바꾸고 같은 통지를 낸다(Docs/Design/WorldEditing.ko.md 3.1절 3항 — CN-D9).
    const usize before = tags_.Size();
    if (auto added = world_tags::Add(tags_, GetWorld().Objects(), tag); !added) {
        return added;
    }

    return tags_.Size() == before ? Result<void>::Success() : NotifyChanged<&Actor::tags_>();
}

Result<void> Actor::RemoveTag(Name tag) noexcept {
    if (!HasWorld()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (GetState() == ActorState::PendingDestroy) {
        return Result<void>::Failure(ErrorCode::Destroyed);
    }

    const usize before = tags_.Size();
    if (auto removed = world_tags::Remove(tags_, tag); !removed) {
        return removed;
    }

    return tags_.Size() == before ? Result<void>::Success() : NotifyChanged<&Actor::tags_>();
}

Result<void> Actor::SetTags(Span<const Name> tags) noexcept {
    if (!HasWorld()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (GetState() == ActorState::PendingDestroy) {
        return Result<void>::Failure(ErrorCode::Destroyed);
    }

    if (auto set = world_tags::Set(tags_, GetWorld().Objects(), tags); !set) {
        return set;
    }

    return NotifyChanged<&Actor::tags_>();
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> Actor::SetLabel(StringView label) noexcept {
    if (label.ByteCount() > MaxLabelBytes) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (HasWorld() && GetState() == ActorState::PendingDestroy) {
        return Result<void>::Failure(ErrorCode::Destroyed);
    }

    if (label_.View() == label) {
        return Result<void>::Success();
    }

    if (auto assigned = label_.TryAssign(label); !assigned) {
        return assigned;
    }

    if (HasWorld()) {
        world_->NoticeAnnouncedActor(ActorNoticeKind::LabelChanged, Handle(), ObjectHandle{});
    }

    return Result<void>::Success();
}

Result<void> Actor::SetRuntimeGrid(Name grid) noexcept {
    if (!HasWorld()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (GetState() == ActorState::PendingDestroy) {
        return Result<void>::Failure(ErrorCode::Destroyed);
    }

    if (auto valid =
            ValidateNameFieldToken(GetWorld().Objects().Names(), grid, worldLayers_.GetAllocator());
        !valid) {
        return valid;
    }

    runtimeGrid_ = grid;
    return Result<void>::Success();
}

Result<void> Actor::SetSpatiallyLoaded(bool spatial) noexcept {
    if (HasWorld() && GetState() == ActorState::PendingDestroy) {
        return Result<void>::Failure(ErrorCode::Destroyed);
    }

    if (spatial && !CanBeSpatiallyLoaded()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    spatiallyLoaded_ = spatial;
    return Result<void>::Success();
}

Result<void> Actor::SetWorldLayers(Span<const SoftObjectRef<Object>> layers) noexcept {
    if (HasWorld() && GetState() == ActorState::PendingDestroy) {
        return Result<void>::Failure(ErrorCode::Destroyed);
    }

    Array<SoftObjectRef<Object>> copy(worldLayers_.GetAllocator());
    if (auto reserved = copy.TryReserve(layers.Size()); !reserved) {
        return reserved;
    }

    for (const SoftObjectRef<Object>& layer : layers) {
        SoftObjectRef<Object> value(copy.GetAllocator());
        if (auto assigned = value.TryAssign(layer); !assigned) {
            return assigned;
        }

        (void)copy.TryPushBack(Move(value));
    }

    worldLayers_ = Move(copy);
    return Result<void>::Success();
}

Result<void> Actor::SetIncludeInHlod(bool include) noexcept {
    if (HasWorld() && GetState() == ActorState::PendingDestroy) {
        return Result<void>::Failure(ErrorCode::Destroyed);
    }

    includeInHlod_ = include;
    return Result<void>::Success();
}

Result<void> Actor::SetHlodLayer(const SoftObjectRef<Object>& layer) noexcept {
    if (HasWorld() && GetState() == ActorState::PendingDestroy) {
        return Result<void>::Failure(ErrorCode::Destroyed);
    }

    return hlodLayer_.TryAssign(layer);
}

bool Actor::CanEdit(const EditQuery& query) const noexcept {
    if (query.origin != EditOrigin::User && query.origin != EditOrigin::Tool) {
        return true;
    }

    static const Guid spatialField = detail::FindActorFieldId(SpatiallyLoadedFieldName);
    return query.memberField != spatialField || CanBeSpatiallyLoaded();
}
#endif

} // namespace rocks
