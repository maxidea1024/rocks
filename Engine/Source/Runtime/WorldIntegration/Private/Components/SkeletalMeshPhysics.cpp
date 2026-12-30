#include <Collision/BodySettings.generated.h>
#include <Collision/CollisionTypes.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Object/ValueCopy.h>
#include <World/Actor.h>
#include <World/Physics/BodyCreateDesc.h>
#include <World/Physics/PhysicsConstraintDesc.h>
#include <World/Physics/PhysicsScene.h>
#include <World/World.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Physics/PhysicsAssetShared.h>

#include "../Physics/RagdollSettings.h"

// SkeletalMeshComponent 래그돌 물리 상태의 생성·파괴·찾기다(Docs/Design/PhysicsModule 9.5절 PH9d1 —
// UE SkeletalMeshComponentPhysics.cpp InitArticulated·TermArticulated·GetBodyInstance·
// ForEachBodyBelow).
namespace rocks {

namespace {

constexpr LogCategory LogSkeletalPhysics{"WorldIntegration.SkeletalPhysics"};

// body 충돌 값이다(UE BuildBodyFilterData의 skeletal 갈래 — 9.1절): 충돌 켬·object type·응답은
// 컴포넌트 값이고, body 응답 Enabled는 모두 Block이라 min이 컴포넌트 응답 그대로다. Disabled면
// 모두 Ignore, 충돌 켬은 PhysicsOnly다.
ResolvedCollision BodyCollision(const ResolvedCollision& component,
                                BodyCollisionResponse response) noexcept {
    ResolvedCollision collision = component;
    if (response == BodyCollisionResponse::Disabled) {
        (void)collision.responses.SetAll(CollisionResponse::Ignore);
        collision.collisionEnabled = CollisionEnabled::PhysicsOnly;
    }

    return collision;
}

// 생성 때 시뮬레이션하는지다(UE GetSimulatingAndBlendWeight — 9.1절). 전용 서버 규칙은 World에
// 서버 판정이 생기는 네트워크 단계다(9.8절).
bool SimulatesAtCreation(BodyPhysicsType type, CollisionEnabled enabled,
                         bool componentSimulates) noexcept {
    if (!CollisionEnabledHasPhysics(enabled)) {
        return false;
    }

    return type == BodyPhysicsType::Simulated ||
           (type == BodyPhysicsType::Default && componentSimulates);
}

// body 값에 컴포넌트 값을 덮는다(UE InstantiatePhysicsAssetBodies_Internal·InitBodies): solver
// 반복 수는 모든 body가 컴포넌트 값이고(override 표지는 body 값), 중력은 body와 컴포넌트의 AND다.
// 루트 body는 컴포넌트 DOF 잠금을 받고 질량 중심 이동을 더한다(UE COMNudge). 나머지는 DOF None이다.
void ApplyComponentSettings(const BodySettings& component, bool root, BodySettings& body) noexcept {
    body.positionIterations = component.positionIterations;
    body.velocityIterations = component.velocityIterations;
    body.enableGravity = body.enableGravity && component.enableGravity;
    if (!root) {
        body.dofMode = DofMode::None;
        return;
    }

    body.centerOfMassOffset = body.centerOfMassOffset + component.centerOfMassOffset;
    body.dofMode = component.dofMode;
    body.lockTranslation = component.lockTranslation;
    body.lockRotation = component.lockRotation;
    body.lockXTranslation = component.lockXTranslation;
    body.lockYTranslation = component.lockYTranslation;
    body.lockZTranslation = component.lockZTranslation;
    body.lockXRotation = component.lockXRotation;
    body.lockYRotation = component.lockYRotation;
    body.lockZRotation = component.lockZRotation;
    body.customDofPlaneNormal = component.customDofPlaneNormal;
}

// 선형 한계 scale이다(UE Scale3D.GetAbsMin, 0이면 KINDA_SMALL_NUMBER).
double ConstraintScale(const Vec3d& scale) noexcept {
    const double smallest =
        math::Min(math::Abs(scale.x), math::Min(math::Abs(scale.y), math::Abs(scale.z)));
    return smallest == 0.0 ? math::KindaSmallNumber<double> : smallest;
}

} // namespace

bool SkeletalMeshComponent::WantsSystemState(SystemStateKind kind) const noexcept {
    if (kind != SystemStateKind::Physics) {
        return SkinnedMeshComponent::WantsSystemState(kind);
    }

    // UE ShouldCreatePhysicsState·InitArticulated 조건(9.5절 1): 장면, physics asset·메시 사본,
    // follower 아님(follower에는 body가 없다), override 재질 대기 아님, override 머티리얼 물리
    // 재질 대기 아님(9.9.12절 — 정적 메시와 같다), body override 물리 재질 대기 아님(PH9e13b), 충돌
    // 켬. per-poly 모드는 physics asset과 원천 유무를 보지 않는다(9.9.1절 PH9e2b2 — 원천이 없으면
    // 만들기가 Warning 뒤 body 없이 둔다). 충돌 켬은 alwaysCreatePhysicsState면 NoCollision도
    // 받는다(9.9.10절).
    const bool needsPhysicsAsset = !EnablesPerPolyCollision();
    if (!HasWorld() || GetWorld().GetPhysicsScene() == nullptr ||
        (needsPhysicsAsset && GetPhysicsAsset() == nullptr) || LoadedSkinnedMesh() == nullptr ||
        !LeaderPoseComponent().IsNull() || IsWaitingForBodyMaterial() || AreMaterialsSettling() ||
        IsBodyOverrideLoadPending()) {
        return false;
    }

    // body 구조 판단이라 자기 값이다(Actor 충돌 표지는 필터만 바꾼다 — WorldSettings 3.4.1절).
    auto resolved = ResolveOwnCollision();
    return resolved && WantsBodyForCollision(resolved.Value().collisionEnabled);
}

Result<void> SkeletalMeshComponent::CreateSystemState(SystemStateKind kind) noexcept {
    if (kind != SystemStateKind::Physics) {
        return SkinnedMeshComponent::CreateSystemState(kind);
    }

    // per-poly 모드는 physics asset body 대신 메시 삼각형 body 하나다(9.9.1절 PH9e2b2 — UE
    // CreatePhysicsState의 bEnablePerPolyCollision 갈래).
    if (EnablesPerPolyCollision()) {
        return CreatePerPolyState();
    }

    PhysicsScene* scene = GetWorld().GetPhysicsScene();
    const PhysicsAssetShared* asset = GetPhysicsAsset();
    if (scene == nullptr || asset == nullptr || LoadedSkinnedMesh() == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return CreateArticulated(*scene, *asset);
}

void SkeletalMeshComponent::DestroySystemState(SystemStateKind kind) noexcept {
    if (kind == SystemStateKind::Physics) {
        // 미룬 kinematic 갱신 표시를 지운다(뼈 body·per-poly 모두 — 9.9.6절, UE OnUnregister의
        // ClearPreSimKinematicUpdate).
        if (PhysicsScene* scene = HasWorld() ? GetWorld().GetPhysicsScene() : nullptr;
            scene != nullptr) {
            scene->ClearDeferredKinematicUpdate(Handle());
        }

        // 뼈 body에 weld된 자손을 body를 지우기 전에 푼다(UE DestroyPhysicsStateInternal의
        // UnWeldChildren → TermArticulated — 9.9.7절 PH9e8a). 풀린 자손은 자기 body를 만든다.
        UnWeldFromThis();
        DestroyArticulated();
    }

    SkinnedMeshComponent::DestroySystemState(kind);
}

int32 SkeletalMeshComponent::FindRootBodyIndex(const PhysicsAssetShared& asset) const noexcept {
    // UE FindRootBodyIndex: 메시 뼈 순서로 처음 body가 있는 뼈다.
    const uint32 bones = NumBones();
    for (uint32 bone = 0; bone < bones; ++bone) {
        const int32 body = asset.FindBodyIndex(BoneName(bone));
        if (body != NoPhysicsBody) {
            return body;
        }
    }

    return NoPhysicsBody;
}

Result<void> SkeletalMeshComponent::ReserveArticulated(usize bodies, usize constraints) noexcept {
    // 뼈 배열(뼈 → body, 섞기 작업 배열)도 여기서 잡아 end physics 섞기가 할당하지 않게 한다.
    const usize bones = NumBones();
    const bool reserved =
        bodies_.TryReserve(bodies) && bodyBones_.TryReserve(bodies) &&
        bodyWeights_.TryReserve(bodies) && bodySimulating_.TryReserve(bodies) &&
        bodyScales_.TryReserve(bodies) && bodyInstanceSettings_.TryReserve(bodies) &&
        bodySceneMaterials_.TryReserve(bodies) && constraints_.TryReserve(constraints) &&
        constraintValues_.TryReserve(constraints) && boneBodies_.TryReserve(bones) &&
        animationPose_.TryReserve(bones) && blendLocal_.TryReserve(bones) &&
        blendWorld_.TryReserve(bones) && blendWorldReady_.TryReserve(bones);
    return reserved ? Result<void>::Success() : Result<void>::Failure(ErrorCode::OutOfMemory);
}

Result<void> SkeletalMeshComponent::CreateArticulated(PhysicsScene& scene,
                                                      const PhysicsAssetShared& asset) noexcept {
    // UE InitArticulated가 앞 루트 본 행렬을 지금 값으로 둔다(SMCP:908 — 천 teleport 판정).
    prevRootBoneMatrix_ = RootBoneWorldMatrix();
    const int32 root = FindRootBodyIndex(asset);
    if (root == NoPhysicsBody) {
        // UE와 같이 Log 뒤 성공이다(물리 상태는 있고 body는 없다).
        Log::Info(LogSkeletalPhysics,
                  "Skeletal mesh component #{Slot} has no root physics body; no ragdoll bodies "
                  "were created",
                  Handle().slot);
        return Result<void>::Success();
    }

    auto resolved = TryResolveCollision();
    if (!resolved) {
        return Result<void>::Failure(resolved.Error());
    }

    if (auto reserved = ReserveArticulated(asset.bodies.Size(), asset.constraints.Size());
        !reserved) {
        DestroyArticulated();
        return reserved;
    }

    // 용량을 잡아 두었으므로 크기 바꾸기는 실패하지 않는다.
    (void)boneBodies_.TryResize(NumBones());
    for (int32& boneBody : boneBodies_) {
        boneBody = NoPhysicsBody;
    }

    Allocator& allocator = bodies_.GetAllocator();
    const Transform componentWorld(WorldQuaternion(), WorldLocation(), WorldScale3D());
    constraintScale_ = ConstraintScale(componentWorld.scale);
    const BodySettings& componentSettings = GetBodySettings();
    const bool movable = Mobility() == ComponentMobility::Movable;
    auto ownerState = GetWorld().GetActorState(GetOwner());
    const bool ownerPlaying = ownerState && ownerState.Value() == ActorState::Playing;
    // UE p.RagdollPhysics(9.9.9절): 거짓이면 루트 body만 장면 body로 만든다. 생성마다 한 번 읽는다.
    const bool ragdollEnabled = ragdoll_settings::RagdollEnabledVar.Get();
    usize deferredConvexes = 0;
    for (usize index = 0; index < asset.bodies.Size(); ++index) {
        const PhysicsAssetBodyShared& body = asset.bodies[index];
        const int32 bone = BoneIndex(body.boneName);
        // 래그돌을 끄면 루트가 아닌 body는 실행 값만 두고 장면 body를 만들지 않는다(UE는 InitBody
        // 전에 건너뛰어 bSimulatePhysics 거짓·무게 0이다).
        const bool skipped = !ragdollEnabled && static_cast<int32>(index) != root;
        // Static·Stationary 컴포넌트는 모두 Static body라 시뮬레이션 표지도 거짓이다.
        const bool simulate =
            !skipped && movable &&
            SimulatesAtCreation(body.physicsType, resolved.Value().collisionEnabled,
                                componentSettings.simulatePhysics);
        // 뼈가 없는 body는 UE InitBody를 하지 않아 무게가 기본 0이다. 형상만 없는 body는
        // 무게·표지를 규칙대로 두고, 시뮬레이션 판정(IsBodySimulating)이 빈 handle을 거짓으로 본다.
        const float weight =
            bone >= 0 && body.physicsType == BodyPhysicsType::Simulated && simulate ? 1.0f : 0.0f;
        PhysicsBodyHandle handle;
        Vec3d scale = Vec3d::One();
        BodyMaterial sceneMaterial;
        // 실행 값 칸이다(용량을 잡아 두었으므로 넣기는 실패하지 않는다). UE처럼 뼈가 있는 body는
        // 형상이 없어도 에셋 값에 컴포넌트 값을 겹친다(UE InstantiatePhysicsAssetBodies_Internal —
        // body instance는 있고 장면 body만 없다). 뼈가 없는 body는 기본값이다.
        BodySettings& settings = *bodyInstanceSettings_.TryEmplaceBack(allocator).Value();
        if (bone >= 0) {
            if (auto copied = detail::TryCopyValue(settings, body.settings, allocator); !copied) {
                DestroyArticulated();
                return copied;
            }

            settings.simulatePhysics = simulate;
            settings.startAwake = componentSettings.startAwake;
            settings.notifyRigidBodyCollision = body.settings.notifyRigidBodyCollision &&
                                                componentSettings.notifyRigidBodyCollision;
            ApplyComponentSettings(componentSettings, static_cast<int32>(index) == root, settings);
        }

        if (bone >= 0 && !skipped && !body.elements.IsEmpty()) {
            auto boneWorld = BoneWorldTransform(static_cast<uint32>(bone));
            if (!boneWorld) {
                DestroyArticulated();
                return Result<void>::Failure(boneWorld.Error());
            }

            deferredConvexes += body.deferredConvexes;
            BodyCreateDesc desc;
            desc.component = Handle();
            desc.actor = GetOwner();
            desc.geometry = body.elements.View();
            desc.worldTransform = boneWorld.Value();
            desc.motion = !movable ? BodyMotion::Static
                                   : (simulate && !IsRootMovedByServer() ? BodyMotion::Dynamic
                                                                         : BodyMotion::Kinematic);
            desc.collision = BodyCollision(resolved.Value(), body.collisionResponse);
            desc.settings = &settings;
            desc.startAwake = settings.startAwake || ownerPlaying;
            sceneMaterial = ArticulatedBodyMaterial(body, index);
            desc.material = sceneMaterial;
            desc.bodyIndex = static_cast<int32>(index);
            desc.boneName = body.boneName;
            desc.multiBodyOverlap = MultiBodyOverlap();
            auto created = scene.CreateBody(desc);
            if (!created) {
                DestroyArticulated();
                return Result<void>::Failure(created.Error());
            }

            handle = created.Value();
            scale = boneWorld.Value().scale;
        }

        // 뼈마다 처음 body다(UE FindBodyIndex — 같은 뼈의 body가 여럿이면 앞 번호).
        if (bone >= 0 && boneBodies_[static_cast<usize>(bone)] == NoPhysicsBody) {
            boneBodies_[static_cast<usize>(bone)] = static_cast<int32>(index);
        }

        // 용량을 잡아 두었으므로 넣기는 실패하지 않는다.
        (void)bodies_.TryPushBack(handle);
        (void)bodyBones_.TryPushBack(bone);
        (void)bodyWeights_.TryPushBack(weight);
        (void)bodySimulating_.TryPushBack(simulate);
        (void)bodyScales_.TryPushBack(scale);
        (void)bodySceneMaterials_.TryPushBack(handle.IsNull() ? BodyMaterial{} : sceneMaterial);
    }

    // 건너뛴 볼록 형상은 생성마다 한 번 알린다(body마다 내면 캐릭터가 많을 때 로그가 넘친다).
    if (deferredConvexes > 0) {
        Log::Warning(LogSkeletalPhysics,
                     "Skeletal mesh component #{Slot} skips {Count} convex elements that have no "
                     "cooked hull in this build",
                     Handle().slot, deferredConvexes);
    }

    rootBody_ = root;
    // UE SetRootBodyIndex: 컴포넌트를 루트 body 장면 자세 기준으로 나타낸다(전환과 같은 함수).
    MeasureTransformToRoot();
    // 뼈 body는 지금 컴포넌트 자세로 만들었다(PhysicsModule 11.3.3절 — 범위 안에서 다시 만들어도
    // body별 질의 기준이 맞는다).
    RecordBodyReferencePose();

    // constraint instance 프로필 값은 에셋 순 기본 값이다(UE CopyConstraintParamsFrom — Static
    // 컴포넌트·만들지 못한 constraint도 칸이 있다, 용량은 잡아 두었다).
    for (const PhysicsAssetConstraint& constraint : asset.constraints) {
        (void)constraintValues_.TryPushBack(constraint.defaults);
    }

    // Static 컴포넌트는 constraint·쌍을 만들지 않는다(모든 body가 Static이라 뜻이 없다). constraint
    // 칸은 에셋 순 빈 handle로 채운다(PhysicsConstraints 계약 — 용량은 잡아 두었다).
    if (!movable) {
        for (usize index = 0; index < asset.constraints.Size(); ++index) {
            (void)constraints_.TryPushBack(PhysicsConstraintHandle{});
        }

        UpdateEndPhysicsRegistration();
        return Result<void>::Success();
    }

    for (const PhysicsAssetConstraint& constraint : asset.constraints) {
        const int32 child = asset.FindBodyIndex(constraint.childBone);
        const int32 parent = asset.FindBodyIndex(constraint.parentBone);
        PhysicsConstraintHandle handle;
        if (child != NoPhysicsBody && parent != NoPhysicsBody &&
            !bodies_[static_cast<usize>(child)].IsNull() &&
            !bodies_[static_cast<usize>(parent)].IsNull()) {
            // frame 위치에 body scale을 곱하고 선형 한계에 컴포넌트 scale을 곱한다(UE
            // InstantiatePhysicsAsset_Internal ScalePosition·InitConstraint).
            PhysicsConstraintDesc desc;
            desc.child = bodies_[static_cast<usize>(child)];
            desc.parent = bodies_[static_cast<usize>(parent)];
            desc.childFrame = constraint.childFrame;
            desc.childFrame.translation =
                constraint.childFrame.translation * bodyScales_[static_cast<usize>(child)];
            desc.parentFrame = constraint.parentFrame;
            desc.parentFrame.translation =
                constraint.parentFrame.translation * bodyScales_[static_cast<usize>(parent)];
            desc.limits = constraint.defaults.limits;
            if (constraint.scaleLinearLimits) {
                desc.limits.linearLimit *= constraintScale_;
            }

            desc.drives = constraint.defaults.drives;
            desc.breaking = constraint.defaults.breaking;
            desc.disableCollision = constraint.defaults.disableCollision;
            desc.owner = Handle();
            desc.onBroken = &SkeletalMeshComponent::OnRagdollConstraintBroken;
            auto created = scene.CreateConstraint(desc);
            if (!created) {
                DestroyArticulated();
                return Result<void>::Failure(created.Error());
            }

            handle = created.Value();
        }

        (void)constraints_.TryPushBack(handle);
    }

    // 마지막으로 충돌 끔 표를 적용한다(UE InitCollisionRelationships).
    for (const PhysicsAssetBodyPair& pair : asset.collisionDisabledPairs) {
        const PhysicsBodyHandle first = bodies_[static_cast<usize>(pair.first)];
        const PhysicsBodyHandle second = bodies_[static_cast<usize>(pair.second)];
        if (first.IsNull() || second.IsNull()) {
            continue;
        }

        if (auto disabled = scene.DisableBodyPairCollision(first, second); !disabled) {
            DestroyArticulated();
            return disabled;
        }
    }

    // 섞기·시뮬레이션 조건이면 end physics에 등록한다(9.5절 6).
    UpdateEndPhysicsRegistration();
    return Result<void>::Success();
}

void SkeletalMeshComponent::DestroyArticulated() noexcept {
    // 섞기 결과가 올라가 있으면 애니메이션 pose로 되돌린다(9.5절 PH9d2). 다음 Tick에 바로 계산한다.
    needsFreshPose_ |= poseBlended_;
    RestoreAnimationPose();
    // constraint → body 순이다. 충돌 끔 쌍은 DestroyBody가 뺀다(9.4절).
    PhysicsScene* scene = HasWorld() ? GetWorld().GetPhysicsScene() : nullptr;
    if (scene != nullptr) {
        for (const PhysicsConstraintHandle constraint : constraints_) {
            if (!constraint.IsNull()) {
                scene->DestroyConstraint(constraint);
            }
        }

        for (const PhysicsBodyHandle body : bodies_) {
            if (!body.IsNull()) {
                scene->DestroyBody(body);
            }
        }

        (void)scene->SetEndPhysicsCallback(Handle(), false);
    }

    endPhysicsRegistered_ = false;
    constraints_.Clear();
    constraintValues_.Clear();
    bodies_.Clear();
    bodyBones_.Clear();
    bodyWeights_.Clear();
    bodySimulating_.Clear();
    bodyScales_.Clear();
    bodyInstanceSettings_.Clear();
    bodySceneMaterials_.Clear();
    boneBodies_.Clear();
    rootBody_ = NoPhysicsBody;
    transformToRoot_ = Transform::Identity();
}

bool SkeletalMeshComponent::IsBodySimulating(int32 body) const noexcept {
    return !IsRootMovedByServer() && IsBodySetToSimulate(body);
}

bool SkeletalMeshComponent::IsBodySetToSimulate(int32 body) const noexcept {
    // UE IsInstanceSimulatingPhysics: 표지 && 유효 body다(빈 handle은 거짓).
    return body >= 0 && static_cast<usize>(body) < bodySimulating_.Size() &&
           bodySimulating_[static_cast<usize>(body)] && !bodies_[static_cast<usize>(body)].IsNull();
}

float SkeletalMeshComponent::BodyBlendWeight(int32 body) const noexcept {
    return body >= 0 && static_cast<usize>(body) < bodyWeights_.Size()
               ? bodyWeights_[static_cast<usize>(body)]
               : 0.0f;
}

PhysicsBodyHandle SkeletalMeshComponent::GetBodyHandle(Name bone) const noexcept {
    const int32 body = bone.IsNone() ? rootBody_ : BodyIndex(bone);
    if (body < 0 || static_cast<usize>(body) >= bodies_.Size()) {
        return {};
    }

    return bodies_[static_cast<usize>(body)];
}

int32 SkeletalMeshComponent::BodyIndex(Name bone) const noexcept {
    const PhysicsAssetShared* asset = GetPhysicsAsset();
    return asset != nullptr ? asset->FindBodyIndex(bone) : NoPhysicsBody;
}

SkeletalMeshComponent::BodiesBelow
SkeletalMeshComponent::BeginBodiesBelow(Name bone, bool includeSelf,
                                        bool skipCustomType) const noexcept {
    BodiesBelow below;
    // UE ForEachBodyBelow: None·includeSelf·!skipCustomType이면 모든 body다(상태 검사 없음).
    if (bone.IsNone() && includeSelf && !skipCustomType) {
        below.active = true;
        below.all = true;
        return below;
    }

    if (GetPhysicsAsset() == nullptr || LoadedSkinnedMesh() == nullptr) {
        return below;
    }

    if (!HasSystemState(SystemStateKind::Physics) || bodies_.IsEmpty()) {
        Log::Warning(LogSkeletalPhysics,
                     "Skeletal mesh component #{Slot} has no ragdoll bodies: make sure collision "
                     "is enabled and the root bone has a body in the physics asset",
                     Handle().slot);
        return below;
    }

    // UE GetBodyIndicesBelow: 뼈를 못 찾으면(None 포함) 비어 있다.
    below.bone = BoneIndex(bone);
    below.active = below.bone >= 0;
    below.includeSelf = includeSelf;
    below.skipCustomType = skipCustomType;
    return below;
}

bool SkeletalMeshComponent::IsBodyBelow(const BodiesBelow& below, usize body) const noexcept {
    if (below.all) {
        return true;
    }

    const PhysicsAssetShared* asset = GetPhysicsAsset();
    const SkinnedMeshShared* mesh = LoadedSkinnedMesh();
    if (asset == nullptr || mesh == nullptr || body >= asset->bodies.Size() ||
        body >= bodyBones_.Size()) {
        return false;
    }

    if (below.skipCustomType && asset->bodies[body].physicsType != BodyPhysicsType::Default) {
        return false;
    }

    const int32 test = bodyBones_[body];
    if (test < 0) {
        return false;
    }

    if (below.includeSelf && test == below.bone) {
        return true;
    }

    // UE BoneIsChildOf: 부모를 따라 올라가 base를 만나면 자손이다(자기 자신은 아니다).
    for (int32 parent = mesh->bones.ParentIndex(static_cast<uint32>(test)); parent >= 0;
         parent = mesh->bones.ParentIndex(static_cast<uint32>(parent))) {
        if (parent == below.bone) {
            return true;
        }
    }

    return false;
}

void SkeletalMeshComponent::PushBodyCollision() noexcept {
    // per-poly body는 컴포넌트 값 그대로다(UE 컴포넌트 BodyInstance — 9.9.1절 PH9e2b2).
    if (EnablesPerPolyCollision()) {
        SkinnedMeshComponent::PushBodyCollision();
        return;
    }

    // UE OnComponentCollisionSettingsChanged: body마다 UpdatePhysicsFilterData(생성과 같은 규칙).
    PhysicsScene* scene = HasWorld() ? GetWorld().GetPhysicsScene() : nullptr;
    const PhysicsAssetShared* asset = GetPhysicsAsset();
    if (scene == nullptr || asset == nullptr || bodies_.IsEmpty()) {
        return;
    }

    auto resolved = TryResolveCollision();
    if (!resolved) {
        return;
    }

    for (usize body = 0; body < bodies_.Size() && body < asset->bodies.Size(); ++body) {
        if (!bodies_[body].IsNull()) {
            scene->SetBodyCollision(
                bodies_[body],
                BodyCollision(resolved.Value(), asset->bodies[body].collisionResponse));
        }
    }
}

BodyMaterial SkeletalMeshComponent::ArticulatedBodyMaterial(const PhysicsAssetBodyShared& body,
                                                            usize index) const noexcept {
    if (const BodyMaterial* own = BodyOverrideMaterial(index)) {
        return *own;
    }

    if (HasOverrideBodyMaterial()) {
        return GetBodyMaterial();
    }

    // body 재질이 없거나 못 썼으면(source null) 슬롯 0이다(UE BodySetup PhysMaterial이 null이면
    // GetPhysicsMaterialBase).
    return body.material.source.IsNull() ? FallbackBodyMaterial() : body.material;
}

void SkeletalMeshComponent::OnBodyMaterialRefreshed() noexcept {
    // UE SetPhysMaterialOverride → body마다 UpdatePhysicalMaterials(생성과 같은 우선순위
    // — 9.9.12절).
    PhysicsScene* scene = HasWorld() ? GetWorld().GetPhysicsScene() : nullptr;
    const PhysicsAssetShared* asset = GetPhysicsAsset();
    if (scene == nullptr || asset == nullptr) {
        return;
    }

    for (usize body = 0;
         body < bodies_.Size() && body < asset->bodies.Size() && body < bodySceneMaterials_.Size();
         ++body) {
        if (!bodies_[body].IsNull()) {
            const BodyMaterial material = ArticulatedBodyMaterial(asset->bodies[body], body);
            scene->SetBodyMaterial(bodies_[body], Handle(), material);
            bodySceneMaterials_[body] = material;
        }
    }
}

void SkeletalMeshComponent::OnBodyContactMaterialRefreshed() noexcept {
    // 슬롯 0을 따르는 body(override 없음·body 재질 없음)만 바뀐다. 접촉 값만 넣는다(UE
    // UMeshComponent::SetMaterial → UpdatePhysicalMaterials — 질량을 다시 계산하지 않는다).
    PhysicsScene* scene = HasWorld() ? GetWorld().GetPhysicsScene() : nullptr;
    const PhysicsAssetShared* asset = GetPhysicsAsset();
    if (scene == nullptr || asset == nullptr) {
        return;
    }

    for (usize body = 0;
         body < bodies_.Size() && body < asset->bodies.Size() && body < bodySceneMaterials_.Size();
         ++body) {
        if (bodies_[body].IsNull()) {
            continue;
        }

        BodyMaterial contact = ArticulatedBodyMaterial(asset->bodies[body], body);
        contact.density = bodySceneMaterials_[body].density;
        contact.raiseMassToPower = bodySceneMaterials_[body].raiseMassToPower;
        if (contact == bodySceneMaterials_[body]) {
            continue;
        }

        scene->SetBodyMaterial(bodies_[body], Handle(), contact);
        bodySceneMaterials_[body] = contact;
    }
}

void SkeletalMeshComponent::WakeAllRigidBodies() noexcept {
    PhysicsScene* scene = HasWorld() ? GetWorld().GetPhysicsScene() : nullptr;
    if (scene == nullptr) {
        return;
    }

    for (const PhysicsBodyHandle body : bodies_) {
        if (!body.IsNull()) {
            scene->SetBodyAwake(body, true);
        }
    }
}

} // namespace rocks
