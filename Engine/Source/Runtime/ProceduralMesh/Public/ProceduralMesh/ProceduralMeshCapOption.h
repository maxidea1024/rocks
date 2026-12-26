#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 절차 메시를 자른 자리를 메우는 법이다(UE EProcMeshSliceCapOption).
ROCKS_ENUM(ScriptType)
enum class ProceduralMeshCapOption : uint8 {
    // 메우지 않는다. 안이 들여다보인다.
    NoCap,
    // 자른 면을 새 구간으로 더한다. 자른 면에 다른 머티리얼을 쓸 때다.
    CreateNewSection,
    // 자른 면을 마지막 구간에 더한다.
    UseLastSection
};

} // namespace rocks
