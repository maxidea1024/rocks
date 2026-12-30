#pragma once
#include <UiWidget/Core/AlignedWidgetSlot.h>

namespace rocks::ui {

// ButtonWidget 자식의 배치 정보다. AddAlignedChild로 설정한 여백과 정렬은 위젯 애셋에 보존된다.
// 기본은 여백 (4, 2)와 가운데 정렬이다(UE UButtonSlot). 단추의 내용 여백은 이 값 하나이고, 스타일의
// 보통·눌림 여백 안쪽에 더한다. 단추를 꽉 채우려면 SetLayout(objects, SlotPlacement{})을 부른다.
ROCKS_CLASS()
class ROCKS_UIWIDGET_API ButtonWidgetSlot final : public AlignedWidgetSlot {
    ROCKS_GENERATED_BODY()
public:
    ButtonWidgetSlot() noexcept;
};
} // namespace rocks::ui
