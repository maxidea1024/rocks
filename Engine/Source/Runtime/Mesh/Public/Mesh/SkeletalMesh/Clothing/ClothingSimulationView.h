#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Mesh/SkeletalMesh/Clothing/ClothConfig.h>
#include <Mesh/SkeletalMesh/Clothing/ClothSharedConfig.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingData.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingLod.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingSimulationData.h>

// 천 solver가 읽는 천 하나의 비소유 view다(Docs/Design/ClothSimulation 9.2절 — CXD52). 에셋
// ClothingData와 컴포넌트 로드 사본 ClothingSimulationData에서 암묵 변환되어,
// ClothSolver::AddCloth가 두 형식을 모두 받는다.
//
// 사용 예:
//   const ClothingData& asset = mesh.clothing[0];
//   auto added = solver.AddCloth(asset, frame, nullptr);   // ClothingSimulationView로 변환된다
//
// 수명: 원본(설정 둘·LOD·표)은 view보다 오래 살아야 하고, view가 있는 동안 원본 배열을 바꾸면 안
// 된다. 스레드: 원본을 바꾸지 않는 동안 여러 스레드가 읽어도 된다.
namespace rocks {

struct ClothingSimulationView {
    ClothingSimulationView() noexcept = default;

    // 에셋 천 데이터를 가리킨다(physicsAsset은 보지 않는다 — 충돌은 따로 넘긴다).
    ClothingSimulationView(const ClothingData& data) noexcept
        : config(&data.config), sharedConfig(&data.sharedConfig), lods(data.lods.View()),
          lodMap(data.lodMap.View()), usedBoneIndices(data.usedBoneIndices.View()),
          referenceBoneIndex(data.referenceBoneIndex) {
    }

    // 실행 사본을 가리킨다.
    ClothingSimulationView(const ClothingSimulationData& data) noexcept
        : config(&data.config), sharedConfig(&data.sharedConfig), lods(data.lods.View()),
          lodMap(data.lodMap.View()), usedBoneIndices(data.usedBoneIndices.View()),
          referenceBoneIndex(data.referenceBoneIndex) {
    }

    // 원본의 설정 둘이다. 기본 생성한 view에서만 null이다.
    const ClothConfig* config = nullptr;
    const ClothSharedConfig* sharedConfig = nullptr;
    Span<const ClothingLod> lods;
    // 메시 LOD마다 천 LOD 번호다(ClothNoLod = 쓰지 않음).
    Span<const int32> lodMap;
    // boneData 영향 번호가 가리키는 메시 본 번호다.
    Span<const int32> usedBoneIndices;
    // 시뮬레이션 출력 공간의 본이다(메시 본 번호).
    int32 referenceBoneIndex = 0;
};

} // namespace rocks
