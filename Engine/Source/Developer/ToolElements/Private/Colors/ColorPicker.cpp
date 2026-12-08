#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/UiHostServices.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Colors/ColorBlock.h>
#include <ToolElements/Colors/ColorPicker.h>
#include <UiFramework/Colors/ColorPickerMath.h>
#include <ToolElements/Colors/ColorSlider.h>
#include <ToolElements/Colors/ColorSpectrum.h>
#include <ToolElements/Colors/ColorSquare.h>
#include <ToolElements/Colors/ColorThemeBar.h>
#include <ToolElements/Colors/ColorThemeStore.h>
#include <ToolElements/Colors/ColorWheel.h>
#include <ToolElements/Colors/EyeDropperButton.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/Image.h>
#include <UiFramework/Popups/ToolTip.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogColorPicker{"UiFramework.ColorPicker"};
constexpr usize ChannelCount = static_cast<usize>(ColorPickerChannel::Count);
// 막대 값(UE 699–814행): 숫자 상한(자르지 않으면 큰 값), 단계, 색상 막대 끝.
constexpr double PickerSpinMaximum = 3.402823466e38;
constexpr double PickerChannelDelta = 0.001;
constexpr double PickerHueDelta = 1.0;
constexpr Vec2 PickerIconSize{20.0f, 20.0f};
// HDR 강도 글자 자릿수(소수 2자리)다.
constexpr double HdrDigitsScale = 100.0;
// 오류 문구다(영어 — 실행 메시지).
constexpr StringView HexErrorText = "Not a hex color";
// 팝업 틀 제목이다(UE 선택기 창 제목).
constexpr StringView PickerTitle = "Color Picker";
// 테마 표시 버튼·견본 "+" 툴팁이다(UE LOCTEXT와 같은 문구).
constexpr StringView ThemesToolTipText = "Toggle visibility of color themes";
constexpr StringView PreviewAddToolTipText = "Add this color to the current color theme";

constexpr const char* ChannelLabels[ChannelCount] = {"R", "G", "B", "A", "H", "S", "V"};

usize Index(ColorPickerChannel channel) noexcept {
    return static_cast<usize>(channel);
}

ColorPickerMode NextMode(ColorPickerMode mode) noexcept {
    const auto next = static_cast<uint8>((static_cast<uint8>(mode) + 1) %
                                         static_cast<uint8>(ColorPickerMode::Count));
    return static_cast<ColorPickerMode>(next);
}

VectorImageKey ModeIcon(ColorPickerMode mode) noexcept {
    switch (mode) {
    case ColorPickerMode::Spectrum:
        return icons::ColorPickerModeSpectrum;
    case ColorPickerMode::Square:
        return icons::ColorPickerModeSquare;
    case ColorPickerMode::Wheel:
    default:
        return icons::ColorPickerModeWheel;
    }
}

// 음수 채널을 0으로 막는다(HDR은 허용 — UE SetNewTargetColor*).
LinearColor ClampNegative(LinearColor color) noexcept {
    return {math::Max(color.r, 0.0f), math::Max(color.g, 0.0f), math::Max(color.b, 0.0f),
            math::Clamp(color.a, 0.0f, 1.0f)};
}

LinearColor ClampUnit(LinearColor color) noexcept {
    return {math::Clamp(color.r, 0.0f, 1.0f), math::Clamp(color.g, 0.0f, 1.0f),
            math::Clamp(color.b, 0.0f, 1.0f), math::Clamp(color.a, 0.0f, 1.0f)};
}

// 네 모서리가 같은 반경이다.
Vec4 UniformRadii(float radius) noexcept {
    return {radius, radius, radius, radius};
}

} // namespace

ColorPicker::ColorPicker(Allocator& allocator, SharedPtr<TextShaper> shaper,
                         Platform platform) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), platform_(platform),
      style_(DefaultColorPickerStyle()), windowStyle_(DefaultWindowStyle()) {
}

ColorPicker::~ColorPicker() noexcept {
    if (args_.themes) {
        args_.themes->RemoveOnChanged(themeSubscription_);
    }
}

Result<SharedPtr<TextLabel>> ColorPicker::MakeLabel(StringView value) noexcept {
    auto label = SharedPtr<TextLabel>::TryMake(allocator_, allocator_);
    if (!label) {
        return label;
    }

    Text text = Text::FromValue(value);

    auto shaped = shaper_->Shape(*label.Value(), text, fontSize_);
    if (!shaped) {
        return Result<SharedPtr<TextLabel>>::Failure(shaped.Error());
    }

    return label;
}

Result<SharedPtr<Button>> ColorPicker::MakeTextButton(StringView value, bool primary) noexcept {
    auto label = MakeLabel(value);
    if (!label) {
        return Result<SharedPtr<Button>>::Failure(label.Error());
    }

    auto button = SharedPtr<Button>::TryMake(allocator_, allocator_);
    if (!button) {
        return button;
    }

    // 대화 상자 버튼 글자는 가운데다(25.6절 — UE SButton HAlign·VAlign Center). 주 단추는 활성
    // "PrimaryButton", 나머지는 기본 "Button" 규칙이다.
    auto built = button.Value()->Construct({.content = label.Value(),
                                            .horizontalAlignment = StackAlignment::Center,
                                            .verticalAlignment = StackAlignment::Center});
    if (built && primary) {
        built = button.Value()->SetThemeStyle(PrimaryButtonStyleName, PrimaryButtonStyle);
    }

    if (!built) {
        return Result<SharedPtr<Button>>::Failure(built.Error());
    }

    return button;
}

Result<SharedPtr<Button>> ColorPicker::MakeIconButton(VectorImageKey icon,
                                                      SharedPtr<Image>* iconOut) noexcept {
    auto image = SharedPtr<Image>::TryMake(allocator_, allocator_);
    if (!image) {
        return Result<SharedPtr<Button>>::Failure(image.Error());
    }

    Brush brush;
    brush.mode = BrushMode::Image;
    brush.vectorImage = icon;
    brush.imageSize = PickerIconSize;
    auto set = image.Value()->SetBrush(brush);
    auto button = set ? SharedPtr<Button>::TryMake(allocator_, allocator_)
                      : Result<SharedPtr<Button>>::Failure(set.Error());
    if (!button) {
        return button;
    }

    // 모양은 기본 "Button" 규칙이다(활성 테마를 따른다).
    auto built = button.Value()->Construct({.content = image.Value()});
    if (!built) {
        return Result<SharedPtr<Button>>::Failure(built.Error());
    }

    if (iconOut) {
        *iconOut = image.Value();
    }

    return button;
}

Result<void> ColorPicker::Initialize(ColorPickerArgs&& args, float fontSize) noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args.initialColor.IsFinite()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    fontSize_ = fontSize;
    args_ = Move(args);
    settings_ = args_.settings;
    currentRgb_ = ClampNegative(args_.initialColor);
    if (args_.clampValue) {
        currentRgb_ = ClampUnit(currentRgb_);
    }

    currentHsv_ = currentRgb_.LinearRGBToHSV();
    oldHsv_ = currentHsv_;

    // 색 영역 셋(모드마다 하나만 보인다).
    auto wheel = SharedPtr<ColorWheel>::TryMake(allocator_, allocator_);
    auto spectrum = SharedPtr<ColorSpectrum>::TryMake(allocator_, allocator_);
    auto square = SharedPtr<ColorSquare>::TryMake(allocator_, allocator_);
    if (!wheel || !spectrum || !square) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    wheel_ = wheel.Value();
    spectrum_ = spectrum.Value();
    square_ = square.Value();
    ColorArea* const areas[] = {wheel_.Get(), spectrum_.Get(), square_.Get()};
    for (ColorArea* area : areas) {
        const bool isWheel = area == wheel_.Get();
        area->SetOnValueChanged(Delegate<void(LinearColor)>::CreateLambda(
            [this, isWheel](LinearColor hsv) noexcept { HandleArea(hsv, isWheel); }));
        area->SetOnDragBegin(
            Delegate<void()>::CreateLambda([this]() noexcept { BeginInteractive(); }));
        area->SetOnDragEnd(Delegate<void()>::CreateLambda([this]() noexcept { EndInteractive(); }));
    }

    Result<void> built = TryAddChild(wheel_);
    if (built) {
        built = TryAddChild(spectrum_);
    }

    if (built) {
        built = TryAddChild(square_);
    }

    if (built) {
        built = BuildSliders();
    }

    if (built && !args_.inlineForm) {
        built = BuildTools();
    }

    if (built && !args_.inlineForm) {
        built = BuildHexRow();
    }

    if (built && !args_.inlineForm) {
        built = BuildDialogButtons();
    }

    if (built && !args_.inlineForm) {
        built = BuildFrame();
    }

    if (built && !args_.inlineForm && args_.themes) {
        built = BuildThemes();
    }

    if (!built) {
        return built;
    }

    if (args_.themes && !args_.inlineForm) {
        auto subscribed = args_.themes->AddOnChanged(
            Delegate<void()>::CreateLambda([this]() noexcept { RefreshThemeControls(); }));
        if (!subscribed) {
            return Result<void>::Failure(subscribed.Error());
        }

        themeSubscription_ = subscribed.Value();
    }

    initialized_ = true;
    RefreshThemeControls();
    RefreshModeVisibility();
    RefreshControls();
    InvalidateLayout();
    return Result<void>::Success();
}

Result<void> ColorPicker::BuildSliders() noexcept {
    const auto make = [this]() noexcept {
        return SharedPtr<ColorSlider>::TryMake(allocator_, allocator_, shaper_, platform_);
    };
    // 세로 막대: 휠 모드의 채도·명도, 사각형·인라인의 알파.
    SharedPtr<ColorSlider>* verticals[] = {&verticalSaturation_, &verticalValue_, &verticalAlpha_};
    const ColorPickerChannel verticalChannels[] = {
        ColorPickerChannel::Saturation, ColorPickerChannel::Value, ColorPickerChannel::Alpha};
    for (usize i = 0; i < 3; ++i) {
        auto made = make();
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        auto ready = made.Value()->Initialize(fontSize_, ColorSliderOrientation::Vertical);
        if (ready) {
            ready = TryAddChild(made.Value());
        }

        if (!ready) {
            return ready;
        }

        const ColorPickerChannel channel = verticalChannels[i];
        ColorSlider& slider = *made.Value();
        slider.SetOnValueChanged(Delegate<void(double)>::CreateLambda(
            [this, channel](double value) noexcept { HandleChannel(channel, value); }));
        slider.SetOnBarDragBegin(
            Delegate<void()>::CreateLambda([this]() noexcept { BeginInteractive(); }));
        slider.SetOnBarDragEnd(
            Delegate<void(double)>::CreateLambda([this](double) noexcept { EndInteractive(); }));
        if (channel == ColorPickerChannel::Alpha) {
            slider.SetAlphaBackground(true);
        }

        *verticals[i] = made.Value();
    }

    if (args_.inlineForm) {
        return Result<void>::Success();
    }

    // 가로 막대 일곱(R·G·B·A·H·S·V — UE MakeColorSpinBox).
    for (usize i = 0; i < ChannelCount; ++i) {
        const auto channel = static_cast<ColorPickerChannel>(i);
        if (channel == ColorPickerChannel::Alpha && !args_.useAlpha) {
            continue;
        }

        auto made = make();
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        ColorSlider& slider = *made.Value();
        auto ready = slider.Initialize(fontSize_, ColorSliderOrientation::Horizontal);
        const bool hue = channel == ColorPickerChannel::Hue;
        const bool alpha = channel == ColorPickerChannel::Alpha;
        if (ready) {
            ready = slider.SetSpinRange(
                0.0, args_.clampValue || alpha ? 1.0 : (hue ? HueSliderEnd : PickerSpinMaximum));
        }

        if (ready) {
            ready = slider.SetSliderRange(0.0, hue ? HueSliderEnd : 1.0);
        }

        if (ready) {
            ready = slider.SetDelta(hue ? PickerHueDelta : PickerChannelDelta);
        }

        if (ready) {
            auto label = MakeLabel(ChannelLabels[i]);
            ready = label ? slider.SetLabel(label.Value()) : Result<void>::Failure(label.Error());
        }

        if (ready) {
            ready = TryAddChild(made.Value());
        }

        if (!ready) {
            return ready;
        }

        slider.SetDynamicMaximum(!hue);
        slider.SetAlphaBackground(alpha);
        slider.SetOnValueChanged(Delegate<void(double)>::CreateLambda(
            [this, channel](double value) noexcept { HandleChannel(channel, value); }));
        slider.SetOnBarDragBegin(
            Delegate<void()>::CreateLambda([this]() noexcept { BeginInteractive(); }));
        slider.SetOnBarDragEnd(
            Delegate<void(double)>::CreateLambda([this](double) noexcept { EndInteractive(); }));
        slider.SetOnSpinDragBegin(
            Delegate<void()>::CreateLambda([this]() noexcept { BeginInteractive(); }));
        slider.SetOnSpinDragEnd(
            Delegate<void(double)>::CreateLambda([this](double) noexcept { EndInteractive(); }));
        sliders_[i] = made.Value();
    }

    return Result<void>::Success();
}

Result<void> ColorPicker::BuildTools() noexcept {
    auto newBlock = SharedPtr<ColorBlock>::TryMake(allocator_, allocator_);
    auto oldBlock = SharedPtr<ColorBlock>::TryMake(allocator_, allocator_);
    if (!newBlock || !oldBlock) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    newBlock_ = newBlock.Value();
    oldBlock_ = oldBlock.Value();
    ColorBlock* const blocks[] = {newBlock_.Get(), oldBlock_.Get()};
    for (ColorBlock* block : blocks) {
        block->SetColorIsHsv(true);
        block->SetShowAlphaBackground(true);
        block->SetAlphaMode(args_.useAlpha ? ColorBlockAlphaMode::SeparateReverse
                                           : ColorBlockAlphaMode::Ignore);
        auto ready = block->SetSize(ColorPickerPreviewSize);
        if (ready) {
            ready = block->SetCornerRadius(UniformRadii(style_.previewRadius));
        }

        if (!ready) {
            return ready;
        }
    }

    auto hdr = MakeLabel("HDR x1.00");
    auto check = SharedPtr<CheckBox>::TryMake(allocator_, allocator_);
    auto checkLabel = MakeLabel("sRGB Preview");
    auto mode = MakeIconButton(ModeIcon(NextMode(settings_.mode)), &modeIcon_);
    auto dropper = SharedPtr<EyeDropperButton>::TryMake(allocator_, allocator_, shaper_);
    if (!hdr || !check || !checkLabel || !mode || !dropper) {
        return Result<void>::Failure(!hdr          ? hdr.Error()
                                     : !check      ? check.Error()
                                     : !checkLabel ? checkLabel.Error()
                                     : !mode       ? mode.Error()
                                                   : dropper.Error());
    }

    auto dropperReady = dropper.Value()->Initialize();
    if (!dropperReady) {
        return dropperReady;
    }

    eyeDropper_ = dropper.Value();
    eyeDropper_->SetOnBegin(
        Delegate<void()>::CreateLambda([this]() noexcept { HandleDropperBegin(); }));
    eyeDropper_->SetOnValueChanged(Delegate<void(LinearColor)>::CreateLambda(
        [this](LinearColor rgb) noexcept { HandleDropperValue(rgb); }));
    eyeDropper_->SetOnComplete(Delegate<void(bool)>::CreateLambda(
        [this](bool cancelled) noexcept { HandleDropperComplete(cancelled); }));

    hdrLabel_ = hdr.Value();
    srgbCheck_ = check.Value();
    srgbLabel_ = checkLabel.Value();
    modeButton_ = mode.Value();
    auto state =
        srgbCheck_->SetState(settings_.srgbPreview ? CheckState::Checked : CheckState::Unchecked);
    if (!state) {
        return state;
    }

    srgbCheck_->SetOnChanged(
        Delegate<void(CheckState)>::CreateLambda([this](CheckState next) noexcept {
            settings_.srgbPreview = next == CheckState::Checked;
            RefreshControls();
            NotifySettings();
        }));
    modeButton_->SetOnClicked(Delegate<void()>::CreateLambda(
        [this]() noexcept { SetMode(NextMode(settings_.mode), true); }));
    const SharedPtr<Element> children[] = {newBlock_,  oldBlock_,   hdrLabel_,  srgbCheck_,
                                           srgbLabel_, modeButton_, eyeDropper_};
    for (const SharedPtr<Element>& child : children) {
        auto added = TryAddChild(child);
        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> ColorPicker::BuildHexRow() noexcept {
    auto modeLabel =
        MakeLabel(settings_.hexMode == ColorPickerHexMode::Srgb ? "Hex sRGB" : "Hex Linear");
    if (!modeLabel) {
        return Result<void>::Failure(modeLabel.Error());
    }

    hexModeLabel_ = modeLabel.Value();
    auto button = SharedPtr<Button>::TryMake(allocator_, allocator_);
    if (!button) {
        return Result<void>::Failure(button.Error());
    }

    auto built = button.Value()->Construct({.content = hexModeLabel_,
                                            .horizontalAlignment = StackAlignment::Center,
                                            .verticalAlignment = StackAlignment::Center});
    if (!built) {
        return built;
    }

    hexModeButton_ = button.Value();
    // 누를 때마다 sRGB ↔ Linear다(UE 콤보 두 항목과 같은 선택 — 25.6절).
    hexModeButton_->SetOnClicked(Delegate<void()>::CreateLambda([this]() noexcept {
        settings_.hexMode = settings_.hexMode == ColorPickerHexMode::Srgb
                                ? ColorPickerHexMode::Linear
                                : ColorPickerHexMode::Srgb;
        RefreshHexModeLabel();
        RefreshControls();
        NotifySettings();
    }));
    auto box =
        SharedPtr<EditableTextBox>::TryMake(allocator_, allocator_, shaper_, platform_, false);
    if (!box) {
        return Result<void>::Failure(box.Error());
    }

    auto ready = box.Value()->Initialize({}, fontSize_);
    if (!ready) {
        return ready;
    }

    hexBox_ = box.Value();
    hexBox_->Editor().SetOnTextCommitted(Delegate<void(StringView, TextCommitReason)>::CreateLambda(
        [this](StringView text, TextCommitReason) noexcept { HandleHexCommitted(text); }));
    auto added = TryAddChild(hexModeButton_);
    if (added) {
        added = TryAddChild(hexBox_);
    }

    return added;
}

Result<void> ColorPicker::BuildDialogButtons() noexcept {
    auto ok = MakeTextButton("OK", true);
    auto cancel = MakeTextButton("Cancel", false);
    if (!ok || !cancel) {
        return Result<void>::Failure(!ok ? ok.Error() : cancel.Error());
    }

    okButton_ = ok.Value();
    cancelButton_ = cancel.Value();
    okButton_->SetOnClicked(Delegate<void()>::CreateLambda([this]() noexcept { Ok(); }));
    cancelButton_->SetOnClicked(Delegate<void()>::CreateLambda([this]() noexcept { Cancel(); }));
    auto added = TryAddChild(okButton_);
    if (added) {
        added = TryAddChild(cancelButton_);
    }

    return added;
}

Result<void> ColorPicker::BuildFrame() noexcept {
    auto title = MakeLabel(PickerTitle);
    if (!title) {
        return Result<void>::Failure(title.Error());
    }

    auto icon = SharedPtr<Image>::TryMake(allocator_, allocator_);
    auto button = SharedPtr<Button>::TryMake(allocator_, allocator_);
    if (!icon || !button) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // 창 닫기 버튼과 같은 모양이다(창 버튼 크기의 아이콘을 전경색으로).
    Brush brush;
    brush.mode = BrushMode::Image;
    brush.vectorImage = windowStyle_.closeIcon;
    brush.imageSize = windowStyle_.buttonSize;
    auto ready = icon.Value()->SetBrush(brush);
    if (ready) {
        ready = button.Value()->Construct({.content = icon.Value(),
                                           .style = windowStyle_.closeButton,
                                           .horizontalAlignment = StackAlignment::Center,
                                           .verticalAlignment = StackAlignment::Center});
    }

    if (ready) {
        ready = TryAddChild(title.Value());
    }

    if (ready) {
        ready = TryAddChild(button.Value());
    }

    if (!ready) {
        return ready;
    }

    titleLabel_ = title.Value();
    closeButton_ = button.Value();
    closeButton_->SetOnClicked(
        Delegate<void()>::CreateLambda([this]() noexcept { CloseFromFrame(); }));
    return Result<void>::Success();
}

Result<SharedPtr<Button>> ColorPicker::MakePreviewAddButton(bool old) noexcept {
    auto icon = SharedPtr<Image>::TryMake(allocator_, allocator_);
    auto button = SharedPtr<Button>::TryMake(allocator_, allocator_);
    if (!icon || !button) {
        return Result<SharedPtr<Button>>::Failure(ErrorCode::OutOfMemory);
    }

    // 견본 위 덮개 버튼이다(UE ColorPicker.ColorPreviewButton): 올리면 어둡게 하고 "+"를 보인다.
    Brush brush;
    brush.mode = BrushMode::Image;
    brush.vectorImage = icons::Plus;
    brush.imageSize = PickerIconSize;
    ButtonStyle style;
    style.hovered = style_.previewButtonOverlay;
    style.pressed = style_.previewButtonOverlay;
    auto ready = icon.Value()->SetBrush(brush);
    if (ready) {
        ready = button.Value()->Construct({.content = icon.Value(),
                                           .style = style,
                                           .horizontalAlignment = StackAlignment::Center,
                                           .verticalAlignment = StackAlignment::Center,
                                           .focusable = false});
    }

    if (ready) {
        ready = button.Value()->SetToolTipFactory(
            Element::ToolTipFactory::CreateLambda([this]() noexcept -> Result<SharedPtr<Element>> {
                auto label = SharedPtr<TextLabel>::TryMake(allocator_, allocator_);
                Text text = Text::FromValue(PreviewAddToolTipText);
                auto tip = SharedPtr<ToolTip>::TryMake(allocator_, allocator_);
                if (!label || !text.IsValid() || !tip) {
                    return Result<SharedPtr<Element>>::Failure(ErrorCode::OutOfMemory);
                }

                auto shaped = shaper_->Shape(*label.Value(), text, ToolTipTextSize(*this));
                if (shaped) {
                    shaped = tip.Value()->Construct({.text = label.Value()});
                }

                if (!shaped) {
                    return Result<SharedPtr<Element>>::Failure(shaped.Error());
                }

                return Result<SharedPtr<Element>>::Success(tip.Value());
            }));
    }

    if (!ready) {
        return Result<SharedPtr<Button>>::Failure(ready.Error());
    }

    Image& plus = *icon.Value();
    plus.SetVisibility(Visibility::Hidden);
    button.Value()->SetOnHovered(Delegate<void()>::CreateLambda(
        [&plus]() noexcept { plus.SetVisibility(Visibility::HitTestInvisible); }));
    button.Value()->SetOnUnhovered(Delegate<void()>::CreateLambda(
        [&plus]() noexcept { plus.SetVisibility(Visibility::Hidden); }));
    // 누르면 그 견본 색을 지금 테마 맨 앞에 더한다(UE HandleNew·OldColorPreviewClicked).
    button.Value()->SetOnClicked(Delegate<void()>::CreateLambda([this, old]() noexcept {
        if (!args_.themes || !args_.themes->CurrentTheme()) {
            return;
        }

        auto added = args_.themes->AddColor(old ? oldHsv_ : currentHsv_);
        if (!added) {
            Log::Warning(LogColorPicker, "Could not add the color to the theme: {Error}",
                         ErrorCodeName(added.Error()));
        }
    }));
    return button;
}

Result<void> ColorPicker::BuildThemes() noexcept {
    auto bar = SharedPtr<ColorThemeBar>::TryMake(allocator_, allocator_, shaper_, platform_);
    if (!bar) {
        return Result<void>::Failure(bar.Error());
    }

    auto ready =
        bar.Value()->Initialize({.store = args_.themes,
                                 .useAlpha = args_.useAlpha,
                                 .srgbPreview = settings_.srgbPreview,
                                 .fontSize = fontSize_,
                                 .onSelect = Delegate<void(LinearColor)>::CreateLambda(
                                     [this](LinearColor hsv) noexcept { HandleThemeColor(hsv); }),
                                 .getActiveColor = Delegate<LinearColor()>::CreateLambda(
                                     [this]() noexcept { return currentHsv_; })});
    auto toggle =
        ready ? MakeIconButton(settings_.showThemes ? icons::ColorThemes : icons::ColorThemesOff,
                               &themesIcon_)
              : Result<SharedPtr<Button>>::Failure(ready.Error());
    auto addNew =
        toggle ? MakePreviewAddButton(false) : Result<SharedPtr<Button>>::Failure(toggle.Error());
    auto addOld =
        addNew ? MakePreviewAddButton(true) : Result<SharedPtr<Button>>::Failure(addNew.Error());
    if (!addOld) {
        return Result<void>::Failure(addOld.Error());
    }

    themeBar_ = bar.Value();
    themesButton_ = toggle.Value();
    addNewButton_ = addNew.Value();
    addOldButton_ = addOld.Value();
    themesButton_->SetOnClicked(
        Delegate<void()>::CreateLambda([this]() noexcept { ToggleThemes(); }));
    auto tip = themesButton_->SetToolTipFactory(
        Element::ToolTipFactory::CreateLambda([this]() noexcept -> Result<SharedPtr<Element>> {
            auto label = MakeLabel(ThemesToolTipText);
            auto made = SharedPtr<ToolTip>::TryMake(allocator_, allocator_);
            if (!label || !made) {
                return Result<SharedPtr<Element>>::Failure(ErrorCode::OutOfMemory);
            }

            auto built = made.Value()->Construct({.text = label.Value()});
            if (!built) {
                return Result<SharedPtr<Element>>::Failure(built.Error());
            }

            return Result<SharedPtr<Element>>::Success(made.Value());
        }));
    if (!tip) {
        return tip;
    }

    // 덮개 버튼은 견본 뒤에 더해 위에서 누름을 받는다.
    const SharedPtr<Element> children[] = {themeBar_, themesButton_, addNewButton_, addOldButton_};
    for (const SharedPtr<Element>& child : children) {
        auto added = TryAddChild(child);
        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

void ColorPicker::RefreshThemeControls() noexcept {
    if (!themeBar_) {
        return;
    }

    // 견본 "+"는 테마일 때만이다(최근 색이면 숨김 — UE HandleColorPreviewButtonVisibility).
    const Visibility add =
        args_.themes->CurrentTheme() ? Visibility::Visible : Visibility::Collapsed;
    addNewButton_->SetVisibility(add);
    addOldButton_->SetVisibility(add);
    themeBar_->SetVisibility(settings_.showThemes ? Visibility::Visible : Visibility::Collapsed);
    InvalidateLayout();
}

void ColorPicker::ToggleThemes() noexcept {
    settings_.showThemes = !settings_.showThemes;
    // 아이콘은 보일 때 ColorThemes, 숨길 때 ColorThemesOff다(UE HandleThemePanelButtonImageBrush).
    if (themesIcon_) {
        Brush brush;
        brush.mode = BrushMode::Image;
        brush.vectorImage = settings_.showThemes ? icons::ColorThemes : icons::ColorThemesOff;
        brush.imageSize = PickerIconSize;
        (void)themesIcon_->SetBrush(brush);
    }

    RefreshThemeControls();
    NotifySettings();
}

void ColorPicker::HandleThemeColor(LinearColor hsv) noexcept {
    // 알파를 안 쓰면 A = 1, 강제 갱신이다(UE HandleThemeBarColorSelected 1007–1017행).
    if (!args_.useAlpha) {
        hsv.a = 1.0f;
    }

    SetFromHsv(hsv, true);
}

void ColorPicker::HandleDropperBegin() noexcept {
    // 시작 색을 기억하고 상호작용을 시작한다(UE HandleEyeDropperButtonBegin).
    dropperStartHsv_ = currentHsv_;
    // 화면 색이 바뀌는 동안 색상환 선택자를 숨긴다(UE 1126–1129행).
    wheel_->SetShowSelector(false);
    BeginInteractive();
}

void ColorPicker::HandleDropperValue(LinearColor rgb) noexcept {
    // 화면 화소에는 알파가 없어 지금 알파를 둔다(Rocks 결정 — UE는 1로 바꾼다).
    rgb.a = currentRgb_.a;
    SetFromRgb(rgb, false);
}

void ColorPicker::HandleDropperComplete(bool cancelled) noexcept {
    wheel_->SetShowSelector(true);
    // 취소는 스포이드 시작 때 색으로 강제 되돌린다(25.8절 — UE는 선택기를 연 때의 색).
    if (cancelled) {
        SetFromHsv(dropperStartHsv_, true);
    }

    EndInteractive();
}

void ColorPicker::AddRecent(LinearColor hsv) noexcept {
    if (!args_.themes) {
        return;
    }

    auto added = args_.themes->AddRecent(hsv);
    if (!added) {
        Log::Warning(LogColorPicker, "Could not add the color to the recent colors: {Error}",
                     ErrorCodeName(added.Error()));
    }
}

bool ColorPicker::ThemesVisible() const noexcept {
    return themeBar_ && settings_.showThemes;
}

Box2<float> ColorPicker::ThemePanelBounds() const noexcept {
    if (!ThemesVisible()) {
        return {};
    }

    // 2행(막대 넷) 아래 + 16, 폭은 내용 폭(여백 안), 높이는 막대 + 위아래 여백 8.
    const Box2<float> area = AreaBounds();
    const float sliders = ColorSliderHorizontalSize.y * 4 + style_.sliderGap * 3;
    const float top = area.max.y + style_.rowGap + sliders + style_.rowGap;
    const float width = ColorPickerAreaSize.x + style_.columnGap + ColorPickerPreviewSize.x;
    const float height = themeBar_->GetDesiredSize().y + style_.themePadding * 2;
    return {{area.min.x, top}, {area.min.x + width, top + height}};
}

Vec4 ColorPicker::FrameInsets() const noexcept {
    if (args_.inlineForm) {
        return {};
    }

    const Vec4 border = windowStyle_.borderPadding;
    return {border.x, border.y + windowStyle_.buttonSize.y, border.z, border.w};
}

void ColorPicker::CloseFromFrame() noexcept {
    // 닫기 요청이 팝업을 닫으며 이 선택기를 놓아도 함수가 끝날 때까지 살려 둔다. 확인·취소가 아니라
    // 닫기 규칙이 적용된다.
    const SharedPtr<Element> keep = Parent() ? Parent()->FindChild(this) : SharedPtr<Element>{};
    requestClose_.ExecuteIfBound();
}

LinearColor ColorPicker::CurrentColor() const noexcept {
    return currentRgb_;
}

LinearColor ColorPicker::CurrentHsv() const noexcept {
    return currentHsv_;
}

LinearColor ColorPicker::InitialColor() const noexcept {
    return HsvToLinearColor(oldHsv_);
}

const ColorPickerSettings& ColorPicker::Settings() const noexcept {
    return settings_;
}

void ColorPicker::SetMode(ColorPickerMode mode, bool save) noexcept {
    if (mode >= ColorPickerMode::Count || mode == settings_.mode) {
        return;
    }

    settings_.mode = mode;
    if (modeIcon_) {
        Brush brush;
        brush.mode = BrushMode::Image;
        brush.vectorImage = ModeIcon(NextMode(mode));
        brush.imageSize = PickerIconSize;
        (void)modeIcon_->SetBrush(brush);
    }

    RefreshModeVisibility();
    RefreshControls();
    InvalidateLayout();
    if (save) {
        NotifySettings();
    }
}

void ColorPicker::NotifySettings() noexcept {
    args_.onSettingsChanged.ExecuteIfBound(settings_);
}

void ColorPicker::SetOnRequestClose(Delegate<void()>&& callback) noexcept {
    requestClose_ = Move(callback);
}

ColorArea* ColorPicker::ActiveArea() const noexcept {
    switch (settings_.mode) {
    case ColorPickerMode::Spectrum:
        return spectrum_.Get();
    case ColorPickerMode::Square:
        return square_.Get();
    case ColorPickerMode::Wheel:
    default:
        return wheel_.Get();
    }
}

ColorSlider* ColorPicker::Slider(ColorPickerChannel channel) const noexcept {
    return channel < ColorPickerChannel::Count ? sliders_[Index(channel)].Get() : nullptr;
}

EditableTextBox* ColorPicker::HexBox() const noexcept {
    return hexBox_.Get();
}

ColorThemeBar* ColorPicker::ThemeBar() const noexcept {
    return themeBar_.Get();
}

EyeDropperButton* ColorPicker::EyeDropper() const noexcept {
    return eyeDropper_.Get();
}

Button* ColorPicker::ThemesButton() const noexcept {
    return themesButton_.Get();
}

Button* ColorPicker::PreviewAddButton(bool old) const noexcept {
    return old ? addOldButton_.Get() : addNewButton_.Get();
}

bool ColorPicker::IsInteractive() const noexcept {
    return interactive_;
}

bool ColorPicker::IsPerformanceLimited() const noexcept {
    return performanceLimited_;
}

void ColorPicker::WriteHexText(char (&output)[Color::HexTextCapacity]) const noexcept {
    const Color quantized = settings_.hexMode == ColorPickerHexMode::Srgb
                                ? currentRgb_.ToSRGB()
                                : currentRgb_.QuantizeRound();
    quantized.WriteHex(output);
}

void ColorPicker::SetFromHsv(LinearColor hsv, bool force) noexcept {
    hsv.r = WrapHue(hsv.r);
    hsv.g = math::Clamp(hsv.g, 0.0f, 1.0f);
    hsv.b = math::Max(hsv.b, 0.0f);
    hsv.a = math::Clamp(hsv.a, 0.0f, 1.0f);
    if (args_.clampValue) {
        hsv.b = math::Min(hsv.b, 1.0f);
    }

    currentHsv_ = hsv;
    currentRgb_ = ClampNegative(HsvToLinearColor(hsv));
    RefreshControls();
    ApplyNewTarget(force);
}

void ColorPicker::SetFromRgb(LinearColor rgb, bool force) noexcept {
    rgb = ClampNegative(rgb);
    if (args_.clampValue) {
        rgb = ClampUnit(rgb);
    }

    currentRgb_ = rgb;
    LinearColor hsv = rgb.LinearRGBToHSV();
    // 회색(S = 0)이나 검정(V = 0)은 색상이 정해지지 않아 지금 색상을 둔다(막대·영역이 튀지 않게).
    if (hsv.g == 0 || hsv.b == 0) {
        hsv.r = currentHsv_.r;
    }

    currentHsv_ = hsv;
    RefreshControls();
    ApplyNewTarget(force);
}

void ColorPicker::ApplyNewTarget(bool force) noexcept {
    // UE ApplyNewTargetColor 608–627행.
    if ((force || (!args_.onlyRefreshOnMouseUp && !performanceLimited_)) &&
        (!args_.onlyRefreshOnOk || args_.inlineForm)) {
        UpdateColorPick();
    }
}

void ColorPicker::UpdateColorPick() noexcept {
    // 반영 시작 때 느림 표지를 끄고, 반영이 0.1초를 넘으면 켠다(UE 639–648행).
    performanceLimited_ = false;
    Application* app = Application::Find(*this);
    const double start = app ? app->ReadClock() : 0.0;
    args_.onCommitted.ExecuteIfBound(currentRgb_);
    if (app) {
        const double elapsed = app->ReadClock() - start;
        if (elapsed > MaxAllowedUpdateSeconds) {
            performanceLimited_ = true;
            Log::Warning(LogColorPicker,
                         "Applying the picked color took {Seconds} s; live updates pause until the "
                         "next commit",
                         elapsed);
        }
    }
}

void ColorPicker::Discard() noexcept {
    if (args_.onCancelled.IsBound()) {
        args_.onCancelled.Execute(HsvToLinearColor(oldHsv_));
        return;
    }

    SetFromHsv(oldHsv_, true);
}

void ColorPicker::BeginInteractive() noexcept {
    if (interactive_) {
        EndInteractive();
    }

    args_.onInteractiveBegin.ExecuteIfBound();
    interactive_ = true;
    interactiveStartHsv_ = currentHsv_;
}

void ColorPicker::EndInteractive() noexcept {
    if (!interactive_) {
        return;
    }

    interactive_ = false;
    // UE UpdateColorPickMouseUp: 확인 때만이고 인라인이 아니면 반영하지 않는다.
    if (!args_.onlyRefreshOnOk || args_.inlineForm) {
        UpdateColorPick();
    }

    // 인라인은 확인이 없으므로 상호작용 끝마다 바뀐 색을 최근 색에 더한다(25.6절 — Rocks 결정).
    if (args_.inlineForm && !AreColorsNearlyEqual(interactiveStartHsv_, currentHsv_)) {
        AddRecent(currentHsv_);
    }

    args_.onInteractiveEnd.ExecuteIfBound();
}

void ColorPicker::Ok() noexcept {
    // 닫기 요청이 팝업을 닫으며 이 선택기를 놓아도 함수가 끝날 때까지 살려 둔다.
    const SharedPtr<Element> keep = Parent() ? Parent()->FindChild(this) : SharedPtr<Element>{};
    UpdateColorPick();
    // 처음과 다르면 최근 색에 더한다(UE 1362–1375행).
    if (!AreColorsNearlyEqual(oldHsv_, currentHsv_)) {
        AddRecent(currentHsv_);
    }

    closedByDialog_ = true;
    requestClose_.ExecuteIfBound();
}

void ColorPicker::Cancel() noexcept {
    // 닫기 요청이 팝업을 닫으며 이 선택기를 놓아도 함수가 끝날 때까지 살려 둔다.
    const SharedPtr<Element> keep = Parent() ? Parent()->FindChild(this) : SharedPtr<Element>{};
    Discard();
    closedByDialog_ = true;
    requestClose_.ExecuteIfBound();
}

void ColorPicker::NotifyClosed() noexcept {
    if (closed_) {
        return;
    }

    closed_ = true;
    // 스포이드가 켜져 있으면 취소로 끝낸다(상호작용 끝도 그 안에서 낸다).
    if (eyeDropper_ && eyeDropper_->IsActive()) {
        eyeDropper_->Cancel();
    }

    if (interactive_) {
        EndInteractive();
    }

    // 확인·취소가 아닌 닫힘은 확인 때만 갱신일 때만 처음 색으로 되돌린다(UE 1391–1413행).
    if (!closedByDialog_ && args_.onlyRefreshOnOk) {
        Discard();
    }

    args_.onClosed.ExecuteIfBound();
}

void ColorPicker::HandleArea(LinearColor hsv, bool wheel) noexcept {
    // 휠: V ≈ 0이면 1, 알파를 안 쓰거나 A ≈ 0이면 1(UE 1050–1062행).
    if (wheel) {
        if (math::Abs(hsv.b) <= ColorEqualTolerance) {
            hsv.b = 1.0f;
        }

        if (!args_.useAlpha || math::Abs(hsv.a) <= ColorEqualTolerance) {
            hsv.a = 1.0f;
        }
    }

    SetFromHsv(hsv, false);
}

void ColorPicker::HandleChannel(ColorPickerChannel channel, double value) noexcept {
    auto next = static_cast<float>(value);
    const bool force = !interactive_;
    LinearColor rgb = currentRgb_;
    LinearColor hsv = currentHsv_;
    float* target = nullptr;
    bool hsvChannel = false;
    switch (channel) {
    case ColorPickerChannel::Red:
        target = &rgb.r;
        break;
    case ColorPickerChannel::Green:
        target = &rgb.g;
        break;
    case ColorPickerChannel::Blue:
        target = &rgb.b;
        break;
    case ColorPickerChannel::Alpha:
        target = &rgb.a;
        break;
    case ColorPickerChannel::Hue:
        next = WrapHue(next);
        target = &hsv.r;
        hsvChannel = true;
        break;
    case ColorPickerChannel::Saturation:
        next = math::Clamp(next, 0.0f, 1.0f);
        target = &hsv.g;
        hsvChannel = true;
        break;
    case ColorPickerChannel::Value:
        target = &hsv.b;
        hsvChannel = true;
        break;
    default:
        return;
    }

    // 같은 값은 무시한다(UE 1087–1121행 KINDA_SMALL_NUMBER).
    if (math::Abs(*target - next) <= ColorEqualTolerance) {
        return;
    }

    *target = next;
    if (hsvChannel) {
        SetFromHsv(hsv, force);
    } else {
        SetFromRgb(rgb, force);
    }
}

void ColorPicker::HandleHexCommitted(StringView text) noexcept {
    char shown[Color::HexTextCapacity] = {};
    WriteHexText(shown);
    // 지금 표시값과 같으면 아무것도 하지 않는다(초점 잃음만으로 HDR이 잘리지 않게 — 25.6절).
    if (text == StringView(shown)) {
        Text cleared = Text::FromValue({});
        if (cleared.IsValid()) {
            (void)hexBox_->SetError(cleared);
        }

        return;
    }

    Color parsed;
    if (!Color::TryParseHex(text, parsed)) {
        Text message = Text::FromValue(HexErrorText);
        if (message.IsValid()) {
            (void)hexBox_->SetError(message);
        }

        return;
    }

    Text cleared = Text::FromValue({});
    if (cleared.IsValid()) {
        (void)hexBox_->SetError(cleared);
    }

    LinearColor rgb = settings_.hexMode == ColorPickerHexMode::Srgb ? LinearColor::FromSRGB(parsed)
                                                                    : parsed.ReinterpretAsLinear();
    if (!args_.useAlpha) {
        rgb.a = currentRgb_.a;
    }

    SetFromRgb(rgb, false);
}

void ColorPicker::RefreshGradients() noexcept {
    const LinearColor hsv = currentHsv_;
    const bool preview = settings_.srgbPreview;
    const auto ends = [&](ColorPickerChannel channel, LinearColor& start,
                          LinearColor& end) noexcept {
        switch (channel) {
        case ColorPickerChannel::Red:
            start = LinearColor::Black();
            end = {1, 0, 0, 1};
            break;
        case ColorPickerChannel::Green:
            start = LinearColor::Black();
            end = {0, 1, 0, 1};
            break;
        case ColorPickerChannel::Blue:
            start = LinearColor::Black();
            end = {0, 0, 1, 1};
            break;
        case ColorPickerChannel::Alpha:
            start = {0, 0, 0, 0};
            end = HsvToLinearColor({hsv.r, hsv.g, hsv.b, 1});
            break;
        case ColorPickerChannel::Saturation:
            start = HsvToLinearColor({hsv.r, 0, 1, 1});
            end = HsvToLinearColor({hsv.r, 1, 1, 1});
            break;
        case ColorPickerChannel::Value:
        default:
            start = HsvToLinearColor({hsv.r, hsv.g, 0, 1});
            end = HsvToLinearColor({hsv.r, hsv.g, 1, 1});
            break;
        }
    };
    const auto apply = [&](ColorSlider* slider, ColorPickerChannel channel) noexcept {
        if (!slider) {
            return;
        }

        slider->SetUseSrgb(preview);
        if (channel == ColorPickerChannel::Hue) {
            LinearColor hue[HueGradientStops];
            for (usize i = 0; i < HueGradientStops; ++i) {
                hue[i] = HsvToLinearColor({HueDegreesPerTurn * static_cast<float>(i) /
                                               static_cast<float>(HueGradientStops - 1),
                                           1, 1, 1});
            }

            (void)slider->SetGradient(hue);
            return;
        }

        LinearColor start;
        LinearColor end;
        ends(channel, start, end);
        // 선형 혼합이라 sRGB 미리보기면 두 스톱이 정확하다. 끄면 표시 색이 비선형이라 11개(25.2절).
        LinearColor stops[NonSrgbGradientStops];
        const usize count = preview ? 2 : NonSrgbGradientStops;
        for (usize i = 0; i < count; ++i) {
            stops[i] = LinearColor::Lerp(start, end,
                                         static_cast<float>(i) / static_cast<float>(count - 1));
        }

        (void)slider->SetGradient(Span<const LinearColor>(stops, count));
    };
    for (usize i = 0; i < ChannelCount; ++i) {
        apply(sliders_[i].Get(), static_cast<ColorPickerChannel>(i));
    }

    apply(verticalSaturation_.Get(), ColorPickerChannel::Saturation);
    apply(verticalValue_.Get(), ColorPickerChannel::Value);
    apply(verticalAlpha_.Get(), ColorPickerChannel::Alpha);
}

void ColorPicker::RefreshControls() noexcept {
    const LinearColor hsv = currentHsv_;
    const double values[ChannelCount] = {currentRgb_.r, currentRgb_.g, currentRgb_.b, currentRgb_.a,
                                         hsv.r,         hsv.g,         hsv.b};
    for (usize i = 0; i < ChannelCount; ++i) {
        if (sliders_[i]) {
            (void)sliders_[i]->SetValue(values[i]);
        }
    }

    if (verticalSaturation_) {
        (void)verticalSaturation_->SetValue(hsv.g);
        (void)verticalValue_->SetValue(hsv.b);
        (void)verticalAlpha_->SetValue(hsv.a);
    }

    ColorArea* const areas[] = {wheel_.Get(), spectrum_.Get(), square_.Get()};
    for (ColorArea* area : areas) {
        if (area) {
            (void)area->SetSelectedColor(hsv);
        }
    }

    if (newBlock_) {
        (void)newBlock_->SetColor(hsv);
        (void)oldBlock_->SetColor(oldHsv_);
        newBlock_->SetUseSrgb(settings_.srgbPreview);
        oldBlock_->SetUseSrgb(settings_.srgbPreview);
    }

    if (themeBar_) {
        themeBar_->SetSrgbPreview(settings_.srgbPreview);
    }

    // HDR 강도(UE에 없음 — 25.10절): max(R,G,B) > 1이면 "HDR x{N}".
    if (hdrLabel_) {
        const float peak = math::Max(currentRgb_.r, math::Max(currentRgb_.g, currentRgb_.b));
        if (peak > 1.0f) {
            char line[32] = {};
            const auto hundredths =
                static_cast<int64>(math::Floor(static_cast<double>(peak) * HdrDigitsScale + 0.5));
            const int64 whole = hundredths / static_cast<int64>(HdrDigitsScale);
            const int64 fraction = hundredths % static_cast<int64>(HdrDigitsScale);
            usize length = 0;
            const auto append = [&](const char* text) noexcept {
                for (usize i = 0; text[i] != '\0' && length + 1 < sizeof(line); ++i) {
                    line[length++] = text[i];
                }
            };
            const auto appendNumber = [&](int64 number, int32 minimumDigits) noexcept {
                char digits[24] = {};
                int32 count = 0;
                do {
                    digits[count++] = static_cast<char>('0' + number % 10);
                    number /= 10;
                } while (number > 0 && count < 23);
                while (count < minimumDigits) {
                    digits[count++] = '0';
                }

                while (count > 0 && length + 1 < sizeof(line)) {
                    line[length++] = digits[--count];
                }
            };
            append("HDR x");
            appendNumber(whole, 1);
            append(".");
            appendNumber(fraction, 2);
            Text text = Text::FromValue(StringView(line, length));
            if (text.IsValid()) {
                (void)shaper_->Shape(*hdrLabel_, text, fontSize_);
            }

            hdrLabel_->SetVisibility(Visibility::Visible);
        } else {
            hdrLabel_->SetVisibility(Visibility::Collapsed);
        }
    }

    if (hexBox_ && !hexBox_->Editor().IsFocused()) {
        char shown[Color::HexTextCapacity] = {};
        WriteHexText(shown);
        (void)hexBox_->Editor().SetText(StringView(shown));
    }

    RefreshGradients();
}

void ColorPicker::RefreshModeVisibility() noexcept {
    const ColorPickerMode mode = settings_.mode;
    const auto show = [](const SharedPtr<ColorSlider>& slider, bool visible) noexcept {
        if (slider) {
            slider->SetVisibility(visible ? Visibility::Visible : Visibility::Collapsed);
        }
    };
    wheel_->SetVisibility(mode == ColorPickerMode::Wheel ? Visibility::Visible
                                                         : Visibility::Collapsed);
    spectrum_->SetVisibility(mode == ColorPickerMode::Spectrum ? Visibility::Visible
                                                               : Visibility::Collapsed);
    square_->SetVisibility(mode == ColorPickerMode::Square ? Visibility::Visible
                                                           : Visibility::Collapsed);
    show(verticalSaturation_, mode == ColorPickerMode::Wheel);
    show(verticalValue_, mode == ColorPickerMode::Wheel);
    // 알파 세로 막대는 사각형 모드와 인라인 형태(알파를 쓸 때)다.
    show(verticalAlpha_, args_.useAlpha && (mode == ColorPickerMode::Square || args_.inlineForm));
}

void ColorPicker::RefreshHexModeLabel() noexcept {
    if (!hexModeLabel_) {
        return;
    }

    Text text =
        Text::FromValue(settings_.hexMode == ColorPickerHexMode::Srgb ? StringView("Hex sRGB")
                                                                      : StringView("Hex Linear"));
    if (text.IsValid()) {
        (void)shaper_->Shape(*hexModeLabel_, text, fontSize_);
    }

    InvalidateLayout();
}

void ColorPicker::ApplyStyles(const UiHostServices& host) noexcept {
    const ColorPickerStyle* style = host.FindStyle<ColorPickerStyle>(ColorPickerStyleName);
    const ColorPickerStyle& next = style ? *style : DefaultColorPickerStyle();
    if (!(next == style_)) {
        style_ = next;
        // 견본 반경과 배치 여백도 이 항목이다(42.7절 UWS4a).
        ColorBlock* const blocks[] = {newBlock_.Get(), oldBlock_.Get()};
        for (ColorBlock* block : blocks) {
            if (!block) {
                continue;
            }

            if (auto rounded = block->SetCornerRadius(UniformRadii(style_.previewRadius));
                !rounded) {
                Log::Warning(LogColorPicker,
                             "The color preview radius could not be applied: {Error}",
                             ErrorCodeName(rounded.Error()));
            }
        }

        InvalidateLayout();
        InvalidatePaint();
    }

    const WindowStyle* window = host.FindStyle<WindowStyle>(WindowStyleName);
    const WindowStyle& nextWindow = window ? *window : DefaultWindowStyle();
    if (!(nextWindow == windowStyle_)) {
        windowStyle_ = nextWindow;
        InvalidateLayout();
    }
}

Box2<float> ColorPicker::AreaBounds() const noexcept {
    const Vec4 frame = FrameInsets();
    const float padding = args_.inlineForm ? 0.0f : style_.padding;
    const Vec2 origin{frame.x + padding, frame.y + padding};
    return {origin, origin + ColorPickerAreaSize};
}

Vec2 ColorPicker::ComputeDesiredSize(float) const noexcept {
    if (args_.inlineForm) {
        return {ColorPickerAreaSize.x + style_.inlineGap + ColorSliderVerticalSize.x,
                ColorPickerAreaSize.y};
    }

    const Vec4 frame = FrameInsets();
    const float width =
        style_.padding * 2 + ColorPickerAreaSize.x + style_.columnGap + ColorPickerPreviewSize.x;
    const float sliders = ColorSliderHorizontalSize.y * 4 + style_.sliderGap * 3;
    float height = style_.padding * 2 + ColorPickerAreaSize.y + style_.rowGap + sliders +
                   style_.rowGap + ColorPickerDialogButtonSize.y;
    // 3행 테마 막대(보일 때)다.
    const Box2<float> themes = ThemePanelBounds();
    if (ThemesVisible()) {
        height += themes.max.y - themes.min.y + style_.rowGap;
    }

    return {width + frame.x + frame.z, height + frame.y + frame.w};
}

Result<void> ColorPicker::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!initialized_) {
        return Result<void>::Success();
    }

    const auto place = [&geometry](const SharedPtr<Element>& child, Vec2 at, Vec2 size) noexcept {
        if (!child || child->GetVisibility() == Visibility::Collapsed) {
            return Result<void>::Success();
        }

        return child->ArrangeIfNeeded(geometry.MakeChild(size, {1, 0, 0, 1, at.x, at.y}, {}, {}));
    };
    // 색 영역(모드마다): 휠 = [200] + 20 + [S] + 20 + [V], 사각형 = [248] + 20 + [A], 스펙트럼 =
    // 304×200.
    const Box2<float> area = AreaBounds();
    const Vec2 at = area.min;
    const float barGap = args_.inlineForm ? style_.inlineGap : style_.columnGap;
    Result<void> arranged = place(wheel_, at, ColorWheelSize);
    const float afterWheel = at.x + ColorWheelSize.x + barGap;
    if (arranged) {
        arranged = place(verticalSaturation_, {afterWheel, at.y}, ColorSliderVerticalSize);
    }

    if (arranged) {
        arranged = place(verticalValue_, {afterWheel + ColorSliderVerticalSize.x + barGap, at.y},
                         ColorSliderVerticalSize);
    }

    if (arranged) {
        arranged = place(spectrum_, at, ColorPickerAreaSize);
    }

    const Vec2 squareSize = square_->ComputeDesiredSize(1);
    if (arranged) {
        arranged = place(square_, at, squareSize);
    }

    if (arranged) {
        // 알파 세로 막대: 인라인은 영역 끝 + 8, 사각형 모드는 사각형 + 20.
        const float alphaX = args_.inlineForm ? area.max.x + style_.inlineGap
                                              : at.x + squareSize.x + style_.columnGap;
        arranged = place(verticalAlpha_, {alphaX, at.y}, ColorSliderVerticalSize);
    }

    if (!arranged || args_.inlineForm) {
        return arranged;
    }

    // 오른쪽 열: 새·이전 견본, HDR, sRGB 체크, 모드 버튼.
    const float right = area.max.x + style_.columnGap;
    float y = area.min.y;
    arranged = place(newBlock_, {right, y}, ColorPickerPreviewSize);
    y += ColorPickerPreviewSize.y + style_.previewGap;
    if (arranged) {
        arranged = place(oldBlock_, {right, y}, ColorPickerPreviewSize);
    }

    y += ColorPickerPreviewSize.y;
    if (arranged) {
        arranged =
            place(hdrLabel_, {right, y}, {ColorPickerPreviewSize.x, ColorPickerHdrLabelHeight});
    }

    y += ColorPickerHdrLabelHeight + style_.itemGap;
    if (arranged) {
        arranged =
            place(srgbCheck_, {right, y}, {ColorPickerCheckBoxSize, ColorPickerCheckBoxSize});
    }

    if (arranged) {
        const float labelX = right + ColorPickerCheckBoxSize + style_.itemGap;
        arranged = place(srgbLabel_, {labelX, y},
                         {ColorPickerPreviewSize.x - ColorPickerCheckBoxSize - style_.itemGap,
                          ColorPickerCheckBoxSize});
    }

    y += ColorPickerCheckBoxSize + style_.itemGap;
    if (arranged) {
        arranged = place(modeButton_, {right, y}, ColorPickerToolButtonSize);
    }

    // 스포이드는 모드 버튼 오른쪽 + 10이다(UE 같은 줄).
    if (arranged) {
        arranged =
            place(eyeDropper_, {right + ColorPickerToolButtonSize.x + style_.toolButtonGap, y},
                  ColorPickerToolButtonSize);
    }

    // 테마 표시 버튼(모드 버튼 아래 + 8)과 견본 위 "+" 덮개 버튼이다.
    y += ColorPickerToolButtonSize.y + style_.itemGap;
    if (arranged) {
        arranged = place(themesButton_, {right, y}, ColorPickerToolButtonSize);
    }

    if (arranged) {
        arranged = place(addNewButton_, {right, area.min.y}, ColorPickerPreviewSize);
    }

    if (arranged) {
        arranged =
            place(addOldButton_, {right, area.min.y + ColorPickerPreviewSize.y + style_.previewGap},
                  ColorPickerPreviewSize);
    }

    // 3행 테마 막대(Recessed 바탕 여백 8 안)다.
    if (arranged && ThemesVisible()) {
        const Box2<float> panel = ThemePanelBounds();
        arranged = place(themeBar_, panel.min + Vec2{style_.themePadding, style_.themePadding},
                         {panel.max.x - panel.min.x - style_.themePadding * 2,
                          panel.max.y - panel.min.y - style_.themePadding * 2});
    }

    // 2행: 왼쪽 R·G·B·A, 오른쪽 H·S·V·16진.
    // 두 열은 내용 폭(색 영역 + 열 간격 + 견본 열)에서 열 사이(rowGap)를 뺀 폭을 반씩 나눈다(UE
    // SColorPicker.cpp 326·359–360행 SHorizontalBox Fill 칸 — 오른쪽 끝이 견본 열·취소 버튼과
    // 같다).
    const float rowTop = area.max.y + style_.rowGap;
    const float leftX = area.min.x;
    const float contentWidth = ColorPickerAreaSize.x + style_.columnGap + ColorPickerPreviewSize.x;
    const float columnWidth = math::Max(0.0f, (contentWidth - style_.rowGap) * 0.5f);
    const Vec2 sliderSize{columnWidth, ColorSliderHorizontalSize.y};
    const float rightX = leftX + columnWidth + style_.rowGap;
    const float pitch = ColorSliderHorizontalSize.y + style_.sliderGap;
    const ColorPickerChannel left[] = {ColorPickerChannel::Red, ColorPickerChannel::Green,
                                       ColorPickerChannel::Blue, ColorPickerChannel::Alpha};
    const ColorPickerChannel rightColumn[] = {
        ColorPickerChannel::Hue, ColorPickerChannel::Saturation, ColorPickerChannel::Value};
    for (usize i = 0; arranged && i < 4; ++i) {
        arranged = place(sliders_[Index(left[i])], {leftX, rowTop + pitch * static_cast<float>(i)},
                         sliderSize);
    }

    for (usize i = 0; arranged && i < 3; ++i) {
        arranged = place(sliders_[Index(rightColumn[i])],
                         {rightX, rowTop + pitch * static_cast<float>(i)}, sliderSize);
    }

    const float hexY = rowTop + pitch * 3;
    if (arranged) {
        arranged = place(hexModeButton_, {rightX, hexY},
                         {ColorPickerHexModeWidth, ColorSliderHorizontalSize.y});
    }

    // 16진 상자는 열 오른쪽 끝에 붙는다(UE 392–420행 — 모드 콤보는 왼쪽, 상자는 HAlign_Right).
    if (arranged) {
        arranged = place(hexBox_, {rightX + columnWidth - ColorPickerHexBoxWidth, hexY},
                         {ColorPickerHexBoxWidth, ColorSliderHorizontalSize.y});
    }

    // 4행: 확인 | 취소(오른쪽 정렬).
    const Vec2 size = geometry.size;
    const Vec4 frame = FrameInsets();
    const float buttonsY = size.y - frame.w - style_.padding - ColorPickerDialogButtonSize.y;
    const float cancelX = size.x - frame.z - style_.padding - ColorPickerDialogButtonSize.x;
    if (arranged) {
        arranged = place(cancelButton_, {cancelX, buttonsY}, ColorPickerDialogButtonSize);
    }

    if (arranged) {
        arranged =
            place(okButton_, {cancelX - style_.itemGap - ColorPickerDialogButtonSize.x, buttonsY},
                  ColorPickerDialogButtonSize);
    }

    // 틀 제목 막대: 왼쪽 제목(세로 가운데), 오른쪽 닫기 버튼(창 버튼 크기).
    const Vec4 border = windowStyle_.borderPadding;
    const float barHeight = windowStyle_.buttonSize.y;
    if (arranged && titleLabel_) {
        const Vec2 titleSize = titleLabel_->GetDesiredSize();
        arranged = place(
            titleLabel_,
            {border.x + windowStyle_.titlePadding.x, border.y + (barHeight - titleSize.y) * 0.5f},
            titleSize);
    }

    if (arranged && closeButton_) {
        arranged = place(closeButton_, {size.x - border.z - windowStyle_.buttonSize.x, border.y},
                         windowStyle_.buttonSize);
    }

    return arranged;
}

Result<void> ColorPicker::OnPaint(PaintList& list, int32 layer) const noexcept {
    if (args_.inlineForm) {
        return Result<void>::Success();
    }

    // 팝업 틀: 창 바탕 → 2 px 틀 → 안쪽 외곽선(WindowChrome과 같다), 그 안 선택기 바탕.
    const auto draw = [&](const StyleBrush& brush, const Geometry& at) noexcept {
        if (brush.mode == BrushMode::None) {
            return Result<void>::Success();
        }

        return list.TryAddBrush(at, brush.Resolve(list.Theme(), list.ColorContext()),
                                LinearColor{1, 1, 1, 1}, layer);
    };
    const Geometry& whole = GetGeometry();
    auto painted = draw(windowStyle_.background, whole);
    if (painted) {
        painted = draw(windowStyle_.border, whole);
    }

    if (painted) {
        const float inset = windowStyle_.outlineInset;
        const Vec2 inner{math::Max(0.0f, whole.size.x - 2 * inset),
                         math::Max(0.0f, whole.size.y - 2 * inset)};
        painted =
            draw(windowStyle_.outline, whole.MakeChild(inner, {1, 0, 0, 1, inset, inset}, {}, {}));
    }

    const Vec4 frame = FrameInsets();
    const Vec2 content{math::Max(0.0f, whole.size.x - frame.x - frame.z),
                       math::Max(0.0f, whole.size.y - frame.y - frame.w)};
    if (painted) {
        painted = draw(style_.background,
                       whole.MakeChild(content, {1, 0, 0, 1, frame.x, frame.y}, {}, {}));
    }

    // 테마 막대 바탕이다(UE ColorPicker.RecessedBackground).
    if (painted && ThemesVisible()) {
        const Box2<float> panel = ThemePanelBounds();
        painted = draw(
            style_.recessedBackground,
            whole.MakeChild(panel.max - panel.min, {1, 0, 0, 1, panel.min.x, panel.min.y}, {}, {}));
    }

    return painted;
}

bool ColorPicker::OnPreviewKeyChord(uint32 user, const input::InputEvent& event,
                                    KeyChord chord) noexcept {
    // 팝업에서 Esc는 취소다(25.6절 — 팝업이 닫기로 먹기 전에 받는다). 스포이드가 켜져 있으면
    // 스포이드가 Esc를 받아 스포이드만 취소한다.
    if (eyeDropper_ && eyeDropper_->IsActive()) {
        return Element::OnPreviewKeyChord(user, event, chord);
    }

    if (!args_.inlineForm && event.type == input::InputEventType::KeyDown &&
        event.key == input::Key::Escape && !closed_) {
        Cancel();
        return true;
    }

    return Element::OnPreviewKeyChord(user, event, chord);
}

PointerReply ColorPicker::OnPreviewPointerDown(const PointerEvent& event) noexcept {
    // 색 영역을 오른쪽 버튼으로 누르면 다음 모드다(저장하지 않는다 — UE 1279–1289행).
    if (event.source == PointerSource::Mouse && event.button == input::MouseButton::Right) {
        AffineTransform2D inverse;
        if (GetGeometry().render.TryInverse(inverse)) {
            const Vec2 local = inverse.Apply(event.position);
            const Box2<float> area = AreaBounds();
            if (local.x >= area.min.x && local.x <= area.max.x && local.y >= area.min.y &&
                local.y <= area.max.y) {
                SetMode(NextMode(settings_.mode), false);
                return {.handled = true};
            }
        }
    }

    return Element::OnPreviewPointerDown(event);
}

} // namespace rocks::ui
