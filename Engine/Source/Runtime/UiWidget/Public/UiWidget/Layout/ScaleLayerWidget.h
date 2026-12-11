#pragma once

#include <UiWidget/Core/ContentWidget.h>
#include <UiFramework/Layout/FitBox.h>
#include <UiWidget/Layout/WidgetFitDirection.h>
#include <UiWidget/Layout/WidgetFitMode.h>

namespace rocks::ui {

// 자식의 종횡비를 유지해 영역에 맞춘다. 정렬은 각 축에서 0이 시작, 1이 끝이다.
ROCKS_CLASS()
class ROCKS_UIWIDGET_API ScaleLayerWidget final : public ContentWidget {
    ROCKS_GENERATED_BODY()
public:
    explicit ScaleLayerWidget(Allocator& allocator) noexcept;
    Result<void> SetAlignment(Vec2 value) noexcept;
    // 맞춤 기준과 축소·확대 허용 범위를 지정한다. User 모드는 명시한 배율을 사용한다.
    Result<void> SetFit(FitMode mode, FitDirection direction = FitDirection::Both) noexcept;
    Result<void> SetUserScale(float value) noexcept;
    Vec2 Alignment() const noexcept;

protected:
    TypeId SlotType() const noexcept override;
    Result<SharedPtr<Element>> CreatePanel(Allocator& allocator) noexcept override;
    void ApplyProperties(Element& element, PropertyApplyReport& report) noexcept override;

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
    ROCKS_PROPERTY(
        Name = "alignment", Edit, Category = "Stretching", Min = 0, Max = 1,
        Help = "Where the content sits in the space left after scaling: 0 is the start, 1 the end.")
    Vec2 alignment_{0.5f, 0.5f};
};

} // namespace rocks::ui
