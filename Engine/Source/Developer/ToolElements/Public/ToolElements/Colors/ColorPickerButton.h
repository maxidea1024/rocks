#pragma once

#include <Core/Delegate.h>
#include <UiFramework/Application/Platform.h>
#include <ToolElements/Colors/ColorPickerSettings.h>
#include <UiFramework/Popups/MenuAnchor.h>

namespace rocks::ui {

class ColorBlock;
class ColorPicker;
class ColorThemeStore;
class TextShaper;

// 선택기 버튼 견본 크기(원하는 크기 — 폭은 받은 만큼 채운다)와 테두리 두께다(UE
// ColorStructCustomization 175·190행). 테두리 안 여백·반경은 활성 "ColorPicker" 항목의
// pickerButtonPadding·pickerButtonRadius다(42.7절 UWS4b2 — 기본 2·4, 견본은 동심 반경).
inline constexpr Vec2 ColorPickerButtonSwatchSize{70.0f, 20.0f};
inline constexpr float ColorPickerButtonOutlineWidth = 1.0f;

// 색 견본을 보이고 누르면 고급 선택기를 팝업으로 여는 버튼이다(Docs/Design/UiToolkit 25.6절 — UE
// 디테일 패널의 색 견본 누름 → OpenColorPicker, bOpenAsMenu). 모양은 UE 디테일 색 속성이다: 입력
// 바탕의 둥근 칸에 테두리 1(평소 InputOutline·올림 Hover)을 두르고, 그 안 1 px 띠를 남긴 채 견본이
// 폭을 채운다(알파를 쓰면 Separate). 선택기는 실시간으로 반영하고 견본도
// 따라 바뀐다. 다른 선택기 버튼을 누르면 메뉴 바깥 누름이라 앞 선택기가 닫기 규칙으로 닫힌다(한
// 번에 하나 — UE DestroyColorPicker). Initialize를 먼저 부른다. 버튼 모양(테두리·여백)은 이 부품이
// 정한다 — 물려받은 SetStyle·SetThemeStyle로 준 값은 다음 스타일 변경 때 덮인다(42.7절 UWS4b2).
//
// 사용 예:
//   auto button = SharedPtr<ColorPickerButton>::TryMake(allocator, allocator, shaper, platform);
//   (void)button.Value()->Initialize(SmallFontSize);
//   (void)button.Value()->SetColor(light.color);
//   button.Value()->SetOnColorCommitted(Delegate<void(LinearColor)>::CreateLambda(
//       [](LinearColor color) noexcept { light.color = color; }));
class ROCKS_TOOLELEMENTS_API ColorPickerButton final : public MenuAnchor {
    ROCKS_UI_ELEMENT(ColorPickerButton, MenuAnchor)

public:
    ColorPickerButton(Allocator& allocator, SharedPtr<TextShaper> shaper,
                      Platform platform) noexcept;
    ~ColorPickerButton() noexcept override;

    // 견본과 팝업 생성기를 만든다. 한 번만 부른다(AlreadyExists).
    Result<void> Initialize(float fontSize) noexcept;
    // 색(선형 RGB)이다. 비유한이면 InvalidArgument다.
    Result<void> SetColor(LinearColor color) noexcept;
    LinearColor GetColor() const noexcept;
    // 다음에 여는 선택기의 설정이다(25.6절 ColorPickerArgs와 같은 뜻).
    void SetUseAlpha(bool useAlpha) noexcept;
    void SetRefreshPolicy(bool onlyOnMouseUp, bool onlyOnOk) noexcept;
    void SetClampValue(bool clamp) noexcept;
    // 테마·최근 색 저장소다(없으면 테마 막대 없음 — 25.7절). 버튼보다 오래 살아야 한다.
    void SetThemeStore(ColorThemeStore* store) noexcept;
    void SetSettings(const ColorPickerSettings& settings) noexcept;
    const ColorPickerSettings& Settings() const noexcept;

    // 사건: 색 반영(실시간·확인), 취소(처음 색 — 묶이지 않으면 반영으로 처음 색), 닫힘, 설정 바뀜.
    void SetOnColorCommitted(Delegate<void(LinearColor)>&& callback) noexcept;
    void SetOnCancelled(Delegate<void(LinearColor)>&& callback) noexcept;
    void SetOnClosed(Delegate<void()>&& callback) noexcept;
    void SetOnSettingsChanged(Delegate<void(const ColorPickerSettings&)>&& callback) noexcept;

    // 열린 선택기다(닫혀 있으면 null — 시험).
    ColorPicker* Picker() const noexcept;

private:
    void ApplyStyles(const UiHostServices& host) noexcept override;
    Result<SharedPtr<Element>> MakePicker() noexcept;
    void ShowColor(LinearColor color) noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    Platform platform_;
    float fontSize_ = 0;
    bool initialized_ = false;
    LinearColor color_{1, 1, 1, 1};
    bool useAlpha_ = true;
    bool onlyOnMouseUp_ = false;
    bool onlyOnOk_ = false;
    bool clamp_ = false;
    ColorThemeStore* themes_ = nullptr;
    ColorPickerSettings settings_{};
    SharedPtr<ColorBlock> swatch_;
    WeakPtr<ColorPicker> picker_;
    Delegate<void(LinearColor)> committed_;
    Delegate<void(LinearColor)> cancelled_;
    Delegate<void()> closed_;
    Delegate<void(const ColorPickerSettings&)> settingsChanged_;
};

} // namespace rocks::ui
