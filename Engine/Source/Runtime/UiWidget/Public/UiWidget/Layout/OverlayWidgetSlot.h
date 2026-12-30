#pragma once
#include <UiWidget/Core/AlignedWidgetSlot.h>

namespace rocks::ui {

// OverlayWidget 자식의 배치 정보다. AddAlignedChild로 설정한 여백과 정렬은 위젯 애셋에 보존된다.
// 기본은 왼쪽 위에 제 크기다(UE UOverlaySlot). 영역을 덮는 자식은 두 축을 Fill로 정한다.
ROCKS_CLASS()
class ROCKS_UIWIDGET_API OverlayWidgetSlot final : public AlignedWidgetSlot {
    ROCKS_GENERATED_BODY()
public:
    OverlayWidgetSlot() noexcept;
};
} // namespace rocks::ui
