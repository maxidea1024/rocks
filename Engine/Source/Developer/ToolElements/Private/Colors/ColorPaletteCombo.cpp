#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/UiHostServices.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Colors/ColorBlock.h>
#include <ToolElements/Colors/ColorPaletteCombo.h>
#include <ToolElements/Colors/ColorPaletteGrid.h>
#include <ToolElements/Colors/ColorPicker.h>
#include <UiFramework/Controls/Image.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogColorPaletteCombo{"ToolElements.ColorPaletteCombo"};

constexpr StringView PaletteComboBoxStyleKey = "ComboBox";
constexpr Vec2 PaletteComboArrowSize{16.0f, 16.0f};

} // namespace

ColorPaletteCombo::ColorPaletteCombo(Allocator& allocator, SharedPtr<TextShaper> shaper,
                                     Platform platform) noexcept
    : MenuAnchor(allocator), allocator_(allocator), shaper_(Move(shaper)), platform_(platform),
      comboStyle_(DefaultComboBoxStyle()), palette_(allocator), displayName_(allocator) {
    OpenOnMousePress();
}

ColorPaletteCombo::~ColorPaletteCombo() noexcept {
    // 열린 팝업의 생성기·콜백이 이 콤보를 raw로 부르므로 끊는다.
    DisconnectMenu();
}

Result<void> ColorPaletteCombo::Initialize(float fontSize) noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_ || !math::IsFinite(fontSize) || fontSize <= 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    fontSize_ = fontSize;
    auto swatch = SharedPtr<ColorBlock>::TryMake(allocator_, allocator_);
    auto label = SharedPtr<TextLabel>::TryMake(allocator_, allocator_);
    auto arrow = SharedPtr<Image>::TryMake(allocator_, allocator_);
    auto row = SharedPtr<HorizontalStack>::TryMake(allocator_, allocator_);
    if (!swatch || !label || !arrow || !row) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    ColorBlock& block = *swatch.Value();
    block.SetShowAlphaBackground(true);
    block.SetAlphaMode(ColorBlockAlphaMode::SeparateReverse);
    auto ready = block.SetSize(ColorPaletteComboSwatchSize);
    if (ready) {
        const float radius = DefaultColorPickerStyle().paletteSwatchRadius;
        ready = block.SetCornerRadius({radius, radius, radius, radius});
    }

    Brush chevron;
    chevron.mode = BrushMode::Image;
    chevron.vectorImage = icons::WideChevronDown;
    chevron.imageSize = PaletteComboArrowSize;
    if (ready) {
        ready = arrow.Value()->SetBrush(chevron);
    }

    // 견본 | 이름(남은 폭) | 화살표다.
    const StackPanel::SlotArgs slots[] = {
        {.align = StackAlignment::Center, .content = swatch.Value()},
        {.size = Fill(1), .align = StackAlignment::Center, .content = label.Value()},
        {.align = StackAlignment::Center, .content = arrow.Value()}};
    if (ready) {
        ready = row.Value()->Construct({.slots = slots});
    }

    if (ready) {
        ready = row.Value()->SetSpacing(DefaultColorPickerStyle().paletteComboGap);
    }

    if (ready) {
        ready = Construct(
            {.content = row.Value(),
             .makeMenu = MenuFactory::CreateLambda([this]() noexcept { return MakePopup(); }),
             .placement = MenuPlacement::ComboBox});
    }

    if (!ready) {
        return ready;
    }

    swatch_ = swatch.Value();
    nameLabel_ = label.Value();
    row_ = row.Value();
    // 닫히면 선택기에 알리고(닫기 규칙) 다음 펼침은 다시 격자다.
    SetOnOpenChanged(Delegate<void(bool)>::CreateLambda([this](bool open) noexcept {
        if (open) {
            return;
        }

        if (const SharedPtr<ColorPicker> picker = picker_.Lock()) {
            picker->NotifyClosed();
        }

        picker_.Reset();
        grid_.Reset();
        pickerMode_ = false;
    }));
    initialized_ = true;
    RefreshDisplay();
    return Result<void>::Success();
}

void ColorPaletteCombo::ApplyStyles(const UiHostServices& host) noexcept {
    // 버튼 모양·여백은 콤보 스타일이다(23.2절 — "Button" 키를 받지 않는다).
    const ComboBoxStyle* style = host.FindStyle<ComboBoxStyle>(PaletteComboBoxStyleKey);
    comboStyle_ = style ? *style : DefaultComboBoxStyle();
    (void)SetStyle(comboStyle_.comboButton.button);
    (void)SetContentPadding(comboStyle_.contentPadding);
    // 견본 반경·칸 사이는 색 선택 스타일이다(42.7절 UWS4b1).
    const ColorPickerStyle* picker = host.FindStyle<ColorPickerStyle>(ColorPickerStyleName);
    const ColorPickerStyle& look = picker ? *picker : DefaultColorPickerStyle();
    // 같은 값이면 SetSpacing이 아무것도 하지 않는다.
    if (row_) {
        if (auto spaced = row_->SetSpacing(look.paletteComboGap); !spaced) {
            Log::Warning(LogColorPaletteCombo,
                         "The palette combo row could not take the theme gap: {Error}",
                         ErrorCodeName(spaced.Error()));
        }
    }

    if (swatch_) {
        const float radius = look.paletteSwatchRadius;
        if (auto rounded = swatch_->SetCornerRadius({radius, radius, radius, radius}); !rounded) {
            Log::Warning(LogColorPaletteCombo,
                         "The palette combo swatch could not take the theme radius: {Error}",
                         ErrorCodeName(rounded.Error()));
        }
    }

    // 테마 slot 값은 지금 테마로 다시 칠한다.
    RefreshDisplay();
}

const ThemeColors& ColorPaletteCombo::CurrentTheme() const noexcept {
    const Application* app = Application::Find(*this);
    return app ? app->Theme() : DefaultThemeColors();
}

Result<void> ColorPaletteCombo::SetPalette(Span<const ColorPaletteEntry> palette) noexcept {
    Array<ColorPaletteEntry> copy(allocator_);
    for (const ColorPaletteEntry& source : palette) {
        ColorPaletteEntry entry(allocator_);
        entry.color = source.color;
        if (!entry.name.TryAssign(source.name.View()) ||
            !entry.group.TryAssign(source.group.View()) || !copy.TryPushBack(Move(entry))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    palette_ = Move(copy);
    RefreshDisplay();
    return Result<void>::Success();
}

void ColorPaletteCombo::SetThemeStore(ColorThemeStore* store) noexcept {
    themes_ = store;
}

void ColorPaletteCombo::SetUseAlpha(bool useAlpha) noexcept {
    useAlpha_ = useAlpha;
}

void ColorPaletteCombo::SetPickerSettings(const ColorPickerSettings& settings) noexcept {
    pickerSettings_ = settings;
}

const ColorPickerSettings& ColorPaletteCombo::PickerSettings() const noexcept {
    return pickerSettings_;
}

void ColorPaletteCombo::SetOnPickerSettingsChanged(
    Delegate<void(const ColorPickerSettings&)>&& callback) noexcept {
    pickerSettingsChanged_ = Move(callback);
}

Result<void> ColorPaletteCombo::SetChoice(const ColorPaletteChoice& choice) noexcept {
    if (!choice.color.IsFinite()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    choice_ = choice;
    RefreshDisplay();
    return Result<void>::Success();
}

const ColorPaletteChoice& ColorPaletteCombo::Choice() const noexcept {
    return choice_;
}

void ColorPaletteCombo::SetOnChosen(Delegate<void(const ColorPaletteChoice&)>&& callback) noexcept {
    chosen_ = Move(callback);
}

ColorPaletteGrid* ColorPaletteCombo::Grid() const noexcept {
    const SharedPtr<ColorPaletteGrid> grid = grid_.Lock();
    return grid && IsOpen() ? grid.Get() : nullptr;
}

ColorPicker* ColorPaletteCombo::Picker() const noexcept {
    const SharedPtr<ColorPicker> picker = picker_.Lock();
    return picker && IsOpen() ? picker.Get() : nullptr;
}

StringView ColorPaletteCombo::DisplayName() const noexcept {
    return displayName_.View();
}

void ColorPaletteCombo::RefreshDisplay() noexcept {
    if (!initialized_) {
        return;
    }

    // 이름: 테마 slot 이름, 팔레트 이름, 그 밖은 16진(sRGB).
    LinearColor color = choice_.color;
    StringBuilder<> name(allocator_);
    bool named = false;
    if (choice_.source == ColorPaletteSource::ThemeSlot) {
        color = CurrentTheme().Get(choice_.slot);
        named = name.TryAppend(ThemeSlotName(choice_.slot)).IsOk();
    } else if (choice_.source == ColorPaletteSource::Palette && choice_.index < palette_.Size()) {
        named = name.TryAppend(palette_[choice_.index].name.View()).IsOk();
    }

    if (!named) {
        char hex[Color::HexTextCapacity] = {};
        color.ToSRGB().WriteHex(hex);
        name.Clear();
        (void)name.TryAppend("#");
        (void)name.TryAppend(StringView(hex));
    }

    (void)swatch_->SetColor(color);
    if (displayName_.View() != name.View() && displayName_.TryAssign(name.View())) {
        // 이름·16진은 실행 중 값이라 FromValue로 묶는다(Docs/Design/Localization 9.2c절 LZ2c3b).
        if (auto shown = BindPlainLabel(*nameLabel_, shaper_, Text::FromValue(displayName_.View()),
                                        fontSize_);
            !shown) {
            Log::Warning(LogColorPaletteCombo, "The color name could not be shown ({Error})",
                         ErrorCodeName(shown.Error()));
        }

        InvalidateLayout();
    }
}

void ColorPaletteCombo::HandleChosen(const ColorPaletteChoice& choice) noexcept {
    // choice가 pickerBefore_일 수 있어 값으로 받아 둔다.
    const ColorPaletteChoice picked = choice;
    choice_ = picked;
    RefreshDisplay();
    chosen_.ExecuteIfBound(choice_);
}

Result<SharedPtr<Element>> ColorPaletteCombo::MakePopup() noexcept {
    return pickerMode_ ? MakePicker() : MakeGrid();
}

Result<SharedPtr<Element>> ColorPaletteCombo::MakeGrid() noexcept {
    auto made = SharedPtr<ColorPaletteGrid>::TryMake(allocator_, allocator_, shaper_);
    if (!made) {
        return Result<SharedPtr<Element>>::Failure(made.Error());
    }

    ColorPaletteGrid::Args args;
    args.theme = &CurrentTheme();
    args.palette = Span<const ColorPaletteEntry>(palette_.Data(), palette_.Size());
    args.themes = themes_;
    args.useAlpha = useAlpha_;
    args.fontSize = fontSize_;
    args.current = choice_;
    // 고르면 닫은 뒤 알린다(메뉴 항목과 같은 순서 — 콜백이 다른 팝업을 열 수 있게).
    args.onChosen = Delegate<void(const ColorPaletteChoice&)>::CreateLambda(
        [this](const ColorPaletteChoice& picked) noexcept {
            const ColorPaletteChoice copy = picked;
            Close();
            HandleChosen(copy);
        });
    args.onMore = Delegate<void()>::CreateLambda([this]() noexcept { OpenPicker(); });
    auto ready = made.Value()->Initialize(Move(args));
    if (!ready) {
        return Result<SharedPtr<Element>>::Failure(ready.Error());
    }

    grid_ = WeakPtr<ColorPaletteGrid>(made.Value());
    return Result<SharedPtr<Element>>::Success(SharedPtr<Element>(made.Value()));
}

void ColorPaletteCombo::OpenPicker() noexcept {
    // 펼침을 닫은 뒤 같은 버튼을 앵커로 고급 선택기를 연다(닫힘 통지가 모드를 되돌리므로 닫은 뒤
    // 켠다).
    Close();
    pickerMode_ = true;
    auto opened = OpenFocused();
    if (!opened) {
        pickerMode_ = false;
    }
}

Result<SharedPtr<Element>> ColorPaletteCombo::MakePicker() noexcept {
    auto made = SharedPtr<ColorPicker>::TryMake(allocator_, allocator_, shaper_, platform_);
    if (!made) {
        return Result<SharedPtr<Element>>::Failure(made.Error());
    }

    // 취소는 선택기를 열기 전 값(테마 slot이면 slot 그대로)으로 되돌린다.
    pickerBefore_ = choice_;
    ColorPickerArgs args;
    args.initialColor = choice_.source == ColorPaletteSource::ThemeSlot
                            ? CurrentTheme().Get(choice_.slot)
                            : choice_.color;
    args.useAlpha = useAlpha_;
    args.themes = themes_;
    args.settings = pickerSettings_;
    args.onCommitted =
        Delegate<void(LinearColor)>::CreateLambda([this](LinearColor color) noexcept {
            ColorPaletteChoice picked;
            picked.color = color;
            picked.source = ColorPaletteSource::Picker;
            picked.ref = ColorRef::Specified(color);
            HandleChosen(picked);
        });
    args.onCancelled = Delegate<void(LinearColor)>::CreateLambda(
        [this](LinearColor) noexcept { HandleChosen(pickerBefore_); });
    args.onSettingsChanged = Delegate<void(const ColorPickerSettings&)>::CreateLambda(
        [this](const ColorPickerSettings& settings) noexcept {
            pickerSettings_ = settings;
            pickerSettingsChanged_.ExecuteIfBound(settings);
        });
    auto initialized = made.Value()->Initialize(Move(args), fontSize_);
    if (!initialized) {
        return Result<SharedPtr<Element>>::Failure(initialized.Error());
    }

    made.Value()->SetOnRequestClose(Delegate<void()>::CreateLambda([this]() noexcept { Close(); }));
    picker_ = WeakPtr<ColorPicker>(made.Value());
    return Result<SharedPtr<Element>>::Success(SharedPtr<Element>(made.Value()));
}

} // namespace rocks::ui
