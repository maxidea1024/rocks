#pragma once

#include <UiCore/ColorRef.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::ui {

// 툴바 단추의 아이콘 위에 같은 크기로 겹쳐 그리는 그림과 그 색이다(Docs/Design/RocksStrata 44.4.1
// 5). icon이 비면 겹침이 없다.
struct ToolBarOverlay {
    VectorImageKey icon{};
    ColorRef color{ColorSource::Foreground};

    constexpr bool operator==(const ToolBarOverlay&) const noexcept = default;
};

} // namespace rocks::ui
