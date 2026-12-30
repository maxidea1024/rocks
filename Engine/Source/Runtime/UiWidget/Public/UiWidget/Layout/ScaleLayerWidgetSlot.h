#pragma once
#include <UiWidget/Core/AlignedWidgetSlot.h>

namespace rocks::ui {

// ScaleLayerWidget 자식의 배치 정보다. 배율을 적용한 자식을 남는 자리의 어디에 둘지 두 축 정렬로
// 정하고, 위젯 애셋에 보존된다. 기본은 가운데다(UE UScaleBoxSlot). Fill이면 그 축은 배율을 그대로
// 둔 채 영역을 꽉 채운다. 여백은 쓰지 않는다(UE도 같다) — 여백은 자식 쪽 상자에 둔다.
ROCKS_CLASS()
class ROCKS_UIWIDGET_API ScaleLayerWidgetSlot final : public AlignedWidgetSlot {
    ROCKS_GENERATED_BODY()
public:
    ScaleLayerWidgetSlot() noexcept;
};
} // namespace rocks::ui
