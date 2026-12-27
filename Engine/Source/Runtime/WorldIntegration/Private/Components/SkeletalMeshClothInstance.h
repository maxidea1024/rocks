#pragma once

#include <Cloth/ClothCollisionData.h>
#include <Cloth/ClothEnvironmentBody.h>
#include <Cloth/ClothSimResult.h>
#include <Cloth/ClothSolver.h>
#include <Core/Assert.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/BoxSphereBounds.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <PhysicsAssets/SimpleCollision.h>
#include <Task/WorkerScheduler.h>
#include <World/Physics/OverlapResult.h>
#include <World/Physics/PhysicsBodyHandle.h>
#include <WorldIntegration/Components/ClothSimulationInteractor.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>

#include "SkeletalMeshClothContext.h"

// 컴포넌트 하나의 천 시뮬레이션 인스턴스다(Docs/Design/ClothSimulation 13.3.5–13.3.8절 — UE
// FClothingSimulationInstance와 Chaos FClothingSimulation). solver 하나에 메시의 쓰이는 천을
// 더하고, 문맥으로 진행해 결과를 꺼낸다. WorldIntegration 비공개 타입이다.
//
// 사용 예:
//   SkeletalMeshClothInstance instance(allocator, mesh, scene.MaxPhysicsDeltaTime());
//   // 컴포넌트가 instance.Context()를 초기화 갈래로 채운다(본 행렬 항등).
//   if (auto created = instance.Create(); !created) { ... }
//   // 프레임마다: 합류 → 문맥 채우기 → 시작(PrepareStep·BeginCompletion → Submit 또는 RunStep)
//   // → 합류 자리에서 Join이 참이면 Writeback.
//   if (instance.PrepareStep()) {
//       instance.BeginCompletion(joinsInTick);
//       if (!instance.Submit(scheduler)) {
//           instance.RunStep();
//       }
//   } else {
//       instance.BeginCompletion(joinsInTick);
//   }
//   if (instance.Join().writeback) {
//       instance.Writeback(component.ComponentSpaceTransforms(), {}, results.View());
//   }
//
// 수명: 로드 사본을 들고 있어 solver가 가리키는 천 데이터가 인스턴스보다 오래 산다. 소멸자는 남은
// 작업을 기다린다(되돌리지 않는다 — 소유자가 먼저 합류한다).
// 스레드: RunStep만 worker에서 돈다. 나머지는 게임 스레드다. 작업이 도는 동안 게임 스레드는
// 문맥·solver를 쓰지 않고 solver를 읽지 않는다(13.3.12절 진행 중 규칙).
namespace rocks {

// worker에서 할당·해제하는 천 solver와 작업 body의 프로세스 수명 할당기다(CXD38 — 스레드 안전,
// 소멸하지 않는 정적 저장소). World allocator는 게임 스레드 계약이라 worker에서 쓰지 않는다.
Allocator& SkeletalMeshClothWorkerAllocator() noexcept;

// 합류 결과다(13.3.12절).
struct SkeletalMeshClothJoin {
    // 되돌려야 하면 참이다(마무리 규칙 — CXD34).
    bool writeback = false;
    // 작업이 돌지 못했으면(Cancelled) 그 오류다(None이면 돌았거나 작업이 없었다).
    ErrorCode notRun = ErrorCode::None;
};

class ROCKS_WORLDINTEGRATION_API SkeletalMeshClothInstance {
public:
    SkeletalMeshClothInstance(Allocator& allocator, SharedPtr<const SkinnedMeshShared> mesh,
                              float maxPhysicsDelta) noexcept;

    ~SkeletalMeshClothInstance() noexcept;
    SkeletalMeshClothInstance(const SkeletalMeshClothInstance&) = delete;
    SkeletalMeshClothInstance& operator=(const SkeletalMeshClothInstance&) = delete;

    // 메시에 쓰이는 천(어느 LOD clothDataIndices에 있는 천 데이터)이 있는지다(UE
    // GetClothingAssetsInUse가 비지 않음).
    static bool UsesCloth(const SkinnedMeshShared& mesh) noexcept;

    // 쓰이는 천을 천 데이터 번호 순으로 더하고 LOD 매핑 표를 만든다(13.3.5절 5–7). 문맥은 초기화
    // 갈래로 채워져 있어야 한다(본 행렬 항등, delta 0). 첫 천의 solver 공간은 L = 문맥 컴포넌트
    // 위치, s = 1 / max(geometryScale, 1e-8f)다. 처음 만들 때 interactor를 만들고 통계를 복사한다
    // (UE 생성자의 이른 sync — 13.6.7절). 통계는 다시 센다(UE ResetStats·UpdateStats).
    //
    // 오류: solver 할당 실패(OutOfMemory), AddCloth 오류(InvalidArgument·OutOfMemory — CXD31).
    // 실패하면 인스턴스를 버려야 한다.
    Result<void> Create() noexcept;

    // 쓰기용 문맥은 작업이 없을 때만 준다(진행 중 규칙 — 13.3.12절).
    SkeletalMeshClothContext& Context() noexcept {
        ROCKS_ASSERT(!task_.IsValid());
        return context_;
    }

    const SkeletalMeshClothContext& Context() const noexcept {
        return context_;
    }

    // 외부 충돌 목록이다(UE 인스턴스 ExternalCollisions — 13.4.5절). frame.externalCollisions가
    // 가리킨다. 쓰기용은 작업이 없을 때만 준다.
    ClothCollisionData& ExternalCollisions() noexcept {
        ROCKS_ASSERT(!task_.IsValid());
        return external_;
    }

    const ClothCollisionData& ExternalCollisions() const noexcept {
        return external_;
    }

    // 환경 질의 결과 작업 배열이다(13.4.7절 — 모을 때마다 비우고 다시 쓴다, 용량을 둔다).
    Array<OverlapResult>& EnvironmentOverlaps() noexcept {
        return environmentOverlaps_;
    }

    // weld 모으기 작업 배열이다(13.4.8절 — 같은 용법). 다룬 body, 부분 컴포넌트, 부분 입력이다.
    Array<PhysicsBodyHandle>& EnvironmentBodies() noexcept {
        return environmentBodies_;
    }

    Array<ObjectHandle>& EnvironmentPartComponents() noexcept {
        return environmentPartComponents_;
    }

    Array<ClothEnvironmentBody>& EnvironmentParts() noexcept {
        return environmentParts_;
    }

    // 형상 컴포넌트 원소 사본이다(부분마다 하나 — 줄이지 않고 앞에서부터 다시 쓴다).
    Array<SimpleCollision>& EnvironmentShapes() noexcept {
        return environmentShapes_;
    }

    // 만들 때 읽은 최대 물리 delta(초)다.
    float MaxPhysicsDelta() const noexcept {
        return maxPhysicsDelta_;
    }

    // 인스턴스가 든 로드 사본이다.
    const SkinnedMeshShared& Mesh() const noexcept {
        return *mesh_;
    }

    // 더한 천 수와 천마다 메시 천 데이터 번호다.
    uint32 ClothCount() const noexcept {
        return static_cast<uint32>(dataIndices_.Size());
    }

    uint32 ClothDataIndex(uint32 cloth) const noexcept {
        return dataIndices_[cloth];
    }

    // 그 메시 LOD를 진행하는지다(UE ShouldSimulateLOD): LOD 매핑 표가 참 ∧ 그 LOD의 lodMap 천
    // LOD가 범위 안이고 입자가 있는 천이 하나 이상.
    bool ShouldSimulateLod(int32 lod) const noexcept;

    // 진행 준비다(게임 스레드 — 13.3.12절 1, UE 인스턴스 Simulate 앞부분). 문맥 LOD를 진행하지
    // 않으면 다음 진행 frame의 teleport 모드를 최소 TeleportAndReset로 올리고(CXD33) 거짓이다.
    // 아니면 천마다 활성 LOD를 두고, 본이 없거나 delta 0이면 거짓이다. 그 밖에는 frame(CVar 값
    // 포함)을 만들어 두고 참이다(RunStep이 그 frame으로 진행한다).
    bool PrepareStep() noexcept;
    // 준비한 frame으로 Step한다(어느 스레드든 — 13.3.12절 2). solver 회전·L을 기록하고 오류를
    // 둔다. 로그는 내지 않는다(Join이 낸다). PrepareStep이 참을 돌려준 뒤 한 번만 부른다.
    void RunStep() noexcept;
    // 마무리 대기를 켠다(13.3.12절 대기 상태). joinsInTick은 1번 항목이 합류할지다(시작 때
    // 기다림 값). PrepareStep 뒤 Submit·RunStep 전에 부른다.
    void BeginCompletion(bool joinsInTick) noexcept;
    // RunStep을 worker 작업으로 보낸다. 실패하면(시작 전·종료 중 ShuttingDown,
    // CapacityExceeded, 할당 실패) 작업이 없고 호출자가 RunStep을 바로 부른다.
    Result<void> Submit(WorkerScheduler& scheduler) noexcept;
    // 마무리 대기인지와 1번 항목이 합류할지다.
    bool CompletionPending() const noexcept {
        return completionPending_;
    }
    bool JoinsInTick() const noexcept {
        return joinsInTick_;
    }
    // 마무리를 기다려 끝낸다(게임 스레드 — 13.3.12절 합류·3). 작업이 있으면 끝날 때까지
    // 기다린다. Step 오류가 OutOfMemory면 Warning, 다른 오류면 Error다(CXD34). 마무리 대기가
    // 아니면 아무것도 안 한다(되돌림 없음).
    SkeletalMeshClothJoin Join() noexcept;
    // 제출 실패를 이 인스턴스에서 처음 알리는지다(처음이면 참 — 다음부터 거짓, CXD38).
    bool MarkSubmitFailureReported() noexcept {
        const bool first = !submitFailureReported_;
        submitFailureReported_ = true;
        return first;
    }

    // 0번 항목이 시작을 1번 항목에 넘겼는지다(물리 섞기 — CXD14).
    bool StartDeferred() const noexcept {
        return startDeferred_;
    }
    void SetStartDeferred(bool deferred) noexcept {
        startDeferred_ = deferred;
    }
    // 결과를 results(메시 천 데이터 번호 순)에 쓴다(13.3.8절·13.5.2절 — UE AppendSimulationData).
    // ClearResults 뒤, 문맥 LOD를 진행하면 천마다 출력 공간 결과를 쓴다. componentSpace는 지금
    // 컴포넌트 공간 transform(leader pose면 leader 것)이고 leaderBoneMap은 leader 본 표(아니면
    // 빈다)다. 기준 본이 범위 밖이면(ReferenceBoneInRange 거짓) UE처럼 그 천과 남은 천을 건너뛰고
    // 참을 돌려준다(Warning은 호출자 — 인스턴스마다 한 번, HardReset이 다시 켠다). GetResult
    // 오류는 그 천을 비우고 Error다.
    bool Writeback(Span<const Transform3f> componentSpace, Span<const int32> leaderBoneMap,
                   Span<ClothSimResult> results) noexcept;
    // 결과를 모두 비우고 bounds를 잰다(leader 본 표가 빈 되돌림 — 13.5.2절).
    void ClearResults(Span<ClothSimResult> results) noexcept;
    // 기준 본 범위 밖 Warning을 처음 낼 차례면 참이다(UE bHasInvalidReferenceBoneTransforms).
    bool MarkInvalidReferenceBoneReported() noexcept {
        const bool first = !invalidReferenceBoneReported_;
        invalidReferenceBoneReported_ = true;
        return first;
    }

    // 다음 되돌림 결과가 앞 결과와 이어지지 않는지 읽고 지운다(천 14.3절 — 렌더 이전 = 현재).
    // 만들기·HardReset, teleport·reset 진행 frame, interactor 천 reset·teleport가 세운다.
    bool TakeResultsDiscontinuous() noexcept {
        const bool value = resultsDiscontinuous_;
        resultsDiscontinuous_ = false;
        return value;
    }

    // solver를 새로 만들어 같은 천을 지금 문맥으로 다시 더한다(UE HardResetSimulation → Chaos
    // RefreshClothConfig — 13.3.5절). L은 문맥 컴포넌트 위치, s는 문맥 geometryScale로 다시
    // 계산한다. 오류는 Create와 같다(실패하면 인스턴스를 버려야 한다).
    Result<void> HardReset() noexcept;

    // solver를 읽는다(진단·시험 — 작업이 없을 때만, 13.3.12절 진행 중 규칙). Create 뒤에만 있다.
    const ClothSolver& Solver() const noexcept {
        ROCKS_ASSERT(solver_ && !task_.IsValid());
        return *solver_;
    }

    // 컴포넌트 interactor다(13.6.4절). 인스턴스와 수명이 같다(HardReset은 그대로 둔다).
    ClothSimulationInteractor& Interactor() noexcept {
        return interactor_;
    }

    // interactor에 쌓인 명령을 한다(UE SyncClothingInteractor — 13.6.7절 차례: 시뮬레이션 명령 →
    // 반복 설정 → 통계 복사 → 천 명령·설정). 작업이 없을 때 게임 스레드에서 부른다. 오류는
    // HardReset·RebuildCloths·천 설정 오류다(실패하면 인스턴스를 버려야 한다 — CXD31). 표지는
    // 실패해도 비운다.
    Result<void> SyncInteractor() noexcept;

    // 컴포넌트 공간 천 bounds다(UE 인스턴스 GetBounds — 13.3.10절). 마지막 되돌림 때 잰 값이다
    // (진행 중 solver를 읽지 않는다 — CXD37). 되돌림 전이면 빈 bounds(원점 0, 크기 0)다.
    const BoxSphereBounds<double>& Bounds() const noexcept {
        return bounds_;
    }

private:
    // 문맥과 CVar로 solver frame을 채운다(9.2.1절 표). boneMatrices·boneTransforms는 문맥 배열을
    // 가리킨다.
    ClothSolverFrame MakeFrame() const noexcept;
    // 지금 solver로 bounds를 잰다. 문맥 LOD를 진행하지 않으면 빈 bounds다. 아니면 solver 월드
    // bounds를 (solver 회전, L)⁻¹로 옮긴다(LocalSpaceScale은 걸지 않는다 — UE 주석).
    BoxSphereBounds<double> MeasureBounds() const noexcept;
    // 천 데이터 dataIndex의 기준 본(leaderBoneMap이 있으면 그 표를 거친 번호)이 componentSpace
    // 안인지다(UE ComponentSpaceTransforms.IsValidIndex — 13.5.2절 4).
    bool ReferenceBoneInRange(uint32 dataIndex, Span<const Transform3f> componentSpace,
                              Span<const int32> leaderBoneMap) const noexcept;
    // 천 cloth의 메시 LOD lod 천 LOD다(UE GetLODIndexFromOwnerLODIndex — 범위 밖은 ClothNoLod).
    int32 ClothLodFor(uint32 cloth, int32 lod) const noexcept;
    // 같은 천을 같은 설정으로 다시 더한다(UE RefreshPhysicsAsset → RefreshCloths — 13.6.3절).
    // 충돌은 로드 사본의 천 충돌이다.
    Result<void> RebuildCloths() noexcept;
    // 통계를 다시 센다(13.6.7절 표 — 만들기·HardReset). first면 반복·substep 수는 1이다(UE
    // Initialize의 ResetStats는 solver 설정 전).
    void ResetStats(bool first) noexcept;
    // 통계를 interactor에 복사한다.
    void CopyStats() noexcept;
    // 쌓인 반복·천 명령 표지를 모두 비운다(동기화 실패 — 13.6.7절 5).
    void DiscardInteractorCommands() noexcept;

    // 게임 스레드 전용 배열(문맥·표)의 allocator다. solver와 작업 body는 worker에서도
    // 할당·해제하므로 스레드 안전한 SkeletalMeshClothWorkerAllocator를 쓴다(CXD38).
    Allocator* allocator_;
    SharedPtr<const SkinnedMeshShared> mesh_;
    UniquePtr<ClothSolver> solver_;
    // solver 천 번호 → 메시 천 데이터 번호다.
    Array<uint32> dataIndices_;
    // 메시 LOD마다 더한 천의 섹션이 있는지다(UE LODHasAnyRenderClothMappingData).
    Array<bool> lodHasCloth_;
    SkeletalMeshClothContext context_;
    // 외부 충돌 목록이다(게임 스레드가 합류 뒤에만 쓰고 worker는 진행 중 읽기만 한다).
    ClothCollisionData external_;
    Array<OverlapResult> environmentOverlaps_;
    Array<PhysicsBodyHandle> environmentBodies_;
    Array<ObjectHandle> environmentPartComponents_;
    Array<ClothEnvironmentBody> environmentParts_;
    Array<SimpleCollision> environmentShapes_;
    float maxPhysicsDelta_ = 0.0f;
    // solver 공간 배율 s다(만들 때 정하고 수명 동안 상수 — 9.8.1절).
    double solverScale_ = 1.0;
    // solver 공간 원점 L과 회전(UE LocalSpaceLocation·LocalSpaceRotation — 만들기·HardReset·진행한
    // 프레임의 문맥 컴포넌트 위치·회전)이다.
    Vec3d solverLocation_{0.0, 0.0, 0.0};
    Quatd solverRotation_ = Quatd::Identity();
    // 다음 진행 frame을 reset으로 올린다(CXD33).
    bool resetPending_ = false;
    // 다음 되돌림 결과가 앞 결과와 이어지지 않는다(TakeResultsDiscontinuous).
    bool resultsDiscontinuous_ = false;
    // 준비한 frame과 진행 결과다(13.3.12절). stepPrepared_는 이번 대기에 Step이 있는지다.
    ClothSolverFrame frame_;
    ErrorCode stepError_ = ErrorCode::None;
    bool stepPrepared_ = false;
    // 진행 작업 handle(바로 진행이면 빈다)과 대기 표지다.
    WorkerTaskHandle task_;
    bool completionPending_ = false;
    bool joinsInTick_ = false;
    bool startDeferred_ = false;
    bool submitFailureReported_ = false;
    bool invalidReferenceBoneReported_ = false;
    // 마지막 되돌림 때 잰 bounds다.
    BoxSphereBounds<double> bounds_;
    // interactor와 만들었는지 표지다(처음 Create에서 천 interactor를 만든다).
    ClothSimulationInteractor interactor_;
    bool interactorCreated_ = false;
    // 컴포넌트 중력 override다(UE FClothingSimulation bUseGravityOverride·GravityOverride —
    // HardReset·RebuildCloths가 건드리지 않는다).
    bool gravityOverridden_ = false;
    Vec3 gravityOverride_{0.0f, 0.0f, 0.0f};
    // 통계다(UE FClothingSimulation 통계 칸). 진행 값(반복 수·시간)은 RunStep이 쓰고 동기화가
    // 합류 뒤 읽는다(13.3.12절 진행 중 규칙).
    int32 statClothCount_ = 0;
    int32 statKinematicParticleCount_ = 0;
    int32 statDynamicParticleCount_ = 0;
    int32 statIterationCount_ = 0;
    int32 statSubstepCount_ = 0;
    float statSimulationTime_ = 0.0f;
};

} // namespace rocks
