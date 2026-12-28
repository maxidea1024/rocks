#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 정점 색(float)을 그릴 8 bit 색으로 옮길 때의 변환이다(UE EDynamicMeshVertexColorTransformMode).
ROCKS_ENUM(ScriptType)
enum class DynamicMeshVertexColorSpace : uint8 {
    // 값 그대로다. 머티리얼이 메시에 담은 값을 읽는다.
    Unchanged,
    // 메시의 색을 선형으로 보고 sRGB로 인코딩한다. 정적 메시와 같다.
    LinearToSrgb,
    // 메시의 색을 sRGB로 보고 선형으로 푼다.
    SrgbToLinear
};

} // namespace rocks
