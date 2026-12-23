#pragma once

#include <Base/Types.h>

namespace rocks::bake_session {

// 진행 창에 하위 작업으로 보이는 굽기의 단계다.
enum class BakeSessionStage : uint8 {
    Extract,
    Bake,
    Assemble,
    Publish,
};

inline constexpr uint32 BakeSessionStageCount = 4;

} // namespace rocks::bake_session
