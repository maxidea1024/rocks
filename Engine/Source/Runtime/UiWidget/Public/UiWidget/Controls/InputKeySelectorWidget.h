#pragma once

#include <UiWidget/Controls/InputChordValue.h>
#include <UiFramework/Application/Commands.h>
#include <UiWidget/Core/Widget.h>

namespace rocks::ui {

// 게임 설정 화면에서 키보드 단축키를 변경한다. 키 이름과 보조 키는 애셋과 화면 재구성을
// 거쳐도 유지된다. 표시에는 WidgetTree의 텍스트 셰이퍼를 사용한다.
ROCKS_CLASS()
class ROCKS_UIWIDGET_API InputKeySelectorWidget final : public Widget {
    ROCKS_GENERATED_BODY()
public:
    explicit InputKeySelectorWidget(Allocator& allocator) noexcept;
    Result<void> SetSelectedKey(KeyChord chord) noexcept;
    KeyChord SelectedKey() const noexcept;
    void SetAllowModifiers(bool enabled) noexcept;
    void SetAllowGamepad(bool enabled) noexcept;
    // 사건은 리플렉션 이벤트다(Docs/Design/UiToolkit 21.5a절): C++는 TryAddLambda·TryAdd(native
    // 구독), 에셋·Sparks는 TryBind(리플렉션 함수)로 받는다. 구독은 여럿일 수 있다.
    Event<const InputChordValue&>& OnSelected() noexcept;

protected:
    Result<SharedPtr<Element>> BuildElement(ObjectRegistry& objects) noexcept override;

private:
    Result<void> StoreChord(KeyChord chord) noexcept;
    ROCKS_PROPERTY(ReadOnly, Name = "keyName") String keyName_;
    ROCKS_PROPERTY(ReadOnly, Name = "shift") bool shift_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "control") bool control_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "alt") bool alt_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "super") bool super_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "allowModifiers", Edit, Category = "Key Selection",
                   DisplayName = "Allow Modifier Keys")
    bool allowModifiers_ = true;
    ROCKS_PROPERTY(ReadOnly, Name = "allowGamepad", Edit, Category = "Key Selection",
                   DisplayName = "Allow Gamepad Keys")
    bool allowGamepad_ = false;
    ROCKS_PROPERTY(Transient, ScriptAssignable, Name = "keySelected", Params = "chord")
    Event<const InputChordValue&> selected_;
};

} // namespace rocks::ui
