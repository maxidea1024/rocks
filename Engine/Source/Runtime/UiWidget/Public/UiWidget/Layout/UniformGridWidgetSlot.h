#pragma once

#include <UiWidget/Core/WidgetSlot.h>
#include <UiWidget/Core/WidgetHorizontalAlignment.h>
#include <UiWidget/Core/WidgetVerticalAlignment.h>
#include <UiCore/StackLayout.h>
#include <Core/Math/IntVector.h>

namespace rocks::ui {

// 모든 셀을 같은 크기로 배치한다. AddAt의 셀 좌표는 x가 열, y가 행이며 0부터 시작한다. 배치는 위젯
// 트리의 슬롯에 저장되어 화면을 재구성할 때도 유지된다. 정렬의 기본은 칸 왼쪽 위에 제 크기다(UE
// UUniformGridSlot).
ROCKS_CLASS()
class ROCKS_UIWIDGET_API UniformGridWidgetSlot final : public WidgetSlot {
    ROCKS_GENERATED_BODY()
public:
    Result<void> SetColumn(ObjectRegistry& objects, int32 value) noexcept;
    Result<void> SetRow(ObjectRegistry& objects, int32 value) noexcept;
    Result<void> SetHorizontalAlignment(ObjectRegistry& objects, StackAlignment value) noexcept;
    Result<void> SetVerticalAlignment(ObjectRegistry& objects, StackAlignment value) noexcept;
    IntVec2 Layout() const noexcept;
    StackAlignment HorizontalAlignment() const noexcept;
    StackAlignment VerticalAlignment() const noexcept;

    // 슬롯 핸들과 자식 포커스를 유지하여 배치를 바꾼다. 실패하면 기존 배치를 보존한다.
    Result<void> UpdateLayout(ObjectRegistry& objects, const IntVec2& layout,
                              StackAlignment horizontal, StackAlignment vertical) noexcept;

private:
    friend class UniformGridPanelWidget;
    Result<void> Configure(const IntVec2& layout, StackAlignment horizontal,
                           StackAlignment vertical) noexcept;
    ROCKS_PROPERTY(ReadOnly, Name = "x", Edit, Category = "Layout", DisplayName = "Column", Min = 0)
    int32 x_ = 0;
    ROCKS_PROPERTY(ReadOnly, Name = "y", Edit, Category = "Layout", DisplayName = "Row", Min = 0)
    int32 y_ = 0;
    ROCKS_PROPERTY(ReadOnly, Name = "horizontal", Edit, Category = "Layout",
                   DisplayName = "Horizontal Alignment")
    WidgetHorizontalAlignment horizontal_ = WidgetHorizontalAlignment::Left;
    ROCKS_PROPERTY(ReadOnly, Name = "vertical", Edit, Category = "Layout",
                   DisplayName = "Vertical Alignment")
    WidgetVerticalAlignment vertical_ = WidgetVerticalAlignment::Top;
};

} // namespace rocks::ui
