#pragma once

#include <Core/Delegate.h>
#include <UiCore/Element.h>
#include <UiCore/Styles/ColorPickerStyle.h>
#include <UiCore/Styles/WindowStyle.h>
#include <UiFramework/Application/Platform.h>
#include <ToolElements/Colors/ColorPickerArgs.h>
#include <ToolElements/Colors/ColorPickerChannel.h>

namespace rocks::ui {

class Button;
class CheckBox;
class ColorArea;
class ColorBlock;
class ColorSlider;
class ColorSpectrum;
class ColorSquare;
class ColorThemeBar;
class ColorWheel;
class EditableTextBox;
class EyeDropperButton;
class Image;
class TextLabel;
class TextShaper;

// 선택기 배치 값이다(Docs/Design/UiToolkit 25.6절 — UE SColorPicker 129–478행: 바탕 여백 16, 행
// 간격 16, 색 영역 304×200, 오른쪽 열 여백 20, 견본 106×32 간격 2, 버튼 48×28, 16진 상자 최소 폭
// 109). 전체 폭 462는 UE DEFAULT_WINDOW_SIZE와 같다.
inline constexpr float ColorPickerPadding = 16.0f;
inline constexpr float ColorPickerRowGap = 16.0f;
inline constexpr Vec2 ColorPickerAreaSize{304.0f, 200.0f};
inline constexpr float ColorPickerColumnGap = 20.0f;
inline constexpr Vec2 ColorPickerPreviewSize{106.0f, 32.0f};
inline constexpr float ColorPickerPreviewGap = 2.0f;
inline constexpr float ColorPickerItemGap = 8.0f;
inline constexpr Vec2 ColorPickerToolButtonSize{48.0f, 28.0f};
inline constexpr float ColorPickerToolButtonGap = 10.0f;
inline constexpr float ColorPickerCheckBoxSize = 16.0f;
inline constexpr float ColorPickerHdrLabelHeight = 14.0f;
inline constexpr float ColorPickerSliderGap = 8.0f;
inline constexpr float ColorPickerHexModeWidth = 82.0f;
inline constexpr float ColorPickerHexBoxWidth = 109.0f;
inline constexpr Vec2 ColorPickerDialogButtonSize{80.0f, 24.0f};
inline constexpr float ColorPickerInlineGap = 8.0f;
// 테마 막대 바탕(Recessed) 여백이다(UE SBorder Padding 8).
inline constexpr float ColorPickerThemePadding = 8.0f;
// 한 번 반영이 이 시간을 넘으면 그 뒤 비강제 갱신을 다음 반영까지 건너뛴다(UE
// MAX_ALLOWED_UPDATE_TIME).
inline constexpr double MaxAllowedUpdateSeconds = 0.1;

// 고급 색 선택기다(Docs/Design/UiToolkit 25.6절 — UE SColorPicker). 색 영역(휠·스펙트럼·사각형 —
// 오른쪽 누름이나 모드 버튼으로 바꾼다), 새·이전 색 견본, HDR 강도, sRGB 미리보기, R·G·B·A·H·S·V 색
// 막대, 16진 입력, 확인·취소(팝업 형태)를 둔다. 색은 실시간으로 반영하고(UE ApplyNewTargetColor
// 조건), 취소하면 처음 색으로 되돌린다. Initialize를 먼저 부른다. 팝업으로 여는 것은
// ColorPickerButton이다.
//
// 사용 예(인라인):
//   auto picker = SharedPtr<ColorPicker>::TryMake(allocator, allocator, shaper, platform);
//   ColorPickerArgs args;
//   args.initialColor = material.color;
//   args.inlineForm = true;
//   args.onCommitted = Delegate<void(LinearColor)>::CreateLambda(
//       [](LinearColor color) noexcept { material.color = color; });
//   (void)picker.Value()->Initialize(Move(args), SmallFontSize);
class ROCKS_TOOLELEMENTS_API ColorPicker final : public Element {
    ROCKS_UI_ELEMENT(ColorPicker, Element)

public:
    ColorPicker(Allocator& allocator, SharedPtr<TextShaper> shaper, Platform platform) noexcept;
    ~ColorPicker() noexcept override;

    // 자식을 만들고 처음 색을 보인다. 한 번만 부른다(AlreadyExists). 처음 색이 비유한이면
    // InvalidArgument, 만들기 실패는 그 오류다.
    Result<void> Initialize(ColorPickerArgs&& args, float fontSize) noexcept;

    // 지금 색(선형 RGB)·HSV·처음 색이다.
    LinearColor CurrentColor() const noexcept;
    LinearColor CurrentHsv() const noexcept;
    LinearColor InitialColor() const noexcept;
    const ColorPickerSettings& Settings() const noexcept;
    // 모드를 바꾼다(save면 설정 바뀜을 알린다 — 모드 버튼, 오른쪽 누름은 저장하지 않는다).
    void SetMode(ColorPickerMode mode, bool save) noexcept;

    // 확인(반영 + 닫기 요청)·취소(처음 색 + 닫기 요청)다. 팝업을 연 쪽이 닫기 요청을 받는다.
    void Ok() noexcept;
    void Cancel() noexcept;
    void SetOnRequestClose(Delegate<void()>&& callback) noexcept;
    // 연 쪽이 선택기를 닫았다(확인·취소가 아니면 확인 때만 갱신일 때만 처음 색으로 되돌린다 — UE
    // 닫기 규칙). 진행 중 상호작용을 끝내고 닫힘 콜백을 부른다. 두 번째부터는 아무것도 하지 않는다.
    void NotifyClosed() noexcept;

    // 시험·갤러리: 지금 모드의 색 영역, 채널 막대, 16진 상자, 상호작용 중인지, 성능 느림인지.
    ColorArea* ActiveArea() const noexcept;
    ColorSlider* Slider(ColorPickerChannel channel) const noexcept;
    EditableTextBox* HexBox() const noexcept;
    // 테마 막대·테마 표시 버튼·새·이전 색 견본 "+" 버튼이다(저장소가 없거나 인라인이면 null).
    ColorThemeBar* ThemeBar() const noexcept;
    // 스포이드 버튼이다(인라인이면 null — 25.8절).
    EyeDropperButton* EyeDropper() const noexcept;
    Button* ThemesButton() const noexcept;
    Button* PreviewAddButton(bool old) const noexcept;
    bool IsInteractive() const noexcept;
    bool IsPerformanceLimited() const noexcept;
    // 16진 상자에 보이는(보일) 글자다.
    void WriteHexText(char (&output)[Color::HexTextCapacity]) const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;
    bool OnPreviewKeyChord(uint32 user, const input::InputEvent& event,
                           KeyChord chord) noexcept override;
    PointerReply OnPreviewPointerDown(const PointerEvent& event) noexcept override;

private:
    void ApplyStyles(const UiHostServices& host) noexcept override;
    Result<SharedPtr<TextLabel>> MakeLabel(StringView text) noexcept;
    Result<void> BuildSliders() noexcept;
    Result<void> BuildTools() noexcept;
    Result<void> BuildHexRow() noexcept;
    Result<void> BuildDialogButtons() noexcept;
    // 팝업 틀의 제목·닫기 버튼이다(25.6절 개정 3).
    Result<void> BuildFrame() noexcept;
    // 테마 막대·테마 표시 버튼·견본 "+" 버튼이다(25.6·25.7절).
    Result<void> BuildThemes() noexcept;
    Result<SharedPtr<Button>> MakePreviewAddButton(bool old) noexcept;
    // 저장소가 바뀌면 견본 "+"(테마일 때만)·막대 보이기를 맞춘다.
    void RefreshThemeControls() noexcept;
    void ToggleThemes() noexcept;
    void HandleThemeColor(LinearColor hsv) noexcept;
    // 스포이드 시작·값·끝이다(UE HandleEyeDropperButtonBegin·HandleRGBColorChanged·Complete).
    void HandleDropperBegin() noexcept;
    void HandleDropperValue(LinearColor rgb) noexcept;
    void HandleDropperComplete(bool cancelled) noexcept;
    void AddRecent(LinearColor hsv) noexcept;
    bool ThemesVisible() const noexcept;
    // 테마 막대 바탕 칸이다(보이지 않으면 빈 칸).
    Box2<float> ThemePanelBounds() const noexcept;
    // 틀이 내용 둘레에 차지하는 두께(왼쪽·위(제목 막대 포함)·오른쪽·아래)다. 인라인은 0이다.
    Vec4 FrameInsets() const noexcept;
    // 틀 닫기 버튼: 확인·취소가 아닌 닫기(닫기 규칙)를 요청한다.
    void CloseFromFrame() noexcept;
    Result<SharedPtr<Button>> MakeTextButton(StringView text, bool primary) noexcept;
    // 아이콘 버튼이다. iconOut이 있으면 아이콘 요소를 돌려준다(아이콘을 바꿀 때).
    Result<SharedPtr<Button>> MakeIconButton(VectorImageKey icon,
                                             SharedPtr<Image>* iconOut = nullptr) noexcept;

    // 색을 바꾸고(HSV·RGB) 화면을 맞춘 뒤 갱신 조건에 따라 반영한다(UE SetNewTargetColor*).
    void SetFromHsv(LinearColor hsv, bool force) noexcept;
    void SetFromRgb(LinearColor rgb, bool force) noexcept;
    void ApplyNewTarget(bool force) noexcept;
    void UpdateColorPick() noexcept;
    void Discard() noexcept;
    void BeginInteractive() noexcept;
    void EndInteractive() noexcept;
    void HandleArea(LinearColor hsv, bool wheel) noexcept;
    void HandleChannel(ColorPickerChannel channel, double value) noexcept;
    void HandleHexCommitted(StringView text) noexcept;
    void RefreshControls() noexcept;
    void RefreshGradients() noexcept;
    void RefreshModeVisibility() noexcept;
    void RefreshHexModeLabel() noexcept;
    void NotifySettings() noexcept;
    Box2<float> AreaBounds() const noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    Platform platform_;
    float fontSize_ = 0;
    bool initialized_ = false;
    ColorPickerStyle style_;
    WindowStyle windowStyle_;
    ColorPickerArgs args_;
    ColorPickerSettings settings_;
    LinearColor oldHsv_{};
    LinearColor currentHsv_{};
    LinearColor currentRgb_{};
    bool interactive_ = false;
    // 상호작용 시작 때 색이다(인라인 최근 색 — 바뀌었을 때만 더한다).
    LinearColor interactiveStartHsv_{};
    bool performanceLimited_ = false;
    bool closedByDialog_ = false;
    bool closed_ = false;
    Delegate<void()> requestClose_;

    SharedPtr<ColorWheel> wheel_;
    SharedPtr<ColorSpectrum> spectrum_;
    SharedPtr<ColorSquare> square_;
    SharedPtr<ColorSlider> verticalSaturation_;
    SharedPtr<ColorSlider> verticalValue_;
    SharedPtr<ColorSlider> verticalAlpha_;
    SharedPtr<ColorBlock> newBlock_;
    SharedPtr<ColorBlock> oldBlock_;
    SharedPtr<TextLabel> hdrLabel_;
    SharedPtr<CheckBox> srgbCheck_;
    SharedPtr<TextLabel> srgbLabel_;
    SharedPtr<Button> modeButton_;
    SharedPtr<EyeDropperButton> eyeDropper_;
    // 스포이드 시작 때 색이다(Esc 취소가 되돌릴 색 — Rocks 결정).
    LinearColor dropperStartHsv_{};
    SharedPtr<Image> modeIcon_;
    SharedPtr<ColorSlider> sliders_[static_cast<usize>(ColorPickerChannel::Count)];
    SharedPtr<Button> hexModeButton_;
    SharedPtr<TextLabel> hexModeLabel_;
    SharedPtr<EditableTextBox> hexBox_;
    SharedPtr<Button> okButton_;
    SharedPtr<TextLabel> titleLabel_;
    SharedPtr<Button> closeButton_;
    SharedPtr<Button> cancelButton_;
    SharedPtr<ColorThemeBar> themeBar_;
    SharedPtr<Button> themesButton_;
    SharedPtr<Image> themesIcon_;
    SharedPtr<Button> addNewButton_;
    SharedPtr<Button> addOldButton_;
    DelegateHandle themeSubscription_{};
};

} // namespace rocks::ui
