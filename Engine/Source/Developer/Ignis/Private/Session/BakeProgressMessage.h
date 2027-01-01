#pragma once

#include <Base/Types.h>

namespace rocks::bake_session {

// 굽는 동안 배경 작업에 보이는 문구다. None이면 작업의 제목이 보인다.
enum class BakeProgressMessage : uint8 {
    None,
    // 미리보기의 초벌을 기다린다.
    PreparingPreview,
    // 고친 장면을 다시 읽거나 새 worker를 기다린다.
    UpdatingScene,
};

} // namespace rocks::bake_session
