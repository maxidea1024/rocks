#pragma once

#include "BrowserAssetType.h"

#include <Core/Text/String.h>

namespace rocks::ui::gallery {

// 견본 Content Browser 모델의 항목 하나(폴더 또는 자산)다(Docs/Design/UiToolkit 26.12절). id는
// 고정 번호(지워도 다시 쓰지 않는다), parent는 부모 폴더 id(루트 "All"은 부모가 없다), order는
// 넣은 순서다. dirty는 저장 전 표시(자산만 — Add·Import·이름 바꾸기)다.
struct BrowserItem {
    explicit BrowserItem(Allocator& allocator) noexcept : name(allocator) {
    }

    uint32 id = 0;
    uint32 parent = 0;
    uint32 order = 0;
    bool folder = false;
    const BrowserAssetType* type = nullptr;
    String name;
    bool dirty = false;
};

} // namespace rocks::ui::gallery
