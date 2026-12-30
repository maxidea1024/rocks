#pragma once

#include <Cloth/ClothSolverIterations.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <WorldIntegration/Components/ClothInteractor.h>

namespace rocks {

class SkeletalMeshClothInstance;

// 컴포넌트 천 시뮬레이션 전체의 interactor다(Docs/Design/ClothSimulation 13.6.6절 — UE
// UChaosClothingSimulationInteractor). 시뮬레이션 명령(다시 만들기·중력 override)과 solver 반복
// 설정을 쌓고, 천마다 ClothInteractor를 준다. 쌓은 명령은 컴포넌트가 다음 천 진행 전 동기화 때
// 한다(13.6.7절). 통계는 마지막 동기화 때 복사한 값이다.
//
// 사용 예(physics asset을 바꾼 뒤 충돌을 다시 읽고, 무중력 구역에서 중력을 끄기):
//   if (ClothSimulationInteractor* simulation = mesh.GetClothingSimulationInteractor()) {
//       simulation->PhysicsAssetUpdated();
//       if (auto enabled = simulation->EnableGravityOverride(Vec3d(0.0, 0.0, 0.0)); !enabled) {
//           ...  // 유한하지 않은 값
//       }
//   }
//
// 수명: 컴포넌트 천 인스턴스가 만들고 가진다(쓰는 쪽은 만들 수 없다). 받은 포인터는 인스턴스를 지울
// 때(RecreateClothingActors· ReleaseAllClothingResources·메시 교체)까지만 유효하다. 인스턴스의
// HardReset은 interactor와 쌓인 명령을 그대로 둔다. 스레드: 게임 스레드만. 명령은 쌓기만 하므로 천
// 작업이 도는 동안에도 부를 수 있다.
class ROCKS_WORLDINTEGRATION_API ClothSimulationInteractor {
public:
    ClothSimulationInteractor(const ClothSimulationInteractor&) = delete;
    ClothSimulationInteractor& operator=(const ClothSimulationInteractor&) = delete;

    // 다음 동기화에서 천을 같은 설정으로 다시 더해 충돌(physics asset)을 다시 읽는다(UE
    // PhysicsAssetUpdated → RefreshCloths). 실행 중 설정·반복 설정·진행 시간은 남고 backstop은 다시
    // 켜진다.
    void PhysicsAssetUpdated() noexcept;
    // 다음 동기화에서 천 시뮬레이션을 데이터 설정으로 다시 만든다(UE ClothConfigUpdated →
    // RefreshClothConfig). 실행 중 설정·반복 설정은 데이터 값으로 돌아간다. 같은 동기화의 천
    // interactor 값은 그 뒤에 쓴다.
    void ClothConfigUpdated() noexcept;
    // 천 interactor마다 SetAnimDriveLinear(stiffness)를 부른다(UE SetAnimDriveSpringStiffness — 천
    // interactor 값과 같은 줄에 서서 나중 값이 이긴다).
    // 오류: stiffness가 유한하지 않으면 InvalidArgument(아무것도 쌓지 않는다).
    Result<void> SetAnimDriveSpringStiffness(float stiffness) noexcept;
    // 컴포넌트 중력 override를 켠다(UE EnableGravityOverride, cm/s²). 켜져 있으면 World 중력 대신
    // 이 값을 쓰고 천 설정의 중력 override는 모두 무시한다. HardReset·PhysicsAssetUpdated 뒤에도
    // 남는다.
    // 오류: 값이 유한하지 않으면 InvalidArgument(쌓지 않는다).
    Result<void> EnableGravityOverride(const Vec3d& gravity) noexcept;
    // 컴포넌트 중력 override를 끈다(UE DisableGravityOverride).
    void DisableGravityOverride() noexcept;
    // solver 반복 설정이다(UE SetNumIterations·SetMaxNumIterations·SetNumSubsteps). 값은 자르지
    // 않고 쌓는다(solver가 쓸 때 자른다 — 9.4.1절).
    void SetNumIterations(int32 iterationCount = 1) noexcept;
    void SetMaxNumIterations(int32 maxIterationCount = 10) noexcept;
    void SetNumSubsteps(int32 subdivisionCount = 1) noexcept;

    // 마지막 동기화 때 복사한 통계다(13.6.7절 표 — UE GetNumCloths·GetNumKinematicParticles·
    // GetNumDynamicParticles·GetNumIterations·GetNumSubsteps·GetSimulationTime).
    int32 GetNumCloths() const noexcept {
        return lastClothCount_;
    }

    int32 GetNumKinematicParticles() const noexcept {
        return lastKinematicParticleCount_;
    }

    int32 GetNumDynamicParticles() const noexcept {
        return lastDynamicParticleCount_;
    }

    int32 GetNumIterations() const noexcept {
        return lastIterationCount_;
    }

    int32 GetNumSubsteps() const noexcept {
        return lastSubstepCount_;
    }

    // 천 진행 시간(ms, 지수 평활)이다.
    float GetSimulationTime() const noexcept {
        return lastSimulationTime_;
    }

    // 그 이름 천(ClothingData::name)의 interactor다. 없으면 null이다(UE는 아무 일도 안 하는 기본
    // 객체 — CXD49). 같은 이름 천이 여럿이면 마지막 천이다(UE 이름 map은 나중 천이 덮는다 —
    // 13.6.6절).
    ClothInteractor* GetClothingInteractor(Name clothingDataName) noexcept;

private:
    friend class SkeletalMeshClothInstance;

    // 천 인스턴스만 만든다(천 interactor 배열은 인스턴스가 처음 만들 때 채운다).
    explicit ClothSimulationInteractor(Allocator& allocator) noexcept;
    // 쌓은 반복 설정 칸을 solver에 넣고 비운다(13.6.7절 2).
    void ApplyIterations(ClothSolver& solver) noexcept;

    Array<ClothInteractor> cloths_;
    bool physicsAssetUpdated_ = false;
    bool clothConfigUpdated_ = false;
    // 중력 override 명령(마지막 명령이 이긴다)이다.
    bool gravityOverrideCommand_ = false;
    bool gravityOverrideEnabled_ = false;
    Vec3 gravityOverride_{0.0f, 0.0f, 0.0f};
    // 쌓은 반복 설정과 쓴 칸 표지다.
    ClothSolverIterations pendingIterations_;
    uint32 pendingIterationFields_ = 0;
    int32 lastClothCount_ = 0;
    int32 lastKinematicParticleCount_ = 0;
    int32 lastDynamicParticleCount_ = 0;
    int32 lastIterationCount_ = 0;
    int32 lastSubstepCount_ = 0;
    float lastSimulationTime_ = 0.0f;
};

} // namespace rocks
