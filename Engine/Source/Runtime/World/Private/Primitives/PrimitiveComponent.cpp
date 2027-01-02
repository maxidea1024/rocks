#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <Collision/BodySettings.generated.h>
#include <Collision/CollisionShape.h>
#include <Collision/CollisionSettings.generated.h>
#include <Collision/CollisionTypes.generated.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogContext.h>
#include <Core/Math/MathUtility.h>
#include <Object/ValueCopy.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Component.generated.h>
#include <World/Physics/HitResult.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Navigation/NavigationSystem.h>
#include <World/Physics/BodyCreateDesc.h>
#include <World/Physics/BodyMaterialResolver.h>
#include <World/Physics/PhysicsScene.h>
#include <World/Physics/WorldCollision.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/Primitives/RenderVisualizerLines.h>
#include <World/SceneComponent.generated.h>
#include <World/Physics/PhysicsVolume.generated.h>
#include <World/Physics/PhysicsVolume.h>
#include <World/World.h>
#include <World/WorldLog.h>
#include <World/ComponentValueChecks.h>

#include "../MoveTeleportScope.h"
#include "../SchemaFieldId.h"

// PrimitiveComponent다(Docs/Design/EngineRuntime 24.3.3–24.3.5절, D2). 데이터만 있고 렌더·충돌
// 연결은 RS1·CR16이다.
namespace rocks {

namespace {

// data의 index번부터 values를 쓴다. 모자란 앞쪽은 0으로 채운다. 값이 바뀌었는지를 준다. 실패하면
// data는 그대로다. values는 data의 일부여도 된다.
Result<bool> WriteCustomPrimitiveData(Array<float>& data, usize index,
                                      Span<const float> values) noexcept {
    constexpr usize Limit = PrimitiveComponent::MaxCustomPrimitiveDataFloats;
    if (index > Limit || values.Size() > Limit - index) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    // data가 자라면 values가 가리키는 자리가 사라질 수 있어 먼저 옮겨 둔다.
    float copied[Limit];
    for (usize at = 0; at < values.Size(); ++at) {
        if (!math::IsFinite(values[at])) {
            return Result<bool>::Failure(ErrorCode::InvalidArgument);
        }

        copied[at] = values[at];
    }

    const usize end = values.IsEmpty() ? 0 : index + values.Size();
    bool changed = data.Size() < end;
    if (changed) {
        if (auto reserved = data.TryReserve(end); !reserved) {
            return Result<bool>::Failure(reserved.Error());
        }

        while (data.Size() < end) {
            // 자리를 잡아 두어 실패하지 않는다.
            if (auto added = data.TryPushBack(0.0f); !added) {
                return Result<bool>::Failure(added.Error());
            }
        }
    }

    for (usize at = 0; at < values.Size(); ++at) {
        changed = changed || data[index + at] != copied[at];
        data[index + at] = copied[at];
    }

    return Result<bool>::Success(changed);
}

} // namespace

Result<void> PrimitiveComponent::SetCustomPrimitiveData(usize index,
                                                        Span<const float> values) noexcept {
    if (!hasCustomPrimitiveDataOverride_) {
        customPrimitiveDataOverride_.Clear();
        if (auto copied = customPrimitiveDataOverride_.TryAppend(DefaultCustomPrimitiveData());
            !copied) {
            return copied;
        }
    }

    auto written = WriteCustomPrimitiveData(customPrimitiveDataOverride_, index, values);
    if (!written) {
        return Result<void>::Failure(written.Error());
    }

    hasCustomPrimitiveDataOverride_ = hasCustomPrimitiveDataOverride_ || !values.IsEmpty();
    if (written.Value()) {
        OnCustomPrimitiveDataChanged();
    }

    return Result<void>::Success();
}

Result<void> PrimitiveComponent::SetDefaultCustomPrimitiveData(usize index,
                                                               Span<const float> values) noexcept {
    auto written = WriteCustomPrimitiveData(customPrimitiveData_, index, values);
    if (!written) {
        return Result<void>::Failure(written.Error());
    }

    if (!written.Value()) {
        return Result<void>::Success();
    }

    DropCustomPrimitiveDataOverride();
    OnCustomPrimitiveDataChanged();
    return NotifyChanged<&PrimitiveComponent::customPrimitiveData_>();
}

void PrimitiveComponent::ResetCustomPrimitiveData() noexcept {
    if (hasCustomPrimitiveDataOverride_) {
        DropCustomPrimitiveDataOverride();
        OnCustomPrimitiveDataChanged();
    }
}

void PrimitiveComponent::DropCustomPrimitiveDataOverride() noexcept {
    hasCustomPrimitiveDataOverride_ = false;
    customPrimitiveDataOverride_.Clear();
}

void PrimitiveComponent::OnCustomPrimitiveDataChanged() noexcept {
    MarkRenderStateDirtyIfPresent();
}

void PrimitiveComponent::OnCustomPrimitiveDataAssigned() noexcept {
    DropCustomPrimitiveDataOverride();
    DeferEditEffect(EditEffect::Render);
}

Result<void> PrimitiveComponent::SetMinDrawDistance(float distance) noexcept {
    if (!component_checks::NonNegative(distance)) {
        return component_checks::Invalid();
    }

    return AssignMinDrawDistance(distance);
}

Result<void> PrimitiveComponent::SetDesiredMaxDrawDistance(float distance) noexcept {
    // UE SetCullDistance(PrimitiveComponent.cpp:2461)는 음수를 무시한다 — Rocks는 거부한다.
    if (!component_checks::NonNegative(distance)) {
        return component_checks::Invalid();
    }

    return AssignDesiredMaxDrawDistance(distance);
}

Result<void> PrimitiveComponent::SetCustomDepthStencilValue(int32 value) noexcept {
    if (value < 0 || value > MaxCustomDepthStencilValue) {
        return component_checks::Invalid();
    }

    return AssignCustomDepthStencilValue(value);
}

Result<void> PrimitiveComponent::SetCustomDepthStencilWriteMask(RendererStencilMask mask) noexcept {
    if (static_cast<uint8>(mask) > static_cast<uint8>(RendererStencilMask::Mask128)) {
        return component_checks::Invalid();
    }

    return AssignCustomDepthStencilWriteMask(mask);
}

Result<void>
PrimitiveComponent::SetVirtualTextures(Span<const SoftObjectRef<Object>> textures) noexcept {
    if (textures.Size() > MaxVirtualTextures) {
        return component_checks::Invalid();
    }

    Array<SoftObjectRef<Object>> copy(virtualTextures_.GetAllocator());
    if (auto reserved = copy.TryReserve(textures.Size()); !reserved) {
        return reserved;
    }

    for (const SoftObjectRef<Object>& texture : textures) {
        if (auto valid = texture.Validate(); !valid) {
            return valid;
        }

        SoftObjectRef<Object> value(copy.GetAllocator());
        if (auto assigned = value.TryAssign(texture); !assigned) {
            return assigned;
        }

        (void)copy.TryPushBack(Move(value));
    }

    return AssignVirtualTextures(copy);
}

Result<void> PrimitiveComponent::SetVirtualTextureLodBias(int32 bias) noexcept {
    if (bias < MinVirtualTextureLodBias || bias > MaxVirtualTextureLodBias) {
        return component_checks::Invalid();
    }

    return AssignVirtualTextureLodBias(bias);
}

Result<void> PrimitiveComponent::SetVirtualTextureCullMips(int32 mips) noexcept {
    if (mips < 0 || mips > MaxVirtualTextureCullMips) {
        return component_checks::Invalid();
    }

    return AssignVirtualTextureCullMips(mips);
}

Result<void> PrimitiveComponent::SetVirtualTextureMinCoverage(int32 coverage) noexcept {
    if (coverage < 0 || coverage > MaxVirtualTextureMinCoverage) {
        return component_checks::Invalid();
    }

    return AssignVirtualTextureMinCoverage(coverage);
}

Result<void>
PrimitiveComponent::SetVirtualTextureMainPass(rocks::VirtualTextureMainPass pass) noexcept {
    if (static_cast<uint8>(pass) > static_cast<uint8>(rocks::VirtualTextureMainPass::Always)) {
        return component_checks::Invalid();
    }

    return AssignVirtualTextureMainPass(pass);
}

Result<void> PrimitiveComponent::SetTranslucencySortDistanceOffset(float offset) noexcept {
    if (!math::IsFinite(offset)) {
        return component_checks::Invalid();
    }

    return AssignTranslucencySortDistanceOffset(offset);
}

#if ROCKS_WITH_EDITOR_DATA
Result<void>
PrimitiveComponent::SetLightBakeSettings(const LightBakePrimitiveSettings& settings) noexcept {
    // UE FLightmassPrimitiveSettings에는 하한이 없다 — 음수 boost는 음의 빛이라 거부한다(Ignis
    // 15.2절). 렌더러가 쓰지 않으므로 Render 다시 보내기는 없다.
    if (!math::IsFinite(settings.diffuseBoost) || settings.diffuseBoost < 0.0f ||
        !math::IsFinite(settings.emissiveBoost) || settings.emissiveBoost < 0.0f) {
        return component_checks::Invalid();
    }

    return AssignLightBakeSettings(settings);
}
#endif

Result<void> PrimitiveComponent::SetBoundsScale(float scale) noexcept {
    if (!math::IsFinite(scale) || scale <= 0.0f) {
        return component_checks::Invalid();
    }

    return AssignBoundsScale(scale);
}

void PrimitiveComponent::OnBoundsScaleAssigned() noexcept {
    InvalidateBounds();
    MarkRenderStateDirtyIfPresent();
}

void PrimitiveComponent::OnPhysicsFieldAssigned() noexcept {
    DeferEditEffect(EditEffect::Rebuild);
}

void PrimitiveComponent::OnNavigationFieldAssigned() noexcept {
    DeferEditEffect(EditEffect::Navigation);
}

void PrimitiveComponent::ApplyEditEffects(uint16 effects) noexcept {
    SceneComponent::ApplyEditEffects(effects);
    if ((effects & EditEffectBit(EditEffect::Geometry)) != 0) {
        // OnGeometryEdited가 body를 새로 만들고 내비게이션 통지까지 했다.
        return;
    }

    if ((effects & EditEffectBit(EditEffect::Rebuild)) != 0) {
        // 내비게이션 통지까지 한다.
        RebuildEditedBody();
    } else if ((effects & EditEffectBit(EditEffect::Navigation)) != 0) {
        NotifyNavigationDataChanged();
    }
}

void PrimitiveComponent::RebuildEditedBody() noexcept {
    // 등록 전이면 등록이 그때 값으로 만든다.
    if (!IsRegistered()) {
        return;
    }

    // 바뀐 재질 override는 다시 요청한다. 하위 객체 경로는 요청이 거부하고 알린다.
    const SoftObjectRef<Object>& material = bodySettings_.physMaterialOverride;
    if (requestedMaterial_ != material.asset || material.objectPath.ByteCount() != 0) {
        ReleaseOverrideMaterial();
        if (material.IsNull()) {
            hasOverrideMaterial_ = false;
            overrideMaterial_ = BodyMaterial{};
            UpdateBodyMaterialValue();
        }

        RequestOverrideMaterial();
    }

    // UE는 편집마다 컴포넌트를 다시 등록한다. 질량·형상·필터가 한꺼번에 바뀔 수 있어 body를 새로
    // 만든다(실패는 RecreateSystemStateNow가 Warning으로 남긴다).
    RebuildBody();
    UpdateOverlaps();
    NotifyNavigationDataChanged();
}

void PrimitiveComponent::RebuildBody() noexcept {
    if (!HasSystemState(SystemStateKind::Physics) && !WantsSystemState(SystemStateKind::Physics)) {
        return;
    }

    (void)RecreateSystemStateNow(SystemStateKind::Physics);
    WeldChildrenAfterRecreate();
}

void PrimitiveComponent::WeldChildrenAfterRecreate() noexcept {
    if (!IsWelded()) {
        ApplyWeldOnChildren();
        return;
    }

    // 다시 루트에 합쳐졌으면 풀렸던 자손은 그 루트가 합친다(자기 body가 없다).
    (void)GetWorld().With<PrimitiveComponent>(
        weldRoot_, [](PrimitiveComponent& root) noexcept { root.ApplyWeldOnChildren(); });
}

Result<void> PrimitiveComponent::SetCanCharacterStepUpOn(rocks::CanBeCharacterBase value) noexcept {
    if (static_cast<uint8>(value) > static_cast<uint8>(rocks::CanBeCharacterBase::Owner)) {
        return component_checks::Invalid();
    }

    return AssignCanCharacterStepUpOn(value);
}

bool PrimitiveComponent::CanCharacterStepUp(ObjectHandle pawn) const noexcept {
    // UE CanCharacterStepUp(PrimitiveComponent.cpp:5287).
    if (canCharacterStepUpOn_ != rocks::CanBeCharacterBase::Owner) {
        return canCharacterStepUpOn_ == rocks::CanBeCharacterBase::Yes;
    }

    const ObjectHandle owner = GetOwner();
    if (owner.IsNull() || !HasWorld()) {
        return false;
    }

    auto allowed = GetWorld().With<Actor>(
        owner, [pawn](Actor& actor) noexcept { return actor.CanBeBaseForCharacter(pawn); });
    return allowed && allowed.Value();
}

StringView PrimitiveComponent::CollisionProfileName() const noexcept {
    return collisionProfileName_.IsEmpty() ? DefaultCollisionProfileName()
                                           : collisionProfileName_.View();
}

namespace {

// 해석한 값이 표의 profile이면 body 사용자 지정 칸에 옮긴다(UE ReadConfig가 body에 복사 —
// CollisionData 5절).
Result<void> CopyResolvedProfile(const CollisionProfileTable& table,
                                 const ResolvedCollision& resolved, BodySettings& body) noexcept {
    if (!resolved.fromProfile) {
        return Result<void>::Success();
    }

    return MakeCustomCollision(table, resolved, body);
}

// MoveComponent 상수다(UE PrimitiveComponent.cpp — 7.1.10절).
// sweep 최소 이동 배율(UE 4·KINDA_SMALL_NUMBER — :3281).
constexpr double MinSweepMovementScale = 4.0;
// pullback(UE PullBackHit — :3095-3099): hit time에서 clamp(PullbackTime, PullbackTime/D, 1/D) +
// PullbackTimeSlack을 뺀다.
constexpr double PullbackTime = 0.1;
constexpr double PullbackTimeSlack = 0.001;
// 시작 겹침에서 빠져나가는지 보는 내적 허용 오차와 시작 겹침으로 보는 hit 거리(UE CVar 기본값 0 —
// :125·:134).
constexpr double InitialOverlapTolerance = 0.0;
constexpr double HitDistanceTolerance = 0.0;
// 같은 회전으로 보는 성분 허용 오차(UE SCENECOMPONENT_QUAT_TOLERANCE — 최소 이동 판정).
constexpr double MoveQuaternionTolerance = 1.0e-8;
// 움직였는지 보는 위치·회전 허용 오차(UE InternalSetWorldLocationAndRotation의 FVector::Equals·
// FQuat::Equals 기본값 KINDA_SMALL_NUMBER — SceneComponent.cpp).
constexpr double MovedTolerance = math::KindaSmallNumber<double>;

// UE FQuat::Equals: 성분마다 허용 오차 안이면 같고, 부호가 반대인 같은 회전도 같다.
bool SameMoveRotation(const Quatd& a, const Quatd& b,
                      double tolerance = MoveQuaternionTolerance) noexcept {
    auto near = [tolerance](const Quatd& p, const Quatd& q, double sign) noexcept {
        return math::Abs(p.x - sign * q.x) <= tolerance &&
               math::Abs(p.y - sign * q.y) <= tolerance &&
               math::Abs(p.z - sign * q.z) <= tolerance && math::Abs(p.w - sign * q.w) <= tolerance;
    };
    return near(a, b, 1.0) || near(a, b, -1.0);
}

// UE FVector::Equals: 성분마다 허용 오차 안이면 같다.
bool SameMoveLocation(const Vec3d& a, const Vec3d& b) noexcept {
    return math::Abs(a.x - b.x) <= MovedTolerance && math::Abs(a.y - b.y) <= MovedTolerance &&
           math::Abs(a.z - b.z) <= MovedTolerance;
}

// UE PullBackHit: 막는 면에 붙지 않게 hit time을 조금 앞으로 당긴다.
void PullBackHit(HitResult& hit, double distance) noexcept {
    const double desiredTimeBack =
        math::Clamp(PullbackTime, PullbackTime / distance, 1.0 / distance) + PullbackTimeSlack;
    hit.time = math::Clamp(hit.time - desiredTimeBack, 0.0, 1.0);
}

// UE ShouldIgnoreHitResult(:3115-3165): 시작 겹침에서 빠져나가는 막는 hit는 무시한다.
bool ShouldIgnoreHit(const HitResult& hit, const Vec3d& moveDirection,
                     const MoveOptions& options) noexcept {
    if (!hit.blockingHit || options.neverIgnoreBlockingOverlaps) {
        return false;
    }

    if (hit.distance < HitDistanceTolerance || hit.startPenetrating) {
        return Dot(hit.impactNormal, moveDirection) > InitialOverlapTolerance;
    }

    return false;
}

// UE ShouldIgnoreHitResult의 base 무시(:3118-3131 — MOVECOMP_IgnoreBases): 이동 Actor와 hit Actor가
// 어느 쪽으로든 base 관계면 참이다. 빌리지 못하는 Actor(옛 handle)는 관계 없음이다.
bool IsMoveBaseRelated(World& world, ObjectHandle movingActor, ObjectHandle hitActor) noexcept {
    if (movingActor.IsNull() || hitActor.IsNull()) {
        return false;
    }

    auto forward = world.With<Actor>(
        movingActor, [hitActor](Actor& actor) noexcept { return actor.IsBasedOnActor(hitActor); });
    if (forward && forward.Value()) {
        return true;
    }

    auto backward = world.With<Actor>(hitActor, [movingActor](Actor& actor) noexcept {
        return actor.IsBasedOnActor(movingActor);
    });
    return backward && backward.Value();
}

// 이동 저장소를 되돌릴 때 남길 최대 원소 용량이다(PhysicsModule 11.4.3절 — 드문 큰 이동이 메모리를
// 계속 쥐지 않게).
constexpr usize MoveScratchRetainLimit = 16;

// 컴포넌트 이동 저장소를 이동 하나 동안 빌린다(11.4.3절). 만들 때 컴포넌트 쪽을 옮겨 오고(컴포넌트
// 쪽은 비어 안쪽 이동은 따로 할당한다), 끝날 때 비운 뒤 상한 안이고 컴포넌트 쪽보다 용량이 크면
// 되돌린다.
template <class T>
class MoveScratchLease {
public:
    explicit MoveScratchLease(Array<T>& owner) noexcept : items(Move(owner)), owner_(owner) {
    }

    MoveScratchLease(const MoveScratchLease&) = delete;
    MoveScratchLease& operator=(const MoveScratchLease&) = delete;

    ~MoveScratchLease() {
        items.Clear();
        if (items.Capacity() <= MoveScratchRetainLimit && items.Capacity() > owner_.Capacity()) {
            owner_ = Move(items);
        }
    }

    // 이번 이동이 쓰는 저장소다.
    Array<T> items;

private:
    Array<T>& owner_;
};

// include면 handle을 더하고(이미 있거나 null이면 그대로) 아니면 뺀다. 오류: 할당 실패.
Result<void> SetHandleInList(Array<ObjectHandle>& list, ObjectHandle handle,
                             bool include) noexcept {
    for (usize index = 0; index < list.Size(); ++index) {
        if (list[index] == handle) {
            if (!include) {
                list[index] = list[list.Size() - 1];
                (void)list.TryPopBack();
            }

            return Result<void>::Success();
        }
    }

    if (!include || handle.IsNull()) {
        return Result<void>::Success();
    }

    return list.TryPushBack(handle);
}

// overlap 알림의 시작·끝이다.
enum class OverlapEdge : uint8 {
    Begin,
    End
};

WeakObjectRef<Actor> ActorRef(ObjectHandle actor) noexcept {
    return WeakObjectRef<Actor>(actor);
}

WeakObjectRef<PrimitiveComponent> PrimitiveRef(ObjectHandle component) noexcept {
    return WeakObjectRef<PrimitiveComponent>(component);
}

// 알림을 받을 수 있는 Actor인지다(UE IsActorValidToNotify — IsValid). Rocks의 파괴 대기는 UE의
// MarkAsGarbage 뒤에 해당한다. 자기 파괴 정리 중(destroying)이면 파괴 대기여도 받는다(UE는 정리가
// MarkAsGarbage보다 먼저다).
bool CanNotifyActor(World& world, ObjectHandle actor, bool destroying) noexcept {
    auto state = world.GetActorState(actor);
    return state && (destroying || state.Value() != ActorState::PendingDestroy);
}

bool CanNotifyComponent(World& world, ObjectHandle component, bool destroying) noexcept {
    auto state = world.GetComponentState(component);
    return state && (destroying || state.Value() != ComponentState::PendingDestroy);
}

// actor의 overlap 가상 hook이다(UE NotifyActorBeginOverlap·NotifyActorEndOverlap).
void CallActorOverlapHook(World& world, ObjectHandle actor, ObjectHandle other, OverlapEdge edge,
                          bool destroying) noexcept {
    if (!CanNotifyActor(world, actor, destroying)) {
        return;
    }

    (void)world.With<Actor>(actor, [&](Actor& target) noexcept {
        if (edge == OverlapEdge::Begin) {
            target.OnBeginOverlap(other);
        } else {
            target.OnEndOverlap(other);
        }
    });
}

// actor의 overlap 이벤트다(UE OnActorBeginOverlap·OnActorEndOverlap).
void BroadcastActorOverlap(World& world, ObjectHandle actor, ObjectHandle other, OverlapEdge edge,
                           bool destroying) noexcept {
    if (!CanNotifyActor(world, actor, destroying)) {
        return;
    }

    (void)world.With<Actor>(actor, [&](Actor& target) noexcept {
        const EventContext context{world.Objects(), world.Access(), actor};
        if (edge == OverlapEdge::Begin) {
            target.actorOverlapBegan.Broadcast(context, ActorRef(actor), ActorRef(other));
        } else {
            target.actorOverlapEnded.Broadcast(context, ActorRef(actor), ActorRef(other));
        }
    });
}

// 외부 물리 관찰자에 쌍의 한쪽을 넘긴다(ScriptRuntime 15장 19.9절 f3-D4 — 컴포넌트 이벤트 바로
// 뒤, 같은 조건).
void NotifyExternal(World& world, ExternalPhysicsNoticeKind kind, ObjectHandle actor,
                    ObjectHandle myComponent, ObjectHandle otherActor, ObjectHandle otherComponent,
                    const HitResult* hit = nullptr) noexcept {
    ExternalPhysicsNotice notice;
    notice.kind = kind;
    notice.actor = actor;
    notice.myComponent = myComponent;
    notice.otherActor = otherActor;
    notice.otherComponent = otherComponent;
    if (hit != nullptr) {
        notice.hit = *hit;
    }

    world.NotifyExternalPhysics(notice);
}

// hit 한쪽을 알린다(UE AActor::InternalDispatchBlockingHit — Actor.cpp:3525-3551,
// DispatchPhysicsCollisionHit — 7.1.14절): Actor가 알림을 받을 수 있으면 OnHit, 그 뒤에도 받을 수
// 있으면 actorHit, 컴포넌트가 아직 살아 있으면 componentHit다(hook이 자기를 파괴하면 이어지는
// 이벤트는 나지 않는다).
void NotifyHitSide(World& world, ObjectHandle actor, ObjectHandle myComponent,
                   ObjectHandle otherActor, ObjectHandle otherComponent, bool selfMoved,
                   const Vec3d& normalImpulse, const HitResult& hit) noexcept {
    if (CanNotifyActor(world, actor, false)) {
        (void)world.With<Actor>(actor, [&](Actor& target) noexcept {
            target.OnHit(myComponent, otherActor, otherComponent, selfMoved, normalImpulse, hit);
        });
    }

    if (CanNotifyActor(world, actor, false)) {
        (void)world.With<Actor>(actor, [&](Actor& target) noexcept {
            target.actorHit.Broadcast({world.Objects(), world.Access(), actor}, ActorRef(actor),
                                      ActorRef(otherActor), normalImpulse, hit);
        });
    }

    if (CanNotifyComponent(world, myComponent, false)) {
        (void)world.With<PrimitiveComponent>(
            myComponent, [&](PrimitiveComponent& component) noexcept {
                component.componentHit.Broadcast({world.Objects(), world.Access(), myComponent},
                                                 PrimitiveRef(myComponent), ActorRef(otherActor),
                                                 PrimitiveRef(otherComponent), normalImpulse, hit);
            });
        NotifyExternal(world, ExternalPhysicsNoticeKind::Hit, actor, myComponent, otherActor,
                       otherComponent, &hit);
    }
}

// sweep이 아닌 겹침의 hit다(UE FOverlapInfo(Component) — 컴포넌트·Actor만 채운다).
HitResult OverlapInfoHit(ObjectHandle component, ObjectHandle actor) noexcept {
    HitResult hit;
    hit.component = component;
    hit.actor = actor;
    return hit;
}

bool KnownCollisionEnabled(CollisionEnabled value) noexcept {
    return static_cast<uint32>(value) < CollisionEnabledCount;
}

bool KnownCollisionChannel(CollisionChannel channel) noexcept {
    return static_cast<uint32>(channel) < CollisionChannelCount;
}

bool KnownCollisionResponse(CollisionResponse response) noexcept {
    return static_cast<uint32>(response) < CollisionResponseCount;
}

} // namespace

Result<void> PrimitiveComponent::SetCollisionProfileName(StringView name) noexcept {
    // 클래스 기본과 같으면 빈 값(기본 따름)으로 둔다(24.3.4절 — UE FName처럼 대소문자 무시).
    String previous = Move(collisionProfileName_);
    collisionProfileName_ = String(previous.GetAllocator());
    if (!EqualsIgnoringAsciiCase(name, DefaultCollisionProfileName())) {
        if (auto assigned = collisionProfileName_.TryAssign(name); !assigned) {
            collisionProfileName_ = Move(previous);
            return assigned;
        }
    }

    if (!HasWorld()) {
        OnCollisionProfileNameSet();
        return NotifyCollisionFields();
    }

    // 표에 있으면 profile 값을 body에 옮긴다. 없으면 body는 마지막 해석 값 그대로다.
    const CollisionProfileTable& table = GetWorld().CollisionProfiles();
    const ResolvedCollision resolved =
        ResolveCollision(table, CollisionProfileName(), bodySettings_);
    if (auto copied = CopyResolvedProfile(table, resolved, bodySettings_); !copied) {
        collisionProfileName_ = Move(previous);
        return copied;
    }

    UpdateBodyCollision();
    OnCollisionProfileNameSet();
    return NotifyCollisionFields();
}

Result<void> PrimitiveComponent::NotifyCollisionFields() noexcept {
    auto name = NotifyChanged<&PrimitiveComponent::collisionProfileName_>();
    auto body = NotifyChanged<&PrimitiveComponent::bodySettings_>();
    return name ? Move(body) : Move(name);
}

bool PrimitiveComponent::UsesOwnCollision() const noexcept {
    if (auto resolved = ResolveOwnCollision(); resolved) {
        return !resolved.Value().fromProfile;
    }

    return EqualsIgnoringAsciiCase(CollisionProfileName(), StringView(CustomCollisionProfileName));
}

Result<void> PrimitiveComponent::AlignOwnCollision() noexcept {
    if (!HasWorld()) {
        return Result<void>::Success();
    }

    const CollisionProfileTable& table = GetWorld().CollisionProfiles();
    const ResolvedCollision resolved =
        ResolveCollision(table, CollisionProfileName(), bodySettings_);
    if (!resolved.fromProfile) {
        return Result<void>::Success();
    }

    if (auto copied = CopyResolvedProfile(table, resolved, bodySettings_); !copied) {
        return copied;
    }

    return NotifyChanged<&PrimitiveComponent::bodySettings_>();
}

namespace {

// 실행 중 API가 거부하는 body 값을 가까운 값으로 옮긴다(질량은 UE ClampMin).
void ClampBodyValues(BodySettings& settings) noexcept {
    settings.massInKgOverride = math::Max(settings.massInKgOverride, MinBodyMassKilograms);
    settings.massScale = math::Max(settings.massScale, MinBodyMassScale);
    settings.linearDamping = math::Max(settings.linearDamping, 0.0f);
    settings.angularDamping = math::Max(settings.angularDamping, 0.0f);
    settings.maxAngularVelocity = math::Max(settings.maxAngularVelocity, 0.0f);
}

bool HasFiniteBodyValues(const BodySettings& settings) noexcept {
    return math::IsFinite(settings.massInKgOverride) && math::IsFinite(settings.massScale) &&
           math::IsFinite(settings.linearDamping) && math::IsFinite(settings.angularDamping) &&
           math::IsFinite(settings.maxAngularVelocity) &&
           math::IsFinite(settings.walkableSlope.angleDegrees) &&
           component_checks::FiniteVector(settings.centerOfMassOffset) &&
           component_checks::FiniteVector(settings.inertiaTensorScale) &&
           component_checks::FiniteVector(settings.customDofPlaneNormal);
}

} // namespace

Result<void> PrimitiveComponent::SetBodySettings(const BodySettings& settings) noexcept {
    if (!HasFiniteBodyValues(settings)) {
        return component_checks::Invalid();
    }

    Allocator& allocator = collisionProfileName_.GetAllocator();
    BodySettings next = detail::MakeAllocatedValue<BodySettings>(allocator);
    if (auto copied = detail::TryCopyValue(next, settings, allocator); !copied) {
        return copied;
    }

    ClampBodyValues(next);
    HoldEditEffect(EditEffect::Rebuild);
    auto assigned = AssignBodySettings(next);
    // 쥔 것이 남아 있으면 Apply가 불리지 않았다: 값이 같거나 쓰지 못했다.
    if (ConsumeEditEffectHold(EditEffect::Rebuild)) {
        return assigned;
    }

    auto aligned = AlignOwnCollision();
    RebuildEditedBody();
    return assigned ? Move(aligned) : Move(assigned);
}

#if ROCKS_WITH_EDITOR_DATA
bool PrimitiveComponent::CanEditField(const EditQuery& query) const noexcept {
    // UE FBodyInstanceCustomization::ShouldEnableCustomCollisionSetup: 다른 profile에서는 profile
    // 값이 이긴다.
    if (query.memberField ==
            GeneratedType<PrimitiveComponent>::NotifyId<&PrimitiveComponent::bodySettings_>() &&
        query.path.steps.Size() > 1) {
        static const Guid objectType = SchemaFieldId<BodySettings>("objectType");
        static const Guid responses = SchemaFieldId<BodySettings>("customResponses");
        const Guid member = query.path.steps[1].fieldId;
        if (member == objectType || member == responses) {
            return UsesOwnCollision();
        }
    }

    return SceneComponent::CanEditField(query);
}

Result<void> PrimitiveComponent::AddLinkedFields(Guid field, EditCompanions& out) const noexcept {
    if (IsCollisionProfileField(field)) {
        return out.Add(
            GeneratedType<PrimitiveComponent>::NotifyId<&PrimitiveComponent::bodySettings_>());
    }

    return SceneComponent::AddLinkedFields(field, out);
}

Result<void> PrimitiveComponent::AddCollisionFields(EditCompanions& out) noexcept {
    using Type = GeneratedType<PrimitiveComponent>;
    if (auto added = out.Add(Type::NotifyId<&PrimitiveComponent::collisionProfileName_>());
        !added) {
        return added;
    }

    return out.Add(Type::NotifyId<&PrimitiveComponent::bodySettings_>());
}

Guid PrimitiveComponent::BodySettingsField() noexcept {
    return GeneratedType<PrimitiveComponent>::NotifyId<&PrimitiveComponent::bodySettings_>();
}

bool PrimitiveComponent::IsCollisionProfileField(Guid field) noexcept {
    return field == GeneratedType<PrimitiveComponent>::NotifyId<
                        &PrimitiveComponent::collisionProfileName_>();
}

Result<void> PrimitiveComponent::SettleEditedField(Guid field) noexcept {
    using Type = GeneratedType<PrimitiveComponent>;
    if (field == Type::NotifyId<&PrimitiveComponent::minDrawDistance_>()) {
        return AssignMinDrawDistance(math::Max(minDrawDistance_, 0.0f));
    }

    if (field == Type::NotifyId<&PrimitiveComponent::desiredMaxDrawDistance_>()) {
        return AssignDesiredMaxDrawDistance(math::Max(desiredMaxDrawDistance_, 0.0f));
    }

    if (field == Type::NotifyId<&PrimitiveComponent::customDepthStencilValue_>()) {
        return AssignCustomDepthStencilValue(
            math::Clamp(customDepthStencilValue_, 0, MaxCustomDepthStencilValue));
    }

    if (field == Type::NotifyId<&PrimitiveComponent::boundsScale_>()) {
        return AssignBoundsScale(math::Max(boundsScale_, MinBoundsScale));
    }

    if (field == Type::NotifyId<&PrimitiveComponent::collisionProfileName_>()) {
        // 클래스 기본과 같으면 빈 값으로 둔다(SetCollisionProfileName과 같다).
        Result<void> named = Result<void>::Success();
        if (!collisionProfileName_.IsEmpty() &&
            EqualsIgnoringAsciiCase(collisionProfileName_.View(), DefaultCollisionProfileName())) {
            named = AssignCollisionProfileName(String(collisionProfileName_.GetAllocator()));
        }

        // 다른 출처(메시 기본 충돌)를 먼저 꺼야 고른 profile의 값을 옮긴다.
        OnCollisionProfileNameSet();
        auto aligned = AlignOwnCollision();
        return named ? Move(aligned) : Move(named);
    }

    if (field == Type::NotifyId<&PrimitiveComponent::bodySettings_>()) {
        ClampBodyValues(bodySettings_);
        return AlignOwnCollision();
    }

    // EditorOnly 필드는 통지 id가 없다.
    static const Guid lightBake = SchemaFieldId<PrimitiveComponent>("lightBakeSettings_");
    if (field == lightBake) {
        // UE StaticMeshComponent.cpp:2015.
        LightBakePrimitiveSettings settings = lightBakeSettings_;
        settings.emissiveBoost = math::Max(settings.emissiveBoost, 0.0f);
        settings.diffuseBoost = math::Max(settings.diffuseBoost, 0.0f);
        return AssignLightBakeSettings(settings);
    }

    return SceneComponent::SettleEditedField(field);
}
#endif

Result<void>
PrimitiveComponent::UseExternalCollision(const BodyCollisionDefaults& defaults) noexcept {
    if (!HasWorld()) {
        return component_checks::Invalid();
    }

    auto copied = CopyExternalCollision(defaults);
    // 통지만 실패했으면 값은 바뀌었다. 바뀐 것이 없으면 아래는 같은 값을 다시 볼 뿐이다.
    UpdateBodyCollision();
    return copied;
}

Result<void>
PrimitiveComponent::CopyExternalCollision(const BodyCollisionDefaults& defaults) noexcept {
    if (!HasWorld()) {
        return component_checks::Invalid();
    }

    const CollisionProfileTable& table = GetWorld().CollisionProfiles();
    const ResolvedCollision resolved = ResolveCollision(table, defaults);
    // 이름을 먼저 준비해 할당 실패 때 아무것도 바꾸지 않는다.
    String name(collisionProfileName_.GetAllocator());
    // 표에 없는 이름은 등록 규칙처럼 이름을 두고 자기 값을 쓴다(UE는 Custom으로 바꾼다 —
    // CollisionData 5절의 Rocks 규칙).
    const StringView chosen = resolved.fromProfile      ? resolved.profileName
                              : resolved.profileMissing ? EffectiveProfileName(defaults)
                                                        : StringView(CustomCollisionProfileName);
    if (!EqualsIgnoringAsciiCase(chosen, DefaultCollisionProfileName())) {
        if (auto assigned = name.TryAssign(chosen); !assigned) {
            return assigned;
        }
    }

    if (resolved.profileMissing) {
        LogContextScope context("World", GetWorld().Name());
        Log::Warning(LogWorld,
                     "Primitive component #{Slot} default collision profile '{Profile}' is not in "
                     "the profile table; keeping the name with its own collision values ({Code})",
                     Handle().slot, EffectiveProfileName(defaults), DiagCollisionProfileMissing);
    } else if (auto made = MakeCustomCollision(table, resolved, bodySettings_); !made) {
        return made;
    }

    collisionProfileName_ = Move(name);
    return NotifyCollisionFields();
}

Result<ResolvedCollision> PrimitiveComponent::TryResolveCollision() const noexcept {
    auto resolved = ResolveOwnCollision();
    // 소유 Actor 표지가 꺼지면 아무 충돌도 없다(UE GetCollisionEnabled·
    // GetCollisionEnabled_CheckOwner — BodyInstance.cpp:927).
    if (resolved && !GetWorld().IsActorCollisionEnabled(GetOwner())) {
        resolved.Value().collisionEnabled = CollisionEnabled::NoCollision;
    }

    return resolved;
}

Result<ResolvedCollision> PrimitiveComponent::ResolveOwnCollision() const noexcept {
    if (!HasWorld()) {
        return Result<ResolvedCollision>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<ResolvedCollision>::Success(
        ResolveCollision(GetWorld().CollisionProfiles(), CollisionProfileName(), bodySettings_));
}

template <class Edit>
Result<void> PrimitiveComponent::EditCustomCollision(Edit&& edit) noexcept {
    if (!HasWorld()) {
        return component_checks::Invalid();
    }

    const CollisionProfileTable& table = GetWorld().CollisionProfiles();
    ResolvedCollision resolved = ResolveCollision(table, CollisionProfileName(), bodySettings_);
    if (!edit(resolved)) {
        return Result<void>::Success();
    }

    // 이름을 먼저 준비해 할당 실패 때 아무것도 바꾸지 않는다.
    String custom(collisionProfileName_.GetAllocator());
    if (auto assigned = custom.TryAssign(CustomCollisionProfileName); !assigned) {
        return assigned;
    }

    if (auto made = MakeCustomCollision(table, resolved, bodySettings_); !made) {
        return made;
    }

    collisionProfileName_ = Move(custom);
    UpdateBodyCollision();
    return NotifyCollisionFields();
}

Result<void> PrimitiveComponent::SetCollisionEnabled(CollisionEnabled enabled) noexcept {
    if (!KnownCollisionEnabled(enabled)) {
        return component_checks::Invalid();
    }

    return EditCustomCollision([enabled](ResolvedCollision& resolved) noexcept {
        if (resolved.collisionEnabled == enabled) {
            return false;
        }

        resolved.collisionEnabled = enabled;
        return true;
    });
}

Result<void> PrimitiveComponent::SetCollisionObjectType(CollisionChannel channel) noexcept {
    if (!KnownCollisionChannel(channel)) {
        return component_checks::Invalid();
    }

    // UE FBodyInstance::SetObjectType(BodyInstance.cpp:675)은 값을 비교하지 않고 언제나 Custom으로
    // 바꾼다(Enabled·응답과 다르다).
    return EditCustomCollision([channel](ResolvedCollision& resolved) noexcept {
        resolved.objectType = channel;
        return true;
    });
}

Result<void>
PrimitiveComponent::SetCollisionResponseToChannel(CollisionChannel channel,
                                                  CollisionResponse response) noexcept {
    if (!KnownCollisionChannel(channel) || !KnownCollisionResponse(response)) {
        return component_checks::Invalid();
    }

    return EditCustomCollision([channel, response](ResolvedCollision& resolved) noexcept {
        return resolved.responses.Set(channel, response);
    });
}

Result<void>
PrimitiveComponent::SetCollisionResponseToAllChannels(CollisionResponse response) noexcept {
    if (!KnownCollisionResponse(response)) {
        return component_checks::Invalid();
    }

    return EditCustomCollision([response](ResolvedCollision& resolved) noexcept {
        return resolved.responses.SetAll(response);
    });
}

Result<void> PrimitiveComponent::BuildBodyGeometry(BodyGeometry&) const noexcept {
    return Result<void>::Success();
}

Result<void> PrimitiveComponent::BuildNavigationGeometry(BodyGeometry& geometry) const noexcept {
    return BuildBodyGeometry(geometry);
}

Result<void> PrimitiveComponent::AppendNavigationInstances(Array<Transform>&) const noexcept {
    return Result<void>::Success();
}

bool PrimitiveComponent::IsZeroExtent() const noexcept {
    return false;
}

bool PrimitiveComponent::QueryBodies(Span<const PhysicsBodyHandle>& out) const noexcept {
    out = {};
    return false;
}

Transform PrimitiveComponent::BodyWorldTransform() const noexcept {
    // 행렬 분해(TryWorldTransform)는 0 scale·shear에서 실패하고 반사 부호를 x축으로 옮긴다. UE처럼
    // 월드 위치·회전·scale을 따로 쓴다(shear·0 scale·반사에서도 값이 있다 — UE
    // GetComponentTransform).
    return Transform(WorldQuaternion(), WorldLocation(), WorldScale3D());
}

BodyMotion PrimitiveComponent::PhysicsBodyMotion() const noexcept {
    if (Mobility() != ComponentMobility::Movable) {
        return BodyMotion::Static;
    }

    return WantsSimulation() ? BodyMotion::Dynamic : BodyMotion::Kinematic;
}

bool PrimitiveComponent::WeldsLikeDynamic() const noexcept {
    return Mobility() == ComponentMobility::Movable && bodySettings_.simulatePhysics;
}

bool PrimitiveComponent::WantsSystemState(SystemStateKind kind) const noexcept {
    if (kind != SystemStateKind::Physics) {
        return SceneComponent::WantsSystemState(kind);
    }

    if (!HasWorld() || GetWorld().GetPhysicsScene() == nullptr) {
        return false;
    }

    // override 재질을 처음 기다리는 동안은 body를 만들지 않는다(PhysicsModule 7.1.31절 PH7a2 —
    // 메시 형상처럼, 다음 우선순위 재질로 시뮬레이션하지 않는다). 값이 오면
    // ApplyOverrideBodyMaterial이 만든다. 이미 있는 body는 새 값이 올 때까지 앞 재질로 둔다 —
    // 기다리는 동안 형상을 바꿨다고 바닥이 사라지지 않는다.
    if (IsWaitingForBodyMaterial() && bodyHandle_.IsNull() && !IsWelded()) {
        return false;
    }

    // body 구조는 자기 값으로 정한다 — Actor 충돌 마커는 필터만 바꾸고 body를 지우지 않는다
    // (Docs/Design/WorldSettings 3.4.1절). 부딪히지 않는 컴포넌트가 형상을 만들지 않게 먼저 본다.
    auto resolved = ResolveOwnCollision();
    if (!resolved || !WantsBodyForCollision(resolved.Value().collisionEnabled)) {
        return false;
    }

    // 할당 실패면 상태를 원한다(만들기가 그 오류를 낸다 — 조용히 body 없이 두지 않는다).
    BodyGeometry geometry(overlappingComponents_.GetAllocator());
    auto built = BuildBodyGeometry(geometry);
    return !built || !geometry.IsEmpty();
}

void PrimitiveComponent::SetAlwaysCreatePhysicsState(bool always) noexcept {
    if (alwaysCreatePhysicsState_ == always) {
        return;
    }

    ChangeFieldNow(EditEffect::Rebuild, &PrimitiveComponent::AssignAlwaysCreatePhysicsState,
                   always);
    // 등록 중이면 원함이 바뀐 물리 상태를 바로 맞춘다(UE는 다음 EnsurePhysicsStateCreated까지
    // 그대로다 — 9.9.10절).
    UpdateBodyCollision();
}

Result<void> PrimitiveComponent::CreateSystemState(SystemStateKind kind) noexcept {
    if (kind != SystemStateKind::Physics) {
        return SceneComponent::CreateSystemState(kind);
    }

    // 자동 weld(UE InitBody — BodyInstance.cpp:1525-1541, 7.1.23절): 게임 World에서 Movable이고
    // 질의 전용이 아니면 부모 쪽 루트 body에 합쳐 본다. 합쳤으면 자기 body를 만들지 않는다.
    if (weldAuthority_ == WeldAuthority::Welded && !Parent().IsNull() &&
        WeldToImplementation(Parent(), true, true)) {
        return Result<void>::Success(); // 서버에서 합쳐져 있다
    }

    if (bodySettings_.autoWeld && weldAuthority_ != WeldAuthority::Separate &&
        PhysicsBodyMotion() != BodyMotion::Static && !Parent().IsNull()) {
        const WorldKind worldKind = GetWorld().Kind();
        auto resolved = ResolveOwnCollision();
        const bool gameWorld = worldKind == WorldKind::Game || worldKind == WorldKind::Tryout;
        if (gameWorld && resolved &&
            resolved.Value().collisionEnabled != CollisionEnabled::QueryOnly &&
            WeldToImplementation(Parent(), false, false)) {
            return Result<void>::Success();
        }
    }

    return CreateOwnBody();
}

Result<void> PrimitiveComponent::CreateOwnBody() noexcept {
    PhysicsScene* scene = GetWorld().GetPhysicsScene();
    auto resolved = TryResolveCollision();
    if (scene == nullptr || !resolved) {
        return Result<void>::Failure(!resolved ? resolved.Error() : ErrorCode::NotReady);
    }

    BodyGeometry geometry(overlappingComponents_.GetAllocator());
    if (auto built = BuildBodyGeometry(geometry); !built) {
        return built;
    }

    if (geometry.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    BodyCreateDesc desc;
    desc.geometry = geometry.View();

    desc.component = Handle();
    desc.actor = GetOwner();
    desc.worldTransform = BodyWorldTransform();
    desc.collision = resolved.Value();
    desc.settings = &bodySettings_;
    desc.material = bodyMaterial_;
    desc.multiBodyOverlap = multiBodyOverlap_;
    sceneMaterial_ = bodyMaterial_;
    Array<BodyMaterial> triangleMaterials(overlappingComponents_.GetAllocator());
    if (auto built = BuildTriangleMaterials(triangleMaterials); !built) {
        return built;
    }

    desc.triangleMaterials = triangleMaterials.View();
    Array<SharedPtr<const TriangleMaterialMask>> triangleMasks(
        overlappingComponents_.GetAllocator());
    if (auto built = BuildTriangleMasks(triangleMasks); !built) {
        return built;
    }

    desc.triangleMasks = triangleMasks.View();
    desc.motion = PhysicsBodyMotion();
    if (desc.motion == BodyMotion::Static && bodySettings_.simulatePhysics) {
        LogContextScope context("World", GetWorld().Name());
        Log::Warning(LogWorld,
                     "Primitive component #{Slot} simulates physics but is not Movable; creating "
                     "a static body ({Code})",
                     Handle().slot, DiagSimulateOnStaticBody);
    }

    // 시작 잠듦: startAwake가 거짓이고 소유 Actor가 시작 전이면 잠든 채 넣는다(2.3절).
    auto ownerState = GetWorld().GetActorState(GetOwner());
    const bool ownerPlaying = ownerState && ownerState.Value() == ActorState::Playing;
    desc.startAwake = bodySettings_.startAwake || ownerPlaying;
    auto created = scene->CreateBody(desc);
    if (!created) {
        return Result<void>::Failure(created.Error());
    }

    bodyHandle_ = created.Value();
    return Result<void>::Success();
}

void PrimitiveComponent::DestroySystemState(SystemStateKind kind) noexcept {
    if (kind != SystemStateKind::Physics) {
        SceneComponent::DestroySystemState(kind);
        return;
    }

    // weld를 푼다(UE OnDestroyPhysicsState — PrimitiveComponent.cpp:1148-1150): 자기는 body를 다시
    // 만들지 않고, 내 body에 weld된 자손은 자기 body를 다시 만든다(7.1.23절).
    UnWeldInternal(false);
    UnWeldFromThis();
    if (!bodyHandle_.IsNull()) {
        if (PhysicsScene* scene = GetWorld().GetPhysicsScene(); scene != nullptr) {
            scene->DestroyBody(bodyHandle_);
        }

        bodyHandle_ = {};
    }
}

void PrimitiveComponent::OnSystemStateChanged(SystemStateKind kind, bool created) noexcept {
    SceneComponent::OnSystemStateChanged(kind, created);
    if (kind != SystemStateKind::Physics) {
        return;
    }

    if (created) {
        WeldReceivedDescendants();
    }

    // UE OnCreatePhysicsState·OnDestroyPhysicsState 끝(PrimitiveComponent.cpp:971·1169 — bit 확정
    // 뒤, 7.1.19절).
    componentPhysicsStateChanged.Broadcast(
        {GetWorld().Objects(), GetWorld().Access(), Handle()}, PrimitiveRef(Handle()),
        created ? ComponentPhysicsStateChange::Created : ComponentPhysicsStateChange::Destroyed);
}

void PrimitiveComponent::DispatchWakeEvents(bool awake) noexcept {
    World& world = GetWorld();
    // UE ShouldDispatchWakeEvents — 발행 때 GetBodyInstance()의 bGenerateWakeEvents
    // (PrimitiveComponent.cpp:3652, skeletal은 루트 body 값 — PhysicsModule 9.5절 PH9d3b).
    if (GetGenerateWakeEvents() && CanNotifyComponent(world, Handle(), false)) {
        const EventContext context{world.Objects(), world.Access(), Handle()};
        if (awake) {
            componentWake.Broadcast(context, PrimitiveRef(Handle()));
        } else {
            componentSleep.Broadcast(context, PrimitiveRef(Handle()));
        }
    }

    // 이 컴포넌트의 루트 body에 직접 weld된 자식에 전한다(UE DispatchWakeEvents — :3623-3637,
    // 7.1.23절: 자식 WeldParent == GetBodyInstance(None)). 뼈마다 body를 가진 파생은 루트 body에
    // weld된 자식만이고 다른 뼈 body에 weld된 자식은 받지 않는다(PhysicsModule 9.9.7절). handler가
    // 계층을 바꿀 수 있어 하나씩 다시 읽는다.
    if (!HasWorld()) {
        return;
    }

    const ObjectHandle self = Handle();
    const PhysicsBodyHandle rootBody = RootPhysicsBody();
    for (usize index = 0; index < Children().Size(); ++index) {
        (void)world.With<PrimitiveComponent>(
            Children()[index], [&](PrimitiveComponent& child) noexcept {
                if (child.weldRoot_ == self && !rootBody.IsNull() && child.weldBody_ == rootBody) {
                    child.DispatchWakeEvents(awake);
                }
            });
    }
}

void PrimitiveComponent::SetSimulatePhysicsValue(bool simulate) noexcept {
    bodySettings_.simulatePhysics = simulate;
}

void PrimitiveComponent::SetNotifyRigidBodyCollisionValue(bool notify) noexcept {
    bodySettings_.notifyRigidBodyCollision = notify;
}

void PrimitiveComponent::SetEnableGravityValue(bool enable) noexcept {
    bodySettings_.enableGravity = enable;
}

void PrimitiveComponent::SetSimulatePhysics(bool simulate) noexcept {
    // 켤 때 부모에서 뗀다(UE FBodyInstance::SetInstanceSimulatePhysics —
    // BodyInstance.cpp:2671-2686). 서버가 위치를 정하는 루트의 붙임도 서버가 정한다. 떼기가
    // 실패하면(KeepWorld를 표현할 수 없는 부모 scale) 붙은 채 시뮬레이션한다.
    if (simulate && !IsMovedByServer() && IsRegistered() && !Parent().IsNull()) {
        (void)Detach(AttachmentRule::KeepWorld);
    }

    const bool wasSimulating = bodySettings_.simulatePhysics;
    bodySettings_.simulatePhysics = simulate;
    if (bodyHandle_.IsNull()) {
        return;
    }

    PhysicsScene* scene = GetWorld().GetPhysicsScene();
    if (scene == nullptr) {
        return;
    }

    const BodyMotion motion = PhysicsBodyMotion();
    if (motion == BodyMotion::Static) {
        if (simulate && !wasSimulating) {
            LogContextScope context("World", GetWorld().Name());
            Log::Warning(
                LogWorld,
                "Primitive component #{Slot} simulates physics but is not Movable; keeping "
                "a static body ({Code})",
                Handle().slot, DiagSimulateOnStaticBody);
        }

        return;
    }

    // 다시 만들지 않고 바꾼다(UE UpdateInstanceSimulatePhysics — 켜면 startAwake일 때 깨운다).
    scene->SetBodyMotion(bodyHandle_, motion, bodySettings_.startAwake);
    // Kinematic → 시뮬레이션이면 자손을 합친다(UE SetInstanceSimulatePhysics →
    // ApplyWeldOnChildren — BodyInstance.cpp:2681-2685, 7.1.23절).
    if (simulate && !wasSimulating) {
        ApplyWeldOnChildren();
    }
}

CollisionShape PrimitiveComponent::GetCollisionShape(double inflation) const noexcept {
    // UE: 형상 클래스가 덮어쓰는 큰 bounds 상자다.
    return CollisionShape::Box(Bounds().boxExtent).Inflate(inflation);
}

void PrimitiveComponent::SetNotifyRigidBodyCollision(bool notify) noexcept {
    bodySettings_.notifyRigidBodyCollision = notify;
    // weld면 루트 body의 부분 표지를 바꾼다(UE UpdatePhysicsFilterData → WeldParent — 7.1.24절).
    if (IsWelded()) {
        ReweldToRoot();
        return;
    }

    if (bodyHandle_.IsNull()) {
        return;
    }

    if (PhysicsScene* scene = GetWorld().GetPhysicsScene(); scene != nullptr) {
        scene->SetBodyNotifyContacts(bodyHandle_, notify);
    }
}

void PrimitiveComponent::ApplyBodyMaterial(const BodyMaterial& material) noexcept {
    bodyMaterial_ = material;
    // weld면 루트 body의 이 부분, 아니면 자기 body다(7.1.31절 PH7a1). body가 없으면(등록 전·World
    // 밖) 값만 쥐고 body를 만들 때 쓴다.
    const PhysicsBodyHandle body = PhysicsBody();
    if (body.IsNull() || !HasWorld()) {
        return;
    }

    // body에 들어간 값과 대조한다(접촉 값만 보낸 뒤에는 밀도가 다를 수 있다 — 전체 반영은 질량도
    // 다시 계산한다, UE SetPhysMaterialOverride).
    if (sceneMaterial_ == material) {
        return;
    }

    if (PhysicsScene* scene = GetWorld().GetPhysicsScene(); scene != nullptr) {
        scene->SetBodyMaterial(body, Handle(), material);
        sceneMaterial_ = material;
    }
}

void PrimitiveComponent::RefreshBodyContactMaterial() noexcept {
    // 삼각형 슬롯 표는 슬롯 0이 아닌 슬롯만 바뀌어도 바뀐다(UE SetMaterial →
    // UpdatePhysicalMaterials — complex 재질도). 같은 표면 장면이 무동작이다.
    PushTriangleMaterials();
    const BodyMaterial effective =
        hasOverrideMaterial_ ? overrideMaterial_ : FallbackBodyMaterial();
    if (bodyMaterial_ == effective) {
        return;
    }

    bodyMaterial_ = effective;
    OnBodyContactMaterialRefreshed();
    const PhysicsBodyHandle body = PhysicsBody();
    if (body.IsNull() || !HasWorld()) {
        return;
    }

    PhysicsScene* scene = GetWorld().GetPhysicsScene();
    if (scene == nullptr) {
        return;
    }

    // 질량 값(밀도·거듭제곱)은 body에 들어간 값을 둔다 — 장면이 형상을 다시 만들지 않는다.
    BodyMaterial contact = effective;
    contact.density = sceneMaterial_.density;
    contact.raiseMassToPower = sceneMaterial_.raiseMassToPower;
    if (sceneMaterial_ == contact) {
        return;
    }

    scene->SetBodyMaterial(body, Handle(), contact);
    sceneMaterial_ = contact;
}

void PrimitiveComponent::CreateDeferredBody() noexcept {
    if (!IsRegistered() || HasSystemState(SystemStateKind::Physics) ||
        !WantsSystemState(SystemStateKind::Physics)) {
        return;
    }

    if (auto created = RecreateSystemStateNow(SystemStateKind::Physics); !created) {
        LogContextScope context("World", GetWorld().Name());
        Log::Warning(LogWorld,
                     "Primitive component #{Slot} body was not created after its materials "
                     "arrived: {Error} ({Code})",
                     Handle().slot, ErrorCodeName(created.Error()), DiagSystemStateRecreateFailed);
        return;
    }

    // 기다리는 동안 자기 body로 등록된 자손을 합친다(UpdateBodyCollision과 같다).
    ApplyWeldOnChildren();
}

// UE GetSimplePhysicalMaterial 우선순위(BodyInstance.cpp:3178–3247): body override → (컴포넌트
// override — UE 기본 null) → BodySetup 재질 → (머티리얼 — PH7b) → 기본 재질(7.1.31절 PH7a2).
void PrimitiveComponent::RefreshBodyMaterial() noexcept {
    ApplyBodyMaterial(hasOverrideMaterial_ ? overrideMaterial_ : FallbackBodyMaterial());
    PushTriangleMaterials();
    OnBodyMaterialRefreshed();
}

Result<void> PrimitiveComponent::BuildTriangleMaterials(Array<BodyMaterial>& out) const noexcept {
    (void)out;
    return Result<void>::Success();
}

Result<void> PrimitiveComponent::BuildTriangleMasks(
    Array<SharedPtr<const TriangleMaterialMask>>& out) const noexcept {
    (void)out;
    return Result<void>::Success();
}

void PrimitiveComponent::PushTriangleMaterials() noexcept {
    const PhysicsBodyHandle body = PhysicsBody();
    if (body.IsNull() || !HasWorld()) {
        return;
    }

    PhysicsScene* scene = GetWorld().GetPhysicsScene();
    if (scene == nullptr) {
        return;
    }

    Array<BodyMaterial> materials(overlappingComponents_.GetAllocator());
    Array<SharedPtr<const TriangleMaterialMask>> masks(overlappingComponents_.GetAllocator());
    Result<void> built = BuildTriangleMaterials(materials);
    if (built) {
        built = BuildTriangleMasks(masks);
    }

    if (!built) {
        LogContextScope context("World", GetWorld().Name());
        Log::Warning(LogWorld,
                     "Primitive component #{Slot} kept its previous triangle physical materials: "
                     "{Error}",
                     Handle().slot, ErrorCodeName(built.Error()));
        return;
    }

    scene->SetBodyTriangleMaterials(body, Handle(), materials.View());
    scene->SetBodyTriangleMasks(body, Handle(), masks.View());
}

void PrimitiveComponent::UpdateBodyMaterialValue() noexcept {
    bodyMaterial_ = hasOverrideMaterial_ ? overrideMaterial_ : FallbackBodyMaterial();
}

Result<void>
PrimitiveComponent::SetPhysMaterialOverride(const SoftObjectRef<Object>& material) noexcept {
    if (auto valid = material.Validate(); !valid) {
        return valid;
    }

    if (bodySettings_.physMaterialOverride == material) {
        return Result<void>::Success();
    }

    if (auto assigned = bodySettings_.physMaterialOverride.TryAssign(material); !assigned) {
        return assigned;
    }

    // 요청은 등록된 동안만 있다(등록 전 값은 OnRegister가 요청한다). 옛 요청을 놓아 늦은 통지가
    // 오지 않는다.
    const bool registered = IsRegistered();
    if (registered) {
        ReleaseOverrideMaterial();
    }

    // null이면 다음 우선순위로 바꾼다. 아니면 새 값이 올 때까지 지금 값을 둔다(위 설명).
    if (material.IsNull()) {
        hasOverrideMaterial_ = false;
        overrideMaterial_ = BodyMaterial{};
        RefreshBodyMaterial();
    }

    if (registered) {
        RequestOverrideMaterial();
    }

    return Result<void>::Success();
}

Result<void> PrimitiveComponent::ApplyOverrideBodyMaterial(AssetId requested,
                                                           const BodyMaterial* material) noexcept {
    // 늦게 끝난 옛 요청이 새 override에 옛 값을 넣지 않게 요청해 둔 에셋과 대조한다. 편집한 참조는
    // 미룬 효과가 올 때 다시 요청하므로 그 사이의 결과는 요청한 에셋의 값으로 받는다. 등록 전에는
    // 요청이 없어 참조와 대조한다.
    const SoftObjectRef<Object>& current = bodySettings_.physMaterialOverride;
    const AssetId expected = IsRegistered()                        ? requestedMaterial_
                             : current.objectPath.ByteCount() == 0 ? current.asset
                                                                   : AssetId{};
    if (requested.IsNull() || requested != expected) {
        return component_checks::Invalid();
    }

    // 원천이 다르면 장면이 결합 방식을 잘못 읽는다(null 원천은 기본 재질로 본다 — BodyMaterial).
    if (material != nullptr && (!IsValidBodyMaterial(*material) || material->source != requested)) {
        return component_checks::Invalid();
    }

    hasOverrideMaterial_ = material != nullptr;
    overrideMaterial_ = material != nullptr ? *material : BodyMaterial{};
    RefreshBodyMaterial();
    // 값을 기다리느라 만들지 않은 body를 만든다(WantsSystemState — 받은 값이 오면 원한다).
    CreateDeferredBody();
    return Result<void>::Success();
}

bool PrimitiveComponent::IsBodyMaterialPending() const noexcept {
    return IsRegistered() && OverrideRequestPending();
}

bool PrimitiveComponent::IsWaitingForBodyMaterial() const noexcept {
    return !hasOverrideMaterial_ && OverrideRequestPending();
}

bool PrimitiveComponent::OverrideRequestPending() const noexcept {
    if (!HasWorld() || bodySettings_.physMaterialOverride.IsNull()) {
        return false;
    }

    const BodyMaterialResolver* resolver = GetWorld().GetBodyMaterialResolver();
    return resolver != nullptr && resolver->IsPending(Handle());
}

bool PrimitiveComponent::IsReadyToStart() const noexcept {
    return !IsBodyMaterialPending() && SceneComponent::IsReadyToStart();
}

void PrimitiveComponent::RequestOverrideMaterial() noexcept {
    const AssetId material = bodySettings_.physMaterialOverride.asset;
    if (bodySettings_.physMaterialOverride.IsNull()) {
        requestedMaterial_ = AssetId{};
        return;
    }

    if (bodySettings_.physMaterialOverride.objectPath.ByteCount() != 0) {
        LogContextScope context("World", GetWorld().Name());
        Log::Warning(LogWorld,
                     "Primitive component #{Slot} physical material override {Asset} is not "
                     "resolved: sub-object paths are not supported ({Code})",
                     Handle().slot, material, DiagPhysMaterialUnresolved);
        requestedMaterial_ = AssetId{};
        return;
    }

    requestedMaterial_ = material;
    BodyMaterialResolver* resolver = GetWorld().GetBodyMaterialResolver();
    if (resolver == nullptr) {
        // 재질 에셋을 읽지 않는 World다(호스트 구성 — 조용히 넘기지 않는다).
        LogContextScope context("World", GetWorld().Name());
        Log::Warning(LogWorld,
                     "Primitive component #{Slot} physical material override {Asset} is not "
                     "resolved: the world has no body material resolver ({Code})",
                     Handle().slot, material, DiagPhysMaterialUnresolved);
        return;
    }

    if (auto requested = resolver->Request(Handle(), material); !requested) {
        LogContextScope context("World", GetWorld().Name());
        Log::Warning(LogWorld,
                     "Primitive component #{Slot} physical material override {Asset} could not be "
                     "requested: {Error} ({Code})",
                     Handle().slot, material, ErrorCodeName(requested.Error()),
                     DiagPhysMaterialUnresolved);
    }
}

void PrimitiveComponent::ReleaseOverrideMaterial() noexcept {
    requestedMaterial_ = AssetId{};
    // OnUnregister에서는 World가 이미 등록 표지를 내렸으므로 World 연결로 판단한다.
    if (!HasWorld()) {
        return;
    }

    if (BodyMaterialResolver* resolver = GetWorld().GetBodyMaterialResolver()) {
        resolver->Release(Handle());
    }
}

void PrimitiveComponent::UpdateBodyCollision() noexcept {
    if (!IsRegistered()) {
        return;
    }

    // NoCollision 경계를 넘으면 그 자리에서 만들거나 지운다(UE PrimitiveComponentPhysics.cpp:
    // 1376-1393). 실패는 RecreateSystemStateNow가 Warning으로 남기고 값은 바뀐 채 둔다(ERD25).
    if (WantsSystemState(SystemStateKind::Physics) != HasSystemState(SystemStateKind::Physics)) {
        (void)RecreateSystemStateNow(SystemStateKind::Physics);
        // 다시 만든 루트는 풀렸던 자손을 합친다(UE SetCollisionEnabled → ApplyWeldOnChildren —
        // PrimitiveComponentPhysics.cpp:1386-1391, 7.1.23절).
        WeldChildrenAfterRecreate();
    } else if (IsWelded()) {
        // weld 부분의 충돌 켬을 바꾼다(UE UpdatePhysicsFilterData → WeldParent — 7.1.23절).
        ReweldToRoot();
    } else {
        PushBodyCollision();
    }

    // 응답·켬이 바뀌면 겹침이 달라진다(UE OnComponentCollisionSettingsChanged —
    // PrimitiveComponentPhysics.cpp:1434-1447, PhysicsModule 7.1.11절).
    UpdateOverlaps();
    // 관여가 바뀔 수 있다(UE는 관여가 뒤집힐 때만 UpdateComponentData —
    // PrimitiveComponentPhysics.cpp: 1449-1454. Rocks는 바뀔 때마다 알리고 받는 쪽이 관여를 다시
    // 본다 — Navigation 2.5절).
    NotifyNavigationDataChanged();
}

void PrimitiveComponent::OnActorEnableCollisionChanged() noexcept {
    if (!IsRegistered()) {
        return;
    }

    // body 필터만 바꾼다(UE BodyInstance.UpdatePhysicsFilterData — weld 부분은 루트 compound를
    // 다시 만든다, 7.1.23절).
    if (IsWelded()) {
        ReweldToRoot();
    } else {
        PushBodyCollision();
    }

    NotifyNavigationDataChanged();
}

void PrimitiveComponent::PushBodyCollision() noexcept {
    if (bodyHandle_.IsNull()) {
        return;
    }

    PhysicsScene* scene = GetWorld().GetPhysicsScene();
    auto resolved = TryResolveCollision();
    if (scene != nullptr && resolved) {
        scene->SetBodyCollision(bodyHandle_, resolved.Value());
    }
}

bool PrimitiveComponent::RefreshBodyGeometry() noexcept {
    if (!IsRegistered()) {
        return true;
    }
    // 앞의 형상 바꾸기가 실패해 물리 상태만 있고 body가 없으면(weld가 풀린 부분) 다시 만든다.
    const bool wanted = WantsSystemState(SystemStateKind::Physics);
    const bool bodyLost = wanted && bodyHandle_.IsNull() && !IsWelded();
    if (wanted == HasSystemState(SystemStateKind::Physics) && !bodyLost) {
        return UpdateBodyGeometry();
    }

    // 실패는 RecreateSystemStateNow가 Warning으로 남긴다.
    const bool changed = RecreateSystemStateNow(SystemStateKind::Physics).IsOk();
    WeldChildrenAfterRecreate();
    UpdateOverlaps();
    NotifyNavigationDataChanged();
    return changed;
}

bool PrimitiveComponent::UpdateBodyGeometry() noexcept {
    // weld면 새 형상으로 다시 합친다(7.1.23절).
    if (IsWelded()) {
        ReweldToRoot();
        // 합치지 못하면 풀리고 자기 body를 만든다. 그것도 실패하면 충돌이 없다.
        const bool current = IsWelded() || !bodyHandle_.IsNull();
        UpdateOverlaps();
        NotifyNavigationDataChanged();
        return current;
    }

    PhysicsScene* scene = bodyHandle_.IsNull() ? nullptr : GetWorld().GetPhysicsScene();
    BodyGeometry geometry(overlappingComponents_.GetAllocator());
    bool current = true;
    if (scene != nullptr) {
        auto built = BuildBodyGeometry(geometry);
        Result<void> updated = built ? scene->SetBodyGeometry(bodyHandle_, geometry.View())
                                     : Result<void>::Failure(built.Error());
        if (!updated) {
            current = false;
            LogContextScope context("World", GetWorld().Name());
            Log::Warning(
                LogWorld,
                "Primitive component #{Slot} body shape could not be updated: {Error}; keeping "
                "the previous shape ({Code})",
                Handle().slot, ErrorCodeName(updated.Error()), DiagBodyShapeUpdateFailed);
        }
    }

    // 형상 크기가 바뀌면 겹침이 달라진다(UE SetBoxExtent·SetSphereRadius·SetCapsuleSize의
    // bUpdateOverlaps 기본 참 — 7.1.11절).
    UpdateOverlaps();
    NotifyNavigationDataChanged();
    return current;
}

Result<void> PrimitiveComponent::CollectVisualizerLines(RenderVisualizerLines& out) const noexcept {
    (void)out;
    return Result<void>::Success();
}

Result<void>
PrimitiveComponent::SetNavigationGeometryExport(rocks::NavigationGeometryExport value) noexcept {
    if (static_cast<uint8>(value) > static_cast<uint8>(rocks::NavigationGeometryExport::Never)) {
        return component_checks::Invalid();
    }

    if (navigationGeometryExport_ != value) {
        ChangeFieldNow(EditEffect::Navigation, &PrimitiveComponent::AssignNavigationGeometryExport,
                       value);
        NotifyNavigationDataChanged();
    }

    return Result<void>::Success();
}

bool PrimitiveComponent::IsNavigationRelevant() const noexcept {
    if (!canEverAffectNavigation_ ||
        navigationGeometryExport_ == rocks::NavigationGeometryExport::Never) {
        return false;
    }

    Result<ResolvedCollision> resolved = TryResolveCollision();
    if (!resolved) {
        return false;
    }

    if (navigationGeometryExport_ == rocks::NavigationGeometryExport::Always) {
        return true;
    }

    const ResolvedCollision& collision = resolved.Value();
    return CollisionEnabledHasQuery(collision.collisionEnabled) &&
           (collision.responses.Get(CollisionChannel::Pawn) == CollisionResponse::Block ||
            collision.responses.Get(CollisionChannel::Vehicle) == CollisionResponse::Block);
}

void PrimitiveComponent::NotifyNavigationDataChanged() noexcept {
    SendNavigationElementChange(NavElementChange::DataChanged);
}

void PrimitiveComponent::NotifyNavigationGeometryReplaced() noexcept {
#if ROCKS_WITH_EDITOR_DATA
    if (HasWorld() && GetWorld().Kind() == WorldKind::Editor && IsNavigationGeometryPending()) {
        NotifyNavigationDataChanged();
    }
#endif
}

void PrimitiveComponent::NotifyNavigationInstancesChanged(
    Span<const Transform> transforms) noexcept {
    if (!HasWorld() || !IsRegistered()) {
        return;
    }

    if (NavigationSystem* navigation = GetWorld().GetNavigationSystem(); navigation != nullptr) {
        navigation->OnNavigationInstancesChanged(*this, transforms);
    }
}

void PrimitiveComponent::SendNavigationElementChange(NavElementChange change) noexcept {
    // 등록 전(레벨 채우기 중 값 설정)은 아직 수집 대상이 아니다. Registered·Unregistered는 등록
    // 표지가 서기 전(OnRegister 끝)·내려간 뒤(OnUnregister 처음)에 온다.
    const bool lifetime =
        change == NavElementChange::Registered || change == NavElementChange::Unregistered;
    if (!HasWorld() || (!lifetime && !IsRegistered())) {
        return;
    }

    if (change == NavElementChange::Moved && navigationTrackTag_ == 0) {
        return;
    }

    if (NavigationSystem* navigation = GetWorld().GetNavigationSystem(); navigation != nullptr) {
        navigation->OnNavigationElementChanged(*this, change);
    }
}

void PrimitiveComponent::OnStart() noexcept {
    SceneComponent::OnStart();
    // 시뮬레이션하는 컴포넌트는 부착될 수 없다(UE UPrimitiveComponent::BeginPlay —
    // PrimitiveComponent.cpp:4378-4392). UE는 이 떼기의 overlap 갱신을 끈다 — 여기서는 소유 Actor가
    // 아직 Playing이 아니라 갱신하지 않고, Playing이 된 뒤 초기 겹침을 계산한다(7.1.11절).
    if (WantsSimulation() && !Parent().IsNull()) {
        (void)Detach(AttachmentRule::KeepWorld);
    }
}

void PrimitiveComponent::OnMovedByServerChanged() noexcept {
    SceneComponent::OnMovedByServerChanged();
    if (!IsMovedByServer()) {
        ReleaseReceivedWeld();
    }

    // 용접된 것의 운동 종류는 weld 루트의 것이다.
    if (IsWelded() || !bodySettings_.simulatePhysics) {
        return;
    }

    // 서버에서 용접됐지만 이쪽 body가 아직 없으면 떼지 않는다. body가 생기면 합친다.
    if (WantsSimulation() && IsRegistered() && !Parent().IsNull()) {
        DetachInPlace();
    }

    RefreshBodyMotion();
}

void PrimitiveComponent::RefreshBodyMotion() noexcept {
    PhysicsScene* scene = HasWorld() ? GetWorld().GetPhysicsScene() : nullptr;
    const BodyMotion motion = PhysicsBodyMotion();
    if (scene != nullptr && !bodyHandle_.IsNull() && motion != BodyMotion::Static) {
        scene->SetBodyMotion(bodyHandle_, motion, bodySettings_.startAwake);
    }
}

Result<void> PrimitiveComponent::IgnoreActorWhenMoving(ObjectHandle actor, bool ignore) noexcept {
    return SetHandleInList(moveIgnoreActors_, actor, ignore);
}

Result<void> PrimitiveComponent::IgnoreComponentWhenMoving(ObjectHandle component,
                                                           bool ignore) noexcept {
    return SetHandleInList(moveIgnoreComponents_, component, ignore);
}

Result<bool> PrimitiveComponent::MoveComponent(const Vec3d& delta, const Quatd& rotation,
                                               bool sweep, HitResult* outHit,
                                               const MoveOptions& options) noexcept {
    const Vec3d traceStart = WorldLocation();
    const Vec3d traceEnd = traceStart + delta;
    if (outHit != nullptr) {
        *outHit = HitResult{};
        outHit->traceStart = traceStart;
        outHit->traceEnd = traceEnd;
    }

    // UE는 등록 뒤 Static 이동을 경고 뒤 거부한다(:3264-3271).
    if (auto movable = CheckMovable("move"); !movable) {
        return Result<bool>::Failure(movable.Error());
    }

    auto unit = rotation.TryNormalize();
    if (!unit || !math::IsFinite(delta.x) || !math::IsFinite(delta.y) || !math::IsFinite(delta.z)) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    const Quatd initialRotation = WorldQuaternion();
    double deltaSizeSquared = (traceEnd - traceStart).LengthSquared();
    // sweep은 아주 작은 이동을 하지 않는다(질의가 그 거리를 다루지 않는다 — :3281-3296).
    const double minSweepDistance = MinSweepMovementScale * math::KindaSmallNumber<double>;
    const double minMovementSquared = sweep ? minSweepDistance * minSweepDistance : 0.0;
    if (deltaSizeSquared <= minMovementSquared) {
        if (SameMoveRotation(unit.Value(), initialRotation)) {
            OnMoveCompleted(options.teleport);
            return Result<bool>::Success(true);
        }

        deltaSizeSquared = 0.0;
    }

    HitResult blocking;
    bool hasBlocking = false;
    Vec3d newLocation = traceEnd;
    // sweep이 지나며 만난 겹침이다(UE MovementOverlaps — 7.1.11절). 할당 실패로 빠진 겹침은 끝 위치
    // 갱신이 다시 찾는다(지나치기만 한 겹침의 시작·끝은 잃는다).
    MoveScratchLease<MovementOverlap> overlapScratch(moveOverlaps_);
    Array<MovementOverlap>& pendingOverlaps = overlapScratch.items;
    if (sweep) {
        newLocation = traceStart;
        auto resolved = TryResolveCollision();
        const bool queryEnabled =
            resolved && CollisionEnabledHasQuery(resolved.Value().collisionEnabled);
        if (HasWorld() && queryEnabled && deltaSizeSquared > 0.0) {
            QueryParams params;
            params.ignoreActors = moveIgnoreActors_.View();
            params.ignoreComponents = moveIgnoreComponents_.View();
            // 자기가 overlap 이벤트를 내지 않으면 겹침을 볼 일이 없다(:3351).
            params.ignoreTouches = !generateOverlapEvents_;
            // UE InitSweepCollisionParams(PrimitiveComponent.cpp:3206–3207 — bTraceComplexOnMove·
            // bReturnMaterialOnMove).
            params.traceComplex = traceComplexOnMove_;
            params.returnPhysicalMaterial = returnMaterialOnMove_;
            // 이동 저장소를 빌린다(11.4.3절 — 이동마다 할당하지 않는다).
            MoveScratchLease<HitResult> hitScratch(moveHits_);
            Array<HitResult>& hits = hitScratch.items;
            auto traced = ComponentTraceAll(GetWorld(), Handle(), traceStart, traceEnd,
                                            initialRotation, params, hits);
            if (!traced) {
                return Result<bool>::Failure(traced.Error());
            }

            const double deltaSize = math::Sqrt(deltaSizeSquared);
            for (HitResult& hit : hits) {
                PullBackHit(hit, deltaSize);
            }

            // 시작 겹침은 법선이 이동에 가장 맞서는 것, 없으면 첫 막음이다(:3380-3398). 막음이 아닌
            // hit는 대기 겹침이다(:3399-3420 — 막는 hit 뒤의 것은 보지 않는다).
            const Vec3d moveDirection = delta * (1.0 / deltaSize);
            const ObjectHandle baseMover = options.ignoreBases ? GetOwner() : ObjectHandle{};
            usize blockingIndex = IndexNone;
            double blockingDot = NumericLimits<double>::Max();
            usize firstNonInitialOverlap = IndexNone;
            for (usize index = 0; index < hits.Size(); ++index) {
                const HitResult& hit = hits[index];
                if (hit.blockingHit) {
                    // base 무시를 먼저 본다(UE ShouldIgnoreHitResult 순서). 겹침은 거르지 않는다.
                    if (IsMoveBaseRelated(GetWorld(), baseMover, hit.actor) ||
                        ShouldIgnoreHit(hit, moveDirection, options)) {
                        continue;
                    }

                    if (hit.startPenetrating) {
                        const double normalDotDelta = Dot(hit.impactNormal, delta);
                        if (normalDotDelta < blockingDot) {
                            blockingDot = normalDotDelta;
                            blockingIndex = index;
                        }
                    } else if (blockingIndex == IndexNone) {
                        blockingIndex = index;
                        break;
                    }
                } else if (generateOverlapEvents_ &&
                           IsOverlapCandidate(GetWorld(), hit.component, hit.actor)) {
                    if (blockingIndex != IndexNone && hit.time > hits[blockingIndex].time) {
                        break;
                    }

                    if (firstNonInitialOverlap == IndexNone && hit.time > 0.0) {
                        firstNonInitialOverlap = pendingOverlaps.Size();
                    }

                    bool known = false;
                    for (const MovementOverlap& pending : pendingOverlaps) {
                        known = known || pending.component == hit.component;
                    }

                    if (!known) {
                        (void)pendingOverlaps.TryPushBack(
                            MovementOverlap{hit.component, true, hit});
                    }
                }
            }

            if (blockingIndex != IndexNone) {
                blocking = hits[blockingIndex];
                hasBlocking = true;
                newLocation = traceStart + (traceEnd - traceStart) * blocking.time;
                // 아주 작은 이동으로 면 위·안에 들어가지 않는다(:3434-3456). 시작에 머물면 지나가지
                // 않은 겹침은 버린다(시작 겹침만 남는다).
                if ((newLocation - traceStart).LengthSquared() <= minMovementSquared) {
                    newLocation = traceStart;
                    blocking.time = 0.0;
                    if (firstNonInitialOverlap != IndexNone) {
                        (void)pendingOverlaps.TryResize(firstNonInitialOverlap);
                    }
                }
            } else {
                newLocation = traceEnd;
            }
        } else if (deltaSizeSquared > 0.0) {
            // 질의 충돌이 꺼져 있으면 그냥 옮긴다(:3480-3485).
            newLocation = traceStart + delta;
        }
    }

    // 바뀌지 않으면 transform을 설정하지 않는다(UE InternalSetWorldLocationAndRotation — 같으면
    // UpdateComponentToWorld 없이 false, 자손 body·Render·bounds도 건드리지 않는다).
    const bool moved = !SameMoveLocation(newLocation, traceStart) ||
                       !SameMoveRotation(unit.Value(), initialRotation, MovedTolerance);
    if (moved) {
        // teleport 방식·skipPhysicsMove는 옮기기에만 적용한다(overlap hook의 다른 이동에 새지
        // 않는다 — UE는 인자로만 넘긴다).
        Result<void> placed = Result<void>::Success();
        {
            detail::MoveTeleportScope teleport(options.teleport);
            const bool previousSkip = applyingPhysicsResult_;
            const bool previousDeferred = overlapUpdateDeferred_;
            applyingPhysicsResult_ = previousSkip || options.skipPhysicsMove;
            // 옮기는 setter의 자동 overlap 갱신 대신 대기 겹침으로 아래에서 갱신한다(7.1.11절).
            overlapUpdateDeferred_ = true;
            placed = SetWorldLocationAndRotation(newLocation, unit.Value());
            applyingPhysicsResult_ = previousSkip;
            overlapUpdateDeferred_ = previousDeferred;
        }

        if (!placed) {
            return Result<bool>::Failure(placed.Error());
        }

        // overlap 알림이 막는 hit 알림보다 먼저다(UE :3519-3535).
        UpdateOverlapsWith(pendingOverlaps.View());
    }

    // 막는 hit 발행(:3537-3550): 시작 겹침은 disableBlockingOverlapDispatch면 내지 않는다. 미루는
    // 범위 안이면 범위 끝으로 미룬다(UE AppendBlockingHitAfterMove — PhysicsModule 11.3.3절 3).
    if (hasBlocking && (!blocking.startPenetrating || !options.disableBlockingOverlapDispatch) &&
        GetState() != ComponentState::PendingDestroy) {
        if (IsDeferringMovementUpdates()) {
            if (!scopedHits_.TryPushBack(blocking)) {
                Log::Warning(LogWorld,
                             "Primitive component #{Slot} dropped a blocking hit deferred by a "
                             "scoped movement update ({Code})",
                             Handle().slot, DiagScopedBlockingHitDropped);
            }
        } else {
            DispatchBlockingHit(blocking);
        }
    }

    if (outHit != nullptr && hasBlocking) {
        *outHit = blocking;
    }

    if (moved) {
        OnMoveCompleted(options.teleport);
    }

    return Result<bool>::Success(moved);
}

void PrimitiveComponent::UpdateOverlaps() noexcept {
    UpdateOverlapsWith({});
}

namespace {

// 두 bounds가 구·상자 모두 겹치는지다(UE FBoxSphereBounds::SpheresIntersect·BoxesIntersect).
bool BoundsMayOverlap(const ComponentBounds& a, const ComponentBounds& b) noexcept {
    const Vec3d offset = a.origin - b.origin;
    const double reach = a.sphereRadius + b.sphereRadius;
    if (Dot(offset, offset) > reach * reach) {
        return false;
    }

    return math::Abs(offset.x) <= a.boxExtent.x + b.boxExtent.x &&
           math::Abs(offset.y) <= a.boxExtent.y + b.boxExtent.y &&
           math::Abs(offset.z) <= a.boxExtent.z + b.boxExtent.z;
}

// actor가 볼륨이면 후보로 본다(UE UpdatePhysicsVolume의 priority·IsOverlapInVolume 비교).
void ConsiderPhysicsVolume(World& world, ObjectHandle actor, const SceneComponent& self,
                           ObjectHandle& best, int32& bestPriority) noexcept {
    (void)world.With<PhysicsVolume>(actor, [&](PhysicsVolume& volume) noexcept {
        if (!volume.IsLeavingWorld() && volume.Priority() > bestPriority &&
            volume.IsOverlapInVolume(self)) {
            best = actor;
            bestPriority = volume.Priority();
        }
    });
}

} // namespace

void PrimitiveComponent::UpdatePhysicsVolume(bool notify) noexcept {
    // UE UPrimitiveComponent::UpdatePhysicsVolume(PrimitiveComponent.cpp:4783).
    World* world = PhysicsVolumeWorld();
    if (world == nullptr) {
        return;
    }

    ObjectHandle best;
    int32 bestPriority = DefaultPhysicsVolumePriority;
    if (world->PhysicsVolumes().Size() == 0) {
        (void)SetPhysicsVolume(best, notify);
        return;
    }

    auto resolved = TryResolveCollision();
    const bool queryEnabled =
        resolved && CollisionEnabledHasQuery(resolved.Value().collisionEnabled);
    if (generateOverlapEvents_ && queryEnabled) {
        for (const ObjectHandle other : overlappingComponents_) {
            auto owner =
                world->With<PrimitiveComponent>(other, [](PrimitiveComponent& value) noexcept {
                    return value.GeneratesOverlapEvents() ? value.GetOwner() : ObjectHandle{};
                });
            if (owner && !owner.Value().IsNull()) {
                ConsiderPhysicsVolume(*world, owner.Value(), *this, best, bestPriority);
            }
        }

        (void)SetPhysicsVolume(best, notify);
        return;
    }

    // overlap 이벤트가 없으면 자기 형상으로 질의한다(UE Super::UpdatePhysicsVolume의 Primitive 분기
    // — 볼륨 bounds와 겹칠 가능성이 있을 때만).
    bool anyPotentialOverlap = false;
    const ComponentBounds& own = Bounds();
    for (const ObjectHandle volume : world->PhysicsVolumes()) {
        auto volumeRoot =
            world->With<Actor>(volume, [](Actor& actor) noexcept { return actor.RootComponent(); });
        if (!volumeRoot || volumeRoot.Value().IsNull()) {
            continue;
        }

        auto overlaps =
            world->With<SceneComponent>(volumeRoot.Value(), [&own](SceneComponent& scene) noexcept {
                return BoundsMayOverlap(scene.Bounds(), own);
            });
        if (overlaps && overlaps.Value()) {
            anyPotentialOverlap = true;
            break;
        }
    }

    if (anyPotentialOverlap && resolved) {
        // UE ComponentOverlapMultiByChannel(채널 = 자기 object type, 응답 = 자기 응답 묶음).
        const ObjectHandle owner = GetOwner();
        QueryParams params;
        params.ignoreBlocks = true;
        params.ignoreActors = Span<const ObjectHandle>(&owner, owner.IsNull() ? 0 : 1);
        Array<OverlapResult> results(overlappingComponents_.GetAllocator());
        auto found =
            ComponentOverlapAllByChannel(*world, Handle(), WorldLocation(), WorldQuaternion(),
                                         resolved.Value().objectType, params, results);
        if (!found) {
            // 질의를 못 했으면 볼륨을 떠났다고 알리지 않고 지금 볼륨을 둔다.
            Log::Warning(LogWorld, "Physics volume query failed; keeping the current volume");
            return;
        }

        for (const OverlapResult& result : results) {
            ConsiderPhysicsVolume(*world, result.actor, *this, best, bestPriority);
        }
    }

    (void)SetPhysicsVolume(best, notify);
}

void PrimitiveComponent::UpdateOverlapsWith(Span<const MovementOverlap> pending) noexcept {
    // 미루는 범위 안이면 겹침 후보를 쌓고 범위 끝으로 미룬다(UE ForceOverlapUpdate·
    // AppendOverlapsAfterMove — PhysicsModule 11.3.3절 2). 쌓지 못한 후보는 끝의 전체 갱신이 다시
    // 찾는다(지나치기만 한 겹침의 시작·끝은 잃는다 — 7.1.11절과 같다).
    if (IsDeferringMovementUpdates()) {
        MarkScopedMovementMoved();
        if (!scopedOverlaps_.TryAppend(pending)) {
            Log::Warning(LogWorld,
                         "Primitive component #{Slot} dropped {Count} overlap candidates "
                         "deferred by a scoped movement update; overlaps passed through are "
                         "not reported ({Code})",
                         Handle().slot, pending.Size(), DiagScopedOverlapDropped);
        }

        return;
    }

    if (!HasWorld()) {
        return;
    }

    World& world = GetWorld();
    if (world.HoldOverlaps(Handle())) {
        return;
    }

    // 시작 전 Actor는 하지 않는다(자식도 — UE HasActorBegunPlay, :4475).
    auto ownerState = world.GetActorState(GetOwner());
    if (!ownerState || ownerState.Value() != ActorState::Playing) {
        return;
    }

    auto resolved = TryResolveCollision();
    const bool queryEnabled =
        resolved && CollisionEnabledHasQuery(resolved.Value().collisionEnabled);
    if (generateOverlapEvents_ && queryEnabled && IsRegistered()) {
        for (const MovementOverlap& overlap : pending) {
            BeginComponentOverlap(overlap);
        }

        // 대기 겹침 알림이 자기를 파괴하거나 표지를 껐을 수 있다(:4517).
        if (generateOverlapEvents_ && GetState() != ComponentState::PendingDestroy) {
            RefreshOverlaps(world);
        }
    } else {
        // 방금 꺼졌을 수 있다(:4620-4635).
        ClearComponentOverlaps();
    }

    SceneComponent::UpdateOverlaps();
}

void PrimitiveComponent::ScopedMovementListSizes(usize& overlaps, usize& hits) const noexcept {
    overlaps = scopedOverlaps_.Size();
    hits = scopedHits_.Size();
}

void PrimitiveComponent::TruncateScopedMovementLists(usize overlaps, usize hits) noexcept {
    if (overlaps < scopedOverlaps_.Size()) {
        (void)scopedOverlaps_.TryResize(overlaps);
    }

    if (hits < scopedHits_.Size()) {
        (void)scopedHits_.TryResize(hits);
    }
}

namespace {

// 미룬 막는 hit를 아직 Block으로 보는지다(UE GetCollisionResponseToComponent — SC:3070-3092):
// 상대가 없거나 Primitive가 아니거나 어느 쪽이든 NoCollision이면 Ignore, 아니면 내 응답(상대
// object type)과 상대 응답(내 object type)의 작은 쪽이다.
bool ScopedHitStillBlocks(const PrimitiveComponent& self, World& world,
                          ObjectHandle other) noexcept {
    auto own = self.TryResolveCollision();
    if (!own || own.Value().collisionEnabled == CollisionEnabled::NoCollision || other.IsNull()) {
        return false;
    }

    auto response =
        world.With<PrimitiveComponent>(other, [&own](PrimitiveComponent& target) noexcept {
            auto theirs = target.TryResolveCollision();
            if (!theirs || theirs.Value().collisionEnabled == CollisionEnabled::NoCollision) {
                return CollisionResponse::Ignore;
            }

            const CollisionResponse mine = own.Value().responses.Get(theirs.Value().objectType);
            const CollisionResponse their = theirs.Value().responses.Get(own.Value().objectType);
            return mine < their ? mine : their;
        });
    if (!response) {
        if (response.Error() != ErrorCode::StaleHandle &&
            response.Error() != ErrorCode::TypeMismatch) {
            Log::Error(LogWorld,
                       "Primitive component #{Slot} could not read the collision response of "
                       "#{Other} for a deferred blocking hit; the hit is not dispatched "
                       "({Error}; {Code})",
                       self.Handle().slot, other.slot, response.Error(),
                       DiagScopedMovementContract);
        }

        return false;
    }

    return response.Value() == CollisionResponse::Block;
}

} // namespace

void PrimitiveComponent::CompleteScopedMovement(const ScopedMovementRecord& record) noexcept {
    // 전파 전에 목록을 지역으로 꺼낸다(PhysicsModule 11.3.5절): 전파가 부르는 자손 hook이나 뒤
    // 알림이 같은 컴포넌트에 새 범위를 열면 그 범위 목록 시작 길이가 이 범위 몫을 포함해 hit를
    // 두 번 내거나 겹침을 잃는다.
    Array<MovementOverlap> overlaps(Move(scopedOverlaps_));
    Array<HitResult> hits(Move(scopedHits_));
    if (PropagateScopedMovement(record)) {
        UpdateOverlapsWith(overlaps.View());
    }

    // 소유 Actor가 없으면 내지 않는다(SC:1314). 앞선 알림이 파괴했으면 멈춘다(SC:1318).
    if (hits.IsEmpty() || !HasWorld() || GetOwner().IsNull()) {
        return;
    }

    World& world = GetWorld();
    for (const HitResult& hit : hits) {
        if (GetState() == ComponentState::PendingDestroy) {
            break;
        }

        if (ScopedHitStillBlocks(*this, world, hit.component)) {
            DispatchBlockingHit(hit);
        }
    }
}

void PrimitiveComponent::RefreshOverlaps(World& world) noexcept {
    const ObjectHandle self = Handle();
    const ObjectHandle owner = GetOwner();
    auto root =
        world.With<Actor>(owner, [](Actor& actor) noexcept { return actor.RootComponent(); });
    // 루트는 자기 Actor 전체를 뺀다(자식은 자기 차례에 갱신한다 — 7.1.11절).
    const bool isRoot = root && root.Value() == self;
    Allocator& allocator = overlappingComponents_.GetAllocator();
    Array<ObjectHandle> ignoreActors(allocator);
    if (!ignoreActors.TryAppend(moveIgnoreActors_.View()) ||
        (isRoot && !ignoreActors.TryPushBack(owner))) {
        return;
    }

    // 막음은 overlap 이벤트가 아니다(UE Params.bIgnoreBlocks — :4527).
    QueryParams params;
    params.ignoreBlocks = true;
    params.ignoreActors = ignoreActors.View();
    params.ignoreComponents = moveIgnoreComponents_.View();
    Array<OverlapResult> results(allocator);
    if (!ComponentOverlapAll(world, self, WorldLocation(), WorldQuaternion(), params, results)) {
        return;
    }

    Array<OverlapResult> current(allocator);
    if (!current.TryReserve(results.Size())) {
        return;
    }

    auto inCurrent = [&current](ObjectHandle component) noexcept {
        for (const OverlapResult& entry : current) {
            if (entry.component == component) {
                return true;
            }
        }

        return false;
    };

    for (const OverlapResult& result : results) {
        if (IsOverlapCandidate(world, result.component, result.actor) &&
            !inCurrent(result.component)) {
            (void)current.TryPushBack(result);
        }
    }

    // 끝이 먼저다(:4580-4610). 알림이 장부를 바꾸므로 옛 목록의 복사본으로 돈다.
    Array<ObjectHandle> previous(allocator);
    if (!previous.TryAppend(overlappingComponents_.View())) {
        return;
    }

    for (const ObjectHandle other : previous) {
        if (inCurrent(other)) {
            continue;
        }

        auto otherOwner = world.With<Component>(
            other, [](Component& component) noexcept { return component.GetOwner(); });
        if (!otherOwner) {
            // 사라진 컴포넌트는 알림 없이 지운다(UE의 무효 weak pointer 정리).
            (void)SetHandleInList(overlappingComponents_, other, false);
            continue;
        }

        // 루트 질의는 자기 Actor를 보지 않으므로 같은 Actor 겹침은 자식 쪽 갱신이 맡는다.
        if (isRoot && otherOwner.Value() == owner) {
            continue;
        }

        EndComponentOverlap(other);
    }

    for (const OverlapResult& entry : current) {
        BeginComponentOverlap(
            MovementOverlap{entry.component, false, OverlapInfoHit(entry.component, entry.actor)});
    }
}

bool PrimitiveComponent::IsOverlapCandidate(World& world, ObjectHandle component,
                                            ObjectHandle actor) const noexcept {
    if (component.IsNull() || component == Handle() || actor.IsNull()) {
        return false;
    }

    auto actorState = world.GetActorState(actor);
    if (!actorState || actorState.Value() == ActorState::Constructed) {
        return false;
    }

    auto generates = world.With<PrimitiveComponent>(
        component, [](PrimitiveComponent& other) noexcept { return other.generateOverlapEvents_; });
    return generates && generates.Value();
}

bool PrimitiveComponent::IsCollisionEnabled() const noexcept {
    auto collision = TryResolveCollision();
    return collision && collision.Value().collisionEnabled != CollisionEnabled::NoCollision;
}

bool PrimitiveComponent::CanGenerateOverlapWith(const PrimitiveComponent& other) const noexcept {
    // UE CanComponentsGenerateOverlap(:224-231): 양쪽 표지, 양쪽 충돌 켬, 서로의 object type에 대한
    // 응답의 최소가 Overlap.
    if (!generateOverlapEvents_ || !other.generateOverlapEvents_) {
        return false;
    }

    auto mine = TryResolveCollision();
    auto theirs = other.TryResolveCollision();
    if (!mine || !theirs || mine.Value().collisionEnabled == CollisionEnabled::NoCollision ||
        theirs.Value().collisionEnabled == CollisionEnabled::NoCollision) {
        return false;
    }

    const CollisionResponse toOther = mine.Value().responses.Get(theirs.Value().objectType);
    const CollisionResponse toSelf = theirs.Value().responses.Get(mine.Value().objectType);
    const CollisionResponse weaker = toOther < toSelf ? toOther : toSelf;
    return weaker == CollisionResponse::Overlap;
}

void PrimitiveComponent::BeginComponentOverlap(const MovementOverlap& overlap) noexcept {
    // UE BeginComponentOverlap(:4100-4172).
    const ObjectHandle other = overlap.component;
    if (!HasWorld() || other.IsNull() || other == Handle() ||
        GetState() == ComponentState::PendingDestroy || IsOverlappingComponent(other)) {
        return;
    }

    World& world = GetWorld();
    struct OtherSide {
        bool allowed = false;
        ObjectHandle actor;
    };

    auto side = world.With<PrimitiveComponent>(other, [this](PrimitiveComponent& target) noexcept {
        OtherSide value;
        value.allowed =
            target.GetState() != ComponentState::PendingDestroy && CanGenerateOverlapWith(target);
        value.actor = target.GetOwner();
        return value;
    });
    if (!side || !side.Value().allowed) {
        return;
    }

    // 새 Actor 쌍인지는 장부에 넣기 전에 본다.
    const ObjectHandle self = Handle();
    const ObjectHandle owner = GetOwner();
    const ObjectHandle otherActor = side.Value().actor;
    const bool newActorPair = owner != otherActor && !IsOverlappingActor(world, owner, otherActor);
    // 할당 실패면 기록하지 않는다(다음 갱신 때 다시 시도한다).
    if (!overlappingComponents_.TryPushBack(other)) {
        return;
    }

    auto recorded =
        world.With<PrimitiveComponent>(other, [self](PrimitiveComponent& target) noexcept {
            return SetHandleInList(target.overlappingComponents_, self, true);
        });
    if (!recorded) {
        (void)SetHandleInList(overlappingComponents_, other, false);
        return;
    }

    // 알림은 World가 Playing일 때만이다(UE HasBegunPlay — :4131). 컴포넌트 이벤트(자기 → 상대) →
    // 새 Actor 쌍이면 Actor hook(자기 → 상대) → Actor 이벤트(자기 → 상대)다(:4133-4166).
    if (world.State() != WorldState::Playing) {
        return;
    }

    componentOverlapBegan.Broadcast({world.Objects(), world.Access(), self}, PrimitiveRef(self),
                                    ActorRef(otherActor), PrimitiveRef(other), overlap.fromSweep,
                                    overlap.hit);
    NotifyExternal(world, ExternalPhysicsNoticeKind::OverlapBegin, owner, self, otherActor, other);
    // 상대에게는 sweep이면 뒤집은 hit(이 쪽이 움직였다), 아니면 같은 hit다(UE).
    HitResult otherHit = overlap.hit;
    if (overlap.fromSweep) {
        otherHit.normal = overlap.hit.normal * -1.0;
        otherHit.impactNormal = overlap.hit.impactNormal * -1.0;
    }

    // 상대가 그 사이 파괴 대기가 됐으면 내지 않는다(UE IsValid(OtherComp)).
    if (CanNotifyComponent(world, other, false)) {
        (void)world.With<PrimitiveComponent>(other, [&](PrimitiveComponent& target) noexcept {
            target.componentOverlapBegan.Broadcast({world.Objects(), world.Access(), other},
                                                   PrimitiveRef(other), ActorRef(owner),
                                                   PrimitiveRef(self), overlap.fromSweep, otherHit);
        });
        NotifyExternal(world, ExternalPhysicsNoticeKind::OverlapBegin, otherActor, other, owner,
                       self);
    }

    if (newActorPair) {
        CallActorOverlapHook(world, owner, otherActor, OverlapEdge::Begin, false);
        CallActorOverlapHook(world, otherActor, owner, OverlapEdge::Begin, false);
        BroadcastActorOverlap(world, owner, otherActor, OverlapEdge::Begin, false);
        BroadcastActorOverlap(world, otherActor, owner, OverlapEdge::Begin, false);
    }
}

void PrimitiveComponent::EndComponentOverlap(ObjectHandle other) noexcept {
    // UE EndComponentOverlap(:4174-4231): 상대 장부에서 빼고 자기 장부에서 뺀다.
    if (!HasWorld()) {
        return;
    }

    World& world = GetWorld();
    const ObjectHandle self = Handle();
    auto otherActor =
        world.With<PrimitiveComponent>(other, [self](PrimitiveComponent& target) noexcept {
            (void)SetHandleInList(target.overlappingComponents_, self, false);
            return target.GetOwner();
        });
    const bool recorded = IsOverlappingComponent(other);
    (void)SetHandleInList(overlappingComponents_, other, false);
    if (!recorded || !otherActor || otherActor.Value().IsNull() ||
        world.State() != WorldState::Playing) {
        return;
    }

    // 컴포넌트 이벤트(자기 → 상대) 뒤, 마지막 Actor 쌍 겹침이었으면 Actor마다 hook → 이벤트다(UE
    // :4206-4228). 파괴 대기 쪽은 받지 않는다(UE IsPrimCompValidAndAlive) — 단 자기 OnDestroy의
    // 모두 끝내기는 자기와 자기 Actor도 받는다(UE는 MarkAsGarbage 전에 끝낸다).
    const ObjectHandle owner = GetOwner();
    const ObjectHandle otherOwner = otherActor.Value();
    const bool destroying = clearingForDestroy_;
    if (CanNotifyComponent(world, self, destroying)) {
        componentOverlapEnded.Broadcast({world.Objects(), world.Access(), self}, PrimitiveRef(self),
                                        ActorRef(otherOwner), PrimitiveRef(other));
        NotifyExternal(world, ExternalPhysicsNoticeKind::OverlapEnd, owner, self, otherOwner,
                       other);
    }

    if (CanNotifyComponent(world, other, false)) {
        (void)world.With<PrimitiveComponent>(other, [&](PrimitiveComponent& target) noexcept {
            target.componentOverlapEnded.Broadcast({world.Objects(), world.Access(), other},
                                                   PrimitiveRef(other), ActorRef(owner),
                                                   PrimitiveRef(self));
        });
        NotifyExternal(world, ExternalPhysicsNoticeKind::OverlapEnd, otherOwner, other, owner,
                       self);
    }

    if (owner == otherOwner || IsOverlappingActor(world, owner, otherOwner)) {
        return;
    }

    CallActorOverlapHook(world, owner, otherOwner, OverlapEdge::End, destroying);
    BroadcastActorOverlap(world, owner, otherOwner, OverlapEdge::End, destroying);
    CallActorOverlapHook(world, otherOwner, owner, OverlapEdge::End, false);
    BroadcastActorOverlap(world, otherOwner, owner, OverlapEdge::End, false);
}

void PrimitiveComponent::ClearComponentOverlaps() noexcept {
    // UE ClearComponentOverlaps(:4690-4720): 알림이 장부를 바꾸므로 복사본으로 돈다. 복사 할당이
    // 실패하면 끝 칸부터 처음 개수만큼 끝낸다(알림이 더한 겹침은 다음 갱신 몫이다).
    Array<ObjectHandle> previous(overlappingComponents_.GetAllocator());
    if (previous.TryAppend(overlappingComponents_.View())) {
        for (const ObjectHandle other : previous) {
            EndComponentOverlap(other);
        }

        return;
    }

    for (usize remaining = overlappingComponents_.Size();
         remaining > 0 && overlappingComponents_.Size() > 0; --remaining) {
        EndComponentOverlap(overlappingComponents_[overlappingComponents_.Size() - 1]);
    }
}

bool PrimitiveComponent::IsOverlappingActor(World& world, ObjectHandle actor,
                                            ObjectHandle other) noexcept {
    if (actor.IsNull() || other.IsNull()) {
        return false;
    }

    auto found = world.With<Actor>(actor, [&world, other](Actor& owner) noexcept {
        for (const ObjectHandle component : owner.Components()) {
            auto overlapping = world.With<PrimitiveComponent>(
                component, [&world, other](PrimitiveComponent& primitive) noexcept {
                    for (const ObjectHandle entry : primitive.overlappingComponents_) {
                        auto entryOwner = world.With<Component>(
                            entry, [](Component& value) noexcept { return value.GetOwner(); });
                        if (entryOwner && entryOwner.Value() == other) {
                            return true;
                        }
                    }

                    return false;
                });
            if (overlapping && overlapping.Value()) {
                return true;
            }
        }

        return false;
    });
    return found && found.Value();
}

void PrimitiveComponent::OnDestroy(EndPlayReason reason) noexcept {
    SceneComponent::OnDestroy(reason);
    // UE OnComponentDestroyed(:2026-2044): 다시 겹치지 않게 표지를 끄고 모두 끝낸다(알림 있음).
    generateOverlapEvents_ = false;
    clearingForDestroy_ = true;
    ClearComponentOverlaps();
    clearingForDestroy_ = false;
    // 이동 저장소를 놓는다(11.4.3절). 진행 중 이동이 끝에 되돌린 몫은 객체와 함께 풀린다.
    moveHits_.Empty();
    moveOverlaps_.Empty();
}

void PrimitiveComponent::DispatchBlockingHit(const HitResult& hit) noexcept {
    // UE DispatchBlockingHit(:3588-3607)·AActor::InternalDispatchBlockingHit(Actor.cpp:3525-3556).
    if (hit.component.IsNull() || !HasWorld()) {
        return;
    }

    World& world = GetWorld();
    if (world.IsHoldingMovementEvents()) {
        return;
    }

    const ObjectHandle self = Handle();
    const ObjectHandle owner = GetOwner();
    // sweep hit의 충격량은 0이다.
    NotifyHitSide(world, owner, self, hit.actor, hit.component, true, Vec3d::Zero(), hit);
    // 발행 중 상대 컴포넌트가 파괴될 수 있다(UE IsValid(BlockingHitComponent)).
    auto otherState = world.GetComponentState(hit.component);
    if (!otherState || otherState.Value() == ComponentState::PendingDestroy) {
        return;
    }

    // 상대에게는 뒤집은 hit다(UE FHitResult::GetReversedHit — 법선 부호만 바꾼다).
    HitResult reversed = hit;
    reversed.normal = hit.normal * -1.0;
    reversed.impactNormal = hit.impactNormal * -1.0;
    NotifyHitSide(world, hit.actor, hit.component, owner, self, false, Vec3d::Zero(), reversed);
}

void PrimitiveComponent::DispatchPhysicsHit(World& world, const PhysicsContactHit& hit) noexcept {
    // 앞선 hit의 hook이 자기 컴포넌트·Actor를 파괴했을 수 있다(UE Info0.Actor.Get() 약한 참조,
    // IsActorValidToNotify).
    auto component = world.GetComponentState(hit.myComponent);
    if (!component || component.Value() == ComponentState::PendingDestroy) {
        return;
    }

    auto actor = world.GetActorState(hit.myActor);
    if (!actor || actor.Value() == ActorState::PendingDestroy) {
        return;
    }

    NotifyHitSide(world, hit.myActor, hit.myComponent, hit.otherActor, hit.otherComponent, true,
                  hit.normalImpulse, hit.hit);
}

void PrimitiveComponent::DispatchPhysicsContactChange(World& world,
                                                      const PhysicsContactChange& change) noexcept {
    // 앞선 이벤트가 받는 컴포넌트·Actor를 파괴했을 수 있다(hit와 같다).
    const PhysicsContactHit& contact = change.contact;
    if (!CanNotifyComponent(world, contact.myComponent, false) ||
        !CanNotifyActor(world, contact.myActor, false)) {
        return;
    }

    (void)world.With<PrimitiveComponent>(
        contact.myComponent, [&](PrimitiveComponent& component) noexcept {
            const EventContext context{world.Objects(), world.Access(), contact.myComponent};
            if (change.began) {
                component.componentContactBegan.Broadcast(
                    context, PrimitiveRef(contact.myComponent), ActorRef(contact.otherActor),
                    PrimitiveRef(contact.otherComponent), contact.hit);
            } else {
                component.componentContactEnded.Broadcast(
                    context, PrimitiveRef(contact.myComponent), ActorRef(contact.otherActor),
                    PrimitiveRef(contact.otherComponent));
            }
        });
    NotifyExternal(world,
                   change.began ? ExternalPhysicsNoticeKind::ContactBegin
                                : ExternalPhysicsNoticeKind::ContactEnd,
                   contact.myActor, contact.myComponent, contact.otherActor, contact.otherComponent,
                   change.began ? &contact.hit : nullptr);
}

Result<void> PrimitiveComponent::ApplyPhysicsTransform(const Vec3d& location,
                                                       const Quatd& rotation) noexcept {
    // body 결과를 컴포넌트에 되돌리지 않는 파생(per-poly — PhysicsModule 9.9.1절 PH9e2b2)이다.
    if (!CouplesTransformWithBody()) {
        return Result<void>::Success();
    }

    // overlap은 옮기기를 끝내고 표지를 되돌린 뒤 갱신한다: hook이 이 컴포넌트를 옮기면 body도
    // 따라가야 한다(UE MOVECOMP_SkipPhysicsMove는 인자라 hook에 새지 않는다 — 7.1.11절).
    const bool previousDeferred = overlapUpdateDeferred_;
    applyingPhysicsResult_ = true;
    overlapUpdateDeferred_ = true;
    overlapUpdateSkipped_ = false;
    auto moved = SetWorldLocationAndRotation(location, rotation);
    applyingPhysicsResult_ = false;
    overlapUpdateDeferred_ = previousDeferred;
    if (overlapUpdateSkipped_) {
        overlapUpdateSkipped_ = false;
        UpdateOverlaps();
    }

    return moved;
}

void PrimitiveComponent::OnTransformUpdated() noexcept {
    SceneComponent::OnTransformUpdated();
    // 따라가는 Primitive만 알린다(UE SceneComponent PropagateTransformUpdate의 bNavigationRelevant
    // && bRegistered 거르기 — SceneComponent.cpp:1037-1041, 움직이는 비관여 Primitive는 bool 읽기
    // 하나). weld·body 없음과 관계없이 월드 transform이 바뀌었다.
    if (navigationTrackTag_ != 0) {
        SendNavigationElementChange(NavElementChange::Moved);
    }

    // weld면 직접 바뀐 변경만 루트에 다시 합친다(UE OnUpdateTransform의 PropagateFromParent·
    // SetWeldedBodyTransform — 7.1.23절). 부모에서 전해진 변경은 루트 body가 이미 옮긴다.
    if (IsWelded()) {
        if (!IsTransformUpdateFromParent() && !applyingPhysicsResult_) {
            ReweldToRoot();
        }

        return;
    }

    // 파생이 따로 옮기는 body(per-poly — PhysicsModule 9.9.1절 PH9e2b2)는 옮기지 않는다.
    if (bodyHandle_.IsNull() || applyingPhysicsResult_ || !CouplesTransformWithBody()) {
        return;
    }

    if (PhysicsScene* scene = GetWorld().GetPhysicsScene(); scene != nullptr) {
        // MoveComponent 범위 안이면 그 이동의 teleport 방식이다(자손도 같다 — 7.1.10절).
        scene->SetBodyTransform(bodyHandle_, BodyWorldTransform(), detail::t_moveTeleport);
    }
}

Result<void> PrimitiveComponent::OnRegister() noexcept {
    if (auto base = SceneComponent::OnRegister(); !base) {
        return base;
    }

    const CollisionProfileTable& table = GetWorld().CollisionProfiles();
    const ResolvedCollision resolved =
        ResolveCollision(table, CollisionProfileName(), bodySettings_);
    if (resolved.profileMissing) {
        // UE는 경고 없이 이름을 Custom으로 바꾼다. Rocks는 이름을 두고 한 번 알린다(CollisionData
        // 5절).
        LogContextScope context("World", GetWorld().Name());
        Log::Warning(LogWorld,
                     "Primitive component #{Slot} collision profile '{Profile}' is not in the "
                     "profile table; using its custom collision values ({Code})",
                     Handle().slot, CollisionProfileName(), DiagCollisionProfileMissing);
    } else if (auto copied = CopyResolvedProfile(table, resolved, bodySettings_); !copied) {
        return copied;
    }

    // override 재질을 요청한다(7.1.31절 PH7a2 — 값은 나중 통지가 넣는다, 그 전 body는 다음
    // 우선순위 재질).
    RequestOverrideMaterial();
    // UE UPrimitiveComponent::OnRegister → FNavigationSystem::OnComponentRegistered
    // (PrimitiveComponent.cpp:670-688). 관여는 받는 쪽이 본다(Navigation 2.5절).
    SendNavigationElementChange(NavElementChange::Registered);
    return Result<void>::Success();
}

void PrimitiveComponent::OnUnregister() noexcept {
    // UE UPrimitiveComponent::OnUnregister → OnComponentUnregistered(PrimitiveComponent.cpp:
    // 740-749). 받는 쪽이 표지를 끄지 않았어도 등록이 풀리면 끈다.
    SendNavigationElementChange(NavElementChange::Unregistered);
    navigationTrackTag_ = 0;
    ReleaseOverrideMaterial();
    hasOverrideMaterial_ = false;
    overrideMaterial_ = BodyMaterial{};
    // body는 이미 지웠다(물리 상태 정리가 먼저다) — 값만 다음 우선순위로 맞춘다.
    UpdateBodyMaterialValue();
    SceneComponent::OnUnregister();
}

uint32 PrimitiveComponent::RemapRegenerationHandles(ActorRegenerationRemap remap,
                                                    void* user) noexcept {
    // 이동 무시 목록만 옮긴다. overlap 목록은 끝나는 component의 등록 해제가 비우고 새 component의
    // 등록이 다시 재며, 용접은 끝나는 root가 푼다(c5d2-D2 표).
    uint32 changed = SceneComponent::RemapRegenerationHandles(remap, user);
    for (ObjectHandle& actor : moveIgnoreActors_) {
        changed += RemapRegenerationHandle(actor, remap, user);
    }

    for (ObjectHandle& component : moveIgnoreComponents_) {
        changed += RemapRegenerationHandle(component, remap, user);
    }

    return changed;
}

} // namespace rocks
