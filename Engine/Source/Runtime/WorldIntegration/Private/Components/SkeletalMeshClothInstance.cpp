#include "SkeletalMeshClothInstance.h"

#include <Core/Assert.h>
#include <Cloth/ClothResultInput.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Function.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Clock.h>

#include "SkeletalMeshClothSettings.h"

// 천 시뮬레이션 인스턴스다(Docs/Design/ClothSimulation 13.3.5–13.3.8절·13.3.12절 — CX7b1b2a·CX7b2).
namespace rocks {

namespace {

constexpr LogCategory LogSkeletalMeshClothInstance{"WorldIntegration.SkeletalMeshCloth"};
// solver 배율 하한이다(UE UE_SMALL_NUMBER — float 1e-8f, 9.8.1절).
constexpr float ClothInstanceSmallScale = 1.0e-8f;
// 진행 시간 지수 평활 비율이다(UE SimulationTimeDecay — 13.6.7절).
constexpr float ClothInstanceSimulationTimeDecay = 0.03f;
constexpr double ClothInstanceNanosecondsPerMillisecond = 1.0e6;

} // namespace

Allocator& SkeletalMeshClothWorkerAllocator() noexcept {
    // 소멸하지 않는 정적 저장소다(프로세스 종료 때 남은 인스턴스가 있어도 할당기가 먼저 사라지지
    // 않게 — Navigation 모듈 할당기와 같은 방식).
    alignas(SystemAllocator) static unsigned char storage[sizeof(SystemAllocator)];
    static SystemAllocator* allocator = ::new (static_cast<void*>(storage)) SystemAllocator();
    return *allocator;
}

SkeletalMeshClothInstance::SkeletalMeshClothInstance(Allocator& allocator,
                                                     SharedPtr<const SkinnedMeshShared> mesh,
                                                     float maxPhysicsDelta) noexcept
    : allocator_(&allocator), mesh_(Move(mesh)), dataIndices_(allocator), lodHasCloth_(allocator),
      context_(allocator), external_(allocator), environmentOverlaps_(allocator),
      environmentBodies_(allocator), environmentPartComponents_(allocator),
      environmentParts_(allocator), environmentShapes_(allocator),
      maxPhysicsDelta_(maxPhysicsDelta), interactor_(allocator) {
    ROCKS_ASSERT(mesh_);
}

SkeletalMeshClothInstance::~SkeletalMeshClothInstance() noexcept {
    // 보호 장치다: 소유자가 먼저 합류하므로 보통 작업이 없다(13.3.12절). 남았으면 solver를 놓기
    // 전에 끝날 때까지 기다린다(되돌리지 않는다).
    if (task_.IsValid()) {
        // 게임 스레드에서 지운다(worker에서 지우면 WrongThread — 계약 위반).
        auto waited = task_.Wait();
        ROCKS_ASSERT(waited);
    }
}

bool SkeletalMeshClothInstance::UsesCloth(const SkinnedMeshShared& mesh) noexcept {
    for (const SkinnedMeshLodInfo& lod : mesh.lods) {
        if (!lod.clothDataIndices.IsEmpty()) {
            return true;
        }
    }

    return false;
}

Result<void> SkeletalMeshClothInstance::Create() noexcept {
    // 새 천(만들기·HardReset)의 결과는 앞 결과와 이어지지 않는다(천 14.3절).
    resultsDiscontinuous_ = true;
    const SkinnedMeshShared& mesh = *mesh_;
    // 쓰이는 천 표다(UE GetClothingAssetsInUse — 천 데이터 번호 순으로 더한다).
    Array<bool> used(*allocator_);
    if (!used.TryResize(mesh.cloth.Size()) || !lodHasCloth_.TryResize(mesh.lods.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize lod = 0; lod < mesh.lods.Size(); ++lod) {
        const Array<uint32>& indices = mesh.lods[lod].clothDataIndices;
        // 더하는 천은 쓰이는 천 전부라 섹션이 있는 LOD는 늘 매핑이 있다(UE EndCreateActor).
        lodHasCloth_[lod] = !indices.IsEmpty();
        for (const uint32 index : indices) {
            ROCKS_ASSERT(index < used.Size());
            used[index] = true;
        }
    }

    Allocator& workerAllocator = SkeletalMeshClothWorkerAllocator();
    auto solver = UniquePtr<ClothSolver>::TryMake(workerAllocator, workerAllocator);
    if (!solver) {
        return Result<void>::Failure(solver.Error());
    }

    solver_ = Move(solver.Value());
    dataIndices_.Clear();
    solverLocation_ = context_.componentToWorld.translation;
    solverRotation_ = context_.componentToWorld.rotation;
    solverScale_ =
        1.0 / static_cast<double>(math::Max(context_.geometryScale, ClothInstanceSmallScale));
    const ClothSolverFrame frame = MakeFrame();
    for (usize index = 0; index < used.Size(); ++index) {
        if (!used[index]) {
            continue;
        }

        const SkinnedMeshCloth& cloth = mesh.cloth[index];
        ROCKS_ASSERT(cloth.data);
        auto added =
            solver_->AddCloth(*cloth.data, frame, cloth.hasCollision ? &cloth.collision : nullptr);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        if (!dataIndices_.TryPushBack(static_cast<uint32>(index))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    // 천 interactor는 처음 만들 때만 만든다(UE CreateClothingInteractor — HardReset은 그대로).
    const bool first = !interactorCreated_;
    if (first) {
        Array<ClothInteractor>& cloths = interactor_.cloths_;
        if (!cloths.TryResize(dataIndices_.Size())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (uint32 cloth = 0; cloth < ClothCount(); ++cloth) {
            cloths[cloth].name_ = mesh.cloth[dataIndices_[cloth]].data->name;
            cloths[cloth].cloth_ = cloth;
        }

        interactorCreated_ = true;
    }

    ResetStats(first);
    if (first) {
        // UE 생성자의 이른 sync다(새 interactor라 명령은 없고 통계만 — 13.6.7절).
        CopyStats();
    }

    return Result<void>::Success();
}

void SkeletalMeshClothInstance::ResetStats(bool first) noexcept {
    // UE ResetStats 뒤 천마다 UpdateStats(더한 직후의 문맥 LOD 천 LOD 입자 수)다.
    statClothCount_ = static_cast<int32>(ClothCount());
    statKinematicParticleCount_ = 0;
    statDynamicParticleCount_ = 0;
    for (uint32 cloth = 0; cloth < ClothCount(); ++cloth) {
        const int32 lod = ClothLodFor(cloth, context_.lod);
        statKinematicParticleCount_ +=
            static_cast<int32>(solver_->KinematicParticleCount(cloth, lod));
        statDynamicParticleCount_ += static_cast<int32>(solver_->DynamicParticleCount(cloth, lod));
    }

    // 처음은 UE 통계 기본값(반복 설정 기본값과 같다), 그 뒤는 설정 값이다.
    const ClothSolverIterations iterations =
        first ? ClothSolverIterations{} : solver_->Iterations();
    statIterationCount_ = iterations.iterationCount;
    statSubstepCount_ = iterations.subdivisionCount;
    statSimulationTime_ = 0.0f;
}

void SkeletalMeshClothInstance::CopyStats() noexcept {
    interactor_.lastClothCount_ = statClothCount_;
    interactor_.lastKinematicParticleCount_ = statKinematicParticleCount_;
    interactor_.lastDynamicParticleCount_ = statDynamicParticleCount_;
    interactor_.lastIterationCount_ = statIterationCount_;
    interactor_.lastSubstepCount_ = statSubstepCount_;
    interactor_.lastSimulationTime_ = statSimulationTime_;
}

Result<void> SkeletalMeshClothInstance::RebuildCloths() noexcept {
    ROCKS_ASSERT(!task_.IsValid());
    Array<const ClothCollisionData*> collisions(*allocator_);
    if (!collisions.TryResize(ClothCount())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32 cloth = 0; cloth < ClothCount(); ++cloth) {
        const SkinnedMeshCloth& source = mesh_->cloth[dataIndices_[cloth]];
        collisions[cloth] = source.hasCollision ? &source.collision : nullptr;
    }

    // frame의 solver 원점·배율은 읽지 않는다(RebuildCloths가 지금 값을 쓴다).
    return solver_->RebuildCloths(MakeFrame(), collisions.View());
}

Result<void> SkeletalMeshClothInstance::SyncInteractor() noexcept {
    ROCKS_ASSERT(!task_.IsValid());
    ClothSimulationInteractor& interactor = interactor_;
    // 1. 시뮬레이션 명령(CXD49 — ClothConfigUpdated가 있으면 HardReset만).
    const bool hardReset = interactor.clothConfigUpdated_;
    const bool rebuild = interactor.physicsAssetUpdated_ && !hardReset;
    interactor.clothConfigUpdated_ = false;
    interactor.physicsAssetUpdated_ = false;
    if (interactor.gravityOverrideCommand_) {
        interactor.gravityOverrideCommand_ = false;
        gravityOverridden_ = interactor.gravityOverrideEnabled_;
        gravityOverride_ = interactor.gravityOverride_;
    }

    if (hardReset) {
        if (auto reset = HardReset(); !reset) {
            DiscardInteractorCommands();
            return reset;
        }
    } else if (rebuild) {
        if (auto rebuilt = RebuildCloths(); !rebuilt) {
            DiscardInteractorCommands();
            return rebuilt;
        }
    }

    // 천 reset·teleport 명령은 결과를 끊는다(천 14.3절 — 렌더 이전 = 현재).
    for (const ClothInteractor& cloth : interactor.cloths_) {
        if (cloth.resetPending_ || cloth.teleportPending_) {
            resultsDiscontinuous_ = true;
        }
    }

    // 2. 반복 설정, 3. 통계, 4. 천 명령·설정이다.
    interactor.ApplyIterations(*solver_);
    CopyStats();
    ErrorCode failed = ErrorCode::None;
    for (uint32 cloth = 0; cloth < ClothCount(); ++cloth) {
        const ClothConfig& config = mesh_->cloth[dataIndices_[cloth]].data->config;
        // 실패해도 남은 천의 표지를 비운다(UE Commands.Reset). 첫 오류를 돌려준다.
        if (auto applied = interactor.cloths_[cloth].Apply(*solver_, config);
            !applied && failed == ErrorCode::None) {
            failed = applied.Error();
        }
    }

    return failed == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(failed);
}

void SkeletalMeshClothInstance::DiscardInteractorCommands() noexcept {
    interactor_.pendingIterationFields_ = 0;
    for (ClothInteractor& cloth : interactor_.cloths_) {
        cloth.pendingFields_ = 0;
        cloth.resetPending_ = false;
        cloth.teleportPending_ = false;
    }
}

int32 SkeletalMeshClothInstance::ClothLodFor(uint32 cloth, int32 lod) const noexcept {
    const ClothingData& data = *mesh_->cloth[dataIndices_[cloth]].data;
    if (lod < 0 || static_cast<usize>(lod) >= data.lodMap.Size()) {
        return ClothNoLod;
    }

    const int32 clothLod = data.lodMap[static_cast<usize>(lod)];
    return clothLod >= 0 && static_cast<usize>(clothLod) < data.lods.Size() ? clothLod : ClothNoLod;
}

bool SkeletalMeshClothInstance::ShouldSimulateLod(int32 lod) const noexcept {
    if (lod < 0 || static_cast<usize>(lod) >= lodHasCloth_.Size() ||
        !lodHasCloth_[static_cast<usize>(lod)]) {
        return false;
    }

    for (uint32 cloth = 0; cloth < ClothCount(); ++cloth) {
        const int32 clothLod = ClothLodFor(cloth, lod);
        if (clothLod != ClothNoLod && !mesh_->cloth[dataIndices_[cloth]]
                                           .data->lods[static_cast<usize>(clothLod)]
                                           .simMesh.positions.IsEmpty()) {
            return true;
        }
    }

    return false;
}

ClothSolverFrame SkeletalMeshClothInstance::MakeFrame() const noexcept {
    namespace settings = skeletal_mesh_cloth_settings;
    ClothSolverFrame frame;
    frame.deltaTime = context_.deltaTime;
    frame.teleportMode = context_.teleportMode;
    frame.velocityScale = context_.velocityScale;
    frame.timeStepSmoothing = settings::TimeStepSmoothingVar.Get();
    frame.maxRelativeVelocity = settings::MaxVelocityVar.Get();
    frame.globalMaxLinearVelocity = settings::GlobalMaxLinearVelocityVar.Get();
    frame.globalMaxLinearAcceleration = settings::GlobalMaxLinearAccelerationVar.Get();
    frame.globalMaxAngularVelocity = settings::GlobalMaxAngularVelocityVar.Get();
    frame.globalMaxAngularAcceleration = settings::GlobalMaxAngularAccelerationVar.Get();
    frame.boneMatrices = context_.boneMatrices.View();
    frame.boneTransforms = context_.boneTransforms.View();
    // 외부 충돌(13.4.5절 — 원천·환경). 빈 목록은 null과 같다(11.7.1절).
    frame.externalCollisions = &external_;
    frame.componentToWorld = context_.componentToWorld;
    frame.solverOrigin = context_.componentToWorld.translation;
    frame.solverScale = solverScale_;
    // 컴포넌트 중력 override는 천 설정 override를 모두 끈다(UE SetGravity(override)·
    // EnableClothGravityOverride(false) — 13.6.6절).
    frame.gravity = gravityOverridden_ ? gravityOverride_ : context_.gravity;
    frame.clothGravityOverrideAllowed = !gravityOverridden_;
    frame.gravityMultiplier = settings::GravityMultiplierVar.Get();
    frame.timeDependentIterations = !settings::DisableTimeDependentIterationsVar.Get();
    // UE MeshScale = (float)world scale GetMax() × (1 / LocalSpaceScale)(9.6.2절 반올림 순서).
    const Vec3d& scale = context_.componentToWorld.scale;
    const float maxScale = static_cast<float>(math::Max(math::Max(scale.x, scale.y), scale.z));
    frame.meshScale = static_cast<float>(static_cast<double>(maxScale) * (1.0 / solverScale_));
    frame.maxDistanceScale = context_.maxDistanceScale;
    frame.pointBasedWindDisablesAerodynamics = settings::LegacyDisablesAccurateWindVar.Get();
    frame.triangleIntersectionMaxDelta = settings::TriangleIntersectionMaxDeltaVar.Get();
    return frame;
}

bool SkeletalMeshClothInstance::PrepareStep() noexcept {
    ROCKS_ASSERT(!task_.IsValid());
    stepPrepared_ = false;
    stepError_ = ErrorCode::None;
    if (!ShouldSimulateLod(context_.lod)) {
        // UE ForceClothNextUpdateTeleportAndReset_AnyThread → Cloth->Reset()(CXD33).
        resetPending_ = true;
        return false;
    }

    for (uint32 cloth = 0; cloth < ClothCount(); ++cloth) {
        // 범위 밖 LOD는 ClothLodFor가 ClothNoLod로 바꿔 실패하지 않는다.
        (void)solver_->SetActiveLod(cloth, ClothLodFor(cloth, context_.lod));
    }

    // 본이 없는 문맥은 진행하지 않는다(UE zero bones — 13.3.6절 5). delta 0은 UE도 돌아간다.
    if (context_.boneTransforms.IsEmpty() || context_.deltaTime == 0.0f) {
        return false;
    }

    // CVar는 게임 스레드 snapshot에서 읽는다(worker에서는 기본값 — 13.3.12절 1).
    frame_ = MakeFrame();
    if (resetPending_ && frame_.teleportMode < ClothTeleportMode::TeleportAndReset) {
        frame_.teleportMode = ClothTeleportMode::TeleportAndReset;
    }

    // teleport·reset 진행의 결과는 앞 결과와 이어지지 않는다(천 14.3절).
    if (frame_.teleportMode != ClothTeleportMode::None) {
        resultsDiscontinuous_ = true;
    }

    resetPending_ = false;
    stepPrepared_ = true;
    return true;
}

void SkeletalMeshClothInstance::RunStep() noexcept {
    ROCKS_ASSERT(stepPrepared_);
    const uint64 started = platform::MonotonicNanoseconds();
    auto stepped = solver_->Step(frame_);
    stepError_ = stepped ? ErrorCode::None : stepped.Error();
    if (stepped || stepError_ == ErrorCode::OutOfMemory) {
        // 진행한 frame의 L·회전이 solver 공간이 된다(UE SetLocalSpaceLocation·Rotation).
        solverLocation_ = frame_.solverOrigin;
        solverRotation_ = frame_.componentToWorld.rotation;
        // 통계(UE Simulate_AnyThread 끝): 쓴 반복 수와 지수 평활 진행 시간(ms)이다.
        statIterationCount_ = static_cast<int32>(solver_->LastIterationCount());
        const float current =
            static_cast<float>(static_cast<double>(platform::MonotonicNanoseconds() - started) /
                               ClothInstanceNanosecondsPerMillisecond);
        const float previous = statSimulationTime_;
        statSimulationTime_ =
            previous != 0.0f ? previous + (current - previous) * ClothInstanceSimulationTimeDecay
                             : current;
    }
}

void SkeletalMeshClothInstance::BeginCompletion(bool joinsInTick) noexcept {
    ROCKS_ASSERT(!completionPending_ && !task_.IsValid());
    completionPending_ = true;
    joinsInTick_ = joinsInTick;
}

Result<void> SkeletalMeshClothInstance::Submit(WorkerScheduler& scheduler) noexcept {
    ROCKS_ASSERT(completionPending_ && stepPrepared_ && !task_.IsValid());
    // body는 이 인스턴스의 RunStep만 부른다(컴포넌트·World는 만지지 않는다). 인스턴스는 합류나
    // 소멸자 기다림까지 산다.
    auto body = Function<void(WorkerTaskContext&)>::TryCreate(
        SkeletalMeshClothWorkerAllocator(), [this](WorkerTaskContext&) noexcept { RunStep(); });
    if (!body) {
        return Result<void>::Failure(body.Error());
    }

    auto submitted = scheduler.Submit(Move(body.Value()));
    if (!submitted) {
        return Result<void>::Failure(submitted.Error());
    }

    task_ = Move(submitted.Value());
    return Result<void>::Success();
}

SkeletalMeshClothJoin SkeletalMeshClothInstance::Join() noexcept {
    SkeletalMeshClothJoin joined;
    if (!completionPending_) {
        return joined;
    }

    completionPending_ = false;
    if (task_.IsValid()) {
        // 게임 스레드라 WrongThread가 나지 않는다(계약 — 13.3.12절 합류).
        auto waited = task_.Wait();
        ROCKS_ASSERT(waited);
        auto status = task_.Status();
        ROCKS_ASSERT(status);
        task_.Reset();
        if (status.Value().state != WorkerTaskState::Succeeded) {
            joined.notRun = status.Value().error != ErrorCode::None ? status.Value().error
                                                                    : ErrorCode::Cancelled;
            stepPrepared_ = false;
            // 돌지 못한 frame의 reset 요청(컴포넌트 모드·CXD33)은 이미 지웠으므로 되살린다.
            if (frame_.teleportMode >= ClothTeleportMode::TeleportAndReset) {
                resetPending_ = true;
            }

            return joined;
        }
    }

    // Step이 없었으면(LOD 진행 안 함·본 없음·delta 0) 되돌린다(UE도 그 프레임 결과를 다시 쓴다).
    if (!stepPrepared_) {
        joined.writeback = true;
        return joined;
    }

    stepPrepared_ = false;
    if (stepError_ == ErrorCode::None) {
        joined.writeback = true;
    } else if (stepError_ == ErrorCode::OutOfMemory) {
        // 자기 충돌 구 늘리기 실패도 진행한 결과다(12.3.6절 — CXD34).
        Log::Warning(LogSkeletalMeshClothInstance,
                     "Cloth simulation step ran out of memory: {Error}", ErrorCodeName(stepError_));
        joined.writeback = true;
    } else {
        Log::Error(LogSkeletalMeshClothInstance, "Cloth simulation step failed: {Error}",
                   ErrorCodeName(stepError_));
    }

    return joined;
}

void SkeletalMeshClothInstance::ClearResults(Span<ClothSimResult> results) noexcept {
    ROCKS_ASSERT(!task_.IsValid());
    for (ClothSimResult& result : results) {
        result.positions.Clear();
        result.normals.Clear();
    }

    bounds_ = MeasureBounds();
}

bool SkeletalMeshClothInstance::Writeback(Span<const Transform3f> componentSpace,
                                          Span<const int32> leaderBoneMap,
                                          Span<ClothSimResult> results) noexcept {
    ClearResults(results);
    if (!ShouldSimulateLod(context_.lod)) {
        return false;
    }

    ClothResultInput input;
    input.componentToWorld = context_.componentToWorld;
    input.componentSpaceTransforms = componentSpace;
    input.leaderBoneMap = leaderBoneMap;
    for (uint32 cloth = 0; cloth < ClothCount(); ++cloth) {
        const uint32 index = dataIndices_[cloth];
        ROCKS_ASSERT(index < results.Size());
        // 기준 본이 범위 밖이면 UE처럼 남은 천을 건너뛴다(ChaosClothingSimulation.cpp:734–741 —
        // 앞 천 결과는 남는다, CXD25). GetResult의 다른 InvalidArgument(비유한 transform 등)와
        // 섞이지 않게 여기서 먼저 본다.
        if (!ReferenceBoneInRange(index, componentSpace, leaderBoneMap)) {
            return true;
        }

        auto written = solver_->GetResult(cloth, input, results[index]);
        if (written) {
            continue;
        }

        Log::Error(LogSkeletalMeshClothInstance,
                   "Cloth {Cloth} simulation result could not be read: {Error}", index,
                   ErrorCodeName(written.Error()));
    }

    return false;
}

Result<void> SkeletalMeshClothInstance::HardReset() noexcept {
    // 천을 모두 지우고 같은 쓰이는 천을 다시 더한다(UE RefreshClothConfig). 다음 진행은 새 천이라
    // 활성 LOD가 바뀌어 reset한다.
    ROCKS_ASSERT(!task_.IsValid());
    solver_.Reset();
    resetPending_ = false;
    // 기준 본 Warning도 다시 낸다(UE ResetStats — ChaosClothingSimulation.cpp RefreshClothConfig).
    invalidReferenceBoneReported_ = false;
    return Create();
}

bool SkeletalMeshClothInstance::ReferenceBoneInRange(
    uint32 dataIndex, Span<const Transform3f> componentSpace,
    Span<const int32> leaderBoneMap) const noexcept {
    ROCKS_ASSERT(dataIndex < mesh_->cloth.Size() && mesh_->cloth[dataIndex].data);
    int32 bone = mesh_->cloth[dataIndex].data->referenceBoneIndex;
    if (!leaderBoneMap.IsEmpty()) {
        if (bone < 0 || static_cast<usize>(bone) >= leaderBoneMap.Size()) {
            return false;
        }

        bone = leaderBoneMap[static_cast<usize>(bone)];
    }

    return bone >= 0 && static_cast<usize>(bone) < componentSpace.Size();
}

BoxSphereBounds<double> SkeletalMeshClothInstance::MeasureBounds() const noexcept {
    if (!ShouldSimulateLod(context_.lod)) {
        return {};
    }

    // UE Bounds.TransformBy(FTransform(R, L).Inverse()) — 역은 회전 R⁻¹, 이동 R⁻¹(−L), scale 1이다.
    const Quatd inverseRotation = solverRotation_.Conjugate();
    const Transform inverse(inverseRotation, inverseRotation.RotateVector(-solverLocation_),
                            Vec3d::One());
    return TransformBoxSphereBounds(solver_->CalculateBounds(), inverse.ToMatrix());
}

} // namespace rocks
