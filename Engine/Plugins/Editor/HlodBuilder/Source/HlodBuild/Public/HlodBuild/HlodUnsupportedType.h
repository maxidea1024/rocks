#pragma once

#include <Base/Types.h>
#include <Meta/TypeSchema.h>

namespace rocks {

// 소스 변환이 없어 대신에 들지 않은 Component 클래스다.
struct HlodUnsupportedType {
    TypeId type;
    uint32 components = 0;
};

} // namespace rocks
