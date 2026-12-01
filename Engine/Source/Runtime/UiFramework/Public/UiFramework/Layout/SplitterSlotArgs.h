#pragma once

#include <Core/Delegate.h>
#include <UiFramework/Layout/SplitterSizeRule.h>

namespace rocks::ui {

// 분할 막대 칸 설정이다(UE SSplitter::FSlot — 26.4절). value는 비율 칸의 몫(기본 1), minSize는 그
// 칸의 최소 길이, resizable이 거짓이면 그 칸 양쪽 손잡이로 이 칸을 바꾸지 않는다. onResized가
// 묶이면 끌기가 값을 바꾸지 않고 새 값(비율 칸은 몫, 내용 칸은 길이)을 알린다 — 값을 앱이 들 때.
struct SplitterSlotArgs {
    SplitterSizeRule sizeRule = SplitterSizeRule::FractionOfParent;
    float value = 1.0f;
    float minSize = 0.0f;
    bool resizable = true;
    Delegate<void(float)> onResized{};
};

} // namespace rocks::ui
