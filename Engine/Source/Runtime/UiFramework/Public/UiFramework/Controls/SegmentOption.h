#pragma once

#include <Core/Optional.h>
#include <Localization/Text.h>
#include <UiCore/StackLayout.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::ui {

// 세그먼트 하나다(Docs/Design/UiToolkit 31.5절 — UE SSegmentedControl::FSlot): 값(호출자 뜻 —
// 칸마다 달라야 한다), 글자·아이콘(둘 다 있으면 사이 8), 툴팁, 보이기, 칸 안 내용 가로 정렬(기본
// 가운데 — UE FSlot HAlign_Center). 글자·툴팁은 Text(창의 언어를 따른다 — 비우면 없다)이고
// Initialize가 복제한다. Text가 복사 금지라 이동 전용이다 — 배열은 쓰는 자리에서 만든다(정적
// 초기화에 Text를 만들지 않는다).
struct SegmentOption {
    uint64 value = 0;
    Text text{};
    Optional<VectorImageKey> icon{};
    Text toolTip{};
    bool visible = true;
    StackAlignment horizontalAlignment = StackAlignment::Center;
};

} // namespace rocks::ui
