#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 합친 메시를 Polyte로 만들지다(Docs/Design/Hlod 4.3절).
ROCKS_ENUM()
enum class HlodPolyteMode : uint8 {
    // 소스 가운데 Polyte 메시가 있으면 켠다.
    Auto = 0,
    On = 1,
    Off = 2
};

} // namespace rocks
