#include <Collision/CollisionTypes.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogContext.h>
#include <Core/Math/MathUtility.h>
#include <World/Component.generated.h>
#include <World/Physics/MoveOptions.h>
#include <World/Physics/PhysicsScene.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <World/WorldLog.h>
#include <WorldIntegration/Components/AnimationMode.generated.h>
#include <WorldIntegration/Components/KinematicBonesUpdateToPhysics.generated.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/PhysicsTransformUpdateMode.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Physics/PhysicsAssetShared.h>

#include "SkeletalMeshAnimationCompositions.h"
#include "SkeletalMeshClothSettings.h"

// SkeletalMeshComponent 래그돌의 시뮬레이션 전환·섞기 무게·애니메이션 → body·end physics(루트 이동·
// 섞기·마무리)·순간이동 통지다(Docs/Design/PhysicsModule 9.5절 3·4·5·6·10 PH9d2 — UE
// SkeletalMeshComponentPhysics.cpp SetSimulatePhysics·SetAllBodies*·EndPhysicsTickComponent,
// PhysAnim.cpp UpdateKinematicBonesToAnim·PerformBlendPhysicsBones·FinalizeAnimationUpdate).
namespace rocks {

namespace {

// 이름은 SkeletalMeshPhysics.cpp의 익명 이름과 겹치지 않게 둔다(유니티 묶음 — 같은 범주 문자열).
constexpr LogCategory LogSkeletalPhysicsBlend{"WorldIntegration.SkeletalPhysics"};

// 의미 있는 섞기 무게의 하한이다(UE ZERO_ANIMWEIGHT_THRESH — FTransform::Blend).
constexpr double BlendZeroWeight = 1.0e-5;

// 0 성분 역수 값이다(UE FVector::Reciprocal의 BIG_NUMBER).
constexpr double BlendBigNumber = 3.4e+38;

// UE FQuat::Normalize: 길이 제곱이 SMALL_NUMBER 이상이면 정규화, 아니면 항등이다.
Quatd NormalizeRotationOrIdentity(const Quatd& value) noexcept {
    const double lengthSquared = Dot(value, value);
    if (!(lengthSquared >= math::SmallNumber<double>)) {
        return Quatd::Identity();
    }

    const double inverse = 1.0 / math::Sqrt(lengthSquared);
    return Quatd(value.x * inverse, value.y * inverse, value.z * inverse, value.w * inverse);
}

// UE FTransform::Blend(atom1, atom2, alpha): 무게가 거의 0이면 atom1, 거의 1이면 atom2, 그 사이는
// 위치·scale lerp와 회전 FastLerp(짧은 쪽 부호) 뒤 정규화다.
Transform3d BlendPhysicsTransform(const Transform3d& animation, const Transform3d& physics,
                                  double weight) noexcept {
    if (weight <= BlendZeroWeight) {
        return animation;
    }

    if (weight >= 1.0 - BlendZeroWeight) {
        return physics;
    }

    const double bias = Dot(animation.rotation, physics.rotation) >= 0.0 ? 1.0 : -1.0;
    const double animationScale = bias * (1.0 - weight);
    const Quatd rotation(physics.rotation.x * weight + animation.rotation.x * animationScale,
                         physics.rotation.y * weight + animation.rotation.y * animationScale,
                         physics.rotation.z * weight + animation.rotation.z * animationScale,
                         physics.rotation.w * weight + animation.rotation.w * animationScale);
    return Transform3d(NormalizeRotationOrIdentity(rotation),
                       Lerp(animation.translation, physics.translation, weight),
                       Lerp(animation.scale, physics.scale, weight));
}

// UE FVector::Reciprocal: 0 성분은 BIG_NUMBER다.
Vec3d SafeReciprocal(const Vec3d& value) noexcept {
    return Vec3d(value.x != 0.0 ? 1.0 / value.x : BlendBigNumber,
                 value.y != 0.0 ? 1.0 / value.y : BlendBigNumber,
                 value.z != 0.0 ? 1.0 / value.z : BlendBigNumber);
}

// UE FVector::Equals(One, SMALL_NUMBER)다.
bool IsUnitScale(const Vec3d& scale) noexcept {
    return math::Abs(scale.x - 1.0) <= math::SmallNumber<double> &&
           math::Abs(scale.y - 1.0) <= math::SmallNumber<double> &&
           math::Abs(scale.z - 1.0) <= math::SmallNumber<double>;
}

// UE FQuat::Equals: 성분 차가 모두 tolerance 안이거나 부호를 바꾼 합이 모두 tolerance 안이다.
bool SameRotation(const Quatd& a, const Quatd& b, double tolerance) noexcept {
    const bool same = math::Abs(a.x - b.x) <= tolerance && math::Abs(a.y - b.y) <= tolerance &&
                      math::Abs(a.z - b.z) <= tolerance && math::Abs(a.w - b.w) <= tolerance;
    const bool opposite = math::Abs(a.x + b.x) <= tolerance && math::Abs(a.y + b.y) <= tolerance &&
                          math::Abs(a.z + b.z) <= tolerance && math::Abs(a.w + b.w) <= tolerance;
    return same || opposite;
}

bool SameLocation(const Vec3d& a, const Vec3d& b, double tolerance) noexcept {
    return math::Abs(a.x - b.x) <= tolerance && math::Abs(a.y - b.y) <= tolerance &&
           math::Abs(a.z - b.z) <= tolerance;
}

// body 장면 자세다(UE GetUnrealWorldTransform — scale 없음).
Transform3d BodyPose(const BodyKinematics& kinematics) noexcept {
    return Transform3d(kinematics.rotation, kinematics.location, Vec3d::One());
}

// 섞기 월드 캐시를 bone까지 채운다(UE UpdateWorldBoneTM — local 위치에 scale을 곱해 부모 월드에
// 합성, 루트 뼈의 부모는 scale 뺀 컴포넌트). 재귀 대신 아직 없는 가장 높은 조상부터 채운다.
void EnsureBlendBoneWorld(const PoseSkeleton& skeleton, uint32 bone, Span<const Transform3d> local,
                          Span<Transform3d> world, Span<bool> ready,
                          const Transform3d& localToWorld, const Vec3d& scale) noexcept {
    while (!ready[bone]) {
        uint32 current = bone;
        int32 parent = skeleton.ParentIndex(current);
        while (parent >= 0 && !ready[static_cast<usize>(parent)]) {
            current = static_cast<uint32>(parent);
            parent = skeleton.ParentIndex(current);
        }

        Transform3d relative = local[current];
        relative.translation = relative.translation * scale;
        world[current] = Transform3d::MultiplyDiscardShear(
            relative, parent < 0 ? localToWorld : world[static_cast<usize>(parent)]);
        ready[current] = true;
    }
}

} // namespace

// --- 전환(9.5절 3) ---

bool SkeletalMeshComponent::AllowsBodySimulation(bool simulate) const noexcept {
    if (!simulate || bodies_.IsEmpty() || Mobility() == ComponentMobility::Movable) {
        return true;
    }

    LogContextScope context("World", GetWorld().Name());
    Log::Warning(LogSkeletalPhysicsBlend,
                 "Skeletal mesh component #{Slot} simulates physics but is not Movable; keeping "
                 "static ragdoll bodies ({Code})",
                 Handle().slot, DiagSimulateOnStaticBody);
    return false;
}

bool SkeletalMeshComponent::CollisionHasPhysics() const noexcept {
    auto resolved = TryResolveCollision();
    return resolved && CollisionEnabledHasPhysics(resolved.Value().collisionEnabled);
}

void SkeletalMeshComponent::SetBodySimulate(usize body, bool simulate) noexcept {
    bodySimulating_[body] = simulate;
    bodyWeights_[body] = simulate ? 1.0f : 0.0f;
    // 실행 값도 같은 표지다(UE body instance bSimulatePhysics — 경고 판정이 읽는다).
    bodyInstanceSettings_[body].simulatePhysics = simulate;
    const PhysicsBodyHandle handle = bodies_[body];
    if (handle.IsNull()) {
        return;
    }

    PhysicsScene* scene = HasWorld() ? GetWorld().GetPhysicsScene() : nullptr;
    if (scene != nullptr) {
        // 켜면 startAwake일 때 깨운다(UE UpdateInstanceSimulatePhysics). Static body는 장면이
        // 무시한다.
        scene->SetBodyMotion(handle,
                             simulate && !IsRootMovedByServer() ? BodyMotion::Dynamic
                                                                : BodyMotion::Kinematic,
                             GetBodySettings().startAwake);
    }
}

void SkeletalMeshComponent::OnMovedByServerChanged() noexcept {
    if (!IsMovedByServer()) {
        ReleaseReceivedWeld();
    }

    // 기반의 떼기는 하지 않는다. 뼈 body가 없는 per-poly 모드의 body는 결과를 component에 되돌리지
    // 않으므로 그대로 둔다.
    PhysicsScene* scene = HasWorld() ? GetWorld().GetPhysicsScene() : nullptr;
    if (scene == nullptr || Mobility() != ComponentMobility::Movable) {
        return;
    }

    for (usize body = 0; body < bodies_.Size(); ++body) {
        if (IsBodySetToSimulate(static_cast<int32>(body))) {
            scene->SetBodyMotion(
                bodies_[body], IsRootMovedByServer() ? BodyMotion::Kinematic : BodyMotion::Dynamic,
                GetBodySettings().startAwake);
        }
    }

    MeasureTransformToRootIfSimulating();
    UpdateEndPhysicsRegistration();
}

void SkeletalMeshComponent::SetSimulatePhysics(bool simulate) noexcept {
    // 부모에서 떼지 않는다(UE SetInstanceSimulatePhysics의 bPreserveExistingAttachment = true).
    SetSimulatePhysicsValue(simulate);
    blendPhysics_ = simulate;
    const PhysicsAssetShared* asset = GetPhysicsAsset();
    if (asset != nullptr && AllowsBodySimulation(simulate)) {
        for (usize body = 0; body < bodies_.Size() && body < asset->bodies.Size(); ++body) {
            if (asset->bodies[body].physicsType == BodyPhysicsType::Default) {
                SetBodySimulate(body, simulate);
            }
        }
    }

    MeasureTransformToRootIfSimulating();
    UpdateEndPhysicsRegistration();
}

bool SkeletalMeshComponent::IsSimulatingPhysics() const noexcept {
    return IsBodySimulating(rootBody_);
}

void SkeletalMeshComponent::SetAllBodiesSimulatePhysics(bool simulate) noexcept {
    if (!AllowsBodySimulation(simulate)) {
        return;
    }

    for (usize body = 0; body < bodies_.Size(); ++body) {
        SetBodySimulate(body, simulate);
    }

    // UE SetAllBodiesSimulatePhysics는 시뮬레이션 여부와 상관없이 다시 잰다.
    MeasureTransformToRoot();
    UpdateEndPhysicsRegistration();
}

void SkeletalMeshComponent::SetAllBodiesBelowSimulatePhysics(Name bone, bool simulate,
                                                             bool includeSelf) noexcept {
    if (!AllowsBodySimulation(simulate)) {
        return;
    }

    const int32 found =
        ForEachBodyBelow(bone, includeSelf, false, [&](int32 body, PhysicsBodyHandle) noexcept {
            SetBodySimulate(static_cast<usize>(body), simulate);
        });
    if (found > 0) {
        MeasureTransformToRootIfSimulating();
        UpdateEndPhysicsRegistration();
    }
}

void SkeletalMeshComponent::SetBodySimulatePhysics(Name bone, bool simulate) noexcept {
    const int32 body = bone.IsNone() ? rootBody_ : BodyIndex(bone);
    if (body < 0 || static_cast<usize>(body) >= bodies_.Size() || !AllowsBodySimulation(simulate)) {
        return;
    }

    SetBodySimulate(static_cast<usize>(body), simulate);
    MeasureTransformToRootIfSimulating();
    UpdateEndPhysicsRegistration();
}

void SkeletalMeshComponent::ResetAllBodiesSimulatePhysics() noexcept {
    const PhysicsAssetShared* asset = GetPhysicsAsset();
    if (asset == nullptr || bodies_.IsEmpty() || !CollisionHasPhysics()) {
        return;
    }

    bool simulates = false;
    for (usize body = 0; body < bodies_.Size() && body < asset->bodies.Size(); ++body) {
        simulates = simulates || asset->bodies[body].physicsType == BodyPhysicsType::Simulated;
    }

    if (!AllowsBodySimulation(simulates)) {
        return;
    }

    for (usize body = 0; body < bodies_.Size() && body < asset->bodies.Size(); ++body) {
        const BodyPhysicsType type = asset->bodies[body].physicsType;
        if (type == BodyPhysicsType::Simulated) {
            SetBodySimulate(body, true);
        } else if (type == BodyPhysicsType::Kinematic) {
            SetBodySimulate(body, false);
        }
    }

    UpdateEndPhysicsRegistration();
}

void SkeletalMeshComponent::MeasureTransformToRoot() noexcept {
    // UE SetRootBodyIndex: 컴포넌트를 루트 body 장면 자세(scale 없음) 기준으로 나타낸다. 루트
    // body가 없으면 항등이다.
    if (rootBody_ < 0 || static_cast<usize>(rootBody_) >= bodies_.Size() ||
        bodies_[static_cast<usize>(rootBody_)].IsNull()) {
        transformToRoot_ = Transform::Identity();
        return;
    }

    PhysicsScene* scene = HasWorld() ? GetWorld().GetPhysicsScene() : nullptr;
    if (scene == nullptr) {
        return;
    }

    auto kinematics = scene->ReadKinematics(bodies_[static_cast<usize>(rootBody_)]);
    if (!kinematics) {
        Log::Warning(LogSkeletalPhysicsBlend,
                     "Skeletal mesh component #{Slot} could not read its root body pose: {Error}",
                     Handle().slot, ErrorCodeName(kinematics.Error()));
        return;
    }

    const Transform3d componentWorld =
        Transform(WorldQuaternion(), WorldLocation(), WorldScale3D()).ToTransform3d();
    transformToRoot_ =
        componentWorld.RelativeToDiscardShear(BodyPose(kinematics.Value())).ToTransform();
}

void SkeletalMeshComponent::MeasureTransformToRootIfSimulating() noexcept {
    if (IsSimulatingPhysics()) {
        MeasureTransformToRoot();
    }
}

bool SkeletalMeshComponent::IsRootBodyAwake() const noexcept {
    if (rootBody_ < 0 || static_cast<usize>(rootBody_) >= bodies_.Size() ||
        bodies_[static_cast<usize>(rootBody_)].IsNull() || !HasWorld()) {
        return false;
    }

    const PhysicsScene* scene = GetWorld().GetPhysicsScene();
    if (scene == nullptr) {
        return false;
    }

    auto kinematics = scene->ReadKinematics(bodies_[static_cast<usize>(rootBody_)]);
    return kinematics && kinematics.Value().awake;
}

// --- 무게(9.5절 4) ---

Result<void> SkeletalMeshComponent::SetPhysicsBlendWeight(float weight) noexcept {
    if (!math::IsFinite(weight)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const bool simulate = weight > 0.0f;
    if (simulate != IsSimulatingPhysics()) {
        SetSimulatePhysics(simulate);
    }

    // 1이 아니면 무게를 직접 쓴다(UE — blendPhysics를 끄고 Default body만).
    if (weight < 1.0f) {
        return SetAllBodiesPhysicsBlendWeight(weight, true);
    }

    return Result<void>::Success();
}

Result<void> SkeletalMeshComponent::SetAllBodiesPhysicsBlendWeight(float weight,
                                                                   bool skipCustomType) noexcept {
    if (!math::IsFinite(weight)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // physics asset이 없으면 무동작이다(UE — 섞기 표지도 그대로).
    const PhysicsAssetShared* asset = GetPhysicsAsset();
    if (asset == nullptr) {
        return Result<void>::Success();
    }

    for (usize body = 0; body < bodyWeights_.Size(); ++body) {
        if (skipCustomType && body < asset->bodies.Size() &&
            asset->bodies[body].physicsType != BodyPhysicsType::Default) {
            continue;
        }

        bodyWeights_[body] = weight;
    }

    blendPhysics_ = false;
    UpdateEndPhysicsRegistration();
    return Result<void>::Success();
}

Result<void> SkeletalMeshComponent::SetAllBodiesBelowPhysicsBlendWeight(Name bone, float weight,
                                                                        bool skipCustomType,
                                                                        bool includeSelf) noexcept {
    if (!math::IsFinite(weight)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const int32 found = ForEachBodyBelow(bone, includeSelf, skipCustomType,
                                         [&](int32 body, PhysicsBodyHandle) noexcept {
                                             bodyWeights_[static_cast<usize>(body)] = weight;
                                         });
    if (found > 0) {
        blendPhysics_ = false;
        UpdateEndPhysicsRegistration();
    }

    return Result<void>::Success();
}

Result<void>
SkeletalMeshComponent::AccumulateAllBodiesBelowPhysicsBlendWeight(Name bone, float weight,
                                                                  bool skipCustomType) noexcept {
    if (!math::IsFinite(weight)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const int32 found =
        ForEachBodyBelow(bone, true, skipCustomType, [&](int32 body, PhysicsBodyHandle) noexcept {
            float& value = bodyWeights_[static_cast<usize>(body)];
            value = math::Min(value + weight, 1.0f);
        });
    if (found > 0) {
        blendPhysics_ = false;
        UpdateEndPhysicsRegistration();
    }

    return Result<void>::Success();
}

void SkeletalMeshComponent::SetEnablePhysicsBlending(bool enable) noexcept {
    blendPhysics_ = enable;
    UpdateEndPhysicsRegistration();
}

bool SkeletalMeshComponent::ShouldBlendPhysicsBones() const noexcept {
    // 서버가 옮기는 루트의 body는 애니메이션을 따라간다. 섞을 것이 없다.
    if (bodies_.IsEmpty() || IsRootMovedByServer() || !CollisionHasPhysics()) {
        return false;
    }

    if (blendPhysics_) {
        return true;
    }

    for (const float weight : bodyWeights_) {
        if (weight > 0.0f) {
            return true;
        }
    }

    return false;
}

void SkeletalMeshComponent::UpdateEndPhysicsRegistration() noexcept {
    UpdateEndPhysicsCallback();
    UpdateClothTickRegistration();
}

void SkeletalMeshComponent::UpdateEndPhysicsCallback() noexcept {
    PhysicsScene* scene = HasWorld() ? GetWorld().GetPhysicsScene() : nullptr;
    if (scene == nullptr) {
        return;
    }

    // UE ShouldRunEndPhysicsTick(9.5절 6).
    const bool wanted = (IsSimulatingPhysics() && IsRootBodyAwake()) || ShouldBlendPhysicsBones();
    if (wanted == endPhysicsRegistered_) {
        return;
    }

    if (auto changed = scene->SetEndPhysicsCallback(Handle(), wanted); !changed) {
        Log::Warning(LogSkeletalPhysicsBlend,
                     "Skeletal mesh component #{Slot} could not change its end physics callback: "
                     "{Error}",
                     Handle().slot, ErrorCodeName(changed.Error()));
        return;
    }

    endPhysicsRegistered_ = wanted;
}

// --- 애니메이션 → body(9.5절 5) ---

void SkeletalMeshComponent::UpdateKinematicBonesToAnim(TeleportMode teleport, bool needsSkinning,
                                                       KinematicDeferral deferral) noexcept {
    // per-poly는 뼈 body 대신 삼각형 body 하나를 갱신한다(9.9.1절 PH9e2c — UE는 Mobility를 보지
    // 않는다).
    if (EnablesPerPolyCollision()) {
        UpdatePerPolyToAnim(teleport, needsSkinning, deferral);
        return;
    }

    if (bodies_.IsEmpty() || !HasWorld() || Mobility() != ComponentMobility::Movable) {
        return;
    }

    // ResetPhysics는 보통 이동이다(UE bTeleport = TeleportPhysics).
    const bool teleporting = teleport == TeleportMode::TeleportPhysics;
    if (kinematicBonesUpdateType_ == rocks::KinematicBonesUpdateToPhysics::SkipAllBones) {
        bool anySimulating = false;
        for (usize body = 0; body < bodies_.Size() && !anySimulating; ++body) {
            anySimulating = IsBodySimulating(static_cast<int32>(body));
        }

        if (!(teleporting && anySimulating)) {
            return;
        }
    }

    // SkipAllBones 판정 뒤 미룬다(UE PA:588 순서 — 9.9.6절).
    if (deferral == KinematicDeferral::Allow && DeferKinematicUpdate(teleport, needsSkinning)) {
        return;
    }

    PushBonesToBodies(teleporting ? TeleportMode::TeleportPhysics : TeleportMode::None,
                      teleporting);
}

bool SkeletalMeshComponent::DeferKinematicUpdate(TeleportMode teleport,
                                                 bool needsSkinning) noexcept {
    // 물리에만 쓰는 body(PhysicsOnly — 질의에 안 나온다)는 칸이 꺼져도 미룬다(UE).
    auto resolved = TryResolveCollision();
    const bool physicsOnly =
        resolved && resolved.Value().collisionEnabled == CollisionEnabled::PhysicsOnly;
    if (!deferKinematicBoneUpdate_ && !physicsOnly) {
        return false;
    }

    PhysicsScene* scene = HasWorld() ? GetWorld().GetPhysicsScene() : nullptr;
    if (scene == nullptr) {
        return false;
    }

    if (auto marked = scene->MarkDeferredKinematicUpdate(Handle(), teleport, needsSkinning);
        !marked) {
        Log::Warning(LogSkeletalPhysicsBlend,
                     "Skeletal mesh component #{Slot} could not defer its kinematic bone update; "
                     "it updates the physics bodies now: {Error}",
                     Handle().slot, ErrorCodeName(marked.Error()));
        return false;
    }

    return true;
}

void SkeletalMeshComponent::OnDeferredKinematicUpdate(TeleportMode teleport,
                                                      bool needsSkinning) noexcept {
    // per-poly는 미루지 않고 바로 갱신한다(UE DisallowDeferral 호출).
    if (EnablesPerPolyCollision()) {
        UpdatePerPolyToAnim(teleport, needsSkinning, KinematicDeferral::Disallow);
        return;
    }

    if (bodies_.IsEmpty() || !HasWorld()) {
        return;
    }

    // UE는 kinematic 목표 없이 늘 순간이동한다(SetX·SetR — "TODO: Kinematic targets"). 표시 때 본
    // SkipAllBones·Mobility는 다시 보지 않는다.
    PushBonesToBodies(TeleportMode::TeleportPhysics, teleport != TeleportMode::None);
}

void SkeletalMeshComponent::PushBonesToBodies(TeleportMode mode, bool moveSimulating) noexcept {
    PhysicsScene* scene = HasWorld() ? GetWorld().GetPhysicsScene() : nullptr;
    const PhysicsAssetShared* asset = GetPhysicsAsset();
    if (scene == nullptr || asset == nullptr) {
        return;
    }

    const Transform3d componentWorld =
        Transform(WorldQuaternion(), WorldLocation(), WorldScale3D()).ToTransform3d();
    // 비균등 scale이면 모든 body가 컴포넌트 scale이다(UE — 뼈 scale로 형상을 자주 다시 만들지
    // 않는다).
    const bool uniformScale = componentWorld.HasUniformScale(math::KindaSmallNumber<double>);
    Span<const Transform3f> pose = ComponentSpaceTransforms();
    bool pushed = false;
    for (usize body = 0; body < bodies_.Size(); ++body) {
        const PhysicsBodyHandle handle = bodies_[body];
        if (handle.IsNull() || (!moveSimulating && IsBodySimulating(static_cast<int32>(body)))) {
            continue;
        }

        const int32 bone = bodyBones_[body];
        if (bone < 0 || static_cast<usize>(bone) >= pose.Size()) {
            Log::Info(LogSkeletalPhysicsBlend,
                      "Skeletal mesh component #{Slot} has no pose bone for physics body {Body}",
                      Handle().slot, body);
            continue;
        }

        const Transform3d boneWorld = Transform3d::MultiplyDiscardShear(
            pose[static_cast<usize>(bone)].ToTransform3d(), componentWorld);
        if (!boneWorld.IsValid()) {
            Log::Warning(LogSkeletalPhysicsBlend,
                         "Skeletal mesh component #{Slot} skips physics body {Body}: the "
                         "animated bone transform is invalid",
                         Handle().slot, body);
            continue;
        }

        Vec3d scale = bodyScales_[body];
        if (body >= asset->bodies.Size() || !asset->bodies[body].skipScaleFromAnimation) {
            scale = uniformScale ? boneWorld.scale : componentWorld.scale;
        }

        scene->SetBodyTransform(handle, Transform(boneWorld.rotation, boneWorld.translation, scale),
                                mode);
        bodyScales_[body] = scale;
        pushed = true;
    }

    // body가 이 컴포넌트 자세를 받았다(PhysicsModule 11.3.3절 — 하나도 옮기지 않았으면 기준도
    // 그대로다).
    if (pushed) {
        RecordBodyReferencePose();
    }
}

void SkeletalMeshComponent::RecordBodyReferencePose() noexcept {
    bodyReferenceLocation_ = WorldLocation();
    bodyReferenceRotation_ = WorldQuaternion();
}

void SkeletalMeshComponent::OnPoseTick(const TickContext& context) noexcept {
    // 지난 섞기 결과가 다음 입력이 되지 않게 애니메이션 pose로 되돌린 뒤 평가한다.
    const bool wasBlended = poseBlended_;
    RestoreAnimationPose();
    // 섞기를 끝낸 Tick에는 되돌린 pose에 머물지 않고 바로 계산한다.
    needsFreshPose_ |= wasBlended;
    if (!TickAnimation(context)) {
        // 되돌린 pose로 kinematic body를 옮긴다. 옮기지 않으면 래그돌을 끈 자리에 남는다.
        if (wasBlended) {
            holdsPose_ = false;
            UpdateKinematicBonesToAnim(TeleportMode::None, true);
        }

        return;
    }

    if (!keepsBodyPose_) {
        MoveBodiesToPose();
    }
}

void SkeletalMeshComponent::MoveBodiesToPose() noexcept {
    UpdateKinematicBonesToAnim(TeleportMode::None, true);
    // UE: body가 있으면 애니메이션 자세를 motor 목표로 넘긴다(9.9.4절 PH9e5).
    if (!bodies_.IsEmpty()) {
        UpdateRBJointMotors();
    }
}

void SkeletalMeshComponent::OnTransformUpdated() noexcept {
    SkinnedMeshComponent::OnTransformUpdated();
    // 결과 반영·skipPhysicsMove 이동은 body로 되돌려 보내지 않는다(UE SkipPhysicsUpdate).
    if (!IsApplyingPhysicsResult()) {
        // 부모에서 전해진 이동은 Tick 안 물리 루프 전에만 미룬다(그 밖은 반영이 다음 프레임까지
        // 밀린다 — UE PropagateFromParent는 PrePhysics·StartPhysics tick 중만, 9.9.6절).
        const bool parentBeyondPhysics =
            IsTransformUpdateFromParent() && !(HasWorld() && GetWorld().FramePhysicsPending());
        UpdateKinematicBonesToAnim(CurrentMoveTeleport(), false,
                                   parentBeyondPhysics ? KinematicDeferral::Disallow
                                                       : KinematicDeferral::Allow);
    }

    // 천 외부 충돌 다시 모으기 표지다(UE OnUpdateTransform → UpdateClothTransform, 모든 이동 —
    // ClothSimulation 13.4.1절 1).
    // CVar는 teleport 이동이고 천 인스턴스가 있을 때만 읽는다. 모드는 인스턴스 진행만 쓰고(만들기는
    // 기준 pose에서 시작한다), 설정 snapshot이 없는 World도 컴포넌트를 옮긴다.
    TeleportMode teleport = CurrentMoveTeleport();
    if (teleport != TeleportMode::None &&
        (!clothInstance_ || !skeletal_mesh_cloth_settings::TransformTeleportVar.Get())) {
        teleport = TeleportMode::None;
    }

    UpdateClothTransform(teleport);
}

void SkeletalMeshComponent::OnMoveCompleted(TeleportMode teleport) noexcept {
    if (teleport == TeleportMode::None || !HasWorld()) {
        return;
    }

    World& world = GetWorld();
    const EventContext context{world.Objects(), world.Access(), Handle()};
    physicsTeleported.Broadcast(context, WeakObjectRef<SkeletalMeshComponent>(Handle()));
}

// --- end physics(9.5절 6) ---

void SkeletalMeshComponent::OnEndPhysics() noexcept {
    SyncComponentToRootBody();
    // Tick 뒤 조건이 바뀌어 섞지 않아도 미룬 마무리는 끝낸다(skinning이 낡지 않게).
    const bool blended = ShouldBlendPhysicsBones() && BlendPhysicsBones();
    if (blended || poseFinalizeDeferred_) {
        FinalizeDeferredPose();
    }
}

void SkeletalMeshComponent::FinalizeDeferredPose() noexcept {
    poseFinalizeDeferred_ = false;
    if (!HasWorld()) {
        return;
    }

    // UE FinalizeAnimationUpdate 순서다(skinning → 소켓 자식 → overlap → bounds → follower).
    // frame은 이번 World Tick 번호다(Tick이 돌지 않은 프레임에도 같은 번호를 다시 쓰지 않는다).
    const uint64 frame = GetWorld().LastStep().frameIndex;
    RefreshPendingSkinning(frame);
    // pose 확정 알림(UE FinalizeBoneTransform — 버퍼 뒤집기 뒤, ClothSimulation 13.4.2절 2).
    BroadcastBoneTransformsFinalized();
    NotifyChildSocketsChanged();
    if (updateOverlapsOnAnimationFinalize_) {
        UpdateOverlaps();
    }

    InvalidateBounds();
    RefreshFollowersFromLeader(frame);
}

void SkeletalMeshComponent::OnPoseWritten() noexcept {
    MarkSkinningDirty();
    if (poseFinalizeDeferred_) {
        return;
    }

    InvalidateBounds();
    NotifyChildSocketsChanged();
}

void SkeletalMeshComponent::OnPoseStateReset() noexcept {
    poseBlended_ = false;
}

bool SkeletalMeshComponent::FollowsRootBody() const noexcept {
    // 배치를 서버에서 받는 mesh는 ragdoll이 돌아도 서버의 자리에 있다.
    return IsSimulatingPhysics() && !IsMovedByServer() &&
           physicsTransformUpdateMode_ ==
               rocks::PhysicsTransformUpdateMode::SimulationUpdatesComponentTransform;
}

void SkeletalMeshComponent::SyncComponentToRootBody() noexcept {
    // ComponentTransformIsKinematic이면 새 transform이 지금 값이라 옮기지 않는다(UE
    // GetComponentTransformFromBodyInstance).
    if (!FollowsRootBody()) {
        return;
    }

    const PhysicsScene* scene = GetWorld().GetPhysicsScene();
    if (scene == nullptr) {
        return;
    }

    auto kinematics = scene->ReadKinematics(bodies_[static_cast<usize>(rootBody_)]);
    if (!kinematics || !kinematics.Value().awake) {
        return;
    }

    const Transform3d target = Transform3d::MultiplyDiscardShear(transformToRoot_.ToTransform3d(),
                                                                 BodyPose(kinematics.Value()));
    const Vec3d location = WorldLocation();
    // UE FTransform::EqualsNoScale(기본 KINDA_SMALL_NUMBER)다.
    if (SameLocation(target.translation, location, math::KindaSmallNumber<double>) &&
        SameRotation(target.rotation, WorldQuaternion(), math::KindaSmallNumber<double>)) {
        // 이미 body 자리다(기준이 body와 맞는다 — PhysicsModule 11.3.3절).
        RecordBodyReferencePose();
        return;
    }

    MoveOptions options;
    options.skipPhysicsMove = true;
    if (auto moved =
            MoveComponent(target.translation - location, target.rotation, false, nullptr, options);
        !moved) {
        Log::Warning(LogSkeletalPhysicsBlend,
                     "Skeletal mesh component #{Slot} could not follow its root body: {Error}",
                     Handle().slot, ErrorCodeName(moved.Error()));
        return;
    }

    // 컴포넌트가 body를 따라 옮겨졌다(PhysicsModule 11.3.3절 — 기준이 body와 맞는다).
    RecordBodyReferencePose();
}

bool SkeletalMeshComponent::BlendPhysicsBones() noexcept {
    PhysicsScene* scene = HasWorld() ? GetWorld().GetPhysicsScene() : nullptr;
    const SkinnedMeshShared* mesh = LoadedSkinnedMesh();
    Span<Transform3f> pose = MutableComponentSpace();
    const usize bones = pose.Size();
    if (scene == nullptr || mesh == nullptr || bones == 0) {
        return false;
    }

    if (boneBodies_.Size() != bones) {
        Log::Warning(LogSkeletalPhysicsBlend,
                     "Skeletal mesh component #{Slot} skips physics blending: {Bones} pose bones "
                     "but {Mapped} mapped bones",
                     Handle().slot, bones, boneBodies_.Size());
        return false;
    }

    // 생성 때 뼈 수만큼 잡아 두어 보통은 할당하지 않는다.
    if (!animationPose_.TryResize(bones) || !blendLocal_.TryResize(bones) ||
        !blendWorld_.TryResize(bones) || !blendWorldReady_.TryResize(bones)) {
        Log::Warning(LogSkeletalPhysicsBlend,
                     "Skeletal mesh component #{Slot} could not blend physics bones: out of memory",
                     Handle().slot);
        return false;
    }

    // 시작: 애니메이션 pose를 잡거나(처음), 지난 섞기 결과를 버린다.
    for (usize bone = 0; bone < bones; ++bone) {
        if (poseBlended_) {
            pose[bone] = animationPose_[bone];
        } else {
            animationPose_[bone] = pose[bone];
        }
    }

    const PoseSkeleton& skeleton = mesh->bones;
    for (usize bone = 0; bone < bones; ++bone) {
        const int32 parent = skeleton.ParentIndex(static_cast<uint32>(bone));
        const Transform3d component = animationPose_[bone].ToTransform3d();
        blendLocal_[bone] = parent < 0
                                ? component
                                : component.RelativeToDiscardShear(
                                      animationPose_[static_cast<usize>(parent)].ToTransform3d());
        blendWorldReady_[bone] = false;
    }

    const Transform3d componentWorld =
        Transform(WorldQuaternion(), WorldLocation(), WorldScale3D()).ToTransform3d();
    const Transform3d localToWorld(NormalizeRotationOrIdentity(componentWorld.rotation),
                                   componentWorld.translation, Vec3d::One());
    const bool simulatedRoot = IsSimulatingPhysics();
    // 루트 body가 시뮬레이션하면 컴포넌트가 옮겨 갈 transform이다(UE
    // GetComponentTransformFromBodyInstance — 루트 이동 뒤라 보통 지금 값과 같다).
    Transform3d newComponent = componentWorld;
    if (FollowsRootBody()) {
        if (auto root = scene->ReadKinematics(bodies_[static_cast<usize>(rootBody_)]); root) {
            newComponent = Transform3d::MultiplyDiscardShear(transformToRoot_.ToTransform3d(),
                                                             BodyPose(root.Value()));
        } else {
            Log::Warning(LogSkeletalPhysicsBlend,
                         "Skeletal mesh component #{Slot} blends against its current transform: "
                         "the root body pose is unreadable ({Error})",
                         Handle().slot, ErrorCodeName(root.Error()));
        }
    }

    Vec3d totalScale = componentWorld.scale;
    Vec3d reciprocalScale = SafeReciprocal(totalScale);
    // 루트 뼈가 아닌 body 위치에는 루트 뼈 scale 역수도 곱한다(처음 그런 body에서 한 번).
    const Vec3d rootBoneScale = blendLocal_[0].scale;
    const bool unitRootBone = IsUnitScale(rootBoneScale);
    bool parentScaleApplied = unitRootBone;
    Span<const Transform3d> local = blendLocal_.View();
    for (usize bone = 0; bone < bones; ++bone) {
        const int32 parent = skeleton.ParentIndex(static_cast<uint32>(bone));
        // handle이 없는 body는 body가 없는 뼈로 본다(UE weld body와 같은 갈래).
        int32 body = boneBodies_[bone];
        if (body >= 0 && bodies_[static_cast<usize>(body)].IsNull()) {
            body = NoPhysicsBody;
        }

        bool driveMesh = false;
        bool simulating = false;
        bool hasPhysicsPose = false;
        Transform3d physicsPose;
        if (body >= 0) {
            driveMesh = updateMeshWhenKinematic_;
            simulating = IsBodySimulating(body);
            if (simulating || driveMesh || !unitRootBone) {
                auto kinematics = scene->ReadKinematics(bodies_[static_cast<usize>(body)]);
                if (!kinematics) {
                    Log::Warning(LogSkeletalPhysicsBlend,
                                 "Skeletal mesh component #{Slot} blends bone {Bone} without "
                                 "physics: {Error}",
                                 Handle().slot, bone, ErrorCodeName(kinematics.Error()));
                    body = NoPhysicsBody;
                    driveMesh = false;
                    simulating = false;
                } else {
                    physicsPose = BodyPose(kinematics.Value());
                    hasPhysicsPose = true;
                    blendWorld_[bone] = physicsPose;
                    blendWorldReady_[bone] = true;
                    // 루트 뼈 scale 때문에 채운 kinematic body는 섞지 않고 component 값도 그대로다.
                    if (!simulating && !driveMesh) {
                        continue;
                    }

                    if (bone > 0 && !parentScaleApplied) {
                        totalScale = totalScale * rootBoneScale;
                        reciprocalScale = SafeReciprocal(totalScale);
                        parentScaleApplied = true;
                    }

                    const double weight =
                        blendPhysics_ ? 1.0
                                      : static_cast<double>(bodyWeights_[static_cast<usize>(body)]);
                    if (weight > 0.0) {
                        Transform3d parentWorld = localToWorld;
                        if (parent >= 0) {
                            EnsureBlendBoneWorld(skeleton, static_cast<uint32>(parent), local,
                                                 blendWorld_.View(), blendWorldReady_.View(),
                                                 localToWorld, totalScale);
                            parentWorld = blendWorld_[static_cast<usize>(parent)];
                        }

                        const Transform3d relative =
                            physicsPose.RelativeToDiscardShear(parentWorld);
                        const Transform3d physicsLocal(
                            NormalizeRotationOrIdentity(relative.rotation),
                            reciprocalScale * relative.translation, blendLocal_[bone].scale);
                        blendLocal_[bone] =
                            BlendPhysicsTransform(blendLocal_[bone], physicsLocal, weight);
                    }
                }
            }
        }

        // component 값: 루트 뼈는 local, 섞인 뼈·body 없는 뼈는 local × 부모, 시뮬레이션 루트 아래
        // kinematic body 뼈는 body 자세를 새 컴포넌트 기준으로, 그 밖은 애니메이션 값 그대로다.
        Transform3d component;
        if (parent < 0) {
            component = blendLocal_[bone];
        } else if (driveMesh || body < 0 || simulating) {
            component = Transform3d::MultiplyDiscardShear(
                blendLocal_[bone], pose[static_cast<usize>(parent)].ToTransform3d());
            component.rotation = NormalizeRotationOrIdentity(component.rotation);
        } else if (simulatedRoot) {
            if (!hasPhysicsPose) {
                auto kinematics = scene->ReadKinematics(bodies_[static_cast<usize>(body)]);
                if (!kinematics) {
                    Log::Warning(LogSkeletalPhysicsBlend,
                                 "Skeletal mesh component #{Slot} keeps the animated bone {Bone}: "
                                 "{Error}",
                                 Handle().slot, bone, ErrorCodeName(kinematics.Error()));
                    continue;
                }

                physicsPose = BodyPose(kinematics.Value());
            }

            component = physicsPose.RelativeToDiscardShear(newComponent);
        } else {
            continue;
        }

        pose[bone] = component.RoundToTransform3f();
    }

    poseBlended_ = true;
    MarkSkinningDirty();
    return true;
}

void SkeletalMeshComponent::RestoreAnimationPose() noexcept {
    if (!poseBlended_) {
        return;
    }

    poseBlended_ = false;
    Span<Transform3f> pose = MutableComponentSpace();
    // 메시가 바뀌어 pose 길이가 다르면 새 pose가 이미 기준이다.
    if (animationPose_.Size() != pose.Size()) {
        return;
    }

    for (usize bone = 0; bone < pose.Size(); ++bone) {
        pose[bone] = animationPose_[bone];
    }

    OnPoseWritten();
}

// --- 읽기(9.5절 7) ---

Span<const Transform3f> SkeletalMeshComponent::AnimationComponentPose() const noexcept {
    Span<const Transform3f> pose = ComponentSpaceTransforms();
    if (poseBlended_ && animationPose_.Size() == pose.Size()) {
        return animationPose_.View();
    }

    return pose;
}

SkeletalMeshPoseView SkeletalMeshComponent::PoseView() const noexcept {
    SkeletalMeshPoseView view;
    view.mesh = LoadedSkinnedMeshShared();
    if (!view.mesh) {
        return view;
    }

    view.component = ComponentSpaceTransforms();
    const ObjectHandle leader = LeaderPoseComponent();
    if (leader.IsNull()) {
        view.curves = &ShownChannels().curves;
        view.attributes = &ShownChannels().attributes;
        if (clipLocalShown_) {
            view.evaluated = clipRequired_.Component();
        }

        return view;
    }

    (void)GetWorld().With<SkeletalMeshComponent>(
        leader, [&](const SkeletalMeshComponent& component) noexcept {
            view.curves = &component.ShownChannels().curves;
            if (component.clipLocalShown_) {
                view.evaluated = FollowedBones(component.clipRequired_.Component());
            }
        });
    return view;
}

Span<const uint16>
SkeletalMeshComponent::FollowedBones(Span<const uint16> leaderBones) const noexcept {
    const auto contains = [](Span<const uint16> bones, int32 bone) noexcept {
        usize low = 0;
        usize high = bones.Size();
        while (low < high) {
            const usize middle = low + (high - low) / 2;
            if (static_cast<int32>(bones[middle]) < bone) {
                low = middle + 1;
            } else {
                high = middle;
            }
        }

        return low < bones.Size() && static_cast<int32>(bones[low]) == bone;
    };
    const PoseSkeleton& bones = LoadedSkinnedMesh()->bones;
    const Span<const int32> map = LeaderBoneMap();
    followedBones_.Clear();
    for (uint32 bone = 0; bone < bones.BoneCount(); ++bone) {
        // leader에 없는 본은 부모에 이어 두었으므로 부모와 같다. 부모가 먼저 나온다.
        const int32 source = bone < map.Size() ? map[bone] : -1;
        const int32 parent = bones.ParentIndex(bone);
        const bool isGiven = source >= 0 ? contains(leaderBones, source)
                                         : parent < 0 || contains(followedBones_.View(), parent);
        if (isGiven && !followedBones_.TryPushBack(static_cast<uint16>(bone))) {
            // 모든 본에 있다고 답한다.
            return {};
        }
    }

    return followedBones_.View();
}

Result<void> SkeletalMeshComponent::AnimationLocalPose(Span<Transform3f> out) const noexcept {
    Span<const Transform3f> pose = AnimationComponentPose();
    if (out.Size() != pose.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const SkinnedMeshShared* mesh = LoadedSkinnedMesh();
    if (mesh == nullptr) {
        return Result<void>::Success();
    }

    for (usize bone = 0; bone < pose.Size(); ++bone) {
        const int32 parent = mesh->bones.ParentIndex(static_cast<uint32>(bone));
        out[bone] = parent < 0
                        ? pose[bone]
                        : pose[bone].RelativeToDiscardShear(pose[static_cast<usize>(parent)]);
    }

    return Result<void>::Success();
}

} // namespace rocks
