#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// SkeletalMeshPort가 뼈·표면 값을 어떻게 스키닝할지다(UE ENDISkeletalMesh_SkinningMode —
// Docs/Design/Plume/09-DataPorts/09.21-Pu8g4SkeletalMeshPort.ko.md 9.21.5·9.21.6절). 값은 UE 값
// 차례와 같다(0–2). UE의 숨긴 값 Invalid(−1)는 두지 않는다(PUD369).
// - None: 기준 pose만 쓴다(뼈·소켓·삼각형·정점 모두 기준 pose).
// - SkinOnTheFly: 뼈·소켓 값은 미리 세고 삼각형·정점은 읽을 때 스키닝한다.
// - PreSkin: 고른 LOD 정점 전부를 미리 스키닝한다(삼각형·정점을 많이 읽을 때).
ROCKS_ENUM()
enum class PlumeSkeletalMeshSkinningMode : uint8 {
    None = 0,
    SkinOnTheFly = 1,
    PreSkin = 2,
};

} // namespace rocks
