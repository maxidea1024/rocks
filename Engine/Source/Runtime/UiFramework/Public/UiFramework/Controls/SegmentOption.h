#pragma once

#include <Core/Optional.h>
#include <Core/Text/StringView.h>
#include <UiCore/StackLayout.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::ui {

// 세그먼트 하나다(Docs/Design/UiToolkit 31.5절 — UE SSegmentedControl::FSlot): 값(호출자 뜻 —
// 칸마다 달라야 한다), 글자·아이콘(둘 다 있으면 사이 8), 툴팁, 보이기, 칸 안 내용 가로 정렬(기본
// 가운데 — UE FSlot HAlign_Center). 문자열은 Initialize가 복사한다.
struct SegmentOption {
    uint64 value = 0;
    StringView text{};
    Optional<VectorImageKey> icon{};
    StringView toolTip{};
    bool visible = true;
    StackAlignment horizontalAlignment = StackAlignment::Center;
};

} // namespace rocks::ui
