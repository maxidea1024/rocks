#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <UiCore/Styles/ComboBoxStyle.h>
#include <UiFramework/Application/Platform.h>
#include <ToolElements/Colors/ColorPaletteChoice.h>
#include <ToolElements/Colors/ColorPaletteEntry.h>
#include <ToolElements/Colors/ColorPickerSettings.h>
#include <UiFramework/Popups/MenuAnchor.h>

namespace rocks::ui {

class ColorBlock;
class ColorPaletteGrid;
class ColorPicker;
class ColorThemeStore;
class HorizontalStack;
class TextLabel;
class TextShaper;

// 콤보 견본 크기다(Docs/Design/UiToolkit 25.9절 — 16×16). 견본 반경·칸 사이는 테마 칸이다
// (`ColorPickerStyle::paletteSwatchRadius`·`paletteComboGap` — 42.7절 UWS4b1).
inline constexpr Vec2 ColorPaletteComboSwatchSize{16.0f, 16.0f};

// 정해진 색 중에서 고르는 콤보다(Docs/Design/UiToolkit 25.9절 — Rocks 추가). 버튼 = 색 견본 + 이름
// + 펼침 화살표(ComboBox 스타일). 펼침 = ColorPaletteGrid(테마 slot 묶음·앱 팔레트·최근 색·
// "More..."). "More..."를 고르면 펼침을 닫고 같은 버튼을 앵커로 고급 선택기(ColorPicker) 팝업을
// 연다 — 선택기의 반영마다 출처 Picker로 알린다. 고르면 버튼이 그 견본·이름을 보인다(테마 slot이면
// 테마 색으로 다시 칠한다).
//
// 사용 예:
//   auto combo = SharedPtr<ColorPaletteCombo>::TryMake(allocator, allocator, shaper, platform);
//   (void)combo.Value()->Initialize(13);
//   (void)combo.Value()->SetPalette(brandColors);
//   combo.Value()->SetOnChosen(Delegate<void(const ColorPaletteChoice&)>::CreateLambda(
//       [](const ColorPaletteChoice& choice) noexcept { label.SetColor(choice.ref); }));
class ROCKS_TOOLELEMENTS_API ColorPaletteCombo final : public MenuAnchor {
    ROCKS_UI_ELEMENT(ColorPaletteCombo, MenuAnchor)

public:
    ColorPaletteCombo(Allocator& allocator, SharedPtr<TextShaper> shaper,
                      Platform platform) noexcept;
    ~ColorPaletteCombo() noexcept override;

    // 견본·이름·화살표와 팝업 생성기를 만든다. 한 번만 부른다(AlreadyExists). 글꼴 크기가 양의
    // 유한수가 아니면 InvalidArgument, 만들기 실패는 그 오류다.
    Result<void> Initialize(float fontSize) noexcept;
    // 앱 팔레트를 복사해 둔다(다음 펼침부터). 할당 실패는 OutOfMemory이고 앞 팔레트를 둔다.
    Result<void> SetPalette(Span<const ColorPaletteEntry> palette) noexcept;
    // 최근 색 줄과 선택기 테마 막대의 저장소다(콤보보다 오래 살아야 한다).
    void SetThemeStore(ColorThemeStore* store) noexcept;
    void SetUseAlpha(bool useAlpha) noexcept;
    // "More..." 선택기의 화면 설정이다(선택기가 바꾸면 이어 간다 — 25.6절 ColorPickerSettings).
    void SetPickerSettings(const ColorPickerSettings& settings) noexcept;
    const ColorPickerSettings& PickerSettings() const noexcept;
    void SetOnPickerSettingsChanged(Delegate<void(const ColorPickerSettings&)>&& callback) noexcept;
    // 보이는 값이다(알리지 않는다). 색이 비유한이면 InvalidArgument다.
    Result<void> SetChoice(const ColorPaletteChoice& choice) noexcept;
    const ColorPaletteChoice& Choice() const noexcept;
    void SetOnChosen(Delegate<void(const ColorPaletteChoice&)>&& callback) noexcept;

    // 시험: 열린 격자·선택기(닫혀 있으면 null), 보이는 이름.
    ColorPaletteGrid* Grid() const noexcept;
    ColorPicker* Picker() const noexcept;
    StringView DisplayName() const noexcept;

private:
    void ApplyStyles(const UiHostServices& host) noexcept override;
    Result<SharedPtr<Element>> MakePopup() noexcept;
    Result<SharedPtr<Element>> MakeGrid() noexcept;
    Result<SharedPtr<Element>> MakePicker() noexcept;
    void HandleChosen(const ColorPaletteChoice& choice) noexcept;
    void OpenPicker() noexcept;
    void RefreshDisplay() noexcept;
    const ThemeColors& CurrentTheme() const noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    Platform platform_;
    float fontSize_ = 0;
    bool initialized_ = false;
    bool useAlpha_ = true;
    ColorThemeStore* themes_ = nullptr;
    ComboBoxStyle comboStyle_;
    Array<ColorPaletteEntry> palette_;
    ColorPaletteChoice choice_{};
    String displayName_;
    SharedPtr<ColorBlock> swatch_;
    SharedPtr<TextLabel> nameLabel_;
    // 견본 | 이름 | 화살표 줄이다(칸 사이를 테마로 다시 넣는다).
    SharedPtr<HorizontalStack> row_;
    // 다음 펼침이 고급 선택기인지다("More..." 뒤 한 번).
    bool pickerMode_ = false;
    // 선택기를 열기 전 값이다(취소가 되돌린다 — 테마 slot이면 slot 그대로).
    ColorPaletteChoice pickerBefore_{};
    ColorPickerSettings pickerSettings_{};
    Delegate<void(const ColorPickerSettings&)> pickerSettingsChanged_;
    WeakPtr<ColorPaletteGrid> grid_;
    WeakPtr<ColorPicker> picker_;
    Delegate<void(const ColorPaletteChoice&)> chosen_;
};

} // namespace rocks::ui
