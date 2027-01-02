#pragma once

#include <Base/Types.h>

namespace rocks {

// 빌더가 만든 Component의 종류다(Docs/Design/Hlod 4.2절).
enum class HlodOutputShape : uint8 {
    // 정적 메시 하나다.
    StaticMesh,
    // HlodInstancedStaticMeshComponent다.
    Instances,
    // 소스와 같은 종류의 Component 하나다(스플라인 메시, shear가 있는 메시).
    Copy
};

} // namespace rocks
