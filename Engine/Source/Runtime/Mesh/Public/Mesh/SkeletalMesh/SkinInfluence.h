#pragma once

#include <Base/Types.h>

namespace rocks {

// 스킨 정점의 영향 칸 하나다(SkinnedMeshLodVertices::Influence가 준다). boneMapIndex는 LOD bone
// map 안 자리(메시 뼈 번호는 BoneMap()[boneMapIndex]), weight는 [0, 1]이다. 쿠킹은 빈 칸을
// (0, 0)으로 쓴다.
//
// 스레드: 값 타입이다(동기화 없음).
struct SkinInfluence {
    uint16 boneMapIndex = 0;
    float weight = 0.0f;
};

} // namespace rocks
