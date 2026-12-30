#pragma once

#include <Core/Containers/Span.h>
#include <IgnisCore/Lightmap/LightmapTexelMark.h>

namespace rocks::ignis {

// 모두 아는 상태인지다. 파일에서 읽은 byte를 셰이더에 넘기기 전에 본다.
inline bool AreLightmapTexelMarks(Span<const uint8> marks) noexcept {
    for (const uint8 mark : marks) {
        if (mark >= LightmapTexelMarkCount) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::ignis
