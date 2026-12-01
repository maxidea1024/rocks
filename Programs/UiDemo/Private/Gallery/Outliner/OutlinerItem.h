#pragma once

#include "OutlinerActorClass.h"
#include "OutlinerItemKind.h"

#include <Core/Text/String.h>

namespace rocks::ui::gallery {

// Outliner 모델의 항목 하나다(Docs/Design/UiToolkit 26.11절). id는 트리 키로 쓰는 고정 번호(지워도
// 다시 쓰지 않는다), parent는 부모 id(World는 부모가 없다), order는 넣은 순서(정렬을 끄면 이
// 순서)다. 숨김은 액터만 가진다 — 폴더·World의 숨김은 아래 액터에서 구한다.
struct OutlinerItem {
    explicit OutlinerItem(Allocator& allocator) noexcept : label(allocator) {
    }

    uint32 id = 0;
    uint32 parent = 0;
    uint32 order = 0;
    OutlinerItemKind kind = OutlinerItemKind::Actor;
    const OutlinerActorClass* type = nullptr;
    String label;
    bool hidden = false;
    // 지금 거르기에 들어 있는지다(맞거나 맞는 항목의 조상).
    bool included = true;
};

} // namespace rocks::ui::gallery
