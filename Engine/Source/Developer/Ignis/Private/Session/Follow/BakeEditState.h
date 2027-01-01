#pragma once

#include <Base/Types.h>

namespace rocks::bake_session {

// 굽는 동안 고친 것을 아직 읽지 않았는지다.
enum class BakeEditState : uint8 {
    None,
    // 고쳤지만 아직 읽지 않는다. 막 고쳤거나 끌기가 끝나지 않았다.
    Waiting,
    // 지금 읽는다.
    Due,
};

} // namespace rocks::bake_session
