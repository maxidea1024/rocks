#pragma once

#include <Base/Types.h>

namespace sandbox {

// `--streaming-cells`가 찍는 화면이다(Docs/Design/Ignis 14.17.9절).
enum class StreamingCellsView : rocks::uint8 {
    // 셀을 건드리지 않는다.
    None,
    // 스트리밍 셀을 모두 내린 화면이다.
    Unloaded,
    // 셀을 모두 내렸다가 다시 올린 화면이다.
    Reloaded
};

} // namespace sandbox
