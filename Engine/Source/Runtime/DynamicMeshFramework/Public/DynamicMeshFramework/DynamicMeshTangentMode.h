#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 그릴 때 쓰는 접선을 어디에서 얻는가(UE EDynamicMeshComponentTangentsMode).
ROCKS_ENUM(ScriptType)
enum class DynamicMeshTangentMode : uint8 {
    // 메시의 접선 층이다. 값이 없는 삼각형은 None과 같다.
    FromMesh,
    // UV 0과 법선에서 다시 계산한다. 메시는 고치지 않는다. 메시가 바뀔 때마다 계산하므로 큰
    // 메시에는 FromMesh가 가볍다.
    Computed,
    // 법선에 수직인 아무 방향이다. 노멀 맵을 쓰지 않는 머티리얼에 쓴다.
    None
};

} // namespace rocks
