#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 머티리얼 대신 색을 보이는 법이다(UE EDynamicMeshComponentColorOverrideMode).
ROCKS_ENUM(ScriptType)
enum class DynamicMeshColorMode : uint8 {
    // 제 머티리얼로 그린다. 정점 색은 머티리얼이 읽을 수 있다.
    None,
    // 정점 색을 보인다.
    VertexColors,
    // 묶음 층 0의 번호마다 다른 색이다. 묶음 0은 흰색이다.
    Groups,
    // 모두 한 색이다.
    Constant
};

} // namespace rocks
