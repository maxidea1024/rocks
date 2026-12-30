#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/UiHostServices.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Colors/ColorBlock.h>
#include <ToolElements/Colors/ColorPaletteGrid.h>
#include <UiFramework/Colors/ColorPickerMath.h>
#include <ToolElements/Colors/ColorThemeStore.h>
#include <UiFramework/Popups/ToolTip.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogColorPaletteGrid{"ToolElements.ColorPaletteGrid"};

constexpr StringView PaletteComboStyleKey = "ComboBox";
// 고급 선택기 칸·최근 색 묶음 제목이다(창 언어를 따른다).
constexpr TextLiteral PaletteMoreText = Loc("ToolElements.ColorPalette.More", "More...");
constexpr TextLiteral PaletteRecentHeading = Loc("ToolElements.ColorPalette.Recent", "Recent");
// 테마 slot 묶음 제목이다(UE 테마 색 묶음 이름).
constexpr TextLiteral PaletteAccentHeading = Loc("ToolElements.ColorPalette.Accent", "Accent");
constexpr TextLiteral PaletteStatusHeading = Loc("ToolElements.ColorPalette.Status", "Status");
constexpr TextLiteral PaletteBaseHeading = Loc("ToolElements.ColorPalette.Base", "Base");
constexpr TextLiteral PaletteUserHeading = Loc("ToolElements.ColorPalette.User", "User");

// 테마 slot 묶음이다(25.9절 표 — 내부용 slot은 넣지 않는다).
constexpr ThemeSlot AccentSlots[] = {
    ThemeSlot::AccentBlue,  ThemeSlot::AccentPurple, ThemeSlot::AccentPink,
    ThemeSlot::AccentRed,   ThemeSlot::AccentOrange, ThemeSlot::AccentYellow,
    ThemeSlot::AccentGreen, ThemeSlot::AccentBrown,  ThemeSlot::AccentBlack,
    ThemeSlot::AccentGray,  ThemeSlot::AccentWhite,  ThemeSlot::AccentFolder};
constexpr ThemeSlot StatusSlots[] = {
    ThemeSlot::Primary, ThemeSlot::Secondary,     ThemeSlot::Warning,  ThemeSlot::Error,
    ThemeSlot::Success, ThemeSlot::Notifications, ThemeSlot::Highlight};
constexpr ThemeSlot BaseSlots[] = {ThemeSlot::Black, ThemeSlot::White,     ThemeSlot::Background,
                                   ThemeSlot::Panel, ThemeSlot::Recessed,  ThemeSlot::Header,
                                   ThemeSlot::Input, ThemeSlot::Foreground};
constexpr ThemeSlot UserSlots[] = {
    ThemeSlot::User1,  ThemeSlot::User2,  ThemeSlot::User3,  ThemeSlot::User4,
    ThemeSlot::User5,  ThemeSlot::User6,  ThemeSlot::User7,  ThemeSlot::User8,
    ThemeSlot::User9,  ThemeSlot::User10, ThemeSlot::User11, ThemeSlot::User12,
    ThemeSlot::User13, ThemeSlot::User14, ThemeSlot::User15, ThemeSlot::User16};

char32_t FoldAscii(char32_t value) noexcept {
    return value >= U'A' && value <= U'Z' ? value - U'A' + U'a' : value;
}

// name이 prefix로 시작하는지다(ASCII 대소문자 무시 — 이름은 영어 slot·팔레트 이름).
bool StartsWithFolded(StringView name, StringView prefix) noexcept {
    if (prefix.ByteCount() > name.ByteCount()) {
        return false;
    }

    for (usize i = 0; i < prefix.ByteCount(); ++i) {
        if (FoldAscii(static_cast<unsigned char>(name.Data()[i])) !=
            FoldAscii(static_cast<unsigned char>(prefix.Data()[i]))) {
            return false;
        }
    }

    return true;
}

} // namespace

ColorPaletteGrid::ColorPaletteGrid(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)),
      style_(DefaultColorPickerStyle()), comboStyle_(DefaultComboBoxStyle()), cells_(allocator),
      sections_(allocator), blocks_(allocator), search_(allocator) {
}

ColorPaletteGrid::~ColorPaletteGrid() noexcept = default;

Result<void> ColorPaletteGrid::AddSection(const Text& heading) noexcept {
    auto label = MakePlainLabel(allocator_, shaper_, heading, fontSize_);
    if (!label) {
        return Result<void>::Failure(label.Error());
    }

    auto added = TryAddChild(label.Value());
    if (added) {
        label.Value()->SetVisibility(Visibility::HitTestInvisible);
        added = sections_.TryPushBack({.label = label.Value(), .first = cells_.Size()});
    }

    return added;
}

Result<void> ColorPaletteGrid::AddCell(StringView name, const ColorPaletteChoice& choice) noexcept {
    Cell cell(allocator_);
    auto ready = cell.name.TryAssign(name);
    auto block = SharedPtr<ColorBlock>::TryMake(allocator_, allocator_);
    if (!ready || !block) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    cell.choice = choice;
    ColorBlock& swatch = *block.Value();
    const usize index = cells_.Size();
    ready = swatch.SetColor(choice.color);
    if (ready) {
        ready = swatch.SetSize({PaletteSwatchSize, PaletteSwatchSize});
    }

    if (ready) {
        ready = swatch.SetCornerRadius(SwatchRadii());
    }

    if (ready) {
        ready = swatch.SetToolTipFactory(Element::ToolTipFactory::CreateLambda(
            [this, index]() noexcept { return MakeCellToolTip(index); }));
    }

    if (ready) {
        swatch.SetShowAlphaBackground(useAlpha_);
        swatch.SetAlphaMode(useAlpha_ ? ColorBlockAlphaMode::SeparateReverse
                                      : ColorBlockAlphaMode::Ignore);
        ready = TryAddChild(block.Value());
    }

    if (ready) {
        ready = blocks_.TryPushBack(block.Value());
    }

    if (ready) {
        ready = cells_.TryPushBack(Move(cell));
    }

    return ready;
}

Result<void> ColorPaletteGrid::AddSlots(const Text& heading, Span<const ThemeSlot> slots,
                                        const ThemeColors& theme) noexcept {
    auto ready = AddSection(heading);
    for (usize i = 0; ready && i < slots.Size(); ++i) {
        const ThemeSlot slot = slots[i];
        ColorPaletteChoice choice;
        choice.color = theme.Get(slot);
        choice.source = ColorPaletteSource::ThemeSlot;
        choice.slot = slot;
        choice.ref = ColorRef::FromTheme(slot);
        ready = AddCell(ThemeSlotName(slot), choice);
    }

    return ready;
}

Result<void> ColorPaletteGrid::Initialize(Args&& args) noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args.theme || !shaper_ || !math::IsFinite(args.fontSize) || args.fontSize <= 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    fontSize_ = args.fontSize;
    useAlpha_ = args.useAlpha;
    chosen_ = Move(args.onChosen);
    more_ = Move(args.onMore);
    const ThemeColors& theme = *args.theme;
    Result<void> ready = AddSlots(PaletteAccentHeading, AccentSlots, theme);
    if (ready) {
        ready = AddSlots(PaletteStatusHeading, StatusSlots, theme);
    }

    if (ready) {
        ready = AddSlots(PaletteBaseHeading, BaseSlots, theme);
    }

    if (ready) {
        ready = AddSlots(PaletteUserHeading, UserSlots, theme);
    }

    // 앱 팔레트: 묶음 이름이 처음 나온 순서대로, 같은 묶음 항목은 팔레트 순서대로다.
    for (usize i = 0; ready && i < args.palette.Size(); ++i) {
        const StringView group = args.palette[i].group.View();
        bool seen = false;
        for (usize j = 0; j < i && !seen; ++j) {
            seen = args.palette[j].group.View() == group;
        }

        if (seen) {
            continue;
        }

        ready = AddSection(Text::FromValue(group));
        for (usize j = i; ready && j < args.palette.Size(); ++j) {
            if (args.palette[j].group.View() != group) {
                continue;
            }

            ColorPaletteChoice choice;
            choice.color = args.palette[j].color;
            choice.source = ColorPaletteSource::Palette;
            choice.index = j;
            choice.ref = ColorRef::Specified(choice.color);
            ready = AddCell(args.palette[j].name.View(), choice);
        }
    }

    // 최근 색(저장소가 있고 비어 있지 않을 때) — 이름은 16진이다.
    if (ready && args.themes && !args.themes->Recents().IsEmpty()) {
        ready = AddSection(PaletteRecentHeading);
        const Span<const LinearColor> recents = args.themes->Recents();
        for (usize i = 0; ready && i < recents.Size(); ++i) {
            ColorPaletteChoice choice;
            choice.color = HsvToLinearColor(recents[i]);
            choice.source = ColorPaletteSource::Recent;
            choice.index = i;
            choice.ref = ColorRef::Specified(choice.color);
            char hex[Color::HexTextCapacity] = {};
            choice.color.ToSRGB().WriteHex(hex);
            ready = AddCell(StringView(hex), choice);
        }
    }

    // 마지막 칸 "More..."(고급 선택기).
    if (ready) {
        auto label = MakePlainLabel(allocator_, shaper_, PaletteMoreText, fontSize_);
        if (!label) {
            return Result<void>::Failure(label.Error());
        }

        // 칸 이름은 원문이다(CellName — 글자 찾기·시험이 쓰는 식별 글자).
        Cell more(allocator_);
        if (!more.name.TryAssign(PaletteMoreText.Source())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        more.more = true;
        ready = TryAddChild(label.Value());

        if (ready) {
            ready = cells_.TryPushBack(Move(more));
        }

        if (ready) {
            moreLabel_ = label.Value();
            moreLabel_->SetVisibility(Visibility::HitTestInvisible);
        }
    }

    if (!ready) {
        return ready;
    }

    // 처음 강조는 지금 값과 같은 칸이다(없으면 첫 칸).
    if (args.current) {
        const ColorPaletteChoice& current = args.current.Value();
        for (usize i = 0; i + 1 < cells_.Size(); ++i) {
            const ColorPaletteChoice& choice = cells_[i].choice;
            if (choice.source == current.source &&
                (current.source == ColorPaletteSource::ThemeSlot ? choice.slot == current.slot
                                                                 : choice.index == current.index)) {
                highlight_ = i;
                break;
            }
        }
    }

    initialized_ = true;
    LayoutCells();
    InvalidateLayout();
    return Result<void>::Success();
}

float ColorPaletteGrid::Pitch() const noexcept {
    return PaletteSwatchSize + style_.paletteSwatchGap;
}

Vec4 ColorPaletteGrid::SwatchRadii() const noexcept {
    const float radius = style_.paletteSwatchRadius;
    return {radius, radius, radius, radius};
}

void ColorPaletteGrid::LayoutCells() noexcept {
    // 묶음: 머리글 → 머리글 아래 간격 → 8열 줄들 → 묶음 사이. 마지막 줄 "More..."(전체 폭).
    const float gap = style_.paletteSwatchGap;
    const float width = Pitch() * static_cast<float>(PaletteColumns) - gap;
    const usize moreIndex = cells_.Size() - 1;
    float y = style_.palettePadding;
    for (usize s = 0; s < sections_.Size(); ++s) {
        Section& section = sections_[s];
        section.origin = {style_.palettePadding, y};
        y += section.label->ComputeDesiredSize(1).y + style_.paletteHeaderGap;
        const usize end = s + 1 < sections_.Size() ? sections_[s + 1].first : moreIndex;
        const usize count = end - section.first;
        for (usize i = 0; i < count; ++i) {
            cells_[section.first + i].origin = {
                style_.palettePadding + Pitch() * static_cast<float>(i % PaletteColumns),
                y + Pitch() * static_cast<float>(i / PaletteColumns)};
        }

        const usize rows = (count + PaletteColumns - 1) / PaletteColumns;
        y += Pitch() * static_cast<float>(rows) - gap + style_.paletteSectionGap;
    }

    cells_[moreIndex].origin = {style_.palettePadding, y};
    y += Pitch();
    size_ = {width + style_.palettePadding * 2, y + style_.palettePadding};
}

Box2<float> ColorPaletteGrid::CellBounds(usize index) const noexcept {
    if (index >= cells_.Size()) {
        return {};
    }

    const Cell& cell = cells_[index];
    const float gap = style_.paletteSwatchGap;
    const Vec2 extent = cell.more
                            ? Vec2{Pitch() * static_cast<float>(PaletteColumns) - gap, Pitch()}
                            : Vec2{PaletteSwatchSize, PaletteSwatchSize};
    return {cell.origin, cell.origin + extent};
}

Optional<usize> ColorPaletteGrid::CellAt(Vec2 position) const noexcept {
    AffineTransform2D inverse;
    if (!GetGeometry().render.TryInverse(inverse)) {
        return {};
    }

    // 견본은 칸 간격의 절반까지 받는다(칸 사이 빈틈이 없게).
    const Vec2 local = inverse.Apply(position);
    const float half = style_.paletteSwatchGap * 0.5f;
    for (usize i = 0; i < cells_.Size(); ++i) {
        const Box2<float> bounds = CellBounds(i);
        const float grow = cells_[i].more ? 0.0f : half;
        if (local.x >= bounds.min.x - grow && local.x < bounds.max.x + grow &&
            local.y >= bounds.min.y - grow && local.y < bounds.max.y + grow) {
            return i;
        }
    }

    return {};
}

bool ColorPaletteGrid::SupportsKeyboardFocus() const noexcept {
    return true;
}

void ColorPaletteGrid::ApplyStyles(const UiHostServices& host) noexcept {
    const ComboBoxStyle* combo = host.FindStyle<ComboBoxStyle>(PaletteComboStyleKey);
    const ComboBoxStyle& nextCombo = combo ? *combo : DefaultComboBoxStyle();
    const ColorPickerStyle* picker = host.FindStyle<ColorPickerStyle>(ColorPickerStyleName);
    const ColorPickerStyle& nextPicker = picker ? *picker : DefaultColorPickerStyle();
    if (!(nextCombo == comboStyle_) || !(nextPicker == style_)) {
        comboStyle_ = nextCombo;
        style_ = nextPicker;
        // 격자 여백·간격·견본 반경도 이 항목이다(42.7절 UWS4b1).
        for (usize i = 0; i < blocks_.Size(); ++i) {
            if (auto rounded = blocks_[i]->SetCornerRadius(SwatchRadii()); !rounded) {
                Log::Warning(LogColorPaletteGrid,
                             "Palette swatch {Index} could not take the theme radius: {Error}", i,
                             ErrorCodeName(rounded.Error()));
            }
        }

        if (initialized_) {
            LayoutCells();
        }

        InvalidateLayout();
        InvalidatePaint();
    }
}

Vec2 ColorPaletteGrid::ComputeDesiredSize(float) const noexcept {
    return size_;
}

Result<void> ColorPaletteGrid::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!initialized_) {
        return Result<void>::Success();
    }

    const auto place = [&geometry](Element& child, Vec2 at, Vec2 size) noexcept {
        return child.ArrangeIfNeeded(geometry.MakeChild(size, {1, 0, 0, 1, at.x, at.y}, {}, {}));
    };
    Result<void> arranged = Result<void>::Success();
    for (usize s = 0; arranged && s < sections_.Size(); ++s) {
        TextLabel& label = *sections_[s].label;
        arranged = place(label, sections_[s].origin, label.GetDesiredSize());
    }

    for (usize i = 0; arranged && i < blocks_.Size(); ++i) {
        arranged = place(*blocks_[i], cells_[i].origin, {PaletteSwatchSize, PaletteSwatchSize});
    }

    if (arranged && moreLabel_) {
        // "More..."는 줄 안 왼쪽 여백 4, 세로 가운데다.
        const Box2<float> row = CellBounds(cells_.Size() - 1);
        const Vec2 label = moreLabel_->GetDesiredSize();
        arranged = place(
            *moreLabel_,
            {row.min.x + style_.paletteHeaderGap, row.min.y + (Pitch() - label.y) * 0.5f}, label);
    }

    return arranged;
}

Result<void> ColorPaletteGrid::OnPaint(PaintList& list, int32 layer) const noexcept {
    // 펼침 바탕이다(콤보 스타일 MenuBorder — 23.2절).
    const StyleBrush& background = comboStyle_.comboButton.menuBorder;
    if (background.mode == BrushMode::None) {
        return Result<void>::Success();
    }

    return list.TryAddBrush(GetGeometry(), background.Resolve(list.Theme(), list.ColorContext()),
                            LinearColor{1, 1, 1, 1}, layer);
}

Result<void> ColorPaletteGrid::OnPaintOverlay(PaintList& list, int32 layer) const noexcept {
    // 올림은 Hovered 테두리, 키보드 강조는 Active 테두리다(견본 둘레 2 — 칸 24).
    const auto ring = [&](usize index, const StyleBrush& brush) noexcept {
        if (index >= cells_.Size() || brush.mode == BrushMode::None) {
            return Result<void>::Success();
        }

        Box2<float> bounds = CellBounds(index);
        if (!cells_[index].more) {
            const float half = style_.paletteSwatchGap * 0.5f;
            bounds = {bounds.min - Vec2{half, half}, bounds.max + Vec2{half, half}};
        }

        return list.TryAddBrush(
            GetGeometry().MakeChild(bounds.max - bounds.min,
                                    {1, 0, 0, 1, bounds.min.x, bounds.min.y}, {}, {}),
            brush.Resolve(list.Theme(), list.ColorContext()), LinearColor{1, 1, 1, 1}, layer);
    };
    Result<void> painted = Result<void>::Success();
    if (hovered_ && hovered_.Value() != highlight_) {
        painted = ring(hovered_.Value(), style_.inputBorderHovered);
    }

    if (painted) {
        painted = ring(highlight_, style_.inputBorderActive);
    }

    return painted;
}

void ColorPaletteGrid::SetHighlight(usize index) noexcept {
    if (index < cells_.Size() && index != highlight_) {
        highlight_ = index;
        InvalidatePaint();
    }
}

void ColorPaletteGrid::MoveHighlight(int32 columns, int32 rows) noexcept {
    if (cells_.IsEmpty()) {
        return;
    }

    // 왼쪽·오른쪽은 칸 순서(묶음을 넘는다), 위·아래는 가장 가까운 앞·뒤 줄에서 가장 가까운 열이다.
    if (columns != 0) {
        const auto last = static_cast<int64>(cells_.Size() - 1);
        const int64 moved = static_cast<int64>(highlight_) + columns;
        const int64 next = moved < 0 ? 0 : (moved > last ? last : moved);
        SetHighlight(static_cast<usize>(next));
        return;
    }

    const Vec2 from = cells_[highlight_].origin;
    Optional<float> rowY{};
    for (const Cell& cell : cells_) {
        const bool beyond = rows < 0 ? cell.origin.y < from.y : cell.origin.y > from.y;
        if (beyond &&
            (!rowY || (rows < 0 ? cell.origin.y > rowY.Value() : cell.origin.y < rowY.Value()))) {
            rowY = cell.origin.y;
        }
    }

    if (!rowY) {
        return;
    }

    usize best = highlight_;
    float bestDistance = 0;
    bool found = false;
    for (usize i = 0; i < cells_.Size(); ++i) {
        if (cells_[i].origin.y != rowY.Value()) {
            continue;
        }

        const float distance = math::Abs(cells_[i].origin.x - from.x);
        if (!found || distance < bestDistance) {
            best = i;
            bestDistance = distance;
            found = true;
        }
    }

    SetHighlight(best);
}

bool ColorPaletteGrid::FindByText(char32_t codePoint) noexcept {
    // 이름은 영어(slot·팔레트)라 ASCII 글자만 찾는다. 그 밖의 글자는 넘긴다.
    if (codePoint < U' ' || codePoint > U'~') {
        return false;
    }

    // 1초 쉬면 새로 찾는다(UE 메뉴 글자 점프). 시계가 없으면 이어 붙인다.
    Application* app = Application::Find(*this);
    const double now = app ? app->ReadClock() : lastSearch_;
    if (now - lastSearch_ > PaletteSearchResetSeconds) {
        search_.Clear();
    }

    lastSearch_ = now;
    const char typed = static_cast<char>(codePoint);
    if (!search_.TryAppend(StringView(&typed, 1))) {
        return true;
    }

    // 새 찾기는 지금 칸 다음부터, 이어 붙인 찾기는 지금 칸부터 본다(같은 칸이 계속 맞으면 머문다).
    const usize count = cells_.Size();
    const usize start = search_.ByteCount() == 1 ? highlight_ + 1 : highlight_;
    for (usize step = 0; step < count; ++step) {
        const usize index = (start + step) % count;
        // "More..." 칸은 원문과 보이는 글자(레이블이 창 언어로 푼 글자) 둘 다로 맞춘다.
        const Cell& cell = cells_[index];
        if (StartsWithFolded(cell.name.View(), search_.View()) ||
            (cell.more && moreLabel_ && StartsWithFolded(moreLabel_->GetText(), search_.View()))) {
            SetHighlight(index);
            break;
        }
    }

    return true;
}

void ColorPaletteGrid::Choose(usize index) noexcept {
    if (index >= cells_.Size()) {
        return;
    }

    // 콜백이 팝업을 닫아 이 격자를 놓아도 함수가 끝날 때까지 살려 둔다(MenuRow와 같다).
    const SharedPtr<Element> self = Parent() ? Parent()->FindChild(this) : SharedPtr<Element>{};
    if (cells_[index].more) {
        more_.ExecuteIfBound();
        return;
    }

    chosen_.ExecuteIfBound(cells_[index].choice);
}

KeyReply ColorPaletteGrid::OnKeyEvent(const KeyEvent& key) noexcept {
    const input::InputEvent& event = key.input;
    if (!initialized_) {
        return Element::OnKeyEvent(key);
    }

    if (event.type == input::InputEventType::Text) {
        return FindByText(event.codePoint) ? KeyReply::Handled() : Element::OnKeyEvent(key);
    }

    if (event.type != input::InputEventType::KeyDown) {
        return Element::OnKeyEvent(key);
    }

    switch (event.key) {
    case input::Key::Left:
        MoveHighlight(-1, 0);
        return KeyReply::Handled();
    case input::Key::Right:
        MoveHighlight(1, 0);
        return KeyReply::Handled();
    case input::Key::Up:
        MoveHighlight(0, -1);
        return KeyReply::Handled();
    case input::Key::Down:
        MoveHighlight(0, 1);
        return KeyReply::Handled();
    case input::Key::Home:
        SetHighlight(0);
        return KeyReply::Handled();
    case input::Key::End:
        SetHighlight(cells_.Size() - 1);
        return KeyReply::Handled();
    case input::Key::Enter:
    case input::Key::NumpadEnter:
    case input::Key::Space:
        if (!event.repeat) {
            Choose(highlight_);
        }

        return KeyReply::Handled();
    default:
        return Element::OnKeyEvent(key);
    }
}

PointerReply ColorPaletteGrid::OnPointerEvent(const PointerEvent& event) noexcept {
    const Optional<usize> hit = CellAt(event.position);
    const bool primary =
        event.source == PointerSource::Touch || event.button == input::MouseButton::Left;
    switch (event.type) {
    case PointerEventType::Move:
        if (hovered_ != hit) {
            hovered_ = hit;
            InvalidatePaint();
        }

        return {.handled = true};
    case PointerEventType::Down:
        if (hit && primary) {
            pressed_ = hit;
            SetHighlight(hit.Value());
            return {.handled = true, .capture = true};
        }
        break;
    case PointerEventType::Up:
        if (pressed_ && primary) {
            const usize pressed = pressed_.Value();
            pressed_.Reset();
            if (hit && hit.Value() == pressed) {
                Choose(pressed);
            }

            return {.handled = true, .releaseCapture = true};
        }
        break;
    case PointerEventType::Cancel:
        pressed_.Reset();
        break;
    default:
        break;
    }

    return Element::OnPointerEvent(event);
}

void ColorPaletteGrid::OnMouseLeave(uint32 user) noexcept {
    if (hovered_) {
        hovered_.Reset();
        InvalidatePaint();
    }

    Element::OnMouseLeave(user);
}

void ColorPaletteGrid::OnPointerCaptureLost(PointerSource source, uint32 userId,
                                            uint32 pointerId) noexcept {
    pressed_.Reset();
    Element::OnPointerCaptureLost(source, userId, pointerId);
}

Result<SharedPtr<Element>> ColorPaletteGrid::MakeCellToolTip(usize index) noexcept {
    if (index >= cells_.Size() || cells_[index].more) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::NotFound);
    }

    // 이름과 16진(sRGB, 알파 포함)이다.
    char hex[Color::HexTextCapacity] = {};
    cells_[index].choice.color.ToSRGB().WriteHex(hex);
    StringBuilder<> line(allocator_);
    if (!line.TryAppend(cells_[index].name.View()) || !line.TryAppend("  #") ||
        !line.TryAppend(StringView(hex))) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::OutOfMemory);
    }

    // 이름·16진은 실행 중 값이라 FromValue로 묶는다(손으로 만든 툴팁 레이블도 묶는다 — LZ2c3b).
    auto label =
        MakePlainLabel(allocator_, shaper_, Text::FromValue(line.View()), ToolTipTextSize(*this));
    auto tip = SharedPtr<ToolTip>::TryMake(allocator_, allocator_);
    if (!label || !tip) {
        return Result<SharedPtr<Element>>::Failure(!label ? label.Error() : tip.Error());
    }

    auto built = tip.Value()->Construct({.text = label.Value()});
    if (!built) {
        return Result<SharedPtr<Element>>::Failure(built.Error());
    }

    return Result<SharedPtr<Element>>::Success(tip.Value());
}

usize ColorPaletteGrid::CellCount() const noexcept {
    return cells_.Size();
}

StringView ColorPaletteGrid::CellName(usize index) const noexcept {
    return index < cells_.Size() ? cells_[index].name.View() : StringView{};
}

ColorPaletteChoice ColorPaletteGrid::CellChoice(usize index) const noexcept {
    return index < cells_.Size() ? cells_[index].choice : ColorPaletteChoice{};
}

usize ColorPaletteGrid::Highlighted() const noexcept {
    return highlight_;
}

usize ColorPaletteGrid::SectionCount() const noexcept {
    return sections_.Size();
}

usize ColorPaletteGrid::SectionFirst(usize section) const noexcept {
    return section < sections_.Size() ? sections_[section].first : cells_.Size();
}

} // namespace rocks::ui
