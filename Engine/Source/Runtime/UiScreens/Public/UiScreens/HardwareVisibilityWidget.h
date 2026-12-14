#pragma once
#include <UiWidget/Core/ContentWidget.h>
#include <UiScreens/ScreenDeviceState.h>
#include <UiScreens/WidgetInputDeviceMask.h>

namespace rocks::ui {

// 한 플레이어의 입력 장치에 따라 콘텐츠를 표시한다. 장치가 바뀔 때만 가시성을 다시 평가한다.
// mask의 비트 순서는 키보드·마우스(1), 게임패드(2), 터치(4)다. 숨김은 레이아웃 유지 또는 회수를
// 선택한다.
ROCKS_CLASS()
class ROCKS_UISCREENS_API HardwareVisibilityWidget final : public ContentWidget {
    ROCKS_GENERATED_BODY()
public:
    explicit HardwareVisibilityWidget(Allocator& allocator) noexcept;
    Result<void> SetDeviceState(const SharedPtr<ScreenDeviceState>& state) noexcept;
    Result<void> SetDeviceMask(uint8 mask, Visibility hidden = Visibility::Collapsed) noexcept;
    void ReleaseElements() noexcept override;

protected:
    Result<SharedPtr<Element>> CreatePanel(Allocator& allocator) noexcept override;
    Result<SharedPtr<Element>> BuildElement(ObjectRegistry& objects) noexcept override;
    void ApplyVisibility(Element& element) noexcept override;

private:
    Result<void> Subscribe(const SharedPtr<Element>& live) noexcept;
    // hiddenMode가 Hidden·Collapsed가 아니면 Collapsed다(한 번 Warning).
    Visibility HiddenVisibility() noexcept;
    void Unsubscribe() noexcept;
    ROCKS_PROPERTY(ReadOnly, Name = "deviceMask", Edit, Category = "Visibility",
                   DisplayName = "Visible Devices")
    WidgetInputDeviceMask deviceMask_ = AllWidgetInputDevices;
    // 장치가 mask 밖일 때 쓰는 값이다(Hidden 또는 Collapsed — Inspector 콤보도 둘만, EditorMetadata
    // 2.11절). 실행 중 다른 값은 Collapsed로 쓰고 한 번 Warning을 남긴다.
    ROCKS_PROPERTY(ReadOnly, Name = "hiddenMode", Edit, Category = "Visibility",
                   DisplayName = "Hidden Type", AllowedValues = "Collapsed,Hidden",
                   Help = "Visibility used while the current input device is outside Visible "
                          "Devices.")
    WidgetVisibility hiddenMode_ = WidgetVisibility::Collapsed;
    ROCKS_NATIVE() SharedPtr<ScreenDeviceState> state_;
    ROCKS_NATIVE() DelegateHandle handle_ {};
    // 구독이 붙잡은 보임·숨김 값이다(바뀌면 다시 구독한다).
    ROCKS_NATIVE() Visibility subscribedShown_ = Visibility::Visible;
    ROCKS_NATIVE() Visibility subscribedHidden_ = Visibility::Collapsed;
    ROCKS_NATIVE() bool hiddenWarned_ = false;
};
} // namespace rocks::ui
