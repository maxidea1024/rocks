#pragma once

#include <Base/Types.h>
#include <Cloth/ClothSimResult.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Object/ObjectHandle.h>

// 렌더에 넘길 천 값이다(Docs/Design/ClothSimulation 13.5.4절 — UE
// USkinnedMeshComponent::GetUpdateClothSimulationData_AnyThread의 세 출력).
// SkeletalMeshComponent::GetUpdateClothSimulationData가 채운다. 렌더 장면 변경은 CX8이 이 값을
// 쓴다.
//
// 사용 예:
//   ClothSimulationUpdate update(allocator);
//   auto filled = mesh.GetUpdateClothSimulationData(update);
//   if (filled && !update.results.IsEmpty()) {
//       // update.results[dataIndex]의 위치를 update.blendWeight로 skin 위치와 섞는다.
//   }
//
// 수명: 배열은 allocator에서 잡는다. allocator는 이 값보다 오래 살아야 한다.
namespace rocks {

struct ClothSimulationUpdate {
    explicit ClothSimulationUpdate(Allocator& allocator) noexcept : results(allocator) {
    }

    // 메시 천 데이터 번호 순 결과 사본이다(UE TMap<int32, FClothSimulData>). 내보낼 결과가 없으면
    // 빈다.
    Array<ClothSimResult> results;
    // 컴포넌트 → 월드다(scale 포함 — UE ToMatrixWithScale).
    Transform componentToWorld;
    // 시뮬레이션 위치 섞기 무게다(UE OutClothBlendWeight — 1 = 시뮬레이션만, 0 = skin만). 결과가
    // 없으면 0이다.
    float blendWeight = 0.0f;
    // 결과 출처(자기 또는 묶인 leader)의 되돌림 수다(되돌릴 때마다 1 오름 — 14.3절). 결과가
    // 없으면 0이다. 렌더 장면이 같은 결과를 처음 싣는 packet을 가린다.
    uint64 revision = 0;
    // 결과 출처의 마지막 되돌림 결과가 앞 결과와 이어지지 않는지다(만들기·HardReset·teleport·
    // reset 진행·interactor 천 reset·teleport — 렌더 이전 = 현재, 5.2절).
    bool teleported = false;
    // 결과 출처 컴포넌트다(자기 또는 묶인 leader — 결과가 없으면 null). 출처가 바뀌면 렌더 장면이
    // teleport로 싣는다(revision은 출처마다 따로 센다).
    ObjectHandle source;
};

} // namespace rocks
