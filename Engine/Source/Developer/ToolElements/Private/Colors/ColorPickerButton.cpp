#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <UiCore/UiHostServices.h>
#include <UiFramework/Colors/ColorBlock.h>
#include <ToolElements/Colors/ColorPicker.h>
#include <ToolElements/Colors/ColorPickerButton.h>
#include <UiCore/Styles/ButtonStyle.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogColorPickerButton{"ToolElements.ColorPickerButton"};

// 견본 모서리다(바깥 반경에서 여백을 뺀 동심 반경 — 기본 4 − 2 = 2, UE 견본은 4).
Vec4 SwatchRadii(const ColorPickerStyle& look) noexcept {
    const float radius = math::Max(0.0f, look.pickerButtonRadius - look.pickerButtonPadding);
    return {radius, radius, radius, radius};
}

// 견본 테두리 버튼이다(UE ColorStructCustomization 170–191행의 테두리 색 — 평소 InputOutline·올림
// Hover, 541–546행): 입력 바탕 둥근 칸에 테두리 1을 두르고 여백(기본 2) 안에 견본을 둔다(테두리와
// 견본 사이 1 px 입력 바탕 띠 — Rocks, UE는 1이라 견본이 테두리에 붙어 답답하다, 35.11).
ButtonStyle SwatchButtonStyle(const ColorPickerStyle& look) noexcept {
    const StyleBrush outline =
        StyleBrush::RoundedBox(ThemeSlot::Input, look.pickerButtonRadius, ThemeSlot::InputOutline,
                               ColorPickerButtonOutlineWidth);
    const StyleBrush hover = StyleBrush::RoundedBox(
        ThemeSlot::Input, look.pickerButtonRadius, ThemeSlot::Hover, ColorPickerButtonOutlineWidth);
    const float padding = look.pickerButtonPadding;
    return {.normal = outline,
            .hovered = hover,
            .pressed = hover,
            .disabled = outline,
            .normalPadding = {padding, padding, padding, padding},
            .pressedPadding = {padding, padding, padding, padding}};
}

ColorBlockAlphaMode SwatchAlphaMode(bool useAlpha) noexcept {
    // 알파를 쓰면 앞 절반 알파 적용·뒤 절반 불투명(UE 디테일 Separate — 25.2절), 아니면 무시한다.
    return useAlpha ? ColorBlockAlphaMode::Separate : ColorBlockAlphaMode::Ignore;
}

} // namespace

ColorPickerButton::ColorPickerButton(Allocator& allocator, SharedPtr<TextShaper> shaper,
                                     Platform platform) noexcept
    : MenuAnchor(allocator), allocator_(allocator), shaper_(Move(shaper)), platform_(platform) {
}

ColorPickerButton::~ColorPickerButton() noexcept = default;

Result<void> ColorPickerButton::Initialize(float fontSize) noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto swatch = SharedPtr<ColorBlock>::TryMake(allocator_, allocator_);
    if (!swatch) {
        return Result<void>::Failure(swatch.Error());
    }

    ColorBlock& block = *swatch.Value();
    auto ready = block.SetColor(color_);
    if (ready) {
        ready = block.SetSize(ColorPickerButtonSwatchSize);
    }

    if (ready) {
        ready = block.SetCornerRadius(SwatchRadii(DefaultColorPickerStyle()));
    }

    if (!ready) {
        return ready;
    }

    block.SetShowAlphaBackground(true);
    block.SetAlphaMode(SwatchAlphaMode(useAlpha_));
    fontSize_ = fontSize;
    swatch_ = swatch.Value();
    auto built = Construct(
        {.content = swatch_,
         .makeMenu = MenuFactory::CreateLambda([this]() noexcept { return MakePicker(); }),
         .placement = MenuPlacement::Below});
    if (built) {
        built = SetStyle(SwatchButtonStyle(DefaultColorPickerStyle()));
    }

    if (!built) {
        return built;
    }

    // 닫히면(확인·취소·바깥 누름) 선택기에 알린다 — 닫기 규칙과 닫힘 콜백.
    SetOnOpenChanged(Delegate<void(bool)>::CreateLambda([this](bool open) noexcept {
        if (open) {
            return;
        }

        if (const SharedPtr<ColorPicker> picker = picker_.Lock()) {
            picker->NotifyClosed();
        }

        picker_.Reset();
    }));
    initialized_ = true;
    return Result<void>::Success();
}

void ColorPickerButton::ApplyStyles(const UiHostServices& host) noexcept {
    MenuAnchor::ApplyStyles(host);
    if (!swatch_) {
        return;
    }

    // 테두리 여백·반경과 동심 견본 반경은 활성 "ColorPicker" 항목이다(42.7절 UWS4b2).
    const ColorPickerStyle* found = host.FindStyle<ColorPickerStyle>(ColorPickerStyleName);
    const ColorPickerStyle& look = found ? *found : DefaultColorPickerStyle();
    auto applied = SetStyle(SwatchButtonStyle(look));
    if (applied) {
        applied = swatch_->SetCornerRadius(SwatchRadii(look));
    }

    if (!applied) {
        Log::Warning(LogColorPickerButton,
                     "The color picker button could not take the theme style: {Error}",
                     ErrorCodeName(applied.Error()));
    }
}

Result<SharedPtr<Element>> ColorPickerButton::MakePicker() noexcept {
    auto made = SharedPtr<ColorPicker>::TryMake(allocator_, allocator_, shaper_, platform_);
    if (!made) {
        return Result<SharedPtr<Element>>::Failure(made.Error());
    }

    ColorPickerArgs args;
    args.initialColor = color_;
    args.useAlpha = useAlpha_;
    args.onlyRefreshOnMouseUp = onlyOnMouseUp_;
    args.onlyRefreshOnOk = onlyOnOk_;
    args.clampValue = clamp_;
    args.settings = settings_;
    args.themes = themes_;
    args.onCommitted =
        Delegate<void(LinearColor)>::CreateLambda([this](LinearColor color) noexcept {
            ShowColor(color);
            committed_.ExecuteIfBound(color);
        });
    // 취소는 견본을 처음 색으로 되돌리고, 묶인 취소 콜백이 없으면 반영으로 알린다(UE DiscardColor).
    args.onCancelled =
        Delegate<void(LinearColor)>::CreateLambda([this](LinearColor initial) noexcept {
            ShowColor(initial);
            if (cancelled_.IsBound()) {
                cancelled_.Execute(initial);
            } else {
                committed_.ExecuteIfBound(initial);
            }
        });
    args.onClosed = Delegate<void()>::CreateLambda([this]() noexcept { closed_.ExecuteIfBound(); });
    args.onSettingsChanged = Delegate<void(const ColorPickerSettings&)>::CreateLambda(
        [this](const ColorPickerSettings& settings) noexcept {
            settings_ = settings;
            settingsChanged_.ExecuteIfBound(settings);
        });
    auto initialized = made.Value()->Initialize(Move(args), fontSize_);
    if (!initialized) {
        return Result<SharedPtr<Element>>::Failure(initialized.Error());
    }

    made.Value()->SetOnRequestClose(Delegate<void()>::CreateLambda([this]() noexcept { Close(); }));
    picker_ = WeakPtr<ColorPicker>(made.Value());
    return Result<SharedPtr<Element>>::Success(SharedPtr<Element>(made.Value()));
}

void ColorPickerButton::ShowColor(LinearColor color) noexcept {
    color_ = color;
    if (swatch_) {
        (void)swatch_->SetColor(color);
    }
}

Result<void> ColorPickerButton::SetColor(LinearColor color) noexcept {
    if (!color.IsFinite()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ShowColor(color);
    return Result<void>::Success();
}

LinearColor ColorPickerButton::GetColor() const noexcept {
    return color_;
}

void ColorPickerButton::SetUseAlpha(bool useAlpha) noexcept {
    useAlpha_ = useAlpha;
    if (swatch_) {
        swatch_->SetAlphaMode(SwatchAlphaMode(useAlpha));
    }
}

void ColorPickerButton::SetRefreshPolicy(bool onlyOnMouseUp, bool onlyOnOk) noexcept {
    onlyOnMouseUp_ = onlyOnMouseUp;
    onlyOnOk_ = onlyOnOk;
}

void ColorPickerButton::SetClampValue(bool clamp) noexcept {
    clamp_ = clamp;
}

void ColorPickerButton::SetThemeStore(ColorThemeStore* store) noexcept {
    themes_ = store;
}

void ColorPickerButton::SetSettings(const ColorPickerSettings& settings) noexcept {
    settings_ = settings;
}

const ColorPickerSettings& ColorPickerButton::Settings() const noexcept {
    return settings_;
}

void ColorPickerButton::SetOnColorCommitted(Delegate<void(LinearColor)>&& callback) noexcept {
    committed_ = Move(callback);
}

void ColorPickerButton::SetOnCancelled(Delegate<void(LinearColor)>&& callback) noexcept {
    cancelled_ = Move(callback);
}

void ColorPickerButton::SetOnClosed(Delegate<void()>&& callback) noexcept {
    closed_ = Move(callback);
}

void ColorPickerButton::SetOnSettingsChanged(
    Delegate<void(const ColorPickerSettings&)>&& callback) noexcept {
    settingsChanged_ = Move(callback);
}

ColorPicker* ColorPickerButton::Picker() const noexcept {
    return picker_.Lock().Get();
}

} // namespace rocks::ui
