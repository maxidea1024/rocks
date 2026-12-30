#pragma once

#include <Base/Types.h>

namespace rocks {

// SplineMeshComponent setter가 바꾼 값을 언제 반영하는가다(UE bUpdateMesh —
// Docs/Design/EngineRuntime 46.4절).
enum class SplineMeshUpdate : uint8 {
    // 바로 bounds·충돌·렌더 상태에 반영한다.
    Now,
    // 값만 바꾼다. 여러 값을 바꾼 뒤 UpdateMesh()가 한 번에 반영한다.
    Later
};

} // namespace rocks
