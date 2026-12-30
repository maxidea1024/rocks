// PhysicsScene의 Jolt 구현(Docs/Design/PhysicsModule 2장·3.1절, 7.1.1절): 장면의 수명과 통계,
// 활성 알림, 한 step과 옮긴 body다. body는 JoltPhysicsSceneBodies.cpp, 형상은
// JoltPhysicsSceneShapes.cpp, 필터는 JoltPhysicsSceneFilters.cpp, 재질은
// JoltPhysicsSceneMaterials.cpp, 접촉은 JoltPhysicsSceneContacts.cpp에 있다.
#include "JoltPhysicsScene.h"
#include "JoltPhysicsSceneSupport.h"
#include "PhysicsLog.h"

#include <Core/Algorithms.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Platform/FloatingPointEnvironment.h>
#include <Platform/Sync.h>

namespace rocks::physics {

namespace {

// 한 step의 collision step 수다(3.1절 — 고정 스텝마다 1).
constexpr int CollisionStepsPerStep = 1;

// Jolt body 잠금 수다(0 = Jolt 기본값).
constexpr JPH::uint BodyMutexCount = 0;

// 접촉 listener 용량의 하한, 지난 step 대비 배수, 알림 body 하나당 잡는 수다(7.1.12절).
constexpr usize MinContactNoticeCapacity = 64;
constexpr usize ContactNoticeGrowth = 2;
constexpr usize ContactNoticesPerNotifyBody = 4;

// 세 값 가운데 가장 큰 것이다(math::Max는 실수 전용).
constexpr usize LargestOf(usize a, usize b, usize c) noexcept {
    const usize ab = a > b ? a : b;
    return ab > c ? ab : c;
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
      defaultDegreesOfFreedom_(settings.defaultDegreesOfFreedom), queryHits_(allocator),
      seamOrder_(allocator) {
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
