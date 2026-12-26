#pragma once

#include <Base/Types.h>

namespace rocks {

// StateTreeTimeline이 가진 글의 한 조각이다. StateTreeTimeline::TextOf로 읽는다.
struct StateTreeRecordedText {
    uint32 begin = 0;
    uint32 size = 0;

    bool IsEmpty() const noexcept {
        return size == 0;
    }
};

} // namespace rocks
