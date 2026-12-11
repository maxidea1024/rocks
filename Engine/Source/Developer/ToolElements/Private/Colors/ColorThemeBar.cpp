#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiCore/DragEvent.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/UiHostServices.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Colors/ColorBlock.h>
#include <ToolElements/Colors/ColorDragOperation.h>
#include <UiFramework/Colors/ColorPickerMath.h>
#include <ToolElements/Colors/ColorThemeBar.h>
#include <ToolElements/Colors/ColorThemeStore.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/Image.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Popups/TextEntryPopup.h>
#include <UiFramework/Popups/ToolTip.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogColorThemeBar{"UiFramework.ColorThemes"};
// 툴팁 세로 줄 수 상한(견본·레이블·수치·A)이다.
constexpr usize ThemeToolTipRows = 4;

// 표시 문구다(창 언어를 따른다, UE LOCTEXT와 같은 문구).
constexpr TextLiteral EmptyThemeText =
    Loc("ToolElements.ColorThemeBar.Empty", "No Colors Added Yet");
constexpr TextLiteral ComboToolTipText =
    Loc("ToolElements.ColorThemeBar.OptionsToolTip", "Color Theme Options");
constexpr TextLiteral AddToolTipText =
    Loc("ToolElements.ColorThemeBar.AddToolTip",
        "Add the currently selected color to the current color theme");
constexpr TextLiteral ThemeRecentsLabel = Loc("ToolElements.ColorThemeBar.Recents", "Recents");
constexpr TextLiteral SavedThemesHeading =
    Loc("ToolElements.ColorThemeBar.SavedThemes", "Saved Color Themes");
constexpr TextLiteral CreateThemeLabel =
    Loc("ToolElements.ColorThemeBar.CreateTheme", "Create New Theme");
constexpr TextLiteral EditThemeHeading =
    Loc("ToolElements.ColorThemeBar.EditTheme", "Edit Current Theme");
constexpr TextLiteral ThemeRenameLabel = Loc("ToolElements.ColorThemeBar.Rename", "Rename");
constexpr TextLiteral ThemeDuplicateLabel =
    Loc("ToolElements.ColorThemeBar.Duplicate", "Duplicate");
constexpr TextLiteral ThemeDeleteLabel = Loc("ToolElements.ColorThemeBar.Delete", "Delete");
constexpr TextLiteral ThemeSetLabelLabel =
    Loc("ToolElements.ColorThemeBar.SetLabel", "Set Label...");
constexpr TextLiteral ThemeMoveToFrontLabel =
    Loc("ToolElements.ColorThemeBar.MoveToFront", "Move to Front");
constexpr TextLiteral ThemeNamePrompt =
    Loc("ToolElements.ColorThemeBar.ThemeNamePrompt", "Theme Name");
constexpr TextLiteral ColorLabelPrompt =
    Loc("ToolElements.ColorThemeBar.ColorLabelPrompt", "Color Label");
constexpr TextLiteral EmptyNameError =
    Loc("ToolElements.ColorThemeBar.EmptyNameError", "A theme name cannot be empty");
constexpr TextLiteral LongNameError =
    Loc("ToolElements.ColorThemeBar.LongNameError", "A theme name can be at most {Max} characters",
        {.note = "Max is the longest allowed theme name in characters."});
// 견본 툴팁 수치 줄과 채널 글자다(UE SColorThemes "{Identifier}: {Value}"·Red "R" 등).
constexpr TextLiteral ThemeToolTipLineText =
    Loc("ToolElements.ColorThemeBar.ToolTipLine", "{Identifier}: {Value}",
        {.note = "One color channel in the swatch tooltip, such as R: 0.50."});
constexpr TextLiteral ThemeChannelRed = Loc("ToolElements.ColorThemeBar.ChannelR", "R");
constexpr TextLiteral ThemeChannelGreen = Loc("ToolElements.ColorThemeBar.ChannelG", "G");
constexpr TextLiteral ThemeChannelBlue = Loc("ToolElements.ColorThemeBar.ChannelB", "B");
constexpr TextLiteral ThemeChannelHue = Loc("ToolElements.ColorThemeBar.ChannelH", "H");
constexpr TextLiteral ThemeChannelSaturation = Loc("ToolElements.ColorThemeBar.ChannelS", "S");
constexpr TextLiteral ThemeChannelValue = Loc("ToolElements.ColorThemeBar.ChannelV", "V");
constexpr TextLiteral ThemeChannelAlpha = Loc("ToolElements.ColorThemeBar.ChannelA", "A");

// 네 변(모서리)이 같은 값이다.
Vec4 Uniform(float value) noexcept {
    return {value, value, value, value};
}

Delegate<bool()> ThemeMenuEnabled(bool enabled) noexcept {
    return Delegate<bool()>::CreateLambda([enabled]() noexcept { return enabled; });
}

Delegate<bool()> ThemeMenuChecked(bool checked) noexcept {
    return Delegate<bool()>::CreateLambda([checked]() noexcept { return checked; });
}

// 이름 검사(25.7절 — 빈 이름 거부, 128자 한도)다. 받아들이면 빈 Text다.
Text VerifyThemeName(StringView name) noexcept {
    if (name.IsEmpty()) {
        return EmptyNameError;
    }

    if (IsValidColorThemeName(name)) {
        return Text();
    }

    return LongNameError.Format({{"Max", MaxThemeNameLength}});
}

} // namespace

ColorThemeBar::ColorThemeBar(Allocator& allocator, SharedPtr<TextShaper> shaper,
                             Platform platform) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), platform_(platform),
      style_(DefaultColorPickerStyle()), swatches_(allocator), dragTheme_(allocator) {
}

ColorThemeBar::~ColorThemeBar() noexcept {
    if (store_) {
        store_->RemoveOnChanged(subscription_);
    }

    // 끌기가 막대보다 오래 살면 취소를 되돌릴 수 없다(끝 통지를 뗀다).
    if (drag_) {
        drag_->SetOnDropped({});
        Log::Warning(LogColorThemeBar,
                     "A theme bar was destroyed during a color drag; a cancelled drag cannot put "
                     "the color back");
    }

    // 열린 팝업의 생성기가 이 막대를 raw로 부르므로 끊는다.
    MenuAnchor* const anchors[] = {combo_.Get(), contextAnchor_.Get(), entryAnchor_.Get()};
    for (MenuAnchor* anchor : anchors) {
        if (anchor) {
            anchor->DisconnectMenu();
        }
    }
}

Result<SharedPtr<TextLabel>> ColorThemeBar::MakeLabel(const Text& value, float fontSize) noexcept {
    return MakePlainLabel(allocator_, shaper_, value, fontSize);
}

Result<SharedPtr<Image>> ColorThemeBar::MakeIcon(VectorImageKey icon) noexcept {
    auto image = SharedPtr<Image>::TryMake(allocator_, allocator_);
    if (!image) {
        return image;
    }

    Brush brush;
    brush.mode = BrushMode::Image;
    brush.vectorImage = icon;
    brush.imageSize = ThemeBarIconSize;
    auto set = image.Value()->SetBrush(brush);
    if (!set) {
        return Result<SharedPtr<Image>>::Failure(set.Error());
    }

    return image;
}

Result<SharedPtr<MenuAnchor>> ColorThemeBar::MakeHiddenAnchor() noexcept {
    // 보이지 않는 자리 anchor다(26.9절 — 원점에 배치하고 OpenAt으로 연다).
    auto made = MenuAnchor::MakeContextAnchor(allocator_);
    if (!made) {
        return made;
    }

    if (auto added = TryAddChild(made.Value()); !added) {
        return Result<SharedPtr<MenuAnchor>>::Failure(added.Error());
    }

    return made;
}

Result<void> ColorThemeBar::Initialize(Args&& args) noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args.store || !shaper_ || !math::IsFinite(args.fontSize) || args.fontSize <= 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    fontSize_ = args.fontSize;
    useAlpha_ = args.useAlpha;
    srgbPreview_ = args.srgbPreview;
    select_ = Move(args.onSelect);
    activeColor_ = Move(args.getActiveColor);
    Result<void> built = BuildCombo();
    if (built) {
        built = BuildAddButton();
    }

    if (built) {
        auto empty = MakeLabel(EmptyThemeText, fontSize_);
        built = empty ? TryAddChild(empty.Value()) : Result<void>::Failure(empty.Error());
        if (built) {
            emptyLabel_ = empty.Value();
            emptyLabel_->SetVisibility(Visibility::HitTestInvisible);
        }
    }

    if (built) {
        auto context = MakeHiddenAnchor();
        auto entry =
            context ? MakeHiddenAnchor() : Result<SharedPtr<MenuAnchor>>::Failure(context.Error());
        if (!entry) {
            return Result<void>::Failure(entry.Error());
        }

        contextAnchor_ = context.Value();
        entryAnchor_ = entry.Value();
        contextAnchor_->SetMenuFactory(
            MenuAnchor::MenuFactory::CreateRaw(this, &ColorThemeBar::MakeSwatchMenu));
        entryAnchor_->SetMenuFactory(
            MenuAnchor::MenuFactory::CreateRaw(this, &ColorThemeBar::MakeEntryPopup));
    }

    if (!built) {
        return built;
    }

    auto subscribed = args.store->AddOnChanged(Delegate<void()>::CreateLambda([this]() noexcept {
        auto refreshed = Refresh();
        if (!refreshed) {
            Report("refresh the theme bar", refreshed.Error());
        }
    }));
    if (!subscribed) {
        return Result<void>::Failure(subscribed.Error());
    }

    store_ = args.store;
    subscription_ = subscribed.Value();
    initialized_ = true;
    return Refresh();
}

Result<void> ColorThemeBar::BuildCombo() noexcept {
    auto icon = MakeIcon(icons::Recent);
    auto arrow = MakeIcon(icons::WideChevronDown);
    auto row = SharedPtr<HorizontalStack>::TryMake(allocator_, allocator_);
    auto combo = SharedPtr<MenuAnchor>::TryMake(allocator_, allocator_);
    if (!icon || !arrow || !row || !combo) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const StackPanel::SlotArgs slots[] = {
        {.align = StackAlignment::Center, .content = icon.Value()},
        {.align = StackAlignment::Center, .content = arrow.Value()}};
    auto built = row.Value()->Construct({.slots = slots});
    if (built) {
        built = combo.Value()->Construct(
            {.content = row.Value(),
             .makeMenu = MenuAnchor::MenuFactory::CreateRaw(this, &ColorThemeBar::MakeThemeMenu),
             .placement = MenuPlacement::ComboBox});
    }

    if (built) {
        built = TryAddChild(combo.Value());
    }

    if (!built) {
        return built;
    }

    comboIcon_ = icon.Value();
    combo_ = combo.Value();
    auto padded = combo_->SetContentPadding(style_.themeComboPadding);
    if (!padded) {
        return padded;
    }

    return SetTextToolTip(*combo_, allocator_, shaper_, ComboToolTipText);
}

Result<void> ColorThemeBar::BuildAddButton() noexcept {
    auto icon = MakeIcon(icons::Plus);
    auto button = SharedPtr<Button>::TryMake(allocator_, allocator_);
    if (!icon || !button) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto built = button.Value()->Construct({.content = icon.Value(),
                                            .contentPadding = Uniform(style_.themeAddButtonPadding),
                                            .horizontalAlignment = StackAlignment::Center,
                                            .verticalAlignment = StackAlignment::Center});
    if (built) {
        built = TryAddChild(button.Value());
    }

    if (!built) {
        return built;
    }

    addButton_ = button.Value();
    addButton_->SetOnClicked(
        Delegate<void()>::CreateLambda([this]() noexcept { AddActiveColor(); }));
    ApplyButtonStyles();
    return SetTextToolTip(*addButton_, allocator_, shaper_, AddToolTipText);
}

void ColorThemeBar::ApplyButtonStyles() noexcept {
    // 콤보(UE ColorPicker.ThemesComboButton)와 "+"(UE ColorPicker.AddButton) 모양이다.
    if (combo_) {
        ButtonStyle combo;
        combo.normal = style_.themesComboButton;
        combo.hovered = style_.themesComboButton;
        combo.pressed = style_.themesComboButton;
        combo.disabled = style_.themesComboButton;
        (void)combo_->SetStyle(combo);
    }

    if (addButton_) {
        ButtonStyle add;
        add.normal = style_.addButton;
        add.hovered = style_.addButtonHovered;
        add.pressed = style_.addButtonHovered;
        add.disabled = style_.addButton;
        (void)addButton_->SetStyle(add);
    }
}

void ColorThemeBar::ApplyStyles(const UiHostServices& host) noexcept {
    const ColorPickerStyle* style = host.FindStyle<ColorPickerStyle>(ColorPickerStyleName);
    const ColorPickerStyle& next = style ? *style : DefaultColorPickerStyle();
    if (!(next == style_)) {
        style_ = next;
        ApplyButtonStyles();
        ApplyThemeMetrics();
        InvalidateLayout();
        InvalidatePaint();
    }
}

void ColorThemeBar::ApplyThemeMetrics() noexcept {
    // 칸 사이는 Pitch()가 읽는다. 툴팁 여백은 열 때 읽는다.
    for (usize i = 0; i < swatches_.Size(); ++i) {
        if (auto rounded = swatches_[i]->SetCornerRadius(Uniform(style_.themeSwatchRadius));
            !rounded) {
            Log::Warning(LogColorThemeBar,
                         "Theme swatch {Index} could not take the theme radius: {Error}", i,
                         ErrorCodeName(rounded.Error()));
        }
    }

    if (combo_) {
        if (auto padded = combo_->SetContentPadding(style_.themeComboPadding); !padded) {
            Log::Warning(LogColorThemeBar,
                         "The theme combo could not take the theme padding: {Error}",
                         ErrorCodeName(padded.Error()));
        }
    }

    if (addButton_) {
        if (auto padded = addButton_->SetContentPadding(Uniform(style_.themeAddButtonPadding));
            !padded) {
            Log::Warning(LogColorThemeBar,
                         "The add button could not take the theme padding: {Error}",
                         ErrorCodeName(padded.Error()));
        }
    }
}

float ColorThemeBar::Pitch() const noexcept {
    return ThemeBarCellSize + style_.themeSwatchGap;
}

void ColorThemeBar::SetSrgbPreview(bool preview) noexcept {
    if (srgbPreview_ == preview) {
        return;
    }

    srgbPreview_ = preview;
    for (const SharedPtr<ColorBlock>& swatch : swatches_) {
        swatch->SetUseSrgb(preview);
    }
}

usize ColorThemeBar::ShownCount() const noexcept {
    if (!store_) {
        return 0;
    }

    const Optional<usize> theme = store_->CurrentTheme();
    return theme ? store_->Theme(theme.Value()).colors.Size() : store_->Recents().Size();
}

LinearColor ColorThemeBar::ShownColor(usize index) const noexcept {
    const Optional<usize> theme = store_->CurrentTheme();
    return theme ? store_->Theme(theme.Value()).colors[index].hsv : store_->Recents()[index];
}

StringView ColorThemeBar::ShownLabel(usize index) const noexcept {
    const Optional<usize> theme = store_->CurrentTheme();
    return theme ? store_->Theme(theme.Value()).colors[index].label.View() : StringView{};
}

Result<void> ColorThemeBar::Refresh() noexcept {
    if (!initialized_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const usize count = ShownCount();
    // 남는 견본을 떼고 모자란 견본을 만든다(있는 견본은 다시 쓴다 — 툴팁·hover가 덜 흔들린다).
    while (swatches_.Size() > count) {
        const SharedPtr<ColorBlock> last = swatches_[swatches_.Size() - 1];
        (void)RemoveChild(*last);
        (void)swatches_.TryRemoveAt(swatches_.Size() - 1);
    }

    while (swatches_.Size() < count) {
        auto made = SharedPtr<ColorBlock>::TryMake(allocator_, allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        ColorBlock& swatch = *made.Value();
        const usize index = swatches_.Size();
        swatch.SetColorIsHsv(true);
        auto ready = swatch.SetSize({ThemeBarCellSize - ThemeBarSwatchInset * 2,
                                     ThemeBarCellSize - ThemeBarSwatchInset * 2});
        if (ready) {
            ready = swatch.SetCornerRadius(Uniform(style_.themeSwatchRadius));
        }

        if (ready) {
            ready = swatch.SetToolTipFactory(Element::ToolTipFactory::CreateLambda(
                [this, index]() noexcept { return MakeSwatchToolTip(index); }));
        }

        if (ready) {
            ready = TryAddChild(made.Value());
        }

        if (ready) {
            ready = swatches_.TryPushBack(made.Value());
            if (!ready) {
                (void)RemoveChild(swatch);
            }
        }

        if (!ready) {
            return ready;
        }
    }

    for (usize i = 0; i < count; ++i) {
        ColorBlock& swatch = *swatches_[i];
        swatch.SetShowAlphaBackground(useAlpha_);
        // UE SThemeColorBlock::OnGetAlphaDisplayMode(333행) — 알파를 쓰면 SeparateReverse.
        swatch.SetAlphaMode(useAlpha_ ? ColorBlockAlphaMode::SeparateReverse
                                      : ColorBlockAlphaMode::Ignore);
        swatch.SetUseSrgb(srgbPreview_);
        (void)swatch.SetColor(ShownColor(i));
    }

    const bool theme = store_->CurrentTheme().HasValue();
    addButton_->SetVisibility(theme ? Visibility::Visible : Visibility::Collapsed);
    emptyLabel_->SetVisibility(count == 0 ? Visibility::HitTestInvisible : Visibility::Collapsed);
    // 콤보 아이콘: 최근 색이면 Recent, 테마면 ColorThemesSmall(UE GetComboButtonImage).
    Brush brush;
    brush.mode = BrushMode::Image;
    brush.vectorImage = theme ? icons::ColorThemesSmall : icons::Recent;
    brush.imageSize = ThemeBarIconSize;
    (void)comboIcon_->SetBrush(brush);
    // 누르는 중이면 그대로 둔다 — 놓을 때 지금 칸으로 다시 판정한다(capture를 놓쳐 남기지 않게).
    InvalidateLayout();
    return Result<void>::Success();
}

usize ColorThemeBar::SwatchCount() const noexcept {
    return swatches_.Size();
}

ColorBlock* ColorThemeBar::Swatch(usize index) const noexcept {
    return index < swatches_.Size() ? swatches_[index].Get() : nullptr;
}

Button* ColorThemeBar::AddButton() const noexcept {
    return addButton_.Get();
}

MenuAnchor* ColorThemeBar::ThemeCombo() const noexcept {
    return combo_.Get();
}

TextEntryPopup* ColorThemeBar::EntryPopup() const noexcept {
    auto popup = entryPopup_.Lock();
    return popup && entryAnchor_ && entryAnchor_->IsOpen() ? popup.Get() : nullptr;
}

bool ColorThemeBar::IsSwatchMenuOpen() const noexcept {
    return contextAnchor_ && contextAnchor_->IsOpen();
}

usize ColorThemeBar::FirstSwatchCell() const noexcept {
    const bool theme = store_ && store_->CurrentTheme().HasValue();
    return ThemeBarComboCells + (theme ? 1 : 0);
}

Vec2 ColorThemeBar::CellOrigin(usize cell) const noexcept {
    return {Pitch() * static_cast<float>(cell % ThemeBarColumns),
            Pitch() * static_cast<float>(cell / ThemeBarColumns)};
}

usize ColorThemeBar::SwatchCell(usize index) const noexcept {
    const usize shift = placeholder_ && index >= placeholder_.Value() ? 1 : 0;
    return FirstSwatchCell() + index + shift;
}

Optional<usize> ColorThemeBar::DropPlaceholder() const noexcept {
    return placeholder_;
}

void ColorThemeBar::SetPlaceholder(Optional<usize> placeholder) noexcept {
    if (placeholder.HasValue() != placeholder_.HasValue() ||
        (placeholder && placeholder.Value() != placeholder_.Value())) {
        placeholder_ = placeholder;
        InvalidateLayout();
    }
}

Box2<float> ColorThemeBar::SwatchBounds(usize index) const noexcept {
    const Vec2 origin = CellOrigin(SwatchCell(index));
    return {origin, origin + Vec2{ThemeBarCellSize, ThemeBarCellSize}};
}

Optional<usize> ColorThemeBar::SwatchAt(Vec2 position) const noexcept {
    AffineTransform2D inverse;
    if (!GetGeometry().render.TryInverse(inverse)) {
        return {};
    }

    const Vec2 local = inverse.Apply(position);
    if (local.x < 0 || local.y < 0) {
        return {};
    }

    const auto column = static_cast<usize>(local.x / Pitch());
    const auto row = static_cast<usize>(local.y / Pitch());
    // 칸 사이 간격은 어느 견본도 아니다.
    if (column >= ThemeBarColumns ||
        local.x - static_cast<float>(column) * Pitch() > ThemeBarCellSize ||
        local.y - static_cast<float>(row) * Pitch() > ThemeBarCellSize) {
        return {};
    }

    const usize cell = row * ThemeBarColumns + column;
    const usize first = FirstSwatchCell();
    if (cell < first) {
        return {};
    }

    // 놓을 자리 칸은 견본이 아니고, 그 뒤 견본은 한 칸 밀려 있다.
    usize index = cell - first;
    if (placeholder_) {
        if (index == placeholder_.Value()) {
            return {};
        }

        index -= index > placeholder_.Value() ? 1 : 0;
    }

    if (index >= swatches_.Size()) {
        return {};
    }

    return index;
}

Vec2 ColorThemeBar::ComputeDesiredSize(float) const noexcept {
    // 빈 테마도 "No Colors Added Yet" 한 줄을 차지한다. 놓을 자리도 한 칸이다.
    const usize shown = swatches_.Size() + (placeholder_ ? 1 : 0);
    const usize cells = FirstSwatchCell() + (shown == 0 ? 1 : shown);
    const usize rows = (cells + ThemeBarColumns - 1) / ThemeBarColumns;
    const float gap = style_.themeSwatchGap;
    return {Pitch() * static_cast<float>(ThemeBarColumns) - gap,
            Pitch() * static_cast<float>(rows) - gap};
}

Result<void> ColorThemeBar::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!initialized_) {
        return Result<void>::Success();
    }

    // 끌기 중 트리에서 떨어졌다 다시 붙으면 Leave를 받지 못한다 — 그 끌기가 끝났으면 자리 표시를
    // 지운다.
    if (placeholder_) {
        const Application* app = Application::Find(*this);
        if (!app || !app->IsDragging(placeholderUser_)) {
            SetPlaceholder({});
        }
    }

    const auto place = [&geometry](Element& child, Vec2 at, Vec2 size) noexcept {
        if (child.GetVisibility() == Visibility::Collapsed) {
            return Result<void>::Success();
        }

        return child.ArrangeIfNeeded(geometry.MakeChild(size, {1, 0, 0, 1, at.x, at.y}, {}, {}));
    };
    const float gap = style_.themeSwatchGap;
    // 콤보는 앞 두 칸(50×24)이다.
    Result<void> arranged = place(*combo_, CellOrigin(0),
                                  {ThemeBarCellSize * ThemeBarComboCells + gap, ThemeBarCellSize});
    if (arranged) {
        arranged = place(*addButton_, CellOrigin(ThemeBarComboCells),
                         {ThemeBarCellSize, ThemeBarCellSize});
    }

    const usize first = FirstSwatchCell();
    for (usize i = 0; arranged && i < swatches_.Size(); ++i) {
        const Vec2 origin = CellOrigin(SwatchCell(i));
        const float size = ThemeBarCellSize - ThemeBarSwatchInset * 2;
        arranged = place(*swatches_[i], origin + Vec2{ThemeBarSwatchInset, ThemeBarSwatchInset},
                         {size, size});
    }

    if (arranged) {
        // 빈 테마 글자는 첫 견본 칸부터 그 줄 끝까지, 세로 가운데다.
        const Vec2 origin = CellOrigin(first);
        const Vec2 label = emptyLabel_->GetDesiredSize();
        arranged = place(*emptyLabel_, {origin.x, origin.y + (ThemeBarCellSize - label.y) * 0.5f},
                         {math::Max(0.0f, geometry.size.x - origin.x), label.y});
    }

    if (arranged) {
        arranged = place(*contextAnchor_, {}, {});
    }

    if (arranged) {
        arranged = place(*entryAnchor_, {}, {});
    }

    return arranged;
}

Result<void> ColorThemeBar::OnPaint(PaintList& list, int32 layer) const noexcept {
    // 견본마다 MultipleValuesBackground 테두리(칸 24, 견본 22 — UE SBorder Padding 1)다.
    const StyleBrush& border = style_.multipleValuesBackground;
    if (border.mode == BrushMode::None) {
        return Result<void>::Success();
    }

    const Brush resolved = border.Resolve(list.Theme(), list.ColorContext());
    for (usize i = 0; i < swatches_.Size(); ++i) {
        const Vec2 origin = SwatchBounds(i).min;
        auto painted =
            list.TryAddBrush(GetGeometry().MakeChild({ThemeBarCellSize, ThemeBarCellSize},
                                                     {1, 0, 0, 1, origin.x, origin.y}, {}, {}),
                             resolved, LinearColor{1, 1, 1, 1}, layer);
        if (!painted) {
            return painted;
        }
    }

    return Result<void>::Success();
}

PointerReply ColorThemeBar::OnPointerEvent(const PointerEvent& event) noexcept {
    // 견본은 누름을 처리하지 않아 막대로 올라온다. 누르고 같은 견본에서 놓아야 고른다(왼쪽·터치)
    // 거나 메뉴를 연다(오른쪽 — 테마일 때).
    const Optional<usize> hit = SwatchAt(event.position);
    const bool secondary =
        event.source == PointerSource::Mouse && event.button == input::MouseButton::Right;
    switch (event.type) {
    case PointerEventType::Down:
        if (hit && (!secondary || store_->CurrentTheme())) {
            pressedSwatch_ = hit;
            pressedButton_ = event.button;
            // 테마 견본은 끌 수 있다(29.6절 — 최근 색은 아니다).
            return {.handled = true,
                    .capture = true,
                    .detectDrag = !secondary && store_->CurrentTheme().HasValue()};
        }
        break;
    case PointerEventType::Up:
        if (pressedSwatch_ && event.button == pressedButton_) {
            const usize pressed = pressedSwatch_.Value();
            pressedSwatch_.Reset();
            if (hit && hit.Value() == pressed) {
                if (secondary) {
                    AffineTransform2D inverse;
                    const Vec2 local = GetGeometry().render.TryInverse(inverse)
                                           ? inverse.Apply(event.position)
                                           : SwatchBounds(pressed).max;
                    auto opened = OpenSwatchMenu(pressed, local);
                    if (!opened) {
                        Report("open the color menu", opened.Error());
                    }
                } else {
                    select_.ExecuteIfBound(ShownColor(pressed));
                }
            }

            return {.handled = true, .releaseCapture = true};
        }
        break;
    case PointerEventType::Cancel:
        pressedSwatch_.Reset();
        break;
    default:
        break;
    }

    return Element::OnPointerEvent(event);
}

void ColorThemeBar::OnPointerCaptureLost(PointerSource source, uint32 userId,
                                         uint32 pointerId) noexcept {
    pressedSwatch_.Reset();
    Element::OnPointerCaptureLost(source, userId, pointerId);
}

PointerReply ColorThemeBar::OnDragDetected(const PointerEvent&) noexcept {
    // 끌기 시작 때 견본이 그 자리에서 빠진다(UE SThemeColorBlock::OnDragDetected 417행).
    const Optional<usize> theme = store_ ? store_->CurrentTheme() : Optional<usize>{};
    if (!pressedSwatch_ || !theme || drag_ || pressedSwatch_.Value() >= ShownCount()) {
        return {};
    }

    const usize index = pressedSwatch_.Value();
    pressedSwatch_.Reset();
    auto made = SharedPtr<ColorDragOperation>::TryMake(allocator_, allocator_);
    auto ready = made ? made.Value()->Initialize({.hsv = ShownColor(index),
                                                  .label = ShownLabel(index),
                                                  .useAlpha = useAlpha_,
                                                  .srgbPreview = srgbPreview_,
                                                  .style = &style_})
                      : Result<void>::Failure(made.Error());
    if (!ready) {
        Report("start dragging a color", ready.Error());
        return {};
    }

    if (auto named = dragTheme_.TryAssign(store_->Theme(theme.Value()).name.View()); !named) {
        Report("start dragging a color", named.Error());
        return {};
    }

    made.Value()->SetOnDropped(Delegate<void(DragEndReason)>::CreateLambda(
        [this](DragEndReason reason) noexcept { FinishDrag(reason); }));
    drag_ = made.Value();
    dragIndex_ = index;
    if (auto removed = store_->RemoveColor(theme.Value(), index); !removed) {
        drag_.Reset();
        Report("start dragging a color", removed.Error());
        return {};
    }

    return {.handled = true, .beginDrag = made.Value()};
}

void ColorThemeBar::FinishDrag(DragEndReason reason) noexcept {
    const SharedPtr<ColorDragOperation> drag = Move(drag_);
    SetPlaceholder({});
    if (!drag || reason != DragEndReason::Cancelled || !store_) {
        return;
    }

    // 취소는 원래 자리로 되돌린다(UE는 끌기 시작 때 지운 색을 잃는다 — Rocks가 낫게 정한 것).
    // 테마는 이름으로 찾는다.
    usize theme = store_->ThemeCount();
    for (usize i = 0; i < store_->ThemeCount(); ++i) {
        if (store_->Theme(i).name.View() == dragTheme_.View()) {
            theme = i;
            break;
        }
    }

    if (theme == store_->ThemeCount()) {
        Log::Warning(LogColorThemeBar,
                     "The theme of a cancelled color drag no longer exists; the color is not put "
                     "back");
        return;
    }

    const usize count = store_->Theme(theme).colors.Size();
    auto restored = store_->InsertColor(theme, dragIndex_ < count ? dragIndex_ : count, drag->Hsv(),
                                        drag->Label());
    if (!restored) {
        Report("put a dragged color back", restored.Error());
    }
}

void ColorThemeBar::OnDragEnter(const DragEvent& event) noexcept {
    auto* color = DragOperationCast<ColorDragOperation>(event.operation.Get());
    if (color && store_ && store_->CurrentTheme()) {
        color->SetMarkedForDelete(false);
    }
}

void ColorThemeBar::OnDragLeave(const DragEvent& event) noexcept {
    // 이 막대에서 끈 색은 막대 밖에 놓으면 지워진다(UE MarkForDelete). 다른 원천의 색은 지우지
    // 않으므로 흐리게 하지 않는다.
    auto* color = DragOperationCast<ColorDragOperation>(event.operation.Get());
    if (color && color == drag_.Get()) {
        color->SetMarkedForDelete(true);
    }

    SetPlaceholder({});
}

DragOverReply ColorThemeBar::OnDragOver(const DragEvent& event) noexcept {
    auto* color = DragOperationCast<ColorDragOperation>(event.operation.Get());
    if (!color || !store_) {
        return DragOverReply::Unhandled;
    }

    // 최근 색에는 넣지 않는다(UE AddNewColorBlock 634행).
    if (!store_->CurrentTheme()) {
        SetPlaceholder({});
        return DragOverReply::Reject;
    }

    AffineTransform2D inverse;
    if (!GetGeometry().render.TryInverse(inverse)) {
        return DragOverReply::Unhandled;
    }

    // 칸 격자로 놓을 자리를 정한다(UE OnDragOver 575–608행): 콤보 위는 맨 앞, "+" 칸은 지우기,
    // 그 밖은 그 칸(견본 수까지로 자름).
    placeholderUser_ = event.pointer.userId;
    const Vec2 local = inverse.Apply(event.pointer.position);
    const auto column = static_cast<usize>(math::Max(0.0f, local.x) / Pitch());
    const auto row = static_cast<usize>(math::Max(0.0f, local.y) / Pitch());
    const usize first = FirstSwatchCell();
    if (row == 0 && column == ThemeBarComboCells) {
        color->SetMarkedForDelete(true);
        SetPlaceholder({});
        return DragOverReply::Accept;
    }

    color->SetMarkedForDelete(false);
    const usize cell =
        row * ThemeBarColumns + (column < ThemeBarColumns ? column : ThemeBarColumns - 1);
    const usize count = ShownCount();
    SetPlaceholder(cell < first ? 0 : (cell - first < count ? cell - first : count));
    return DragOverReply::Accept;
}

bool ColorThemeBar::OnDrop(const DragEvent& event) noexcept {
    auto* color = DragOperationCast<ColorDragOperation>(event.operation.Get());
    const Optional<usize> theme = store_ ? store_->CurrentTheme() : Optional<usize>{};
    if (!color || !theme) {
        return false;
    }

    // 놓을 자리가 없으면("+" 칸) 지운다 — 처리한 것이다(UE OnDrop 611–627행).
    const Optional<usize> placeholder = placeholder_;
    SetPlaceholder({});
    if (placeholder) {
        auto inserted =
            store_->InsertColor(theme.Value(), placeholder.Value(), color->Hsv(), color->Label());
        if (!inserted) {
            Report("drop a color", inserted.Error());
        }
    }

    color->SetMarkedForDelete(true);
    return true;
}

Result<SharedPtr<Element>> ColorThemeBar::MakeSwatchToolTip(usize index) noexcept {
    if (!store_ || index >= ShownCount()) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::NotFound);
    }

    // UE SThemeColorBlock 툴팁: 큰 견본, 레이블(있으면), R·G·B | H·S·V, A(알파를 쓸 때).
    const LinearColor hsv = ShownColor(index);
    const LinearColor rgb = HsvToLinearColor(hsv);
    const float fontSize = ToolTipTextSize(*this);
    // 수치는 자릿수를 정한 실행 중 값이라 FromValue다(Text 숫자 서식에 자릿수 선택이 없다).
    const auto line = [&](const TextLiteral& name,
                          float value) noexcept -> Result<SharedPtr<TextLabel>> {
        char digits[ColorToolTipNumberCapacity] = {};
        const Text number = Text::FromValue(WriteColorToolTipNumber(value, digits));
        return MakeLabel(ThemeToolTipLineText.Format({{"Identifier", name}, {"Value", number}}),
                         fontSize);
    };
    auto block = SharedPtr<ColorBlock>::TryMake(allocator_, allocator_);
    if (!block) {
        return Result<SharedPtr<Element>>::Failure(block.Error());
    }

    block.Value()->SetColorIsHsv(true);
    block.Value()->SetShowAlphaBackground(useAlpha_);
    // UE 툴팁 견본(465–468행)은 알파를 쓰면 Combined다.
    block.Value()->SetAlphaMode(useAlpha_ ? ColorBlockAlphaMode::Combined
                                          : ColorBlockAlphaMode::Ignore);
    block.Value()->SetUseSrgb(srgbPreview_);
    auto ready = block.Value()->SetSize(ThemeBarToolTipSwatchSize);
    if (ready) {
        ready = block.Value()->SetColor(hsv);
    }

    // H는 반올림한다(UE — 선택기 H 칸 값과 맞춘다).
    auto red = line(ThemeChannelRed, rgb.r);
    auto green = line(ThemeChannelGreen, rgb.g);
    auto blue = line(ThemeChannelBlue, rgb.b);
    auto hue = line(ThemeChannelHue, math::Floor(hsv.r + 0.5f));
    auto saturation = line(ThemeChannelSaturation, hsv.g);
    auto value = line(ThemeChannelValue, hsv.b);
    auto alpha = line(ThemeChannelAlpha, rgb.a);
    auto left = SharedPtr<VerticalStack>::TryMake(allocator_, allocator_);
    auto right = SharedPtr<VerticalStack>::TryMake(allocator_, allocator_);
    auto values = SharedPtr<HorizontalStack>::TryMake(allocator_, allocator_);
    auto column = SharedPtr<VerticalStack>::TryMake(allocator_, allocator_);
    auto tip = SharedPtr<ToolTip>::TryMake(allocator_, allocator_);
    if (!ready || !red || !green || !blue || !hue || !saturation || !value || !alpha || !left ||
        !right || !values || !column || !tip) {
        return Result<SharedPtr<Element>>::Failure(!ready ? ready.Error() : ErrorCode::OutOfMemory);
    }

    const StackPanel::SlotArgs leftSlots[] = {
        {.padding = style_.themeToolTipLinePadding, .content = red.Value()},
        {.padding = style_.themeToolTipLinePadding, .content = green.Value()},
        {.padding = style_.themeToolTipLinePadding, .content = blue.Value()}};
    const StackPanel::SlotArgs rightSlots[] = {
        {.padding = style_.themeToolTipLinePadding, .content = hue.Value()},
        {.padding = style_.themeToolTipLinePadding, .content = saturation.Value()},
        {.padding = style_.themeToolTipLinePadding, .content = value.Value()}};
    const StackPanel::SlotArgs valueSlots[] = {{.size = Fill(1), .content = left.Value()},
                                               {.size = Fill(1), .content = right.Value()}};
    ready = left.Value()->Construct({.slots = leftSlots});
    if (ready) {
        ready = right.Value()->Construct({.slots = rightSlots});
    }

    if (ready) {
        ready = values.Value()->Construct({.slots = valueSlots});
    }

    // 레이블은 있을 때만, A는 알파를 쓸 때만이다.
    const StringView labelText = ShownLabel(index);
    SharedPtr<TextLabel> label;
    if (ready && !labelText.IsEmpty()) {
        auto made = MakeLabel(Text::FromValue(labelText), fontSize);
        if (!made) {
            return Result<SharedPtr<Element>>::Failure(made.Error());
        }

        label = made.Value();
    }

    StackPanel::SlotArgs columnSlots[ThemeToolTipRows] = {};
    usize slotCount = 0;
    columnSlots[slotCount++] = {.padding = style_.themeToolTipPadding, .content = block.Value()};
    if (label) {
        columnSlots[slotCount++] = {.padding = style_.themeToolTipPadding,
                                    .align = StackAlignment::Center,
                                    .content = label};
    }

    columnSlots[slotCount++] = {.padding = style_.themeToolTipPadding, .content = values.Value()};
    if (useAlpha_) {
        columnSlots[slotCount++] = {.padding = style_.themeToolTipPadding,
                                    .align = StackAlignment::Center,
                                    .content = alpha.Value()};
    }

    if (ready) {
        ready = column.Value()->Construct(
            {.slots = Span<const StackPanel::SlotArgs>(columnSlots, slotCount)});
    }

    if (ready) {
        ready = tip.Value()->Construct({.content = column.Value()});
    }

    if (!ready) {
        return Result<SharedPtr<Element>>::Failure(ready.Error());
    }

    return Result<SharedPtr<Element>>::Success(tip.Value());
}

Result<SharedPtr<Element>> ColorThemeBar::MakeThemeMenu() noexcept {
    Application* app = Application::Find(*this);
    if (!app || !store_ || !combo_) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::NotReady);
    }

    auto context = MenuContext::ForElement(allocator_, *this, shaper_, *combo_);
    if (!context) {
        return Result<SharedPtr<Element>>::Failure(context.Error());
    }

    // 항목은 UE SColorThemesViewer::BuildMenu(985–1098행)와 같다.
    MenuBuilder menu(context.Value(), combo_.Get());
    const Optional<usize> current = store_->CurrentTheme();
    menu.BeginSection();
    menu.AddEntry(ThemeRecentsLabel, {.execute = Delegate<void()>::CreateLambda(
                                          [this]() noexcept { SelectTheme({}); }),
                                      .isChecked = ThemeMenuChecked(!current),
                                      .check = MenuCheckKind::Radio,
                                      .icon = icons::Recent});
    menu.BeginSection(SavedThemesHeading);
    for (usize i = 0; i < store_->ThemeCount(); ++i) {
        menu.AddEntry(
            Text::FromValue(store_->Theme(i).name.View()),
            {.execute = Delegate<void()>::CreateLambda([this, i]() noexcept { SelectTheme(i); }),
             .isChecked = ThemeMenuChecked(current && current.Value() == i),
             .check = MenuCheckKind::Radio,
             .icon = icons::ColorThemesSmall});
    }

    menu.BeginSection();
    menu.AddEntry(CreateThemeLabel,
                  {.execute = Delegate<void()>::CreateRaw(this, &ColorThemeBar::CreateTheme),
                   .icon = icons::Plus});
    menu.BeginSection(EditThemeHeading);
    const bool theme = current.HasValue();
    menu.AddEntry(ThemeRenameLabel, {.execute = Delegate<void()>::CreateLambda([this]() noexcept {
                                         auto opened = BeginRenameTheme();
                                         if (!opened) {
                                             Report("rename the theme", opened.Error());
                                         }
                                     }),
                                     .canExecute = ThemeMenuEnabled(theme)});
    menu.AddEntry(ThemeDuplicateLabel,
                  {.execute = Delegate<void()>::CreateRaw(this, &ColorThemeBar::DuplicateTheme),
                   .canExecute = ThemeMenuEnabled(theme)});
    menu.AddEntry(ThemeDeleteLabel,
                  {.execute = Delegate<void()>::CreateRaw(this, &ColorThemeBar::DeleteTheme),
                   .canExecute = ThemeMenuEnabled(theme),
                   .icon = icons::Delete});
    auto panel = menu.MakePanel();
    if (!panel) {
        return Result<SharedPtr<Element>>::Failure(panel.Error());
    }

    return Result<SharedPtr<Element>>::Success(panel.Value());
}

Result<void> ColorThemeBar::OpenSwatchMenu(usize index, Vec2 local) noexcept {
    Application* app = Application::Find(*this);
    if (!app || !initialized_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!store_->CurrentTheme() || index >= swatches_.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    contextAnchor_->Close();
    menuSwatch_ = index;
    // 견본 자리에 연다(26.9절 — anchor는 원점에 있다).
    return contextAnchor_->OpenAt(local);
}

Result<SharedPtr<Element>> ColorThemeBar::MakeSwatchMenu() noexcept {
    Application* app = Application::Find(*this);
    const Optional<usize> theme = store_ ? store_->CurrentTheme() : Optional<usize>{};
    if (!app || !theme || menuSwatch_ >= ShownCount()) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::NotReady);
    }

    auto context = MenuContext::ForElement(allocator_, *this, shaper_, *contextAnchor_);
    if (!context) {
        return Result<SharedPtr<Element>>::Failure(context.Error());
    }

    // UE는 레이블 입력 팝업뿐이고 삭제는 끌어서 휴지통이다(25.7절 — Rocks는 메뉴로 둔다).
    MenuBuilder menu(context.Value(), contextAnchor_.Get());
    const usize index = menuSwatch_;
    const usize themeIndex = theme.Value();
    menu.AddEntry(ThemeSetLabelLabel,
                  {.execute = Delegate<void()>::CreateLambda([this, index]() noexcept {
                       auto opened = BeginSetLabel(index);
                       if (!opened) {
                           Report("edit the color label", opened.Error());
                       }
                   })});
    menu.AddEntry(ThemeMoveToFrontLabel,
                  {.execute = Delegate<void()>::CreateLambda([this, themeIndex, index]() noexcept {
                       auto moved = store_->MoveColorToFront(themeIndex, index);
                       if (!moved) {
                           Report("move the color to the front", moved.Error());
                       }
                   }),
                   .canExecute = ThemeMenuEnabled(index > 0)});
    menu.AddEntry(ThemeDeleteLabel,
                  {.execute = Delegate<void()>::CreateLambda([this, themeIndex, index]() noexcept {
                       auto removed = store_->RemoveColor(themeIndex, index);
                       if (!removed) {
                           Report("delete the color", removed.Error());
                       }
                   }),
                   .icon = icons::Delete});
    auto panel = menu.MakePanel();
    if (!panel) {
        return Result<SharedPtr<Element>>::Failure(panel.Error());
    }

    return Result<SharedPtr<Element>>::Success(panel.Value());
}

Result<void> ColorThemeBar::BeginRenameTheme() noexcept {
    const Optional<usize> theme = store_ ? store_->CurrentTheme() : Optional<usize>{};
    if (!theme) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 콤보 아래에 연다.
    return OpenEntry(ColorThemeEntryKind::RenameTheme, theme.Value(), {0, ThemeBarCellSize});
}

Result<void> ColorThemeBar::BeginSetLabel(usize index) noexcept {
    if (!store_ || !store_->CurrentTheme() || index >= ShownCount()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const Box2<float> bounds = SwatchBounds(index);
    return OpenEntry(ColorThemeEntryKind::ColorLabel, index, {bounds.min.x, bounds.max.y});
}

Result<void> ColorThemeBar::OpenEntry(ColorThemeEntryKind kind, usize index, Vec2 local) noexcept {
    Application* app = Application::Find(*this);
    if (!app || !initialized_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    entryAnchor_->Close();
    entryKind_ = kind;
    entryIndex_ = index;
    // 상자가 초점을 받아 전체 선택된다(UE SelectAllTextWhenFocused).
    return entryAnchor_->OpenAt(local);
}

Result<SharedPtr<Element>> ColorThemeBar::MakeEntryPopup() noexcept {
    const Optional<usize> theme = store_ ? store_->CurrentTheme() : Optional<usize>{};
    if (!theme) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::NotReady);
    }

    const bool rename = entryKind_ == ColorThemeEntryKind::RenameTheme;
    if (rename ? entryIndex_ >= store_->ThemeCount() : entryIndex_ >= ShownCount()) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::NotFound);
    }

    auto popup = SharedPtr<TextEntryPopup>::TryMake(allocator_, allocator_, shaper_, platform_);
    if (!popup) {
        return Result<SharedPtr<Element>>::Failure(popup.Error());
    }

    TextEntryPopup::Args args;
    args.label = rename ? ThemeNamePrompt : ColorLabelPrompt;
    args.text = rename ? store_->Theme(entryIndex_).name.View() : ShownLabel(entryIndex_);
    args.fontSize = fontSize_;
    if (rename) {
        args.verify = TextEntryPopup::Verifier::CreateStatic(&VerifyThemeName);
    }

    args.onCommitted = Delegate<void(StringView)>::CreateRaw(this, &ColorThemeBar::CommitEntry);
    auto ready = popup.Value()->Initialize(Move(args));
    if (!ready) {
        return Result<SharedPtr<Element>>::Failure(ready.Error());
    }

    entryPopup_ = popup.Value();
    return Result<SharedPtr<Element>>::Success(popup.Value());
}

void ColorThemeBar::CommitEntry(StringView text) noexcept {
    const Optional<usize> theme = store_->CurrentTheme();
    Result<void> applied = Result<void>::Failure(ErrorCode::NotFound);
    if (entryKind_ == ColorThemeEntryKind::RenameTheme) {
        applied = store_->RenameTheme(entryIndex_, text);
    } else if (theme) {
        applied = store_->SetColorLabel(theme.Value(), entryIndex_, text);
    }

    if (!applied) {
        Report(entryKind_ == ColorThemeEntryKind::RenameTheme ? StringView("rename the theme")
                                                              : StringView("set the color label"),
               applied.Error());
    }

    entryAnchor_->Close();
}

void ColorThemeBar::SelectTheme(Optional<usize> theme) noexcept {
    auto selected = store_->SelectTheme(theme);
    if (!selected) {
        Report("select the theme", selected.Error());
    }
}

void ColorThemeBar::CreateTheme() noexcept {
    // 만든 뒤 바로 이름 바꾸기다(25.7절 — UE NewColorTheme은 이름 편집을 켠다).
    auto created = store_->CreateTheme();
    Result<void> opened = created ? BeginRenameTheme() : Result<void>::Failure(created.Error());
    if (!opened) {
        Report("create a theme", opened.Error());
    }
}

void ColorThemeBar::DuplicateTheme() noexcept {
    const Optional<usize> theme = store_->CurrentTheme();
    if (!theme) {
        return;
    }

    auto duplicated = store_->DuplicateTheme(theme.Value());
    Result<void> opened =
        duplicated ? BeginRenameTheme() : Result<void>::Failure(duplicated.Error());
    if (!opened) {
        Report("duplicate the theme", opened.Error());
    }
}

void ColorThemeBar::DeleteTheme() noexcept {
    const Optional<usize> theme = store_->CurrentTheme();
    if (!theme) {
        return;
    }

    auto deleted = store_->DeleteTheme(theme.Value());
    if (!deleted) {
        Report("delete the theme", deleted.Error());
    }
}

void ColorThemeBar::AddActiveColor() noexcept {
    if (!activeColor_.IsBound() || !store_->CurrentTheme()) {
        return;
    }

    // 맨 앞과 같은 색이면 더하지 않는다(거짓 — UE AddNewColorBlock).
    auto added = store_->AddColor(activeColor_.Execute());
    if (!added) {
        Report("add the color to the theme", added.Error());
    }
}

void ColorThemeBar::Report(StringView action, ErrorCode error) const noexcept {
    Log::Warning(LogColorThemeBar, "Could not {Action}: {Error}", action, ErrorCodeName(error));
}

} // namespace rocks::ui
