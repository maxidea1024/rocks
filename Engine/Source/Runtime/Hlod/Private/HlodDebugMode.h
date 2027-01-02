#pragma once

#include <Base/Types.h>

namespace rocks::detail {

// CVar hlod.debug의 값이다(Docs/Design/Hlod 6.7절).
enum class HlodDebugMode : uint8 {
    Off,
    // 대신의 상자를 상태 색으로, 남겨 둔 셀의 상자를 빨강으로 그린다.
    Boxes,
    // 대신만 보인다: 보통 셀이 올라와 있어도 대신을 숨기지 않고, 그 셀의 물체를 그리지 않는다.
    StandInsOnly,
    // 보통 셀만 보인다: 대신을 모두 숨긴다. HLOD 셀은 그대로 읽는다.
    SourcesOnly,
};

} // namespace rocks::detail
