#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 본의 축이다.
ROCKS_ENUM()
enum class IkAxis : uint8 {
    None,
    X,
    Y,
    Z,
};

} // namespace rocks
