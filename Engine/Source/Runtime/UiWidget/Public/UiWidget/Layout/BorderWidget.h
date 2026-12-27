#pragma once

#include <UiWidget/Core/ContentWidget.h>

namespace rocks::ui {

// 배경색을 그리고 그 안에 자식 하나를 배치한다. SetTint는 이미 표시 중인 배경에도 적용된다.
ROCKS_CLASS()
class ROCKS_UIWIDGET_API BorderWidget final : public ContentWidget {
    ROCKS_GENERATED_BODY()
public:
    explicit BorderWidget(Allocator& allocator) noexcept;
    Result<void> SetTint(LinearColor value) noexcept;
    Result<void> SetBrush(const Brush& brush) noexcept;
    const Brush& GetBrush() const noexcept;
    // 테두리와 내용 사이의 여백이다. 기본은 (4, 2)다(UE UBorder). 슬롯에 여백을 주면 이 안쪽에
    // 더한다.
    Result<void> SetPadding(Vec4 padding) noexcept;
    Vec4 Padding() const noexcept;
    LinearColor Tint() const noexcept;

protected:
    TypeId SlotType() const noexcept override;
    Result<SharedPtr<Element>> CreatePanel(Allocator& allocator) noexcept override;
    void ApplyProperties(Element& element, PropertyApplyReport& report) noexcept override;

private:
    ROCKS_PROPERTY(ReadOnly, Name = "padding", Edit, Category = "Content", Min = 0)
    Vec4 padding_{4, 2, 4, 2};
    ROCKS_NATIVE() Brush brush_ {};
    ROCKS_PROPERTY(Name = "tint", Edit, Category = "Appearance", DisplayName = "Brush Color")
    LinearColor tint_{1, 1, 1, 1};
};

} // namespace rocks::ui
