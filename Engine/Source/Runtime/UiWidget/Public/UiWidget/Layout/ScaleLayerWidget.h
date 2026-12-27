#pragma once

#include <UiWidget/Core/ContentWidget.h>
#include <UiFramework/Layout/FitBox.h>
#include <UiWidget/Layout/WidgetFitDirection.h>
#include <UiWidget/Layout/WidgetFitMode.h>

namespace rocks::ui {

// 자식의 종횡비를 유지해 영역에 맞춘다. 남는 자리의 정렬은 자식의 슬롯
// (ScaleLayerWidgetSlot)이 정하고 기본은 가운데다.
ROCKS_CLASS()
class ROCKS_UIWIDGET_API ScaleLayerWidget final : public ContentWidget {
    ROCKS_GENERATED_BODY()
public:
    explicit ScaleLayerWidget(Allocator& allocator) noexcept;
    // 맞춤 기준과 축소·확대 허용 범위를 지정한다. User 모드는 명시한 배율을 사용한다.
    Result<void> SetFit(FitMode mode, FitDirection direction = FitDirection::Both) noexcept;
    Result<void> SetUserScale(float value) noexcept;

protected:
    TypeId SlotType() const noexcept override;
    Result<SharedPtr<Element>> CreatePanel(Allocator& allocator) noexcept override;
    void ApplyProperties(Element& element, PropertyApplyReport& report) noexcept override;
    Result<void> AttachChild(ObjectRegistry& objects, ObjectHandle slot, Element& panel,
                             const SharedPtr<Element>& child) noexcept override;
    Result<void> UpdateAlignedSlot(ObjectRegistry& objects, ObjectHandle slot, Element& panel,
                                   Element& child, const SlotPlacement& layout) noexcept override;

private:
    ROCKS_PROPERTY(ReadOnly, Name = "fitMode", Edit, Category = "Stretching",
                   DisplayName = "Stretch")
    WidgetFitMode fitMode_ = WidgetFitMode::Fit;
    ROCKS_PROPERTY(ReadOnly, Name = "fitDirection", Edit, Category = "Stretching",
                   DisplayName = "Stretch Direction")
    WidgetFitDirection fitDirection_ = WidgetFitDirection::Both;
    ROCKS_PROPERTY(ReadOnly, Name = "userScale", Edit, Category = "Stretching",
                   DisplayName = "User Specified Scale", Min = 0,
                   EnableIf = "fitMode == WidgetFitMode::User")
    float userScale_ = 1;
};

} // namespace rocks::ui
