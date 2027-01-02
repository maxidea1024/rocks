#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 도구가 끝나는 방식이다(Docs/Design/MeshModeling 2.1절 — UE EToolShutdownType).
enum class MeshToolEnd : uint8 {
    // 고치는 대로 결과인 도구를 끝낸다(MeshTool::HasAccept가 거짓).
    Complete,
    // 미리 본 것을 결과로 넘긴다.
    Accept,
    // 미리 본 것을 버린다.
    Cancel
};

} // namespace rocks::editor
