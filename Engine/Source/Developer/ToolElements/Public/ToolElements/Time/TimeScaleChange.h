#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// TimeScale에서 바뀐 것이다.
enum class TimeScaleChange : uint8 {
    Range,
    Format,
    CurrentTime,
    PlayRange,
    SelectionRange,
};

} // namespace rocks::ui
