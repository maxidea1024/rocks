// PhysicsScene의 Jolt 구현(Docs/Design/PhysicsModule 2장·3.1절, 7.1.1절).
#include "JoltPhysicsScene.h"

#include "JoltBodyBuild.h"
#include "JoltConversions.h"

#include "PhysicsLog.h"

#include <Core/Algorithms.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Atomics.h>
#include <Platform/FloatingPointEnvironment.h>

// clang-format off
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Collision/EstimateCollisionResponse.h>
#include <Jolt/Physics/Constraints/SixDOFConstraint.h>
// clang-format on
#include <Platform/Fatal.h>

namespace rocks::physics {

namespace {

// 잠든 body 목록 용량 배수다: 한 step 사이에 칸 하나에서 지운 body와 새 body가 함께 잠들 수 있다.
constexpr usize DeactivationSlotsPerBody = 2;

// 한 step의 collision step 수다(3.1절 — 고정 스텝마다 1).
constexpr int CollisionStepsPerStep = 1;

// Jolt body 잠금 수다(0 = Jolt 기본값).
constexpr JPH::uint BodyMutexCount = 0;

// 도/s → rad/s 배율이다.
constexpr double RadiansPerDegree = math::Pi<double> / 180.0;

// 두 값의 결합이다(UE EFrictionCombineMode — 7.1.15절).
float CombineValues(CombineMode mode, float a, float b) noexcept {
    switch (mode) {
    case CombineMode::Min:
        return a < b ? a : b;
    case CombineMode::Multiply:
        return a * b;
    case CombineMode::Max:
        return a < b ? b : a;
    case CombineMode::Average:
        break;
    }

    return 0.5f * (a + b);
}

// Jolt 결합 함수(상태 없는 함수 포인터 — 장면마다 넣는다)다: 마찰·반발 × 결합 방식.
template <bool Friction, CombineMode Mode>
float CombineBodies(const JPH::Body& a, const JPH::SubShapeID&, const JPH::Body& b,
                    const JPH::SubShapeID&) {
    return Friction ? CombineValues(Mode, a.GetFriction(), b.GetFriction())
                    : CombineValues(Mode, a.GetRestitution(), b.GetRestitution());
}

template <bool Friction>
JPH::ContactConstraintManager::CombineFunction CombineFunctionOf(CombineMode mode) noexcept {
    switch (mode) {
    case CombineMode::Min:
        return &CombineBodies<Friction, CombineMode::Min>;
    case CombineMode::Multiply:
        return &CombineBodies<Friction, CombineMode::Multiply>;
    case CombineMode::Max:
        return &CombineBodies<Friction, CombineMode::Max>;
    case CombineMode::Average:
        break;
    }

    return &CombineBodies<Friction, CombineMode::Average>;
}

// 접촉 listener 용량의 하한, 지난 step 대비 배수, 알림 body 하나당 잡는 수다(7.1.12절).
constexpr usize MinContactNoticeCapacity = 64;
constexpr usize ContactNoticeGrowth = 2;
constexpr usize ContactNoticesPerNotifyBody = 4;

// 세 값 가운데 가장 큰 것이다(math::Max는 실수 전용).
constexpr usize LargestOf(usize a, usize b, usize c) noexcept {
    const usize ab = a > b ? a : b;
    return ab > c ? ab : c;
}

// CCD(LinearCast) body인지다 — 추정 충격량은 CCD로만 닿은 쌍에만 쓰인다(6.4절).
bool UsesLinearCast(const JPH::Body& body) noexcept {
    return !body.IsStatic() && body.GetMotionPropertiesUnchecked()->GetMotionQuality() ==
                                   JPH::EMotionQuality::LinearCast;
}

// Jolt 벡터 둘의 사전식 비교다(-1·0·1).
int CompareVectors(JPH::Vec3Arg a, JPH::Vec3Arg b) noexcept {
    for (int axis = 0; axis < 3; ++axis) {
        if (a[axis] != b[axis]) {
            return a[axis] < b[axis] ? -1 : 1;
        }
    }

    return 0;
}

// probe 참여 표지가 있는 body인지다(그 접촉은 반작용이 없다 — 6.4절). compound 층은 잎 단계에서
// 본다(7.1.24절).
bool IsProbeBody(const JPH::Body& body) noexcept {
    const JPH::ObjectLayer layer = body.GetObjectLayer();
    return !IsCompoundLayer(layer) &&
           (ObjectLayerParticipation(layer) & LayerParticipationProbe) != 0;
}

// object 층 참여 bit의 body 충돌 켬이다(원소 값과 교집합을 낼 때 — 7.1.21절).
CollisionEnabled LayerCollisionEnabled(JPH::ObjectLayer layer) noexcept {
    const uint32 participation = ObjectLayerParticipation(layer);
    const bool query = (participation & LayerParticipationQuery) != 0;
    if ((participation & LayerParticipationPhysics) != 0) {
        return query ? CollisionEnabled::QueryAndPhysics : CollisionEnabled::PhysicsOnly;
    }

    if ((participation & LayerParticipationProbe) != 0) {
        return query ? CollisionEnabled::QueryAndProbe : CollisionEnabled::ProbeOnly;
    }

    return query ? CollisionEnabled::QueryOnly : CollisionEnabled::NoCollision;
}

// 접촉한 하위 형상의 부분 번호다(표지가 없으면 루트 0).
uint32 ContactPart(const JPH::Body& body, const JPH::SubShapeID& subShape) noexcept {
    ElementTag tag;
    return UnpackElementUserData(ElementUserDataAt(*body.GetShape(), subShape), tag) ? tag.part : 0;
}

// 접촉 정렬 순서다(7.1.12절): 칸 번호가 작은 쪽·큰 쪽, 하위 형상 ID 둘, 깊이, 접촉점 좌표, 법선,
// 추정 충격량(값이 모두 같으면 어느 쪽이 먼저여도 결과가 같다).
template <class Notice>
bool ContactNoticeBefore(const Notice& a, const Notice& b) noexcept {
    const uint32 a1 = UserDataIndex(a.userData1);
    const uint32 a2 = UserDataIndex(a.userData2);
    const uint32 b1 = UserDataIndex(b.userData1);
    const uint32 b2 = UserDataIndex(b.userData2);
    const uint32 aLow = a1 < a2 ? a1 : a2;
    const uint32 bLow = b1 < b2 ? b1 : b2;
    if (aLow != bLow) {
        return aLow < bLow;
    }

    const uint32 aHigh = a1 < a2 ? a2 : a1;
    const uint32 bHigh = b1 < b2 ? b2 : b1;
    if (aHigh != bHigh) {
        return aHigh < bHigh;
    }

    // 같은 body 쌍 안에서는 부분 쌍 순이다(결정적 — 묶음의 첫 통지가 hit 컴포넌트를 정한다,
    // 7.1.22절).
    if (a.part1 != b.part1) {
        return a.part1 < b.part1;
    }

    if (a.part2 != b.part2) {
        return a.part2 < b.part2;
    }

    if (a.subShape1.GetValue() != b.subShape1.GetValue()) {
        return a.subShape1.GetValue() < b.subShape1.GetValue();
    }

    if (a.subShape2.GetValue() != b.subShape2.GetValue()) {
        return a.subShape2.GetValue() < b.subShape2.GetValue();
    }

    if (a.depth != b.depth) {
        return a.depth < b.depth;
    }

    for (int axis = 0; axis < 3; ++axis) {
        if (a.point[axis] != b.point[axis]) {
            return a.point[axis] < b.point[axis];
        }
    }

    if (const int normal = CompareVectors(a.normal, b.normal); normal != 0) {
        return normal < 0;
    }

    return CompareVectors(a.estimatedImpulse, b.estimatedImpulse) < 0;
}

// 쿠킹 삼각형만 있는 메시 원소(원천 삼각형 없음)가 슬롯 없이 구워졌으면(쓰는 슬롯이 32개 초과 —
// 7.1.32절 PH7b2b 한계) 모든 삼각형이 부분 재질이다. 슬롯 표가 있으면 조용히 넘기지 않고 알린다.
void WarnCookedTrianglesWithoutSlots(Span<const BodyShapeElement> geometry,
                                     const SharedPtr<const TriangleMaterialTable>& table) noexcept {
    if (!table) {
        return;
    }

    for (const BodyShapeElement& element : geometry) {
        if (element.kind == BodyGeometryKind::TriangleMesh && element.cooked &&
            !element.triangles && element.cooked->materialSlots.IsEmpty()) {
            // 같은 원인이 메시 인스턴스마다 반복되므로 프로세스에서 처음 한 번만 남긴다.
            static uint32 reported = 0;
            if (platform::AtomicExchange(&reported, 1u) == 0) {
                Log::Warning(LogPhysics,
                             "Cooked triangle mesh collision has no per-triangle material slots; "
                             "all of its triangles use the body part material (reported once)");
            }

            return;
        }
    }
}

// 원소 가운데 처음 deformable 원소의 삼각형 원천이다(없으면 null — 9.9.1절 PH9e2b1).
// Dynamic body의 ComplexAsSimple 쓰임이다(운동 규칙 원소 — 7.1.29절 PH6d1b): 없음, 단순 형상이
// 대신 시뮬레이션, 단순 형상이 없어 시뮬레이션 충돌 없음.
enum class ComplexAsSimpleUse : uint8 {
    None,
    SimpleShapes,
    NoSimulatedCollision,
};

ComplexAsSimpleUse ComplexAsSimpleUseOf(Span<const BodyShapeElement> elements) noexcept {
    usize ruled = 0;
    usize dynamicOnly = 0;
    for (const BodyShapeElement& element : elements) {
        ruled += element.motionRule != BodyElementMotionRule::None ? 1 : 0;
        dynamicOnly += element.motionRule == BodyElementMotionRule::DynamicOnly ? 1 : 0;
    }

    if (ruled == 0) {
        return ComplexAsSimpleUse::None;
    }

    return dynamicOnly == 0 ? ComplexAsSimpleUse::NoSimulatedCollision
                            : ComplexAsSimpleUse::SimpleShapes;
}

SharedPtr<TriangleMeshData> FirstDeformableSource(Span<const BodyShapeElement> elements) noexcept {
    for (const BodyShapeElement& element : elements) {
        if (element.deformable && element.triangles) {
            return element.triangles;
        }
    }

    return {};
}

} // namespace

JoltPhysicsScene::JoltPhysicsScene(Allocator& allocator, JoltRuntimeLease&& runtime,
                                   const PhysicsSettings& settings,
                                   WorkerScheduler* scheduler) noexcept
    : runtime_(Move(runtime)), responseSets_(allocator), layerPairs_(responseSets_),
      temp_(settings.tempAllocatorBytes),
      jobs_(scheduler, JPH::cMaxPhysicsJobs, JPH::cMaxPhysicsBarriers), activations_(allocator),
      contacts_(*this, allocator), ignoreKeys_(allocator), ignoreCounts_(allocator),
      apiIgnoreKeys_(allocator), endPhysics_(allocator), deferredKinematics_(allocator),
      takenKinematics_(allocator), slots_(allocator), freeSlots_(allocator),
      createPrepared_(allocator), createScratch_(allocator), constraints_(allocator),
      freeConstraints_(allocator), sharedShapes_(allocator), pendingResults_(allocator),
      kinematicTargets_(allocator), kinematicMoving_(allocator), wakeEventBodies_(allocator),
      wakeEvents_(allocator), transitionData_(allocator), transitionAwake_(allocator),
      pendingImpulses_(allocator), frameForces_(allocator), slept_(allocator), moved_(allocator),
      contactHits_(allocator), takenContactHits_(allocator), contactPairs_(allocator),
      nextContactPairs_(allocator), contactTouches_(allocator), contactChanges_(allocator),
      takenContactChanges_(allocator), contactBegins_(allocator), brokenNotices_(allocator),
      takenBrokenNotices_(allocator),
      minDeltaVelocityForHitEvents_(static_cast<double>(settings.minDeltaVelocityForHitEvents)),
      maxAngularVelocityDegrees_(static_cast<double>(settings.maxAngularVelocity)),
      maxAngularVelocityRadians_(
          static_cast<float>(static_cast<double>(settings.maxAngularVelocity) * RadiansPerDegree)),
      maxLinearVelocityMeters_(static_cast<float>(
          math::CentimetersToMeters(static_cast<double>(settings.maxLinearVelocity)))),
      restitutionThreshold_(static_cast<double>(settings.restitutionThreshold)),
      defaultDegreesOfFreedom_(settings.defaultDegreesOfFreedom), queryHits_(allocator) {
    shapeOptions_.collisionMarginFraction = static_cast<double>(settings.collisionMarginFraction);
    shapeOptions_.collisionMarginMax = static_cast<double>(settings.collisionMarginMax);
    system_.Init(settings.maxBodies, BodyMutexCount, settings.maxBodyPairs,
                 settings.maxContactConstraints, broadPhaseLayers_, objectVsBroadPhase_,
                 layerPairs_);
    system_.SetBodyActivationListener(&activations_);
    system_.SetContactListener(&contacts_);
    system_.SetSimShapeFilter(&simShapeFilter_);
    defaultGravityZ_ = static_cast<double>(settings.defaultGravityZ);
    gravityZ_ = defaultGravityZ_;
    maxPhysicsDeltaTime_ = settings.maxPhysicsDeltaTime;
    system_.SetGravity(ToJoltAcceleration(Vec3d(0.0, 0.0, gravityZ_)));
    // 결합 방식(6.6절·7.1.15절 — Jolt 기본 마찰 기하평균·반발 최대 대신 UE). 반발 문턱은 step dt에
    // 따라 Step이 넣는다.
    system_.SetCombineFriction(CombineFunctionOf<true>(settings.frictionCombineMode));
    system_.SetCombineRestitution(CombineFunctionOf<false>(settings.restitutionCombineMode));
    // 기본 재질(원천 에셋 없음)의 결합 방식이다(접촉 listener 재질 결합 — 7.1.31절 PH7a1).
    defaultFrictionCombine_ = settings.frictionCombineMode;
    defaultRestitutionCombine_ = settings.restitutionCombineMode;
}

JoltPhysicsScene::~JoltPhysicsScene() {
    // Jolt WaitForJobs가 끝난 뒤에도 Task가 job 참조를 놓는 중일 수 있다(6.7절).
    jobs_.WaitForOutstandingTasks();
    // 소유자가 지우지 않은 constraint는 장면과 함께 사라진다(8.3절 — Jolt 구속은 PhysicsSystem이
    // 놓는다).
    usize leftConstraints = 0;
    for (const ConstraintSlot& slot : constraints_) {
        leftConstraints += slot.live ? 1u : 0u;
    }

    if (leftConstraints != 0) {
        Log::Warning(LogPhysics, "Physics scene destroyed with {Count} live constraints ({Code})",
                     leftConstraints, DiagConstraintsLeftAtShutdown);
    }
}

Result<UniquePtr<JoltPhysicsScene>> JoltPhysicsScene::Create(Allocator& allocator,
                                                             const PhysicsSettings& settings,
                                                             WorkerScheduler* scheduler) noexcept {
    if (auto valid = PhysicsSettings::Validate(settings); !valid) {
        return Result<UniquePtr<JoltPhysicsScene>>::Failure(valid.Error());
    }

    auto runtime = JoltRuntimeLease::Acquire();
    if (!runtime) {
        return Result<UniquePtr<JoltPhysicsScene>>::Failure(runtime.Error());
    }

    return UniquePtr<JoltPhysicsScene>::TryMake(allocator, allocator, Move(runtime.Value()),
                                                settings, scheduler);
}

PhysicsSceneStats JoltPhysicsScene::Stats() const noexcept {
    PhysicsSceneStats stats;
    stats.bodies = system_.GetNumBodies();
    stats.activeBodies = system_.GetNumActiveBodies(JPH::EBodyType::RigidBody);
    stats.steps = steps_;
    stats.responseSets = responseSets_.Count();
    stats.sharedShapes = static_cast<uint32>(sharedShapes_.Count());
    return stats;
}

void JoltPhysicsScene::AssertNotStepping() const noexcept {
    ROCKS_ASSERT(!stepping_);
}

const JoltPhysicsScene::BodySlot*
JoltPhysicsScene::FindSlot(PhysicsBodyHandle body) const noexcept {
    if (body.IsNull() || body.index >= slots_.Size()) {
        return nullptr;
    }

    const BodySlot& slot = slots_[body.index];
    return slot.live && slot.generation == body.generation ? &slot : nullptr;
}

JoltPhysicsScene::PreparedBody::~PreparedBody() {
    // 형상 참조를 먼저 놓아야 쓰지 않는 공유 항목이 지워진다(7.1.30절).
    bodyMass.shape = nullptr;
    shape.inner = nullptr;
    ReleaseElementShapes(cache, elementShapes);
}

Result<void> JoltPhysicsScene::PrepareBody(const BodyCreateDesc& desc, PreparedBody& prepared,
                                           CreateWarnings& warnings) noexcept {
    if (!desc.worldTransform.IsValid() || desc.bodyIndex < NoBodyIndex) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const BodyMassValues mass = MassValuesOf(desc.settings);
    if (!AreMassValuesValid(mass)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 재질 값은 Jolt 마찰·반발·밀도·질량에 바로 들어간다(7.1.31절 — 계약 위반은 크게 알린다).
    if (!IsValidBodyMaterial(desc.material)) {
        if (!warnings.material) {
            warnings.material = true;
            Log::Warning(LogPhysics,
                         "Physics body was not created: its physical material values are out of "
                         "range ({Code})",
                         DiagInvalidBodyMaterial);
        }

        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 형상과 칸에 둘 원소 값·부분 표·잎 형상을 먼저 만든다(Jolt body를 만든 뒤 할당이 실패하지
    // 않게). 부분은 루트 자신 하나다(7.1.22절).
    if (auto reserved = prepared.geometry.TryReserve(desc.geometry.Size()); !reserved) {
        return reserved;
    }

    for (const BodyShapeElement& element : desc.geometry) {
        (void)prepared.geometry.TryPushBack(element);
    }

    BodyPart root;
    root.component = desc.component;
    root.actor = desc.actor;
    root.bodyIndex = desc.bodyIndex;
    root.boneName = desc.boneName;
    root.multiBodyOverlap = desc.multiBodyOverlap;
    root.count = desc.geometry.Size();
    root.mass = mass;
    root.collisionEnabled = desc.collision.collisionEnabled;
    root.objectType = desc.collision.objectType;
    root.notifyContacts = desc.settings != nullptr && desc.settings->notifyRigidBodyCollision;
    root.material = desc.material;
    auto triangleMaterials = MakeTriangleMaterials(desc.triangleMaterials);
    if (!triangleMaterials) {
        if (triangleMaterials.Error() == ErrorCode::InvalidArgument && !warnings.triangleMaterial) {
            warnings.triangleMaterial = true;
            Log::Warning(LogPhysics,
                         "Physics body was not created: its triangle physical material values are "
                         "out of range ({Code})",
                         DiagInvalidBodyMaterial);
        }

        return Result<void>::Failure(triangleMaterials.Error());
    }

    root.triangleMaterials = Move(triangleMaterials.Value());
    WarnCookedTrianglesWithoutSlots(desc.geometry, root.triangleMaterials);
    if (auto pushed = prepared.parts.TryPushBack(root); !pushed) {
        return pushed;
    }

    // 처음 만들기다(deformable 원소는 이때만 Warning — 9.9.1절 PH9e2b1). 묶음 안에서 바로 앞
    // deformable desc와 같은 소스면 같은 Warning이므로 조용히 만든다(13.2.2절 — 다른 소스·
    // deformable 아닌 desc는 그대로 알린다).
    const SharedPtr<TriangleMeshData> deformable = FirstDeformableSource(desc.geometry);
    BodyShapeOptions initial = shapeOptions_;
    initial.initialBuild = !deformable || deformable.Get() != warnings.deformableSource;
    auto shape = MakeBodyShape(desc.geometry, prepared.parts.View(), desc.worldTransform.scale,
                               initial, desc.motion, &prepared.elementShapes, &sharedShapes_);
    if (deformable) {
        warnings.deformableSource = deformable.Get();
    }

    if (!shape) {
        return Result<void>::Failure(shape.Error());
    }

    prepared.shape = shape.Value();
    prepared.bodyMass = ComputeBodyMass(prepared.shape.inner, prepared.elementShapes.View(),
                                        prepared.parts.View(), desc.worldTransform.scale);
    prepared.mass = mass;
    prepared.dof = ResolveDofLock(desc.settings, defaultDegreesOfFreedom_);
    auto responseSet = responseSets_.Acquire(desc.collision.responses);
    if (!responseSet) {
        if (responseSet.Error() == ErrorCode::CapacityExceeded && !warnings.responseSet) {
            warnings.responseSet = true;
            Log::Warning(LogPhysics,
                         "Physics scene ran out of collision response sets; the body was not "
                         "created ({Code})",
                         DiagResponseSetCapacity);
        }

        return Result<void>::Failure(responseSet.Error());
    }

    prepared.responseSet = responseSet.Value();
    prepared.hasResponseSet = true;
    return Result<void>::Success();
}

JPH::BodyCreationSettings JoltPhysicsScene::MakeBodyCreationSettings(const BodyCreateDesc& desc,
                                                                     const PreparedBody& prepared,
                                                                     uint32 index) const noexcept {
    JPH::BodyCreationSettings settings(
        prepared.bodyMass.shape, ToJoltPosition(desc.worldTransform.translation),
        ToJoltRotation(desc.worldTransform.rotation), ToJoltMotion(desc.motion),
        ObjectLayerFor(desc.collision, desc.motion, prepared.responseSet));
    // body 값(PH2b 몫 — 7.1.3절). Jolt 기본 감쇠 0.05에 맡기지 않는다. settings가 없으면
    // BodySettings 기본값(중력 켬, 선형 감쇠 DefaultLinearDamping, 각감쇠 0)이다.
    settings.mGravityFactor =
        desc.settings == nullptr || desc.settings->enableGravity ? 1.0f : 0.0f;
    settings.mLinearDamping =
        desc.settings != nullptr ? desc.settings->linearDamping : DefaultLinearDamping;
    settings.mAngularDamping = desc.settings != nullptr ? desc.settings->angularDamping : 0.0f;

    // CCD(6.5절 — UE bUseCCD).
    if (desc.settings != nullptr && desc.settings->continuousCollision) {
        settings.mMotionQuality = JPH::EMotionQuality::LinearCast;
    }

    // 질량·관성은 UE 규칙으로 계산해 넣는다(7.1.15절 — Jolt 형상 기본 계산 대신).
    settings.mOverrideMassProperties = JPH::EOverrideMassProperties::MassAndInertiaProvided;
    settings.mMassPropertiesOverride = prepared.bodyMass.properties;
    // 루트 재질 값이다(접촉 결합은 listener가 부분 재질로 다시 계산한다 — 7.1.31절 PH7a1).
    settings.mFriction = static_cast<float>(desc.material.friction);
    settings.mRestitution = static_cast<float>(desc.material.restitution);
    // 속도 상한·solver·그 밖(6.5절 표).
    settings.mMaxAngularVelocity = maxAngularVelocityRadians_;
    if (desc.settings != nullptr && desc.settings->overrideMaxAngularVelocity) {
        settings.mMaxAngularVelocity = static_cast<float>(
            static_cast<double>(desc.settings->maxAngularVelocity) * RadiansPerDegree);
    }

    settings.mMaxLinearVelocity = maxLinearVelocityMeters_;
    if (desc.settings != nullptr) {
        if (desc.settings->overrideSolverIterations) {
            settings.mNumPositionStepsOverride = desc.settings->positionIterations;
            settings.mNumVelocityStepsOverride = desc.settings->velocityIterations;
        }

        settings.mApplyGyroscopicForce = desc.settings->gyroscopicTorque;
        settings.mEnhancedInternalEdgeRemoval = desc.settings->smoothEdgeCollisions;
    }

    // 자유도 잠금(7.1.16절 — Dynamic만, 모두 잠긴 조합은 잠그지 않는다).
    if (desc.motion == BodyMotion::Dynamic) {
        settings.mAllowedDOFs = prepared.dof.allowed;
    }

    // gyroscopic 힘은 회전 축을 잠그면 끈다(Jolt ApplyGyroscopicForceInternal이 각속도를 축
    // 마스크로 거르지 않아 잠긴 축으로 샌다 — 7.1.16절 한계).
    if (prepared.dof.LocksRotation()) {
        settings.mApplyGyroscopicForce = false;
    }

    settings.mUserData = PackUserData(index, slots_[index].generation);
    // 원소 충돌 켬이 섞이면 manifold reduction을 끈다(원소별 probe — 7.1.21절).
    settings.mUseManifoldReduction = !prepared.shape.mixedCollision;
    return settings;
}

void JoltPhysicsScene::FillCreatedSlot(uint32 index, const BodyCreateDesc& desc,
                                       PreparedBody& prepared, JPH::BodyID created,
                                       JPH::ObjectLayer layer, CreateWarnings& warnings) noexcept {
    BodySlot& slot = slots_[index];
    slot.body = created;
    slot.component = desc.component;
    slot.actor = desc.actor;
    slot.motion = desc.motion;
    slot.live = true;
    slot.responseSet = prepared.responseSet;
    prepared.hasResponseSet = false;
    slot.geometry = Move(prepared.geometry);
    slot.deformableOrigin = FirstDeformableSource(slot.geometry.View());
    slot.elementShapes = Move(prepared.elementShapes);
    slot.parts = Move(prepared.parts);
    slot.parts[0].responseSet = slot.responseSet;
    if (slot.motion == BodyMotion::Dynamic) {
        warnings.cylinder = warnings.cylinder || WarnSimulatedCylinder(slot);
        warnings.triangleMesh = warnings.triangleMesh || WarnSimulatedTriangleMesh(slot);
        bool& complexWarned =
            ComplexAsSimpleUseOf(slot.geometry.View()) == ComplexAsSimpleUse::NoSimulatedCollision
                ? warnings.complexAsSimpleNoCollision
                : warnings.complexAsSimpleShapes;
        complexWarned = complexWarned || WarnComplexAsSimpleDynamic(slot);
    }

    slot.parts[0].layer = layer;
    slot.inner = prepared.shape.inner;
    slot.massShift = prepared.bodyMass.shift;
    slot.scale = desc.worldTransform.scale;
    slot.updateMassOnShapeChange =
        desc.settings == nullptr || desc.settings->updateMassWhenScaleChanges;
    slot.mass = prepared.mass;
    slot.massProperties = prepared.bodyMass.properties;
    slot.dof = prepared.dof;
    slot.dofConstraint = nullptr;
    if (desc.motion == BodyMotion::Dynamic) {
        ApplyDegreesOfFreedom(slot);
    }

    slot.pendingResult = false;
    slot.notifyContacts = desc.settings != nullptr && desc.settings->notifyRigidBodyCollision;
    slot.stepStartStamp = 0;
    if (slot.notifyContacts) {
        ++notifyBodies_;
    }

    // queuedTarget은 그대로 둔다: 지운 body의 항목이 목록에 남았을 수 있고(다음 step이 버린다), 그
    // 표지를 지우면 같은 칸 번호가 목록에 두 번 들어간다.
    slot.hasTarget = false;
    slot.movedLastStep = false;
}

Result<PhysicsBodyHandle> JoltPhysicsScene::CreateBody(const BodyCreateDesc& desc) noexcept {
    PhysicsBodyHandle handle;
    if (auto created =
            CreateBodies(Span<const BodyCreateDesc>(&desc, 1), Span<PhysicsBodyHandle>(&handle, 1));
        !created) {
        return Result<PhysicsBodyHandle>::Failure(created.Error());
    }

    return Result<PhysicsBodyHandle>::Success(handle);
}

Result<void> JoltPhysicsScene::CreateBodies(Span<const BodyCreateDesc> descs,
                                            Span<PhysicsBodyHandle> out) noexcept {
    AssertNotStepping();
    if (out.Size() != descs.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize count = descs.Size();
    if (count == 0) {
        return Result<void>::Success();
    }

    // 1. 준비: desc마다 검사·형상·질량·응답 묶음(칸은 그대로). 모든 desc를 먼저 보므로 값 오류가
    //    용량 오류보다 먼저다(13.2.2절). 끝나면(실패 포함) 마련한 것을 받은 차례의 거꾸로 놓는다 —
    //    응답 묶음 빈 칸(LIFO)·공유 형상 순서가 호출 전과 같게. 칸으로 옮긴 것은 마커가 꺼져 있어
    //    무동작이다(형상은 PreparedBody 소멸).
    Allocator& allocator = slots_.GetAllocator();
    Array<PreparedBody>& prepared = createPrepared_;
    struct PreparedReleaser {
        ResponseSetTable& sets;
        Array<PreparedBody>& bodies;

        ~PreparedReleaser() {
            for (usize index = bodies.Size(); index > 0; --index) {
                PreparedBody& body = bodies[index - 1];
                if (body.hasResponseSet) {
                    sets.Release(body.responseSet);
                    body.hasResponseSet = false;
                }
            }

            while (!bodies.IsEmpty()) {
                (void)bodies.TryPopBack();
            }
        }
    };

    const PreparedReleaser releaser{responseSets_, prepared};
    if (auto reserved = prepared.TryReserve(count); !reserved) {
        return reserved;
    }

    CreateWarnings warnings;
    for (usize index = 0; index < count; ++index) {
        // 용량을 앞에서 잡았다.
        (void)prepared.TryEmplaceBack(allocator, sharedShapes_);
        if (auto ready = PrepareBody(descs[index], prepared[index], warnings); !ready) {
            return ready;
        }
    }

    // 장면 body 용량(Jolt body 상한)과 칸·빈 칸 목록·활성 기록·임시 목록 용량을 모두 먼저 잡는다
    // (넣기 단계가 실패하지 않게).
    if (static_cast<uint64>(system_.GetNumBodies()) + count > system_.GetMaxBodies()) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    const usize oldSlots = slots_.Size();
    const usize reused = freeSlots_.Size() < count ? freeSlots_.Size() : count;
    const usize slotCount = oldSlots + (count - reused);
    CreateScratch& scratch = createScratch_;
    scratch.Clear();
    if (!scratch.indices.TryReserve(count) || !scratch.ids.TryReserve(count) ||
        !scratch.layers.TryReserve(count) || !scratch.awake.TryReserve(count) ||
        !scratch.awakeOrder.TryReserve(count) || !scratch.asleep.TryReserve(count) ||
        !freeSlots_.TryReserve(slotCount) || !slots_.TryReserve(slotCount)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (auto reserved = activations_.Reserve(slotCount * DeactivationSlotsPerBody); !reserved) {
        return reserved;
    }

    // 2. 넣기: 칸을 CreateBody 차례대로 받고(빈 칸은 목록 끝부터) Jolt body를 만든다(아직 넣지
    //    않음). Jolt가 거부하면(앞에서 본 용량이라 오지 않아야 한다 — 시험할 길이 없다) 만든 body와
    //    칸을 받은 차례의 거꾸로 되돌린다(Jolt 빈 ID 목록·장면 빈 칸 목록 순서가 호출 전과 같게).
    JPH::BodyInterface& bodies = system_.GetBodyInterface();
    for (usize index = 0; index < count; ++index) {
        uint32 slotIndex = 0;
        if (!freeSlots_.IsEmpty()) {
            slotIndex = freeSlots_.TryPopBack().Value();
        } else {
            (void)slots_.TryPushBack(BodySlot(allocator));
            slotIndex = static_cast<uint32>(slots_.Size() - 1);
        }

        (void)scratch.indices.TryPushBack(slotIndex);
        const JPH::BodyCreationSettings settings =
            MakeBodyCreationSettings(descs[index], prepared[index], slotIndex);
        JPH::Body* body = bodies.CreateBody(settings);
        if (body == nullptr) {
            for (usize made = scratch.ids.Size(); made > 0; --made) {
                bodies.DestroyBody(scratch.ids[made - 1]);
            }

            for (usize taken = scratch.indices.Size(); taken > 0; --taken) {
                if (scratch.indices[taken - 1] >= oldSlots) {
                    (void)slots_.TryPopBack();
                } else {
                    (void)freeSlots_.TryPushBack(scratch.indices[taken - 1]);
                }
            }

            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        const JPH::BodyID id = body->GetID();
        (void)scratch.ids.TryPushBack(id);
        (void)scratch.layers.TryPushBack(settings.mObjectLayer);
        const BodyCreateDesc& desc = descs[index];
        if (desc.motion == BodyMotion::Dynamic && desc.startAwake) {
            (void)scratch.awake.TryPushBack(id);
            (void)scratch.awakeOrder.TryPushBack(id);
        } else {
            (void)scratch.asleep.TryPushBack(id);
        }
    }

    // broadphase에 묶어 넣는다. AddBodiesPrepare가 배열 순서를 바꾸므로 깨움 방식별 목록을 넘기고,
    // 깨우기는 넣은 뒤 desc 차례 사본으로 따로 한다(Finalize의 깨우기는 섞인 차례라 활성 목록
    // 순서가 차례 CreateBody와 달라진다). 생성의 활성은 깨움 이벤트가 아니다(UE 생성 상태 —
    // 7.1.19절).
    activations_.SetRecordTransitions(false);
    if (!scratch.awake.IsEmpty()) {
        const int awakeCount = static_cast<int>(scratch.awake.Size());
        const JPH::BodyInterface::AddState state =
            bodies.AddBodiesPrepare(scratch.awake.Data(), awakeCount);
        bodies.AddBodiesFinalize(scratch.awake.Data(), awakeCount, state,
                                 JPH::EActivation::DontActivate);
        bodies.ActivateBodies(scratch.awakeOrder.Data(), awakeCount);
    }

    if (!scratch.asleep.IsEmpty()) {
        const int asleepCount = static_cast<int>(scratch.asleep.Size());
        const JPH::BodyInterface::AddState state =
            bodies.AddBodiesPrepare(scratch.asleep.Data(), asleepCount);
        bodies.AddBodiesFinalize(scratch.asleep.Data(), asleepCount, state,
                                 JPH::EActivation::DontActivate);
    }

    activations_.SetRecordTransitions(true);
    for (usize index = 0; index < count; ++index) {
        const uint32 slotIndex = scratch.indices[index];
        FillCreatedSlot(slotIndex, descs[index], prepared[index], scratch.ids[index],
                        scratch.layers[index], warnings);
        out[index] = PhysicsBodyHandle{slotIndex, slots_[slotIndex].generation};
    }

    return Result<void>::Success();
}

Result<void> JoltPhysicsScene::SetBodyIndex(PhysicsBodyHandle body, int32 index) noexcept {
    AssertNotStepping();
    if (FindSlot(body) == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    // 루트 부분만 바꾼다(weld 부분은 늘 NoBodyIndex — 9.4절).
    BodyPart& root = slots_[body.index].parts[0];
    if (root.bodyIndex == NoBodyIndex || index < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    root.bodyIndex = index;
    return Result<void>::Success();
}

Result<int32> JoltPhysicsScene::BodyIndex(PhysicsBodyHandle body) const noexcept {
    const BodySlot* slot = FindSlot(body);
    if (slot == nullptr) {
        return Result<int32>::Failure(ErrorCode::StaleHandle);
    }

    return Result<int32>::Success(slot->parts[0].bodyIndex);
}

void JoltPhysicsScene::DestroyBody(PhysicsBodyHandle body) noexcept {
    AssertNotStepping();
    if (FindSlot(body) == nullptr) {
        return;
    }

    BodySlot& slot = slots_[body.index];
    // 구속을 body보다 먼저 뗀다(구속이 body를 가리킨다).
    DetachDofConstraint(slot);
    DetachBodyConstraints(body.index);
    JPH::BodyInterface& bodies = system_.GetBodyInterface();
    // 삭제의 비활성은 잠듦 이벤트가 아니다(세대 검사로 버려질 기록이 용량을 쓰지 않게 끈다).
    activations_.SetRecordTransitions(false);
    bodies.RemoveBody(slot.body);
    activations_.SetRecordTransitions(true);
    bodies.DestroyBody(slot.body);
    responseSets_.Release(slot.responseSet);
    slot.responseSet = 0;
    // weld 부분의 응답 묶음을 놓는다(루트 부분은 칸 것 — 7.1.24절).
    for (usize part = 1; part < slot.parts.Size(); ++part) {
        responseSets_.Release(slot.parts[part].responseSet);
    }

    slot.body = JPH::BodyID();
    slot.component = {};
    slot.actor = {};
    slot.live = false;
    // 끈 body도 지운다(RemoveBody는 broadphase 밖 body에 무동작 — 9.9.5절).
    slot.physicsDisabled = false;
    slot.pendingResult = false;
    if (slot.notifyContacts) {
        --notifyBodies_;
    }

    slot.notifyContacts = false;
    slot.inner = nullptr;
    // body·묶음 형상을 놓은 뒤라 쓰는 body가 없는 공유 항목이 지워진다(7.1.30절).
    ReleaseElementShapes(&sharedShapes_, slot.elementShapes);
    slot.geometry.Clear();
    slot.deformableOrigin = {};
    slot.parts.Clear();
    slot.hasTarget = false;
    slot.movedLastStep = false;
    slot.wakeEvent = WakeTransition::None;
    slot.queuedWakeEvent = false;
    DropPendingImpulse(slot);
    // 세대 0은 "없음"이라 건너뛴다.
    slot.generation = slot.generation + 1 == 0 ? 1 : slot.generation + 1;
    // CreateBody가 칸 수만큼 미리 잡았으므로 실패하지 않는다.
    (void)freeSlots_.TryPushBack(body.index);
}

void JoltPhysicsScene::SetBodyTransform(PhysicsBodyHandle body, const Transform& worldTransform,
                                        TeleportMode mode) noexcept {
    AssertNotStepping();
    if (FindSlot(body) == nullptr || !worldTransform.IsValid()) {
        return;
    }

    BodySlot& slot = slots_[body.index];
    // scale이 바뀌면 형상부터 바꾼다(UE UpdateBodyScale — 7.1.5절, 비교는 UE Scale3D.Equals처럼
    // 성분마다 KindaSmallNumber 허용 오차). 실패(할당·Jolt 형상)하면 이전 형상을 두고 알린다.
    const Vec3d scaleChange = worldTransform.scale - slot.scale;
    const double tolerance = math::KindaSmallNumber<double>;
    if (math::Abs(scaleChange.x) > tolerance || math::Abs(scaleChange.y) > tolerance ||
        math::Abs(scaleChange.z) > tolerance) {
        const Span<const BodyShapeElement> rootGeometry(slot.geometry.Data(), slot.parts[0].count);
        if (auto replaced =
                ReplaceShape(slot, rootGeometry, worldTransform.scale, TriangleMeshReport::Quiet);
            !replaced) {
            Log::Warning(LogPhysics,
                         "Physics body #{Slot} kept its previous shape; rebuilding it for the new "
                         "scale failed: {Error} ({Code})",
                         body.index, ErrorCodeName(replaced.Error()), DiagBodyShapeRebuildFailed);
        }
    }

    JPH::BodyInterface& bodies = system_.GetBodyInterface();
    const JPH::RVec3 position = ToJoltPosition(worldTransform.translation);
    const JPH::Quat rotation = ToJoltRotation(worldTransform.rotation);
    if (slot.motion == BodyMotion::Kinematic) {
        // 그 자리에서 옮긴다(질의가 바로 본다). step하는 장면의 물리적 이동은 시작 자세를 기록해
        // 다음 step이 MoveKinematic으로 속도를 준다(3.3절). teleport·step 없는 장면·물리 끈 body는
        // 속도 0(끈 body는 질의·step에 안 나와 순간이동과 같다 — 9.9.5절).
        if (simulates_ && mode == TeleportMode::None && !slot.physicsDisabled) {
            if (!slot.hasTarget) {
                // 목록에 한 번만 넣고, 다음 step에 움직임 목록에 옮길 용량도 함께 잡는다. 용량을
                // 잡지 못하면 넣은 항목을 뺀다(목록과 표지가 어긋나지 않게).
                bool queued = slot.queuedTarget;
                if (!queued && kinematicTargets_.TryPushBack(body.index)) {
                    queued =
                        static_cast<bool>(kinematicMoving_.TryReserve(kinematicTargets_.Size()));
                    if (!queued) {
                        (void)kinematicTargets_.TryPopBack();
                    }
                }

                if (!queued) {
                    // 목표를 기록하지 못하면 teleport로 둔다(속도 없이 도착 — 할당 실패 한정).
                    bodies.SetPositionAndRotation(slot.body, position, rotation,
                                                  JPH::EActivation::DontActivate);
                    bodies.SetLinearAndAngularVelocity(slot.body, JPH::Vec3::sZero(),
                                                       JPH::Vec3::sZero());
                    return;
                }

                slot.queuedTarget = true;
                slot.startPosition = bodies.GetPosition(slot.body);
                slot.startRotation = bodies.GetRotation(slot.body);
                slot.hasTarget = true;
            }

            slot.targetPosition = position;
            slot.targetRotation = rotation;
            // 고정 스텝 루프 안(Fixed hook)에서 준 목표는 그 스텝에 닿고, 루프 밖 목표는 남은
            // 스텝에 나눈다(3.3절 PMD34). 마지막에 준 쪽을 따른다.
            slot.targetSplits = !inFixedStepLoop_;
            bodies.SetPositionAndRotation(slot.body, position, rotation,
                                          JPH::EActivation::DontActivate);
            return;
        }

        slot.hasTarget = false;
        bodies.SetPositionAndRotation(slot.body, position, rotation,
                                      JPH::EActivation::DontActivate);
        bodies.SetLinearAndAngularVelocity(slot.body, JPH::Vec3::sZero(), JPH::Vec3::sZero());
        return;
    }

    // Static·Dynamic은 즉시 옮긴다(Dynamic 속도 유지 — 3.3절). 잠든 Dynamic은 깨운다(UE
    // SetGlobalPose가 잠든 입자를 깨운다 — ChaosEngineInterface.cpp:2559, Jolt는 Static이면
    // 무시한다).
    bodies.SetPositionAndRotation(slot.body, position, rotation, JPH::EActivation::Activate);
    // 자유도 구속은 옮긴 자세를 새 기준으로 다시 붙인다(PMD19 — teleport한 값을 유지한다, 축 bit
    // 잠금과 같다).
    if (slot.dofConstraint != nullptr) {
        DetachDofConstraint(slot);
        ApplyDegreesOfFreedom(slot);
    }
}

void JoltPhysicsScene::SetBodyMotion(PhysicsBodyHandle body, BodyMotion motion,
                                     bool wake) noexcept {
    AssertNotStepping();
    if (FindSlot(body) == nullptr) {
        return;
    }

    BodySlot& slot = slots_[body.index];
    // Static이 끼는 전환은 Mobility 변경이라 body를 다시 만든다(2.5절 — Jolt Static body는 운동
    // 속성이 없다).
    if (slot.motion == motion || slot.motion == BodyMotion::Static ||
        motion == BodyMotion::Static) {
        return;
    }

    // 앞선 전이를 옛 운동 종류로 옮긴다(Kinematic이 되면 깨움·잠듦 이벤트가 없다 — 7.1.19절).
    CollectWakeTransitions();
    // 대기 Kinematic 목표·정지 표지는 Kinematic에만 뜻이 있다(목록에 남은 칸은 다음 step이
    // 건너뛴다). 결과 목록 표지는 둔다: Dynamic이던 step의 자세가 아직 컴포넌트에 가지 않았을 수
    // 있다.
    slot.hasTarget = false;
    slot.movedLastStep = false;
    slot.motion = motion;
    JPH::BodyInterface& bodies = system_.GetBodyInterface();
    if (motion == BodyMotion::Kinematic) {
        // UE SetIsKinematic은 Kinematic 전환 때 속도를 0으로
        // 둔다(ChaosEngineInterface.cpp:536-541). Jolt Kinematic은 남은 속도로 계속 움직이므로
        // 반드시 지운다.
        bodies.SetMotionType(slot.body, JPH::EMotionType::Kinematic,
                             JPH::EActivation::DontActivate);
        bodies.SetLinearAndAngularVelocity(slot.body, JPH::Vec3::sZero(), JPH::Vec3::sZero());
        // 대기 충격량·프레임 힘을 버린다(Chaos Kinematic은 impulse velocity·힘을 적분하지 않는다 —
        // 7.1.17절). Jolt 누적 힘은 SetMotionType(Kinematic)이 지운다(Body.cpp:62-65). 쌓인 깨움·
        // 잠듦 이벤트도 버린다(Kinematic은 이벤트가 없다 — 7.1.19절).
        DropPendingImpulse(slot);
        slot.wakeEvent = WakeTransition::None;
        // ComplexAsSimple 메시는 다시 메시가 단순 역할이다(7.1.29절 PH6d1b).
        ApplyMotionRoles(slot);

        // Kinematic은 자유도를 막지 않는다(7.1.16절 — Jolt 허용 자유도는 MoveKinematic 속도도
        // 막는다).
        ApplyDegreesOfFreedom(slot);
        return;
    }

    // ComplexAsSimple 메시는 단순 형상이 시뮬레이션한다(7.1.29절 PH6d1b — 깨우기 전에 바꿔 질량도
    // 새 형상 값이다).
    ApplyMotionRoles(slot);
    // 전환의 깨움은 이벤트가 아니고 쌓인 이벤트를 지운다(UE SetInstanceSimulatePhysics →
    // WakeInstance — 7.1.19절).
    (void)WarnSimulatedCylinder(slot);
    (void)WarnSimulatedTriangleMesh(slot);
    (void)WarnComplexAsSimpleDynamic(slot);
    WithoutWakeEvents(slot, wake, [&]() noexcept {
        bodies.SetMotionType(slot.body, JPH::EMotionType::Dynamic,
                             wake ? JPH::EActivation::Activate : JPH::EActivation::DontActivate);
    });
    ApplyDegreesOfFreedom(slot);
}

bool JoltPhysicsScene::WarnComplexAsSimpleDynamic(const BodySlot& slot) const noexcept {
    const ComplexAsSimpleUse use = ComplexAsSimpleUseOf(slot.geometry.View());
    if (use == ComplexAsSimpleUse::None) {
        return false;
    }

    const auto index = static_cast<uint64>(&slot - slots_.Data());
    if (use == ComplexAsSimpleUse::NoSimulatedCollision) {
        Log::Warning(LogPhysics,
                     "Physics body #{Slot} simulates with ComplexAsSimple collision but has no "
                     "simple shapes; its triangle mesh does not simulate, so the body has no "
                     "simulated collision",
                     index);
        return true;
    }

    Log::Warning(LogPhysics,
                 "Physics body #{Slot} simulates with ComplexAsSimple collision; its simple shapes "
                 "simulate instead of the triangle mesh",
                 index);
    return true;
}

void JoltPhysicsScene::ApplyMotionRoles(BodySlot& slot) noexcept {
    bool ruled = false;
    for (const BodyShapeElement& element : slot.geometry) {
        ruled = ruled || element.motionRule != BodyElementMotionRule::None;
    }

    if (!ruled) {
        return;
    }

    // weld 부분도 루트 운동으로 다시 만든다(같은 body다).
    Array<BodyShapeElement> values(slots_.GetAllocator());
    Array<BodyPart> parts(slots_.GetAllocator());
    Result<void> applied = CopyParts(slot, IndexNone, nullptr, values, parts);
    if (applied) {
        applied = ApplyShape(slot, Move(values), Move(parts), slot.scale, ShapeChange::Motion);
    }

    if (!applied) {
        Log::Warning(LogPhysics,
                     "Physics body #{Slot} kept its previous shape; rebuilding it for the new "
                     "motion failed: {Error} ({Code})",
                     static_cast<uint64>(&slot - slots_.Data()), ErrorCodeName(applied.Error()),
                     DiagBodyShapeRebuildFailed);
    }
}

bool JoltPhysicsScene::WarnSimulatedCylinder(const BodySlot& slot) const noexcept {
    // 원기둥은 Jolt에서 가장 불안정한 형상이다(CylinderShape 4.3절 — 캡슐·convex를 권한다).
    // 시뮬레이션에 드는 원기둥만 본다(부분 충돌 켬과 원소 값의 교집합에 Physics — 질의·trigger
    // 원기둥은 아님).
    for (const BodyPart& part : slot.parts) {
        for (usize index = part.first; index < part.first + part.count; ++index) {
            const BodyShapeElement& element = slot.geometry[index];
            const CollisionEnabled effective =
                CollisionEnabledIntersection(part.collisionEnabled, element.collisionEnabled);
            if (element.kind == BodyGeometryKind::Cylinder &&
                CollisionEnabledHasPhysics(effective)) {
                Log::Warning(LogPhysics,
                             "Physics body #{Slot} simulates a cylinder element; cylinders are the "
                             "least stable simulated shape, prefer a capsule or convex hull",
                             static_cast<uint64>(&slot - slots_.Data()));
                return true;
            }
        }
    }

    return false;
}

bool JoltPhysicsScene::WarnSimulatedTriangleMesh(const BodySlot& slot) const noexcept {
    for (const ElementShape& element : slot.elementShapes) {
        if (element.kind == BodyGeometryKind::TriangleMesh && element.simpleQuery) {
            Log::Warning(LogPhysics,
                         "Physics body #{Slot} simulates a triangle mesh element; triangle meshes "
                         "are meant for static or kinematic bodies and do not collide with other "
                         "triangle meshes",
                         static_cast<uint64>(&slot - slots_.Data()));
            return true;
        }
    }

    return false;
}

void JoltPhysicsScene::ApplyDegreesOfFreedom(BodySlot& slot) noexcept {
    const bool dynamic = slot.motion == BodyMotion::Dynamic;
    {
        JPH::BodyLockWrite lock(system_.GetBodyLockInterface(), slot.body);
        if (!lock.Succeeded() || lock.GetBody().IsStatic()) {
            return;
        }

        // 허용 자유도는 질량 속성과 함께 넣고(Jolt가 잠긴 축의 역질량·역관성을 0으로 둔다), 남은
        // 속도를 새 마스크로 거른다(SetMassProperties는 속도를 거르지 않는다 — Body.cpp:424의
        // 순서).
        JPH::MotionProperties* motion = lock.GetBody().GetMotionProperties();
        motion->SetMassProperties(dynamic ? slot.dof.allowed : JPH::EAllowedDOFs::All,
                                  slot.massProperties);
        motion->SetLinearVelocityClamped(motion->GetLinearVelocity());
        motion->SetAngularVelocityClamped(motion->GetAngularVelocity());
    }

    if (!dynamic || !slot.dof.constraint) {
        DetachDofConstraint(slot);
        return;
    }

    if (slot.dofConstraint != nullptr) {
        return;
    }

    // body 대 월드 6자유도 구속(월드 공간, 위치 = 지금 body 원점 — UE CreateDOFLock의 Pos2, X축 =
    // 법선). 기준은 붙이는 때의 자세다(만들 때·Dynamic 전환·teleport·형상 변경 — PMD19).
    JPH::SixDOFConstraintSettings constraint;
    constraint.mSpace = JPH::EConstraintSpace::WorldSpace;
    const JPH::Vec3 normal =
        slot.dof.lockAll ? JPH::Vec3::sAxisX() : ToJoltNormal(slot.dof.constraintNormal);
    constraint.mAxisX1 = normal;
    constraint.mAxisX2 = normal;
    constraint.mAxisY1 = normal.GetNormalizedPerpendicular();
    constraint.mAxisY2 = constraint.mAxisY1;
    if (slot.dof.lockAll) {
        for (int axis = 0; axis < static_cast<int>(JPH::SixDOFConstraintSettings::EAxis::Num);
             ++axis) {
            constraint.MakeFixedAxis(static_cast<JPH::SixDOFConstraintSettings::EAxis>(axis));
        }
    } else {
        if (slot.dof.lockNormalTranslation) {
            constraint.MakeFixedAxis(JPH::SixDOFConstraintSettings::EAxis::TranslationX);
        }

        if (slot.dof.lockPlaneRotation) {
            constraint.MakeFixedAxis(JPH::SixDOFConstraintSettings::EAxis::RotationY);
            constraint.MakeFixedAxis(JPH::SixDOFConstraintSettings::EAxis::RotationZ);
        }
    }

    {
        JPH::BodyLockWrite lock(system_.GetBodyLockInterface(), slot.body);
        if (!lock.Succeeded()) {
            return;
        }

        constraint.mPosition1 = lock.GetBody().GetPosition();
        constraint.mPosition2 = constraint.mPosition1;
        slot.dofConstraint = constraint.Create(JPH::Body::sFixedToWorld, lock.GetBody());
    }

    system_.AddConstraint(slot.dofConstraint.GetPtr());
}

void JoltPhysicsScene::DetachDofConstraint(BodySlot& slot) noexcept {
    if (slot.dofConstraint == nullptr) {
        return;
    }

    system_.RemoveConstraint(slot.dofConstraint.GetPtr());
    slot.dofConstraint = nullptr;
}

void JoltPhysicsScene::SetBodyCollision(PhysicsBodyHandle body,
                                        const ResolvedCollision& collision) noexcept {
    AssertNotStepping();
    if (FindSlot(body) == nullptr) {
        return;
    }

    BodySlot& slot = slots_[body.index];
    // 새 묶음을 먼저 얻고 층을 바꾼 뒤 옛 묶음을 놓는다(같은 묶음이면 같은 칸 — 7.1.6절). 새 묶음을
    // 얻지 못하면 옛 묶음 색인을 둔 채 나머지 bit(object type·참여 표지)만 바꾼다.
    uint32 responseSet = slot.responseSet;
    auto acquired = responseSets_.Acquire(collision.responses);
    if (acquired) {
        responseSet = acquired.Value();
    } else if (acquired.Error() == ErrorCode::CapacityExceeded) {
        Log::Warning(
            LogPhysics,
            "Physics scene ran out of collision response sets; the body keeps its previous "
            "responses ({Code})",
            DiagResponseSetCapacity);
    } else {
        Log::Warning(LogPhysics,
                     "Physics body collision responses were not updated: {Error}; the body keeps "
                     "its previous responses",
                     ErrorCodeName(acquired.Error()));
    }

    // broadphase 층이 바뀌면 Jolt가 body를 옮긴다. UE는 충돌 필터가 바뀌면 body를 늘 깨운다
    // (BodyInstance.cpp:1125-1126 — Static은 깨울 것이 없다). 루트 부분 값을 바꾸고 부분 층·body
    // 층(weld면 compound)을 다시 만든다(7.1.24절).
    const uint32 previousSet = slot.responseSet;
    slot.responseSet = responseSet;
    slot.parts[0].responseSet = responseSet;
    slot.parts[0].collisionEnabled = collision.collisionEnabled;
    slot.parts[0].objectType = collision.objectType;
    RefreshPartLayers(slot);
    JPH::BodyInterface& bodies = system_.GetBodyInterface();
    // 깨움 이벤트는 없고 쌓인 이벤트를 지운다(UE WakeUp_AssumesLocked — 7.1.19절). 물리 끈 body는
    // broadphase 밖이라 깨우지 않는다(9.9.5절).
    if (slot.motion != BodyMotion::Static && !slot.physicsDisabled) {
        WithoutWakeEvents(slot, true, [&]() noexcept { bodies.ActivateBody(slot.body); });
    }

    if (acquired) {
        responseSets_.Release(previousSet);
    }
}

Result<void> JoltPhysicsScene::SetBodyGeometry(PhysicsBodyHandle body,
                                               Span<const BodyShapeElement> geometry) noexcept {
    AssertNotStepping();
    if (FindSlot(body) == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    BodySlot& slot = slots_[body.index];
    // 새 deformable 원천(칸에 없고 처음 원천도 아닌 삼각형 원천)이면 처음 만들기처럼 진단을
    // 남긴다(9.9.1절 PH9e2b1 — 버린 삼각형을 조용히 넘기지 않는다). 같은 원천을 다시 넣으면
    // 조용하다(정점을 바꾼 뒤에도 — 칸 원소는 장면이 만든 사본이다).
    TriangleMeshReport report = TriangleMeshReport::Quiet;
    for (const BodyShapeElement& element : geometry) {
        if (!element.deformable || !element.triangles) {
            continue;
        }

        bool known = element.triangles.Get() == slot.deformableOrigin.Get();
        for (const BodyShapeElement& current : slot.geometry) {
            known = known || current.triangles.Get() == element.triangles.Get();
        }

        if (!known) {
            report = TriangleMeshReport::Warn;
            break;
        }
    }

    auto replaced = ReplaceShape(slot, geometry, slot.scale, report);
    if (replaced) {
        slot.deformableOrigin = FirstDeformableSource(geometry);
    }

    return replaced;
}

Result<void> JoltPhysicsScene::ReplaceDeformableVertices(PhysicsBodyHandle body,
                                                         Span<const Vec3d> vertices) noexcept {
    AssertNotStepping();
    if (FindSlot(body) == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    BodySlot& slot = slots_[body.index];
    // 부분 하나이고 deformable 삼각형 메시가 정확히 하나인 body만 받는다(9.9.1절 PH9e2b1,
    // DynamicMesh 2.3절).
    if (slot.parts.Size() != 1) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    usize target = IndexNone;
    for (usize index = 0; index < slot.geometry.Size(); ++index) {
        if (!slot.geometry[index].deformable) {
            continue;
        }

        if (target != IndexNone) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        target = index;
    }

    if (target == IndexNone) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const BodyShapeElement& current = slot.geometry[target];
    if (current.kind != BodyGeometryKind::TriangleMesh || !current.triangles ||
        current.triangles->vertices.Size() != vertices.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const Vec3d& point : vertices) {
        if (!math::IsFinite(point.x) || !math::IsFinite(point.y) || !math::IsFinite(point.z)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    // 삼각형 집합(index·슬롯)은 그대로 두고 정점만 바꾼 새 원천이다(장면 원소 값 — 호출자 원천은
    // 그대로다).
    Allocator& allocator = slots_.GetAllocator();
    auto mesh = SharedPtr<TriangleMeshData>::TryMake(allocator, allocator);
    if (!mesh) {
        return Result<void>::Failure(mesh.Error());
    }

    TriangleMeshData& data = *mesh.Value();
    if (auto copied = data.vertices.TryAppend(vertices); !copied) {
        return copied;
    }

    if (auto copied = data.indices.TryAppend(current.triangles->indices.View()); !copied) {
        return copied;
    }

    if (auto copied = data.materialSlots.TryAppend(current.triangles->materialSlots.View());
        !copied) {
        return copied;
    }

    Array<BodyShapeElement> values(allocator);
    Array<BodyPart> parts(allocator);
    if (auto copied = CopyParts(slot, IndexNone, nullptr, values, parts); !copied) {
        return copied;
    }

    values[target].triangles = Move(mesh.Value());
    // 앞 정점으로 만든 형상이다.
    values[target].prepared.Reset();
    return ApplyShape(slot, Move(values), Move(parts), slot.scale, ShapeChange::Deform);
}

Result<void> JoltPhysicsScene::ReplaceHeightfield(PhysicsBodyHandle body, ObjectHandle part,
                                                  usize elementIndex,
                                                  SharedPtr<HeightfieldData> data) noexcept {
    AssertNotStepping();
    if (FindSlot(body) == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    // Release는 실행 중 heightfield를 만들지 않는다(12.5절 — 쿠킹 형상만 쓴다).
    if constexpr (!RuntimeShapeBuilding) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    BodySlot& slot = slots_[body.index];
    const usize partIndex = QueryPartIndex(slot, part);
    if (partIndex == IndexNone) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    const BodyPart& owner = slot.parts[partIndex];
    if (elementIndex >= owner.count) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize index = owner.first + elementIndex;
    const BodyShapeElement& current = slot.geometry[index];
    if (current.kind != BodyGeometryKind::Heightfield || !current.heightfield) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // Jolt 형상을 제자리에서 고치지 않고 다시 만든다(12.4절 — compound 자식 경계가 낡고, 제자리
    // 수정은 질의와 경합한다). data 검사와 Warning은 처음 만들 때와 같은 곳(MakeHeightfield)이
    // 한다.
    Array<BodyShapeElement> values(slots_.GetAllocator());
    Array<BodyPart> parts(slots_.GetAllocator());
    if (auto copied = CopyParts(slot, IndexNone, nullptr, values, parts); !copied) {
        return copied;
    }

    // 쿠킹 형상은 옛 표본이라 뗀다(새 원천으로 만든다).
    values[index].heightfield = Move(data);
    values[index].cooked = {};
    return ApplyShape(slot, Move(values), Move(parts), slot.scale, ShapeChange::Deform);
}

Result<void> JoltPhysicsScene::CopyParts(const BodySlot& slot, usize skip,
                                         const Span<const BodyShapeElement>* replaceRoot,
                                         Array<BodyShapeElement>& values,
                                         Array<BodyPart>& parts) const noexcept {
    usize total = 0;
    for (usize index = 0; index < slot.parts.Size(); ++index) {
        if (index != skip) {
            total += index == 0 && replaceRoot != nullptr ? replaceRoot->Size()
                                                          : slot.parts[index].count;
        }
    }

    if (auto reserved = values.TryEnsureCapacity(values.Size() + total); !reserved) {
        return reserved;
    }

    if (auto reserved = parts.TryEnsureCapacity(parts.Size() + slot.parts.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < slot.parts.Size(); ++index) {
        if (index == skip) {
            continue;
        }

        BodyPart part = slot.parts[index];
        const Span<const BodyShapeElement> source =
            index == 0 && replaceRoot != nullptr
                ? *replaceRoot
                : Span<const BodyShapeElement>(slot.geometry.Data() + part.first, part.count);
        part.first = values.Size();
        part.count = source.Size();
        for (const BodyShapeElement& element : source) {
            (void)values.TryPushBack(element);
        }

        (void)parts.TryPushBack(part);
    }

    return Result<void>::Success();
}

Result<void> JoltPhysicsScene::ReplaceShape(BodySlot& slot, Span<const BodyShapeElement> geometry,
                                            const Vec3d& scale,
                                            TriangleMeshReport deformableReport) noexcept {
    // 새 값을 다 만든 뒤 바꾼다(실패하면 이전 형상·값을 둔다). geometry가 slot.geometry 자신일 수
    // 있어 사본을 먼저 만든다. weld 부분은 그대로 잇는다.
    Array<BodyShapeElement> values(slots_.GetAllocator());
    Array<BodyPart> parts(slots_.GetAllocator());
    if (auto copied = CopyParts(slot, IndexNone, &geometry, values, parts); !copied) {
        return copied;
    }

    return ApplyShape(slot, Move(values), Move(parts), scale, ShapeChange::Resize,
                      deformableReport);
}

Result<void> JoltPhysicsScene::ApplyShape(BodySlot& slot, Array<BodyShapeElement>&& values,
                                          Array<BodyPart>&& parts, const Vec3d& scale,
                                          ShapeChange change,
                                          TriangleMeshReport deformableReport) noexcept {
    Array<ElementShape> elementShapes(slots_.GetAllocator());
    // 실패하면 새로 나눈 형상 항목을 놓는다(형상을 쥔 지역 값보다 나중에 소멸 — 7.1.30절).
    const ElementShapeReleaser releaser(sharedShapes_, elementShapes);
    parts[0].mass = slot.mass;
    BodyShapeOptions options = shapeOptions_;
    options.initialBuild = deformableReport == TriangleMeshReport::Warn;
    auto shape = MakeBodyShape(values.View(), parts.View(), scale, options, slot.motion,
                               &elementShapes, &sharedShapes_);
    if (!shape) {
        return Result<void>::Failure(shape.Error());
    }

    const BodyMass bodyMass =
        ComputeBodyMass(shape.Value().inner, elementShapes.View(), parts.View(), scale);
    // 정점 교체는 질량 중심을 옮기지 않는다(아래 Deform 갈래가 constraint frame을 다시 맞추지 않는
    // 근거 — 삼각형 메시는 질량이 0이고 나머지 원소는 그대로다).
    ROCKS_ASSERT(change != ShapeChange::Deform || bodyMass.shift == slot.massShift);
    JPH::BodyInterface& bodies = system_.GetBodyInterface();
    if (change == ShapeChange::Resize) {
        // UE UpdateBodyScale: 형상을 바꾸고 깨운다(BodyInstance.cpp:2545-2575). Jolt는 Static을
        // 깨우지 않는다. 형상 변경의 깨움은 이벤트가 아니고 쌓인 이벤트를 지운다(UE UpdateBodyScale
        // → WakeUp_AssumesLocked — 7.1.19절).
        WithoutWakeEvents(slot, true, [&]() noexcept {
            bodies.SetShape(slot.body, bodyMass.shape.GetPtr(), false, JPH::EActivation::Activate);
        });
    } else {
        // UE Weld·UnWeld는 깨우지 않는다(형상 교체와 PostShapeChange뿐 — 7.1.22절). 운동 규칙
        // 원소의 교체도 운동 전환의 일부라 깨움은 전환이 정한다(7.1.29절 PH6d1b). 재질 교체도
        // 깨우지 않는다(7.1.31절). 정점 교체는 UE UpdateTriMeshVertices처럼 깨우지 않는다(9.9.1절
        // PH9e2b1).
        bodies.SetShape(slot.body, bodyMass.shape.GetPtr(), false, JPH::EActivation::DontActivate);
    }

    // 질량은 Jolt 기본 계산 대신 UE 규칙으로 넣는다(7.1.15절): 크기 변경은
    // updateMassWhenScaleChanges일 때, weld·unweld와 운동 규칙 교체는 늘(UE PostShapeChange →
    // UpdateMassProperties — 시뮬레이션할 형상이 바뀌었다). 정점 교체는 다시 계산하지 않는다(UE
    // UpdateTriMeshVertices — 9.9.1절 PH9e2b1).
    const bool updateMass = change == ShapeChange::Resize ? slot.updateMassOnShapeChange
                                                          : change != ShapeChange::Deform;
    if (updateMass && slot.motion != BodyMotion::Static) {
        JPH::BodyLockWrite lock(system_.GetBodyLockInterface(), slot.body);
        if (lock.Succeeded()) {
            slot.massProperties = bodyMass.properties;
            lock.GetBody().GetMotionProperties()->SetMassProperties(
                slot.motion == BodyMotion::Dynamic ? slot.dof.allowed : JPH::EAllowedDOFs::All,
                slot.massProperties);
        }
    }

    // 형상이 바뀌면 질량 중심이 옮겨질 수 있다(질량 중심 이동 × scale) — 구속은 body 변경을
    // 모르므로 다시 붙인다(Jolt Constraint.h:162-166). 정점 교체는 질량 중심을 다시 계산하지
    // 않으므로(위 질량 규칙) 다시 붙이지 않는다 — 다시 붙이면 기준 자세가 지금 자세로 바뀌어 잠긴
    // 축 오차가 쌓인다.
    if (slot.dofConstraint != nullptr && change != ShapeChange::Deform) {
        DetachDofConstraint(slot);
        ApplyDegreesOfFreedom(slot);
    }

    slot.geometry = Move(values);
    slot.parts = Move(parts);
    // 옛 원소 형상은 옛 묶음 형상(slot.inner)을 바꾼 뒤 놓는다 — 그래야 쓰지 않게 된 공유 항목이
    // 지워진다(같은 원천은 새 형상이 이미 다시 쥐어 남는다, 7.1.30절).
    Array<ElementShape> previous = Move(slot.elementShapes);
    slot.elementShapes = Move(elementShapes);
    slot.inner = shape.Value().inner;
    ReleaseElementShapes(&sharedShapes_, previous);
    slot.massShift = bodyMass.shift;
    // 붙은 constraint frame에 질량 중심 이동을 알린다(8.3절). 정점 교체는 질량 중심이
    // 그대로라(메시는 질량이 0이고 다른 원소는 바뀌지 않는다 — 9.9.1절 PH9e2b1) 다시 맞추지
    // 않는다(warm start 유지).
    if (change != ShapeChange::Deform) {
        SyncConstraintCenters(static_cast<uint32>(&slot - slots_.Data()));
    }
    slot.scale = scale;
    // 운동 전환의 교체는 전환이 알린다(재질·정점 교체는 형상 역할이 그대로라 알리지 않는다).
    if (slot.motion == BodyMotion::Dynamic && change != ShapeChange::Motion &&
        change != ShapeChange::Material && change != ShapeChange::Deform) {
        (void)WarnSimulatedTriangleMesh(slot);
        (void)WarnComplexAsSimpleDynamic(slot);
    }

    // 부분이 바뀌면 부분 층·body 층(compound)·알림 표지를 다시 만든다(7.1.24절).
    RefreshPartLayers(slot);
    return Result<void>::Success();
}

Result<void> JoltPhysicsScene::WeldBody(PhysicsBodyHandle root,
                                        const BodyWeldDesc& child) noexcept {
    AssertNotStepping();
    if (FindSlot(root) == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    BodySlot& slot = slots_[root.index];
    if (!IsValidBodyMaterial(child.material)) {
        Log::Warning(LogPhysics,
                     "Physics body #{Slot} did not weld a child: its physical material values are "
                     "out of range ({Code})",
                     static_cast<uint64>(root.index), DiagInvalidBodyMaterial);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (child.component.IsNull() || child.component == slot.parts[0].component ||
        child.geometry.IsEmpty() || !child.relative.IsValid() ||
        !AreMassValuesValid(MassValuesOf(child.settings))) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 같은 컴포넌트가 이미 부분이면 그 부분을 새 값으로 바꾼다(UE SetWeldedBodyTransform =
    // UnWeld + Weld — 맨 뒤로 간다).
    usize existing = IndexNone;
    for (usize index = 1; index < slot.parts.Size(); ++index) {
        if (slot.parts[index].component == child.component) {
            existing = index;
        }
    }

    Array<BodyShapeElement> values(slots_.GetAllocator());
    Array<BodyPart> parts(slots_.GetAllocator());
    if (auto copied = CopyParts(slot, existing, nullptr, values, parts); !copied) {
        return copied;
    }

    if (parts.Size() >= BodyWeldMaxParts ||
        values.Size() + child.geometry.Size() > BodyGeometryMaxElements) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 삼각형 재질 표를 먼저 만든다(실패하면 응답 묶음을 얻지 않는다).
    auto childTriangles = MakeTriangleMaterials(child.triangleMaterials);
    if (!childTriangles) {
        if (childTriangles.Error() == ErrorCode::InvalidArgument) {
            Log::Warning(
                LogPhysics,
                "Physics body #{Slot} did not weld a child: its triangle physical material "
                "values are out of range ({Code})",
                static_cast<uint64>(root.index), DiagInvalidBodyMaterial);
        }

        return Result<void>::Failure(childTriangles.Error());
    }

    // 부분 응답 묶음을 얻는다(실패하면 아무것도 바꾸지 않는다 — 7.1.24절).
    auto responseSet = responseSets_.Acquire(child.responses);
    if (!responseSet) {
        if (responseSet.Error() == ErrorCode::CapacityExceeded) {
            Log::Warning(LogPhysics,
                         "Physics scene ran out of collision response sets; the part was not "
                         "welded ({Code})",
                         DiagResponseSetCapacity);
        }

        return Result<void>::Failure(responseSet.Error());
    }

    const uint32 replacedSet = existing != IndexNone ? slot.parts[existing].responseSet : 0;
    BodyPart part;
    part.component = child.component;
    part.actor = child.actor;
    part.mass = MassValuesOf(child.settings);
    part.objectType = child.objectType;
    part.responseSet = responseSet.Value();
    part.notifyContacts = child.settings != nullptr && child.settings->notifyRigidBodyCollision;
    part.first = values.Size();
    part.count = child.geometry.Size();
    part.relative = child.relative;
    part.welded = true;
    part.collisionEnabled = child.collisionEnabled;
    part.material = child.material;
    part.triangleMaterials = Move(childTriangles.Value());
    WarnCookedTrianglesWithoutSlots(child.geometry, part.triangleMaterials);
    if (auto reserved = values.TryEnsureCapacity(values.Size() + child.geometry.Size());
        !reserved) {
        responseSets_.Release(responseSet.Value());
        return reserved;
    }

    for (const BodyShapeElement& element : child.geometry) {
        (void)values.TryPushBack(element);
    }

    Result<void> applied = parts.TryPushBack(part);
    if (applied) {
        applied = ApplyShape(slot, Move(values), Move(parts), slot.scale, ShapeChange::Weld);
    }

    // 실패면 새 묶음을, 성공이면 바꾼 부분의 옛 묶음을 놓는다.
    responseSets_.Release(applied ? replacedSet : responseSet.Value());
    return applied;
}

void JoltPhysicsScene::UnweldBody(PhysicsBodyHandle root, ObjectHandle child) noexcept {
    AssertNotStepping();
    if (FindSlot(root) == nullptr || child.IsNull()) {
        return;
    }

    BodySlot& slot = slots_[root.index];
    for (usize index = 1; index < slot.parts.Size(); ++index) {
        if (slot.parts[index].component != child) {
            continue;
        }

        Array<BodyShapeElement> values(slots_.GetAllocator());
        Array<BodyPart> parts(slots_.GetAllocator());
        const uint32 removedSet = slot.parts[index].responseSet;
        auto applied = CopyParts(slot, index, nullptr, values, parts);
        if (applied) {
            applied = ApplyShape(slot, Move(values), Move(parts), slot.scale, ShapeChange::Weld);
        }

        // 뺀 부분의 응답 묶음을 놓는다(7.1.24절).
        if (applied) {
            responseSets_.Release(removedSet);
        }

        if (!applied) {
            Log::Warning(LogPhysics,
                         "Physics body #{Slot} kept a welded part; rebuilding its shape without "
                         "the part failed: {Error} ({Code})",
                         root.index, ErrorCodeName(applied.Error()), DiagBodyShapeRebuildFailed);
        }

        return;
    }
}

const JoltPhysicsScene::BodyPart& JoltPhysicsScene::PartOf(const BodySlot& slot,
                                                           uint32 part) noexcept {
    return part < slot.parts.Size() ? slot.parts[part] : slot.parts[0];
}

usize JoltPhysicsScene::QueryPartIndex(const BodySlot& slot, ObjectHandle part) noexcept {
    if (part.IsNull()) {
        return 0;
    }

    for (usize index = 0; index < slot.parts.Size(); ++index) {
        if (slot.parts[index].component == part) {
            return index;
        }
    }

    return IndexNone;
}

void JoltPhysicsScene::SetBodyNotifyContacts(PhysicsBodyHandle body, bool notify) noexcept {
    AssertNotStepping();
    if (FindSlot(body) == nullptr) {
        return;
    }

    // 루트 부분 표지를 바꾸고 칸 표지(부분 합)를 다시 만든다(7.1.24절).
    BodySlot& slot = slots_[body.index];
    slot.parts[0].notifyContacts = notify;
    RefreshPartLayers(slot);
}

bool JoltPhysicsScene::WantsContacts(JPH::uint64 userData) const noexcept {
    const BodySlot* slot =
        FindSlot(PhysicsBodyHandle{UserDataIndex(userData), UserDataGeneration(userData)});
    return slot != nullptr && slot->notifyContacts;
}

Result<BodyKinematics> JoltPhysicsScene::ReadKinematics(PhysicsBodyHandle body) const noexcept {
    const BodySlot* slot = FindSlot(body);
    if (slot == nullptr) {
        return Result<BodyKinematics>::Failure(ErrorCode::StaleHandle);
    }

    const JPH::BodyInterface& bodies = system_.GetBodyInterface();
    BodyKinematics kinematics;
    kinematics.location = FromJoltPosition(bodies.GetPosition(slot->body));
    kinematics.rotation = FromJoltRotation(bodies.GetRotation(slot->body));
    kinematics.centerOfMass = FromJoltPosition(bodies.GetCenterOfMassPosition(slot->body));
    // UE는 rigid body(Dynamic·Kinematic)만 질량·관성을 낸다(GetMass_AssumesLocked).
    if (slot->motion != BodyMotion::Static) {
        kinematics.mass = static_cast<double>(slot->massProperties.mMass);
        kinematics.inertia = PrincipalInertia(slot->massProperties.mInertia);
    }
    kinematics.linearVelocity = FromJoltLinearVelocity(bodies.GetLinearVelocity(slot->body));
    kinematics.angularVelocityRadians =
        FromJoltAngularVelocity(bodies.GetAngularVelocity(slot->body));
    // 물리 끈 Dynamic은 깨어 있다고 읽는다(Chaos DisableParticle은 자기 island를 깨우고 잠듦 상태를
    // 바꾸지 않아 UE IsInstanceAwake가 참 — Jolt에서는 broadphase 밖이라 비활성이다, 9.9.5절).
    kinematics.awake = bodies.IsActive(slot->body) ||
                       (slot->physicsDisabled && slot->motion == BodyMotion::Dynamic);
    return Result<BodyKinematics>::Success(kinematics);
}

void JoltPhysicsScene::ActivationListener::OnBodyActivated(const JPH::BodyID&,
                                                           JPH::uint64 userData) {
    platform::LockGuard lock(mutex_);
    RecordTransition(userData, true);
}

void JoltPhysicsScene::ActivationListener::OnBodyDeactivated(const JPH::BodyID&,
                                                             JPH::uint64 userData) {
    platform::LockGuard lock(mutex_);
    // 할당하지 않는다(클래스 설명) — 용량이 모자라면 세기만 한다.
    if (deactivated_.Size() < deactivated_.Capacity()) {
        (void)deactivated_.TryPushBack(userData);
    } else {
        ++dropped_;
    }

    RecordTransition(userData, false);
}

void JoltPhysicsScene::ActivationListener::RecordTransition(JPH::uint64 userData,
                                                            bool awake) noexcept {
    // mutex_ 아래에서 부른다. 할당하지 않는다(용량이 모자라면 센다).
    if (!recordTransitions_) {
        return;
    }

    if (transitionData_.Size() < transitionData_.Capacity() &&
        transitionAwake_.Size() < transitionAwake_.Capacity()) {
        (void)transitionData_.TryPushBack(userData);
        (void)transitionAwake_.TryPushBack(awake);
    } else {
        ++droppedTransitions_;
    }
}

void JoltPhysicsScene::ActivationListener::SetRecordTransitions(bool record) noexcept {
    platform::LockGuard lock(mutex_);
    recordTransitions_ = record;
}

uint64 JoltPhysicsScene::ActivationListener::TakeTransitionsInto(Array<JPH::uint64>& userData,
                                                                 Array<bool>& awake) noexcept {
    platform::LockGuard lock(mutex_);
    for (usize index = 0; index < transitionData_.Size(); ++index) {
        if (!userData.TryPushBack(transitionData_[index]) ||
            !awake.TryPushBack(transitionAwake_[index])) {
            ++droppedTransitions_;
        }
    }

    transitionData_.Clear();
    transitionAwake_.Clear();
    const uint64 dropped = droppedTransitions_;
    droppedTransitions_ = 0;
    return dropped;
}

Result<void> JoltPhysicsScene::ActivationListener::Reserve(usize capacity) noexcept {
    platform::LockGuard lock(mutex_);
    if (auto reserved = deactivated_.TryReserve(capacity); !reserved) {
        return reserved;
    }

    if (auto reserved = transitionData_.TryReserve(capacity); !reserved) {
        return reserved;
    }

    return transitionAwake_.TryReserve(capacity);
}

uint64 JoltPhysicsScene::ActivationListener::TakeInto(Array<JPH::uint64>& out) noexcept {
    platform::LockGuard lock(mutex_);
    for (JPH::uint64 userData : deactivated_) {
        if (!out.TryPushBack(userData)) {
            ++dropped_;
        }
    }

    deactivated_.Clear();
    const uint64 dropped = dropped_;
    dropped_ = 0;
    return dropped;
}

bool JoltPhysicsScene::ElementQueryFilter::ShouldCollide(const JPH::Shape* shape2,
                                                         const JPH::SubShapeID&) const {
    // body 값의 질의 켬은 층 필터가 이미 봤다 — 원소 값만 본다(교집합의 질의 = 둘 다 질의).
    ElementTag tag;
    if (!UnpackElementUserData(shape2->GetUserData(), tag)) {
        return true;
    }

    if (!CollisionEnabledHasQuery(tag.enabled)) {
        return false;
    }

    // 질의 역할(UE 형상 SimpleCollision·ComplexCollision 표지 — 7.1.29절): complex 질의는 complex
    // 역할, 단순 질의는 단순 역할 잎만 맞는다.
    if (params_.traceComplex ? !tag.complexQuery : !tag.simpleQuery) {
        return false;
    }

    // 부분이 둘 이상인 body는 무시 목록·제외를 부분마다 본다(body 필터가 미룬다 — 7.1.22절).
    const JPH::uint64 userData = scene_.system_.GetBodyInterfaceNoLock().GetUserData(mBodyID2);
    const BodySlot* slot = scene_.FindSlot({UserDataIndex(userData), UserDataGeneration(userData)});
    if (slot == nullptr || slot->parts.Size() <= 1) {
        return true;
    }

    // 부분 층으로 채널·응답을 다시 판정한다(compound body — 7.1.24절).
    const BodyPart& part = PartOf(*slot, tag.part);
    if (!layerFilter_.ShouldCollide(part.layer)) {
        return false;
    }

    return !scene_.IsExcludedPart(part, params_, exclusion_);
}

bool JoltPhysicsScene::ElementQueryFilter::ShouldCollide(const JPH::Shape*, const JPH::SubShapeID&,
                                                         const JPH::Shape* shape2,
                                                         const JPH::SubShapeID& subShape2) const {
    return ShouldCollide(shape2, subShape2);
}

namespace {

// 시뮬레이션 필터 단계 형상의 원소 표지다(7.1.30절). 표지가 있으면 그것, 표지 없는 잎(공유
// hull·메시 안쪽 — 감싸기가 먼저 벗겨진 dispatch 단계)이면 body 루트에서 하위 형상 경로로 찾은
// 감싸기 표지다. compound·감싸기 단계(아직 잎이 아님)는 거짓이다(다음 단계로 미룬다).
bool SimStageTag(const JPH::Body& body, const JPH::Shape& shape, const JPH::SubShapeID& subShape,
                 ElementTag& tag) noexcept {
    if (UnpackElementUserData(shape.GetUserData(), tag)) {
        return true;
    }

    const JPH::EShapeType type = shape.GetType();
    if (type == JPH::EShapeType::Compound || type == JPH::EShapeType::Decorated) {
        return false;
    }

    return UnpackElementUserData(ElementUserDataAt(*body.GetShape(), subShape), tag);
}

// Jolt 삼각형 면 잎(메시·heightfield)이다 — 둘끼리는 충돌 함수가 없다.
bool IsTriangleSurface(const JPH::Shape& shape) noexcept {
    const JPH::EShapeSubType subType = shape.GetSubType();
    return subType == JPH::EShapeSubType::Mesh || subType == JPH::EShapeSubType::HeightField;
}

} // namespace

bool JoltPhysicsScene::ElementSimFilter::ShouldCollide(
    const JPH::Body& body1, const JPH::Shape* shape1, const JPH::SubShapeID& subShape1,
    const JPH::Body& body2, const JPH::Shape* shape2, const JPH::SubShapeID& subShape2) const {
    if (!scene_.ElementSimulates(body1, shape1) || !scene_.ElementSimulates(body2, shape2)) {
        return false;
    }

    // Jolt는 메시·heightfield끼리 충돌을 만들지 않는다(CollisionDispatch 미지원 쌍 — UE Chaos도
    // trimesh끼리·trimesh와 heightfield가 없다, 7.1.29절·12.3절). 동적 body의 메시는 만들 때
    // Warning을 남겼다.
    if (IsTriangleSurface(*shape1) && IsTriangleSurface(*shape2)) {
        return false;
    }

    // compound body(weld)는 두 잎의 부분 층 응답 쌍을 본다(UE 형상 filter data — 7.1.24절).
    // 아직 잎이 아닌 단계(compound 형상 자체)는 다음 단계로 미룬다. Jolt dispatch는 상대가 표지
    // 없는 단계일 때 감싸기를 먼저 벗기므로 두 표지가 한 호출에 같이 오지 않을 수 있다 — 표지 없는
    // 잎은 루트 경로로 감싸기 표지를 찾는다(7.1.30절).
    if (!IsCompoundLayer(body1.GetObjectLayer()) && !IsCompoundLayer(body2.GetObjectLayer())) {
        return true;
    }

    ElementTag tag1;
    ElementTag tag2;
    if (!SimStageTag(body1, *shape1, subShape1, tag1) ||
        !SimStageTag(body2, *shape2, subShape2, tag2)) {
        return true;
    }

    return scene_.layerPairs_.ShouldCollide(scene_.PartLayer(body1, tag1.part),
                                            scene_.PartLayer(body2, tag2.part));
}

JPH::ObjectLayer JoltPhysicsScene::PartLayer(const JPH::Body& body, uint32 part) const noexcept {
    const JPH::ObjectLayer layer = body.GetObjectLayer();
    if (!IsCompoundLayer(layer)) {
        return layer;
    }

    const JPH::uint64 userData = body.GetUserData();
    const BodySlot* slot = FindSlot({UserDataIndex(userData), UserDataGeneration(userData)});
    return slot != nullptr && part < slot->parts.Size() ? slot->parts[part].layer : layer;
}

bool JoltPhysicsScene::ElementEffective(const JPH::Body& body, JPH::uint64 shapeUserData,
                                        CollisionEnabled& effective) const noexcept {
    ElementTag tag;
    if (!UnpackElementUserData(shapeUserData, tag)) {
        return false;
    }

    effective =
        CollisionEnabledIntersection(LayerCollisionEnabled(PartLayer(body, tag.part)), tag.enabled);
    return true;
}

const BodyMaterial*
JoltPhysicsScene::ContactMaterial(const JPH::Body& body,
                                  const JPH::SubShapeID& subShape) const noexcept {
    const JPH::uint64 userData = body.GetUserData();
    const BodySlot* slot = FindSlot({UserDataIndex(userData), UserDataGeneration(userData)});
    if (slot == nullptr || slot->parts.IsEmpty()) {
        return nullptr;
    }

    // 부분이 하나면 부분을 찾으러 하위 형상을 따라 내려가지 않는다(모든 접촉·step마다 부른다).
    const uint32 found = slot->parts.Size() == 1 ? 0 : ContactPart(body, subShape);
    const BodyPart& part = slot->parts[found < slot->parts.Size() ? found : 0];
    // 합친 manifold는 첫 하위 형상 하나라 UE의 constraint 재질 하나와 같다(7.1.32절 PH7b2).
    return &PartMaterialAt(part, *body.GetShape(), subShape);
}

const BodyMaterial& JoltPhysicsScene::PartMaterialAt(const BodyPart& part, const JPH::Shape& root,
                                                     const JPH::SubShapeID& subShape) noexcept {
    // 삼각형이면 그 슬롯 재질이다(UE face 재질). 표가 없거나 범위 밖이면 부분 재질이다.
    uint16 triangleSlot = 0;
    if (part.triangleMaterials && TriangleSlotAt(root, subShape, triangleSlot) &&
        triangleSlot < part.triangleMaterials->slots.Size()) {
        return part.triangleMaterials->slots[triangleSlot];
    }

    return part.material;
}

Result<SharedPtr<const TriangleMaterialTable>>
JoltPhysicsScene::MakeTriangleMaterials(Span<const BodyMaterial> materials) const noexcept {
    using TableResult = Result<SharedPtr<const TriangleMaterialTable>>;
    if (materials.IsEmpty()) {
        return TableResult::Success(SharedPtr<const TriangleMaterialTable>());
    }

    for (const BodyMaterial& material : materials) {
        if (!IsValidBodyMaterial(material)) {
            return TableResult::Failure(ErrorCode::InvalidArgument);
        }
    }

    auto made =
        SharedPtr<TriangleMaterialTable>::TryMake(slots_.GetAllocator(), slots_.GetAllocator());
    if (!made) {
        return TableResult::Failure(made.Error());
    }

    if (auto copied = made.Value()->slots.TryAppend(materials); !copied) {
        return TableResult::Failure(copied.Error());
    }

    return TableResult::Success(SharedPtr<const TriangleMaterialTable>(Move(made.Value())));
}

void JoltPhysicsScene::CombineContactMaterials(const BodyMaterial* first,
                                               const BodyMaterial* second,
                                               JPH::ContactSettings& settings) const noexcept {
    if (first == nullptr && second == nullptr) {
        return;
    }

    if (first == nullptr || second == nullptr) {
        const BodyMaterial& only = first != nullptr ? *first : *second;
        settings.mCombinedFriction = static_cast<float>(only.friction);
        settings.mCombinedRestitution = static_cast<float>(only.restitution);
        return;
    }

    // 기본 재질(원천 에셋 없음)은 장면 결합 설정이다(Rocks 확장 — UE 5.8 기본 재질은 늘 Average,
    // 장면 기본값이 Average면 같다). 두 방식 가운데 큰 값을 쓴다(UE ChooseCombineMode — Average <
    // Min < Multiply < Max).
    const auto frictionMode = [&](const BodyMaterial& material) noexcept {
        return material.source.IsNull() ? defaultFrictionCombine_ : material.frictionCombineMode;
    };
    const auto restitutionMode = [&](const BodyMaterial& material) noexcept {
        return material.source.IsNull() ? defaultRestitutionCombine_
                                        : material.restitutionCombineMode;
    };
    const auto larger = [](CombineMode a, CombineMode b) noexcept {
        return static_cast<uint8>(a) < static_cast<uint8>(b) ? b : a;
    };
    settings.mCombinedFriction =
        CombineValues(larger(frictionMode(*first), frictionMode(*second)),
                      static_cast<float>(first->friction), static_cast<float>(second->friction));
    settings.mCombinedRestitution = CombineValues(
        larger(restitutionMode(*first), restitutionMode(*second)),
        static_cast<float>(first->restitution), static_cast<float>(second->restitution));
}

void JoltPhysicsScene::SetBodyTriangleMaterials(PhysicsBodyHandle body, ObjectHandle part,
                                                Span<const BodyMaterial> materials) noexcept {
    AssertNotStepping();
    if (FindSlot(body) == nullptr || part.IsNull()) {
        return;
    }

    BodySlot& slot = slots_[body.index];
    usize index = 0;
    while (index < slot.parts.Size() && slot.parts[index].component != part) {
        ++index;
    }

    if (index == slot.parts.Size()) {
        return;
    }

    // 같은 표면 바꾸지 않는다(재질 변경마다 부른다).
    const SharedPtr<const TriangleMaterialTable>& current = slot.parts[index].triangleMaterials;
    const usize currentCount = current ? current->slots.Size() : 0;
    if (currentCount == materials.Size()) {
        bool same = true;
        for (usize at = 0; at < currentCount && same; ++at) {
            same = current->slots[at] == materials[at];
        }

        if (same) {
            return;
        }
    }

    auto table = MakeTriangleMaterials(materials);
    if (!table) {
        Log::Warning(LogPhysics,
                     "Physics body #{Slot} kept its previous triangle physical materials: {Error} "
                     "({Code})",
                     static_cast<uint64>(body.index), ErrorCodeName(table.Error()),
                     DiagInvalidBodyMaterial);
        return;
    }

    // 접촉 값만이다(형상·질량은 그대로 — UE UpdatePhysicalMaterials).
    slot.parts[index].triangleMaterials = Move(table.Value());
}

void JoltPhysicsScene::SetBodyMaterial(PhysicsBodyHandle body, ObjectHandle part,
                                       const BodyMaterial& material) noexcept {
    AssertNotStepping();
    if (FindSlot(body) == nullptr || part.IsNull()) {
        return;
    }

    if (!IsValidBodyMaterial(material)) {
        Log::Warning(LogPhysics,
                     "Physics body #{Slot} kept its previous physical material; the new values are "
                     "out of range ({Code})",
                     static_cast<uint64>(body.index), DiagInvalidBodyMaterial);
        return;
    }

    BodySlot& slot = slots_[body.index];
    usize index = 0;
    while (index < slot.parts.Size() && slot.parts[index].component != part) {
        ++index;
    }

    if (index == slot.parts.Size() || slot.parts[index].material == material) {
        return;
    }

    // 밀도·질량 거듭제곱이 바뀌면 형상을 다시 만들고 질량을 다시 계산한다(UE
    // UpdatePhysicalMaterials → UpdateMassProperties). 접촉 값만 바뀌면 값만 바꾼다(다음 접촉부터
    // listener가 쓴다).
    const BodyMaterial& previous = slot.parts[index].material;
    Result<void> applied = Result<void>::Success();
    if (previous.density != material.density ||
        previous.raiseMassToPower != material.raiseMassToPower) {
        Array<BodyShapeElement> values(slots_.GetAllocator());
        Array<BodyPart> parts(slots_.GetAllocator());
        applied = CopyParts(slot, IndexNone, nullptr, values, parts);
        if (applied) {
            parts[index].material = material;
            applied =
                ApplyShape(slot, Move(values), Move(parts), slot.scale, ShapeChange::Material);
        }
    } else {
        slot.parts[index].material = material;
        // 접촉 값이 부분마다 다르면 manifold reduction을 끈다(RefreshPartLayers).
        RefreshPartLayers(slot);
    }

    if (!applied) {
        Log::Warning(
            LogPhysics,
            "Physics body #{Slot} kept its previous physical material; rebuilding its shape "
            "failed: {Error} ({Code})",
            static_cast<uint64>(body.index), ErrorCodeName(applied.Error()),
            DiagBodyShapeRebuildFailed);
        return;
    }

    if (index == 0) {
        JPH::BodyInterface& bodies = system_.GetBodyInterface();
        bodies.SetFriction(slot.body, static_cast<float>(material.friction));
        bodies.SetRestitution(slot.body, static_cast<float>(material.restitution));
    }
}

bool JoltPhysicsScene::IsProbeElement(const JPH::Body& body,
                                      const JPH::SubShapeID& subShape) const noexcept {
    CollisionEnabled effective = CollisionEnabled::NoCollision;
    return ElementEffective(body, ElementUserDataAt(*body.GetShape(), subShape), effective) &&
           CollisionEnabledHasProbe(effective);
}

bool JoltPhysicsScene::ElementSimulates(const JPH::Body& body,
                                        const JPH::Shape* shape) const noexcept {
    // 단순 역할이 없는 원소(complex 전용 삼각형 메시)는 시뮬레이션하지 않는다(UE trimesh는
    // ComplexAsSimple일 때만 시뮬레이션 — 7.1.29절).
    ElementTag tag;
    if (UnpackElementUserData(shape->GetUserData(), tag) && !tag.simpleQuery) {
        return false;
    }

    CollisionEnabled effective = CollisionEnabled::NoCollision;
    if (!ElementEffective(body, shape->GetUserData(), effective)) {
        return true;
    }

    return CollisionEnabledHasPhysics(effective) || CollisionEnabledHasProbe(effective);
}

void JoltPhysicsScene::RefreshPartLayers(BodySlot& slot) noexcept {
    bool notify = false;
    bool changed = false;
    bool simulates = false;
    bool mixed = false;
    bool firstEnabled = true;
    CollisionEnabled reference = CollisionEnabled::NoCollision;
    for (usize index = 0; index < slot.parts.Size(); ++index) {
        BodyPart& part = slot.parts[index];
        const uint32 responseSet = index == 0 ? slot.responseSet : part.responseSet;
        const JPH::ObjectLayer layer =
            ObjectLayerFor(part.collisionEnabled, part.objectType, slot.motion, responseSet);
        changed = changed || layer != part.layer;
        part.layer = layer;
        notify = notify || part.notifyContacts;
        simulates = simulates || ObjectLayerMotion(layer) != LayerMotion::QueryOnly;
        // 잎의 실효 충돌 켬(부분 값 ∩ 원소 값)이 섞이면 manifold reduction을 끈다(7.1.21·
        // 7.1.24절 — 합친 manifold의 하위 형상 ID 하나로 부분별 probe가 섞이지 않게).
        for (usize element = part.first; element < part.first + part.count; ++element) {
            const CollisionEnabled effective = CollisionEnabledIntersection(
                part.collisionEnabled, slot.geometry[element].collisionEnabled);
            if (firstEnabled) {
                reference = effective;
                firstEnabled = false;
            }

            mixed = mixed || effective != reference;
        }

        // 부분 접촉 재질(마찰·반발·결합 방식)이 다르면 합친 manifold가 한 부분 재질로 결합하지
        // 않게 reduction을 끈다(7.1.31절 PH7a1 — UE는 형상 쌍마다 구속이다). 부분이 둘 이상이면
        // 늘 끈다: Jolt는 법선이 같은 manifold를 거리와 상관없이 합치고 하위 형상 ID 하나만 남겨
        // 떠 있는 weld 자식의 접촉과 루트의 충격량이 한 부분으로 보고된다(7.1.24절 — PH10 리뷰).
        mixed = mixed || index > 0;
        const BodyMaterial& first = slot.parts[0].material;
        mixed = mixed || part.material.friction != first.friction ||
                part.material.restitution != first.restitution ||
                part.material.frictionCombineMode != first.frictionCombineMode ||
                part.material.restitutionCombineMode != first.restitutionCombineMode ||
                part.material.source != first.source;
    }

    // compound 층: 시뮬레이션하는 부분이 없으면 QueryOnly 묶음이다(쌍 필터·broadphase가 바로
    // 거른다).
    const LayerMotion group = !simulates                          ? LayerMotion::QueryOnly
                              : slot.motion == BodyMotion::Static ? LayerMotion::Static
                                                                  : LayerMotion::Moving;
    const JPH::ObjectLayer bodyLayer =
        slot.parts.Size() > 1 ? MakeCompoundLayer(group) : slot.parts[0].layer;
    JPH::BodyInterface& bodies = system_.GetBodyInterface();
    if (bodies.GetObjectLayer(slot.body) != bodyLayer) {
        bodies.SetObjectLayer(slot.body, bodyLayer);
        changed = true;
    }

    if (bodies.GetUseManifoldReduction(slot.body) == mixed) {
        bodies.SetUseManifoldReduction(slot.body, !mixed);
    }

    // 층이 바뀌면 접촉 cache를 버린다(Jolt는 cache가 맞으면 narrowphase·SimShapeFilter를 건너뛴다 —
    // PhysicsSystem.cpp:1098-1099, compound 쌍은 잎 단계에서만 걸러진다).
    if (changed) {
        bodies.InvalidateContactCache(slot.body);
    }

    if (slot.notifyContacts != notify) {
        notifyBodies_ = notify ? notifyBodies_ + 1 : notifyBodies_ - 1;
        slot.notifyContacts = notify;
    }
}

void JoltPhysicsScene::ContactCollector::OnContactAdded(const JPH::Body& body1,
                                                        const JPH::Body& body2,
                                                        const JPH::ContactManifold& manifold,
                                                        JPH::ContactSettings& settings) {
    Record(body1, body2, manifold, settings);
}

void JoltPhysicsScene::ContactCollector::OnContactPersisted(const JPH::Body& body1,
                                                            const JPH::Body& body2,
                                                            const JPH::ContactManifold& manifold,
                                                            JPH::ContactSettings& settings) {
    Record(body1, body2, manifold, settings);
}

void JoltPhysicsScene::ContactCollector::Record(const JPH::Body& body1, const JPH::Body& body2,
                                                const JPH::ContactManifold& manifold,
                                                JPH::ContactSettings& settings) noexcept {
    // 부분 물리 재질로 마찰·반발을 다시 결합한다(7.1.31절 PH7a1 — Jolt 결합 함수는 재질 결합
    // 방식을 볼 수 없다).
    scene_.CombineContactMaterials(scene_.ContactMaterial(body1, manifold.mSubShapeID1),
                                   scene_.ContactMaterial(body2, manifold.mSubShapeID2), settings);
    // probe는 접촉 데이터만 내고 밀어내지 않는다(Jolt는 콜백마다 설정을 새로 채운다 — 6.4절).
    // 원소의 실효 probe(body 값과 교집합 — 7.1.21절)도 같다.
    const bool probe = IsProbeBody(body1) || IsProbeBody(body2) ||
                       scene_.IsProbeElement(body1, manifold.mSubShapeID1) ||
                       scene_.IsProbeElement(body2, manifold.mSubShapeID2);
    if (probe) {
        settings.mIsSensor = true;
    }

    if (manifold.mRelativeContactPointsOn1.empty() ||
        (!scene_.WantsContacts(body1.GetUserData()) &&
         !scene_.WantsContacts(body2.GetUserData()))) {
        return;
    }

    // probe 접촉은 실제로 겹친 것만 낸다: Jolt manifold는 speculative 거리 안의 떨어진 접촉도
    // 주지만 UE는 probe를 거리 0으로 다시 검출한다(Chaos DetectProbeCollisions).
    if (probe && manifold.mPenetrationDepth < 0.0f) {
        return;
    }

    ContactNotice notice;
    notice.userData1 = body1.GetUserData();
    notice.userData2 = body2.GetUserData();
    notice.subShape1 = manifold.mSubShapeID1;
    notice.subShape2 = manifold.mSubShapeID2;
    notice.part1 = ContactPart(body1, manifold.mSubShapeID1);
    notice.part2 = ContactPart(body2, manifold.mSubShapeID2);
    // 두 표면의 첫 점 가운데다(UE Chaos 접촉 위치 — 두 형상 접촉점의 평균).
    notice.point = manifold.mBaseOffset + 0.5f * (manifold.mRelativeContactPointsOn1[0] +
                                                  manifold.mRelativeContactPointsOn2[0]);
    notice.normal = manifold.mWorldSpaceNormal;
    notice.depth = manifold.mPenetrationDepth;
    notice.probe = probe;
    if (!probe && (UsesLinearCast(body1) || UsesLinearCast(body2))) {
        // CCD로만 닿은 쌍은 solver 충격량이 없어 이 추정값을 쓴다(6.4절 — 알림 접촉마다 속도 반복을
        // 돌지 않게 CCD body가 낀 접촉만 계산한다). 콜백의 속도는 해 풀기 전 값이다
        // (ContactListener.h:104-106).
        const JPH::PhysicsSettings& physics = scene_.system_.GetPhysicsSettings();
        JPH::CollisionEstimationResult estimate;
        JPH::EstimateCollisionResponse(body1, body2, manifold, estimate, settings,
                                       physics.mMinVelocityForRestitution,
                                       physics.mNumVelocitySteps);
        float total = 0.0f;
        for (float impulse : estimate.mContactImpulse) {
            total += impulse;
        }

        notice.estimatedImpulse = total * manifold.mWorldSpaceNormal;
    }

    platform::LockGuard lock(mutex_);
    // 할당하지 않는다(클래스 설명) — 용량이 모자라면 세기만 한다.
    if (notices_.Size() < notices_.Capacity()) {
        (void)notices_.TryPushBack(notice);
    } else {
        ++dropped_;
    }
}

Result<void> JoltPhysicsScene::ContactCollector::Reserve(usize capacity) noexcept {
    platform::LockGuard lock(mutex_);
    return notices_.TryReserve(capacity);
}

uint64 JoltPhysicsScene::ContactCollector::TakeDropped() noexcept {
    platform::LockGuard lock(mutex_);
    const uint64 dropped = dropped_;
    dropped_ = 0;
    return dropped;
}

void JoltPhysicsScene::CollectContactHits() noexcept {
    Array<ContactNotice>& notices = contacts_.Notices();
    const uint64 dropped = contacts_.TakeDropped();
    lastContactNotices_ = notices.Size() + static_cast<usize>(dropped);
    if (dropped != 0) {
        Log::Warning(LogPhysics,
                     "Physics step {Step} lost {Count} contact notices; some contact hits were "
                     "not reported",
                     steps_, dropped);
    }

    if (notices.IsEmpty()) {
        // 통지가 없어도 장부의 끝을 판정한다(5.4.1절 PH10).
        UpdateContactPairs(dropped != 0);
        return;
    }

    algo::Sort(notices.View(), [](const ContactNotice& a, const ContactNotice& b) noexcept {
        return ContactNoticeBefore(a, b);
    });
    usize begin = 0;
    while (begin < notices.Size()) {
        usize end = begin + 1;
        while (end < notices.Size() && notices[end].userData1 == notices[begin].userData1 &&
               notices[end].userData2 == notices[begin].userData2) {
            ++end;
        }

        EmitContactPair(Span<ContactNotice>(notices.Data() + begin, end - begin));
        begin = end;
    }

    // 쌍 장부는 통지를 가리키므로 비우기 전에 갱신한다.
    UpdateContactPairs(dropped != 0);
    notices.Clear();
    if (lostContactHits_ != 0) {
        Log::Warning(LogPhysics,
                     "Physics step {Step} could not store {Count} contact hits (out of memory)",
                     steps_, lostContactHits_);
        lostContactHits_ = 0;
    }
}

void JoltPhysicsScene::RecordStepStartVelocities() noexcept {
    system_.GetActiveBodies(JPH::EBodyType::RigidBody, activeBodies_);
    const JPH::BodyInterface& bodies = system_.GetBodyInterfaceNoLock();
    for (const JPH::BodyID& id : activeBodies_) {
        const JPH::uint64 userData = bodies.GetUserData(id);
        const PhysicsBodyHandle handle{UserDataIndex(userData), UserDataGeneration(userData)};
        if (FindSlot(handle) == nullptr || slots_[handle.index].motion != BodyMotion::Dynamic) {
            continue;
        }

        BodySlot& slot = slots_[handle.index];
        slot.stepStartVelocity = bodies.GetLinearVelocity(id);
        slot.stepStartStamp = steps_ + 1;
    }
}

bool JoltPhysicsScene::IsVelocityChangeUnderThreshold(const BodySlot& slot) const noexcept {
    // Dynamic만 본다(UE도 rigid 입자의 V − PreV만 계산한다). step 시작에 잠들어 있었으면 0에서
    // 시작한다.
    if (slot.motion != BodyMotion::Dynamic) {
        return true;
    }

    const JPH::Vec3 before =
        slot.stepStartStamp == steps_ + 1 ? slot.stepStartVelocity : JPH::Vec3::sZero();
    const Vec3d change = FromJoltLinearVelocity(
        system_.GetBodyInterfaceNoLock().GetLinearVelocity(slot.body) - before);
    // UE FVector::IsNearlyZero(threshold)(cm/s, 성분마다)다.
    const double threshold = minDeltaVelocityForHitEvents_;
    return math::Abs(change.x) <= threshold && math::Abs(change.y) <= threshold &&
           math::Abs(change.z) <= threshold;
}

void JoltPhysicsScene::EmitContactPair(Span<ContactNotice> group) noexcept {
    const ContactNotice& first = group[0];
    const PhysicsBodyHandle handle1{UserDataIndex(first.userData1),
                                    UserDataGeneration(first.userData1)};
    const PhysicsBodyHandle handle2{UserDataIndex(first.userData2),
                                    UserDataGeneration(first.userData2)};
    const BodySlot* slot1 = FindSlot(handle1);
    const BodySlot* slot2 = FindSlot(handle2);
    if (slot1 == nullptr || slot2 == nullptr) {
        return;
    }

    bool solid = false;
    JPH::Vec3 estimated = JPH::Vec3::sZero();
    for (const ContactNotice& notice : group) {
        solid = solid || !notice.probe;
        estimated += notice.estimatedImpulse;
    }

    // body 2가 받은 쌍 충격량이다: solver 값(CCD로만 닿았으면 추정값 — 6.4절). probe 접촉만이면
    // 없다.
    JPH::Vec3 impulse = JPH::Vec3::sZero();
    if (solid) {
        JPH::Vec3 applied = JPH::Vec3::sZero();
        JPH::uint appliedPoints = 0;
        const bool solved =
            system_.GetAppliedContactImpulse(slot1->body, slot2->body, applied, appliedPoints);
        impulse = solved && appliedPoints != 0 ? applied : estimated;
    }

    // 통지마다 그 하위 형상 쌍(Jolt manifold — UE 형상 쌍 constraint) 충격량이다: 같은 규칙으로
    // solver 값, 없으면(CCD로만 닿음) 그 통지의 추정값. 통지의 body·하위 형상 순서가 Jolt 캐시
    // key 순서다(listener가 받은 그대로).
    for (ContactNotice& notice : group) {
        if (notice.probe) {
            continue;
        }

        const JPH::SubShapeIDPair key(slot1->body, notice.subShape1, slot2->body, notice.subShape2);
        JPH::Vec3 applied = JPH::Vec3::sZero();
        JPH::uint appliedPoints = 0;
        const bool solved = system_.GetAppliedManifoldImpulse(key, applied, appliedPoints);
        notice.impulse = solved && appliedPoints != 0 ? applied : notice.estimatedImpulse;
    }

    const bool underThreshold = minDeltaVelocityForHitEvents_ > 0.0 &&
                                IsVelocityChangeUnderThreshold(*slot1) &&
                                IsVelocityChangeUnderThreshold(*slot2);
    // hit는 받는 쪽마다 하나이고, 받는 쪽 부분이 알림 표지를 켜고 실제로 민(하위 형상 쌍 충격량이
    // 0이 아니거나 probe) 첫 통지(정렬 순 — 부분 쌍 순)로 정한다(UE
    // GetPendingCollisionForContactPair·GetBodyInstanceFromProxyAndShape — 형상 filter data의 알림
    // bit, PhysScene_Chaos.cpp:1065·1110-1114, 충격량 0인 형상 쌍은 EventDefaults.cpp:173이
    // 거른다, 7.1.22·7.1.24절). sign은 Jolt 법선·충격량(body 2 기준)을 받는 쪽 기준으로 바꾼다
    // (body 1이면 −1).
    auto emit = [&](bool receiverIsFirst) noexcept {
        const BodySlot& meSlot = receiverIsFirst ? *slot1 : *slot2;
        const BodySlot& otherSlot = receiverIsFirst ? *slot2 : *slot1;
        const ContactNotice* chosen = nullptr;
        for (const ContactNotice& notice : group) {
            const uint32 mePart = receiverIsFirst ? notice.part1 : notice.part2;
            if (PartOf(meSlot, mePart).notifyContacts && notice.Pushes()) {
                chosen = &notice;
                break;
            }
        }

        if (chosen == nullptr) {
            return;
        }

        // probe는 반작용이 없어 충격량 0이고 속도 변화로 거르지 않는다.
        if (!chosen->probe && underThreshold) {
            return;
        }

        PhysicsContactHit hit;
        FillContactHit(meSlot, otherSlot, receiverIsFirst, *chosen, impulse, hit);

        if (!contactHits_.TryPushBack(hit)) {
            ++lostContactHits_;
        }
    };

    // 칸 번호가 작은 쪽 먼저다.
    if (handle1.index < handle2.index) {
        emit(true);
        emit(false);
    } else {
        emit(false);
        emit(true);
    }

    // 접촉 쌍 시작·끝(5.4.1절 PH10)이 쓸 컴포넌트 쌍이다.
    RecordContactTouches(group, *slot1, *slot2, impulse);
}

void JoltPhysicsScene::FillContactHit(const BodySlot& meSlot, const BodySlot& otherSlot,
                                      bool receiverIsFirst, const ContactNotice& notice,
                                      const JPH::Vec3& impulse, PhysicsContactHit& hit) noexcept {
    const float sign = receiverIsFirst ? -1.0f : 1.0f;
    const BodyPart& me = PartOf(meSlot, receiverIsFirst ? notice.part1 : notice.part2);
    const BodyPart& other = PartOf(otherSlot, receiverIsFirst ? notice.part2 : notice.part1);
    hit.myComponent = me.component;
    hit.myActor = me.actor;
    hit.otherComponent = other.component;
    hit.otherActor = other.actor;
    hit.normalImpulse = notice.probe ? Vec3d::Zero() : FromJoltLinearImpulse(sign * impulse);
    hit.hit.location = FromJoltPosition(notice.point);
    hit.hit.impactPoint = hit.hit.location;
    hit.hit.normal = FromJoltNormal(sign * notice.normal);
    hit.hit.impactNormal = hit.hit.normal;
    hit.hit.penetrationDepth = math::Max(FromJoltLength(notice.depth), 0.0);
    hit.hit.blockingHit = true;
    hit.hit.component = other.component;
    hit.hit.actor = other.actor;
    hit.hit.item = other.bodyIndex;
    hit.hit.boneName = other.boneName;
    hit.hit.myItem = me.bodyIndex;
    hit.hit.myBoneName = me.boneName;
    // 재질: hit는 상대 쪽, self는 my 쪽이다(UE NotifyHit — 7.1.32절 PH7b3).
    {
        // step 밖(게임 스레드)이라 잠그지 않고 읽는다(같은 우선순위 잠금 둘은 Jolt assert).
        JPH::BodyLockRead meLock(system_.GetBodyLockInterfaceNoLock(), meSlot.body);
        JPH::BodyLockRead otherLock(system_.GetBodyLockInterfaceNoLock(), otherSlot.body);
        if (meLock.Succeeded() && otherLock.Succeeded()) {
            const BodyMaterial& mine =
                PartMaterialAt(me, *meLock.GetBody().GetShape(),
                               receiverIsFirst ? notice.subShape1 : notice.subShape2);
            const BodyMaterial& theirs =
                PartMaterialAt(other, *otherLock.GetBody().GetShape(),
                               receiverIsFirst ? notice.subShape2 : notice.subShape1);
            hit.hit.physicalMaterial = theirs.source;
            hit.hit.surfaceType = theirs.surfaceType;
            hit.selfPhysicalMaterial = mine.source;
            hit.selfSurfaceType = mine.surfaceType;
        }
    }
}

Span<const PhysicsContactHit> JoltPhysicsScene::TakeContactHits() noexcept {
    AssertNotStepping();
    // 두 버퍼를 바꿔 쥐어 쌓는 쪽이 지난 프레임 용량을 다시 쓴다.
    Array<PhysicsContactHit> previous = Move(takenContactHits_);
    takenContactHits_ = Move(contactHits_);
    contactHits_ = Move(previous);
    contactHits_.Clear();
    return takenContactHits_.View();
}

void JoltPhysicsScene::MarkMoved(JPH::uint64 userData) noexcept {
    const PhysicsBodyHandle handle{UserDataIndex(userData), UserDataGeneration(userData)};
    if (FindSlot(handle) == nullptr) {
        return;
    }

    BodySlot& slot = slots_[handle.index];
    if (slot.motion != BodyMotion::Dynamic || slot.pendingResult) {
        return;
    }

    if (pendingResults_.TryPushBack(handle)) {
        slot.pendingResult = true;
    }
}

void JoltPhysicsScene::ApplyKinematicTargets(float seconds, uint32 remainingFrameSteps) noexcept {
    JPH::BodyInterface& bodies = system_.GetBodyInterfaceNoLock();
    // 지난 step에 움직였고 이번 step에 목표가 없는 Kinematic은 멈춘다(Jolt 속도가 남는다 — 3.3절의
    // "현재 자세로 MoveKinematic"과 같은 결과).
    for (uint32 index : kinematicMoving_) {
        BodySlot& slot = slots_[index];
        if (slot.live && slot.movedLastStep && !slot.hasTarget) {
            bodies.SetLinearAndAngularVelocity(slot.body, JPH::Vec3::sZero(), JPH::Vec3::sZero());
        }

        slot.movedLastStep = false;
    }

    // kinematicMoving_ 용량은 목표를 넣을 때 kinematicTargets_만큼 잡았으므로 아래 넣기는 실패하지
    // 않는다. 목표는 이번 프레임에 남은 스텝에 나눈다(PMD34 — 남은 이동의 1/remaining, 위치는 lerp·
    // 회전은 slerp라 k번째 스텝이 시작과 목표 사이 k/N 지점이다). 닿지 않은 목표는 목록에 남는다.
    const uint32 frameRemaining = remainingFrameSteps > 1 ? remainingFrameSteps : 1;
    kinematicMoving_.Clear();
    usize kept = 0;
    for (uint32 index : kinematicTargets_) {
        BodySlot& slot = slots_[index];
        if (!slot.live || !slot.hasTarget) {
            slot.queuedTarget = false;
            continue;
        }

        // 질의용으로 목표에 둔 자세를 이 step 시작 자세로 되돌린다.
        bodies.SetPositionAndRotation(slot.body, slot.startPosition, slot.startRotation,
                                      JPH::EActivation::DontActivate);
        // Fixed hook이 준 목표는 이 스텝에 닿는다.
        const uint32 remaining = slot.targetSplits ? frameRemaining : 1;
        const float fraction = 1.0f / static_cast<float>(remaining);
        JPH::RVec3 position = slot.targetPosition;
        JPH::Quat rotation = slot.targetRotation;
        if (remaining > 1) {
            position = slot.startPosition + (slot.targetPosition - slot.startPosition) * fraction;
            rotation = slot.startRotation.SLERP(slot.targetRotation, fraction).Normalized();
        }

        bodies.MoveKinematic(slot.body, position, rotation, seconds);
        if (kinematicMoving_.TryPushBack(index)) {
            slot.movedLastStep = true;
        }

        if (remaining > 1) {
            // 다음 step은 여기서 이어 간다(목표는 그대로).
            slot.startPosition = position;
            slot.startRotation = rotation;
            kinematicTargets_[kept++] = index;
            continue;
        }

        slot.hasTarget = false;
        slot.queuedTarget = false;
    }

    (void)kinematicTargets_.TryResize(kept);
}

void JoltPhysicsScene::CollectMovedBodies() noexcept {
    // step 밖 게임 thread이므로 잠금 없는 interface로 읽는다.
    system_.GetActiveBodies(JPH::EBodyType::RigidBody, activeBodies_);
    const JPH::BodyInterface& bodies = system_.GetBodyInterfaceNoLock();
    for (const JPH::BodyID& id : activeBodies_) {
        MarkMoved(bodies.GetUserData(id));
    }

    slept_.Clear();
    if (const uint64 dropped = activations_.TakeInto(slept_); dropped != 0) {
        Log::Warning(LogPhysics,
                     "Physics step {Step} lost {Count} body sleep notices; those bodies keep their "
                     "previous component pose",
                     steps_, dropped);
    }

    for (JPH::uint64 userData : slept_) {
        MarkMoved(userData);
    }
}

Result<Span<const MovedBody>> JoltPhysicsScene::TakeMovedBodies() noexcept {
    AssertNotStepping();
    moved_.Clear();
    // 미리 잡아 두어 중간 실패로 일부만 꺼내는 일이 없게 한다(실패하면 목록을 그대로 둔다).
    if (auto reserved = moved_.TryReserve(pendingResults_.Size()); !reserved) {
        return Result<Span<const MovedBody>>::Failure(reserved.Error());
    }

    algo::Sort(pendingResults_.View(),
               [](const PhysicsBodyHandle& a, const PhysicsBodyHandle& b) noexcept {
                   return a.index < b.index;
               });
    const JPH::BodyInterface& bodies = system_.GetBodyInterfaceNoLock();
    for (const PhysicsBodyHandle& handle : pendingResults_) {
        // 그 사이 지워졌거나 칸이 재사용됐으면 세대가 다르다.
        if (FindSlot(handle) == nullptr) {
            continue;
        }

        // 그 사이 Kinematic이 된 칸도 쓴다(Dynamic이던 step의 자세 — Kinematic은 컴포넌트 자세와
        // 같으므로 써도 바뀌지 않는다).
        BodySlot& slot = slots_[handle.index];
        slot.pendingResult = false;
        // 번호 body는 컴포넌트에 쓰지 않는다(뼈 body는 컴포넌트가 end physics에서 읽는다 — 9.4절,
        // 인스턴스 body는 시뮬레이션하지 않는다 — 13.2절).
        if (slot.parts[0].bodyIndex != NoBodyIndex) {
            continue;
        }

        MovedBody moved;
        moved.component = slot.component;
        moved.location = FromJoltPosition(bodies.GetPosition(slot.body));
        moved.rotation = FromJoltRotation(bodies.GetRotation(slot.body));
        (void)moved_.TryPushBack(moved);
    }

    pendingResults_.Clear();
    return Result<Span<const MovedBody>>::Success(moved_.View());
}

Result<void> JoltPhysicsScene::Step(float seconds, uint32 remainingFrameSteps) noexcept {
    if (!(seconds > 0.0f) || !math::IsFinite(seconds)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // Jolt는 모든 실행 thread의 FP 상태가 같아야 한다(어댑터 경계 10.4절). worker job과 같은 결정적
    // 환경에서 step한다(barrier를 기다리는 이 thread도 job을 실행한다).
    struct StepCall {
        JoltPhysicsScene* scene;
        float seconds;
        uint32 remainingFrameSteps;
        JPH::EPhysicsUpdateError error;
    };

    StepCall call{this, seconds, remainingFrameSteps, JPH::EPhysicsUpdateError::None};
    // 반발 문턱 = 가속도 문턱 × step dt(UE Chaos — PBDCollisionContainerSolver.cpp:89, 7.1.15절).
    // dt가 바뀔 때만 다시 넣는다.
    if (seconds != restitutionStepSeconds_) {
        restitutionStepSeconds_ = seconds;
        JPH::PhysicsSettings joltSettings = system_.GetPhysicsSettings();
        joltSettings.mMinVelocityForRestitution = static_cast<float>(
            math::CentimetersToMeters(restitutionThreshold_ * static_cast<double>(seconds)));
        system_.SetPhysicsSettings(joltSettings);
    }

    // listener는 step 중 할당하지 않으므로 지난 step 수에 맞춰 미리 늘린다(실패하면 넘친 몫을
    // 센다).
    (void)contacts_.Reserve(LargestOf(MinContactNoticeCapacity,
                                      ContactNoticeGrowth * lastContactNotices_,
                                      ContactNoticesPerNotifyBody * notifyBodies_));
    if (minDeltaVelocityForHitEvents_ > 0.0) {
        RecordStepStartVelocities();
    }

    // step 전 게임 thread 전이(힘의 깨움 등)를 먼저 칸에 옮긴다(마지막 전이 순서 — 7.1.19절).
    CollectWakeTransitions();
    stepping_ = true;
    if (platform::RunWithDeterministicFloatingPoint(
            [](void* context) noexcept {
                auto& step = *static_cast<StepCall*>(context);
                // 대기 충격량·MoveKinematic의 속도 계산도 같은 FP 환경에서 한다.
                step.scene->ApplyPendingImpulses();
                step.scene->ApplyKinematicTargets(step.seconds, step.remainingFrameSteps);
                step.scene->UpdateSlerpVelocityTargets();
                step.scene->MarkSolvingConstraints();
                step.error = step.scene->system_.Update(step.seconds, CollisionStepsPerStep,
                                                        &step.scene->temp_, &step.scene->jobs_);
            },
            &call)) {
        ++floatingPointCorrections_;
    }

    stepping_ = false;
    const JPH::EPhysicsUpdateError error = call.error;
    // step이 끝난 뒤에도 Task·미룬 목록이 job 참조를 쥐고 있을 수 있다. step마다 놓아 다음 step이
    // 쓸 job 칸이 언제나 남게 한다(타이밍과 무관한 상한 — 7.1.1절).
    jobs_.WaitForOutstandingTasks();
    CollectMovedBodies();
    CollectWakeTransitions();
    CollectContactHits();
    CollectConstraintForces(seconds);
    ++steps_;
    if (error != JPH::EPhysicsUpdateError::None) {
        Log::Warning(LogPhysics,
                     "Physics step {Step} exceeded a Jolt capacity (error bits {Bits}); some body "
                     "pairs or contacts were ignored",
                     steps_, static_cast<uint32>(error));
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    return Result<void>::Success();
}

void JoltPhysicsScene::SetGravityZ(double gravityZ) noexcept {
    // 다음 step부터 쓴다. Jolt SetGravity는 잠든 body를 깨우지 않는다(UE Chaos와 같다 —
    // Docs/Design/WorldSettings 3.4.3절).
    gravityZ_ = gravityZ;
    system_.SetGravity(ToJoltAcceleration(Vec3d(0.0, 0.0, gravityZ)));
}

} // namespace rocks::physics
