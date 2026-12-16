#pragma once

#include <Cloth/ClothSimResult.h>
#include <Cloth/ClothSolver.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/BoxSphereBounds.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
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
//   // 프레임마다: 문맥 채우기 → Simulate → 참이면 Writeback.
//   if (instance.Simulate()) {
//       instance.Writeback(component.ComponentSpaceTransforms(), results.View());
//   }
//
// 수명: 로드 사본을 들고 있어 solver가 가리키는 천 데이터가 인스턴스보다 오래 산다.
// 스레드: 게임 스레드(CX7b1 — worker 진행은 CX7b2).
namespace rocks {

class SkeletalMeshClothInstance {
public:
    SkeletalMeshClothInstance(Allocator& allocator, SharedPtr<const SkinnedMeshShared> mesh,
                              float maxPhysicsDelta) noexcept;

    SkeletalMeshClothInstance(const SkeletalMeshClothInstance&) = delete;
    SkeletalMeshClothInstance& operator=(const SkeletalMeshClothInstance&) = delete;

    // 메시에 쓰이는 천(어느 LOD clothDataIndices에 있는 천 데이터)이 있는지다(UE
    // GetClothingAssetsInUse가 비지 않음).
    static bool UsesCloth(const SkinnedMeshShared& mesh) noexcept;

    // 쓰이는 천을 천 데이터 번호 순으로 더하고 LOD 매핑 표를 만든다(13.3.5절 5–7). 문맥은 초기화
    // 갈래로 채워져 있어야 한다(본 행렬 항등, delta 0). 첫 천의 solver 공간은 L = 문맥 컴포넌트
    // 위치, s = 1 / max(geometryScale, 1e-8f)다.
    //
    // 오류: solver 할당 실패(OutOfMemory), AddCloth 오류(InvalidArgument·OutOfMemory — CXD31).
    // 실패하면 인스턴스를 버려야 한다.
    Result<void> Create() noexcept;

    SkeletalMeshClothContext& Context() noexcept {
        return context_;
    }

    const SkeletalMeshClothContext& Context() const noexcept {
        return context_;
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

    // 문맥으로 한 번 진행한다(13.3.7절 6 — UE 인스턴스 Simulate). 문맥 LOD를 진행하지 않으면
    // 다음 진행 frame의 teleport 모드를 최소 TeleportAndReset로 올린다(CXD33). Step 오류가
    // OutOfMemory면 Warning, 다른 오류면 Error다(CXD34). 되돌림을 해야 하면 참이다(다른 Step
    // 오류만 거짓 — 앞 결과 유지).
    bool Simulate() noexcept;

    // 결과를 results(메시 천 데이터 번호 순)에 쓴다(13.3.8절 — UE AppendSimulationData). 모두
    // 비운 뒤, 문맥 LOD를 진행하면 천마다 출력 공간 결과를 쓴다. componentSpace는 지금 컴포넌트
    // 공간 transform이다. GetResult 오류는 그 천을 비우고 Error다.
    void Writeback(Span<const Transform3f> componentSpace,
                   Span<ClothSimResult> results) const noexcept;

    // solver를 새로 만들어 같은 천을 지금 문맥으로 다시 더한다(UE HardResetSimulation → Chaos
    // RefreshClothConfig — 13.3.5절). L은 문맥 컴포넌트 위치, s는 문맥 geometryScale로 다시
    // 계산한다. 오류는 Create와 같다(실패하면 인스턴스를 버려야 한다).
    Result<void> HardReset() noexcept;

    // 컴포넌트 공간 천 bounds다(UE 인스턴스 GetBounds — 13.3.10절). 문맥 LOD를 진행하지 않으면 빈
    // bounds(원점 0, 크기 0)다. 아니면 solver 월드 bounds를 (solver 회전, L)⁻¹로
    // 옮긴다(LocalSpaceScale은 걸지 않는다 — UE 주석).
    BoxSphereBounds<double> Bounds() const noexcept;

private:
    // 문맥과 CVar로 solver frame을 채운다(9.2.1절 표). boneMatrices·boneTransforms는 문맥 배열을
    // 가리킨다.
    ClothSolverFrame MakeFrame() const noexcept;
    // 천 cloth의 메시 LOD lod 천 LOD다(UE GetLODIndexFromOwnerLODIndex — 범위 밖은 ClothNoLod).
    int32 ClothLodFor(uint32 cloth, int32 lod) const noexcept;

    Allocator* allocator_;
    SharedPtr<const SkinnedMeshShared> mesh_;
    UniquePtr<ClothSolver> solver_;
    // solver 천 번호 → 메시 천 데이터 번호다.
    Array<uint32> dataIndices_;
    // 메시 LOD마다 더한 천의 섹션이 있는지다(UE LODHasAnyRenderClothMappingData).
    Array<bool> lodHasCloth_;
    SkeletalMeshClothContext context_;
    float maxPhysicsDelta_ = 0.0f;
    // solver 공간 배율 s다(만들 때 정하고 수명 동안 상수 — 9.8.1절).
    double solverScale_ = 1.0;
    // solver 공간 원점 L과 회전(UE LocalSpaceLocation·LocalSpaceRotation — 만들기·HardReset·진행한
    // 프레임의 문맥 컴포넌트 위치·회전)이다.
    Vec3d solverLocation_{0.0, 0.0, 0.0};
    Quatd solverRotation_ = Quatd::Identity();
    // 다음 진행 frame을 reset으로 올린다(CXD33).
    bool resetPending_ = false;
};

} // namespace rocks
