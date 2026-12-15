#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

// 천 시뮬레이션 메시 정점 하나의 bone 영향이다(Docs/Design/ClothSimulation 2.3절·7.2절, UE
// FClothVertBoneData — CRI/Public/ClothVertBoneData.h).
namespace rocks {

// 정점 하나의 bone 영향 상한이다(UE FClothVertBoneData::MaxTotalInfluences).
ROCKS_CONSTANT inline constexpr uint32 ClothMaxBoneInfluences = 12;

// 쓰지 않는 영향 칸의 bone 번호다(UE 생성자가 번호 칸을 INDEX_NONE byte로 채운 값과 같다).
ROCKS_CONSTANT inline constexpr uint16 ClothUnusedBoneSlot = 0xFFFF;

// 앞 influenceCount 칸이 쓰는 영향이다. 번호는 ClothingData::usedBoneIndices 안 위치다. 쓰지 않는
// 칸은 (ClothUnusedBoneSlot, 0)이다(검증이 본다). UE 가져오기 데이터는 빈 칸에 유효 번호·가중치
// 0을 두므로, 가져오기·쿠킹이 UE CalculateNumInfluences처럼 처음 가중치 0이거나 번호 없는 칸 앞까지
// 세고 나머지 칸을 이 값으로 다시 쓴다(정규화 — Docs/Design/ClothSimulation 2.8절).
//
// 사용 예:
//   ClothVertexBones bones;
//   bones.influenceCount = 1;
//   bones.boneIndices[0] = 0;
//   bones.boneWeights[0] = 1.0f;
//
// 스레드: 값 타입이다(동기화 없음).
ROCKS_STRUCT()
struct ClothVertexBones {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() uint32 influenceCount = 0;
    ROCKS_PROPERTY()
    uint16 boneIndices[ClothMaxBoneInfluences] = {
        ClothUnusedBoneSlot, ClothUnusedBoneSlot, ClothUnusedBoneSlot, ClothUnusedBoneSlot,
        ClothUnusedBoneSlot, ClothUnusedBoneSlot, ClothUnusedBoneSlot, ClothUnusedBoneSlot,
        ClothUnusedBoneSlot, ClothUnusedBoneSlot, ClothUnusedBoneSlot, ClothUnusedBoneSlot};
    ROCKS_PROPERTY()
    float boneWeights[ClothMaxBoneInfluences] = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                                 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
};

} // namespace rocks
