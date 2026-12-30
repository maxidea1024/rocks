#include "SkyCarrierGraphicsMenu.h"

#include "ScreenHost.h"
#include "SkyCarrierGraphics.h"
#include "SkyCarrierUiParts.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Platform/Clock.h>

namespace sandbox {

namespace {

using namespace rocks;
using sky_carrier::ClearButton;
using sky_carrier::MakeElement;
using sky_carrier::MenuGlass;
using sky_carrier::RoundCorners;
using sky_carrier::WholeSlot;

// 게임의 화면 글자(SkyCarrierHud) 위에 온다.
constexpr float MenuOrder = 100.0f;

constexpr LinearColor White{1.0f, 1.0f, 1.0f, 1.0f};
constexpr LinearColor Quiet{0.86f, 0.93f, 1.0f, 0.70f};
constexpr LinearColor Gold{1.0f, 0.80f, 0.42f, 1.0f};
constexpr LinearColor Hairline{1.0f, 1.0f, 1.0f, 0.16f};
constexpr LinearColor TabFill{0.25f, 0.68f, 1.0f, 0.30f};
// 적용을 기다리는 값과, 적용할 것이 있을 때의 단추다.
constexpr LinearColor Waiting{0.45f, 0.85f, 1.0f, 1.0f};
constexpr LinearColor ApplyFill{0.16f, 0.56f, 1.0f, 0.75f};
constexpr LinearColor ButtonFill{1.0f, 1.0f, 1.0f, 0.10f};

// 화면 배치다(세로 1080 기준 UI 단위). 창은 오른쪽에 붙어 화면 가운데의 장면을 남긴다.
constexpr float Margin = 28.0f;
constexpr float GearSize = 52.0f;
constexpr float GearIconSize = 28.0f;
constexpr float OsdGap = 16.0f;
constexpr float OsdStep = 26.0f;
constexpr float PanelWidth = 920.0f;
constexpr float PanelHeight = 724.0f;
constexpr float PanelRadius = 30.0f;
// 톱니 단추 위에 놓이게 가운데에서 올린다.
constexpr float PanelRise = -36.0f;
constexpr float Inset = 24.0f;
constexpr float TitleY = 42.0f;
constexpr float StatsY = 29.0f;
constexpr float SizesY = 57.0f;
constexpr float TabY = 96.0f;
constexpr float TabHeight = 38.0f;
// 탭마다 글자 말고 차지하는 폭과 탭 사이의 틈이다.
constexpr float TabSides = 20.0f;
constexpr float TabGap = 4.0f;
constexpr float RuleY = 126.0f;
constexpr float RowTop = 156.0f;
constexpr float RowStep = 42.0f;
constexpr float RowHeight = 38.0f;
constexpr float LabelX = 44.0f;
constexpr float PreviousX = 480.0f;
constexpr float NextX = PanelWidth - LabelX;
constexpr float ArrowSize = 34.0f;
constexpr float ArrowIconSize = 20.0f;
constexpr float HintY = 634.0f;
constexpr float FootY = 684.0f;
constexpr float FootWidth = 128.0f;
constexpr float FootHeight = 40.0f;
constexpr float FootGap = 14.0f;

constexpr usize LabelLetters = 26;
constexpr usize ValueLetters = 30;
constexpr usize TabLetters = 12;
constexpr usize StatsLetters = 32;
constexpr usize SizesLetters = 44;

constexpr uint64 RateNanoseconds = 400'000'000ull;
constexpr double NanosecondsPerSecond = 1.0e9;

constexpr const char* DefaultHint = "Click a line to change it, then press APPLY.";
constexpr const char* WaitingHint = "Changes are waiting. APPLY uses them, CANCEL drops them.";

// 왼쪽 위에서 잰 가운데 자리다.
ui::CanvasSlot At(float x, float y, float width, float height) noexcept {
    ui::CanvasSlot slot;
    slot.offset = Vec4(x, y, width, height);
    slot.alignment = Vec2(0.5f, 0.5f);
    return slot;
}

// 오른쪽 아래 구석의 톱니 자리다.
ui::CanvasSlot GearSlot() noexcept {
    ui::CanvasSlot slot;
    slot.anchorMin = Vec2(1.0f, 1.0f);
    slot.anchorMax = slot.anchorMin;
    slot.alignment = slot.anchorMin;
    slot.offset = Vec4(-Margin, -Margin, GearSize, GearSize);
    return slot;
}

ui::CanvasSlot PanelSlot() noexcept {
    ui::CanvasSlot slot;
    slot.anchorMin = Vec2(1.0f, 0.5f);
    slot.anchorMax = slot.anchorMin;
    slot.alignment = slot.anchorMin;
    slot.offset = Vec4(-Margin, PanelRise, PanelWidth, PanelHeight);
    return slot;
}

float LettersOf(usize tab) noexcept {
    return static_cast<float>(
        StringView(SkyCarrierGraphicsTabName(static_cast<SkyCarrierGraphicsTab>(tab))).ByteCount());
}

// 탭의 자리다. 이름이 길수록 넓어 글자 사이의 틈이 고르다.
ui::CanvasSlot TabSlot(usize tab) noexcept {
    float letters = 0.0f;
    float before = 0.0f;
    for (usize index = 0; index < SkyCarrierGraphicsTabCount; ++index) {
        before += index < tab ? LettersOf(index) : 0.0f;
        letters += LettersOf(index);
    }

    const float space =
        PanelWidth - 2.0f * Inset - TabSides * static_cast<float>(SkyCarrierGraphicsTabCount);
    const float letter = space / letters;
    const float width = TabSides + letter * LettersOf(tab);
    const float left = Inset + TabSides * static_cast<float>(tab) + letter * before;
    return At(left + 0.5f * width, TabY, width - TabGap, TabHeight);
}

// 상수 서식과 자리수가 정해진 값이라 실패하지 않는다.
// shown은 화면에 나온 프레임률이다. 생성 프레임이 있으면 그린 것과 나란히 쓴다.
void AppendRate(FixedStringBuilder& text, float framesPerSecond, float shown) noexcept {
    const uint32 rendered = static_cast<uint32>(framesPerSecond + 0.5f);
    const uint32 displayed = static_cast<uint32>(shown + 0.5f);
    if (displayed > rendered) {
        (void)text.TryAppendFormat("{} / {} fps", rendered, displayed);
        return;
    }

    (void)text.TryAppendFormat("{} fps", rendered);
}

void AppendTime(FixedStringBuilder& text, float framesPerSecond) noexcept {
    const float milliseconds = framesPerSecond > 0.0f ? 1000.0f / framesPerSecond : 0.0f;
    (void)text.TryAppendFormat("{}.{} ms", static_cast<uint32>(milliseconds),
                               static_cast<uint32>(milliseconds * 10.0f) % 10);
}

} // namespace

SkyCarrierGraphicsMenu::SkyCarrierGraphicsMenu(Allocator& allocator, SkyCarrierGraphics& graphics,
                                               const screen::ScreenHost& screen) noexcept
    : allocator_(allocator), graphics_(graphics), screen_(screen) {
}

SkyCarrierGraphicsMenu::~SkyCarrierGraphicsMenu() noexcept {
    if (layer_ != nullptr && root_) {
        (void)layer_->RemoveChild(*root_);
    }
}

Result<void> SkyCarrierGraphicsMenu::Build(ui::AnchorCanvas& layer, AssetId letters) noexcept {
    letters_ = letters;
    auto made = MakeElement(allocator_, root_);
    if (made) {
        root_->SetVisibility(ui::Visibility::SelfHitTestInvisible);
        made = BuildPanel();
    }

    if (made) {
        made = BuildRows();
    }

    if (made) {
        made = BuildGear();
    }

    if (made) {
        ui::CanvasSlot slot = WholeSlot();
        slot.zOrder = MenuOrder;
        made = layer.TryAddSlot(root_, slot);
    }

    if (!made) {
        return made;
    }

    layer_ = &layer;
    ShowTab(tab_);
    SetOpen(false);
    return Result<void>::Success();
}

Result<void> SkyCarrierGraphicsMenu::BuildGear() noexcept {
    auto made = MakeElement(allocator_, gearGlass_);
    if (made) {
        made = gearGlass_->SetStyle(MenuGlass(0.40f));
    }

    if (made) {
        made = gearGlass_->SetCornerRadius(RoundCorners(0.5f * GearSize));
    }

    if (made) {
        gearGlass_->SetVisibility(ui::Visibility::HitTestInvisible);
        made = root_->TryAddSlot(gearGlass_, GearSlot());
    }

    if (made) {
        made = AddButton(*root_, GearSlot(), 0.5f * GearSize, Command::Toggle, 0, 0, gear_);
    }

    if (made) {
        ui::CanvasSlot slot = GearSlot();
        const float inside = 0.5f * (GearSize - GearIconSize);
        slot.offset = Vec4(-Margin - inside, -Margin - inside, GearIconSize, GearIconSize);
        made = AddIcon(*root_, slot, SkyCarrierGearIcon, gearIcon_);
    }

    if (made) {
        made = AddLine(*root_, StatsLetters, Vec2(), 0.0f, osdRate_);
    }

    return made ? AddLine(*root_, SizesLetters, Vec2(), 0.0f, osdSizes_) : Move(made);
}

Result<void> SkyCarrierGraphicsMenu::BuildPanel() noexcept {
    auto made = MakeElement(allocator_, panel_);
    if (made) {
        made = root_->TryAddSlot(panel_, PanelSlot());
    }

    SharedPtr<ui::ShadowBox> shadow;
    if (made) {
        made = MakeElement(allocator_, shadow);
    }

    if (made) {
        ui::BoxShadow look;
        look.offset = Vec2(0.0f, 14.0f);
        look.blur = 44.0f;
        look.color = ui::ColorRef::Specified(LinearColor{0.0f, 0.01f, 0.03f, 0.50f});
        shadow->SetVisibility(ui::Visibility::HitTestInvisible);
        made = shadow->SetShadow(look);
    }

    if (made) {
        made = shadow->SetCornerRadius(RoundCorners(PanelRadius));
    }

    if (made) {
        made = panel_->TryAddSlot(shadow, WholeSlot());
    }

    SharedPtr<ui::GlassSurface> glass;
    if (made) {
        made = MakeElement(allocator_, glass);
    }

    if (made) {
        glass->SetVisibility(ui::Visibility::HitTestInvisible);
        made = glass->SetStyle(MenuGlass(0.66f));
    }

    if (made) {
        made = glass->SetCornerRadius(RoundCorners(PanelRadius));
    }

    if (made) {
        made = panel_->TryAddSlot(glass, WholeSlot());
    }

    const Vec2 corner(0.0f, 0.0f);
    SkyCarrierHudLine fixed;
    if (made) {
        made = AddLine(*panel_, 8, corner, 0.0f, fixed);
    }

    if (made) {
        fixed.Write("GRAPHICS", Vec2(LabelX, TitleY),
                    SkyCarrierHudLook{&SkyCarrierSmallFace, 0.74f, White, 3.0f});
        made = AddLine(*panel_, StatsLetters, corner, 1.0f, stats_);
    }

    if (made) {
        made = AddLine(*panel_, SizesLetters, corner, 1.0f, sizes_);
    }

    if (made) {
        made = AddRule(*panel_, TabSlot(0), TabFill, 0.5f * TabHeight, tabMark_);
        for (usize tab = 0; made && tab < SkyCarrierGraphicsTabCount; ++tab) {
            SharedPtr<ui::Button> button;
            made = AddButton(*panel_, TabSlot(tab), 0.5f * TabHeight, Command::Tab, tab, 0, button);
            if (made) {
                made = AddLine(*panel_, TabLetters, corner, 0.5f, tabs_[tab]);
            }
        }
    }

    SharedPtr<ui::Image> rule;
    if (made) {
        made = AddRule(*panel_, At(0.5f * PanelWidth, RuleY, PanelWidth - 2.0f * Inset, 1.5f),
                       Hairline, 0.0f, rule);
    }

    if (made) {
        made =
            AddRule(*panel_, At(0.5f * PanelWidth, HintY - 24.0f, PanelWidth - 2.0f * Inset, 1.5f),
                    Hairline, 0.0f, rule);
    }

    if (made) {
        made = AddLine(*panel_, SkyCarrierHudLine::MaxLetters, corner, 0.0f, hint_);
    }

    const float cancelX = PanelWidth - Inset - 0.5f * FootWidth;
    const float applyX = cancelX - FootWidth - FootGap;
    const float resetX = applyX - FootWidth - FootGap;
    const struct {
        const char* text;
        float x;
        Command command;
        SharedPtr<ui::Image>& fill;
    } feet[] = {{"RESET", resetX, Command::Reset, rule},
                {"APPLY", applyX, Command::Apply, applyFill_},
                {"CANCEL", cancelX, Command::Cancel, rule}};
    for (const auto& foot : feet) {
        const ui::CanvasSlot slot = At(foot.x, FootY, FootWidth, FootHeight);
        SharedPtr<ui::Button> button;
        if (made) {
            made = AddRule(*panel_, slot, ButtonFill, 0.5f * FootHeight, foot.fill);
        }

        if (made) {
            made = AddButton(*panel_, slot, 0.5f * FootHeight, foot.command, 0, 0, button);
        }

        if (made) {
            made = AddLine(*panel_, 6, corner, 0.5f, fixed);
        }

        if (made) {
            fixed.Write(foot.text, Vec2(foot.x, FootY),
                        SkyCarrierHudLook{&SkyCarrierCaptionFace, 0.40f, White, 1.2f});
        }
    }

    return made;
}

Result<void> SkyCarrierGraphicsMenu::BuildRows() noexcept {
    const Vec2 corner(0.0f, 0.0f);
    SharedPtr<ui::Image> icon;
    Result<void> made = Result<void>::Success();
    for (usize index = 0; made && index < MaxRows; ++index) {
        Row& row = rows_[index];
        const float y = RowTop + RowStep * static_cast<float>(index);
        made = AddButton(*panel_, At(0.5f * PanelWidth, y, PanelWidth - 2.0f * Inset, RowHeight),
                         0.5f * RowHeight, Command::Step, index, 1, row.body);
        if (made) {
            made = AddLine(*panel_, LabelLetters, corner, 0.0f, row.label);
        }

        if (made) {
            made = AddLine(*panel_, ValueLetters, corner, 0.5f, row.value);
        }

        if (made) {
            made = AddButton(*panel_, At(PreviousX, y, ArrowSize, ArrowSize), 0.5f * ArrowSize,
                             Command::Step, index, -1, row.previous);
        }

        if (made) {
            made = AddButton(*panel_, At(NextX, y, ArrowSize, ArrowSize), 0.5f * ArrowSize,
                             Command::Step, index, 1, row.next);
        }

        // 화살표 그림은 단추의 자식이라 단추와 함께 숨는다.
        const struct {
            ui::Button* button;
            const SkyCarrierLetter& icon;
        } arrows[] = {{row.previous.Get(), SkyCarrierPreviousIcon},
                      {row.next.Get(), SkyCarrierNextIcon}};
        for (const auto& arrow : arrows) {
            SharedPtr<ui::AnchorCanvas> inside;
            if (made) {
                made = MakeElement(allocator_, inside);
            }

            if (made) {
                inside->SetVisibility(ui::Visibility::HitTestInvisible);
                made = AddIcon(*inside,
                               At(0.5f * ArrowSize, 0.5f * ArrowSize, ArrowIconSize, ArrowIconSize),
                               arrow.icon, icon);
            }

            if (made) {
                made = arrow.button->TryAddChild(inside);
            }
        }
    }

    return made;
}

Result<void> SkyCarrierGraphicsMenu::AddButton(ui::AnchorCanvas& canvas, const ui::CanvasSlot& slot,
                                               float radius, Command command, usize index,
                                               int32 step, SharedPtr<ui::Button>& button) noexcept {
    auto made = MakeElement(allocator_, button);
    if (made) {
        made = button->Construct(
            {.style = ClearButton(radius),
             .onClicked = Delegate<void()>::CreateLambda([this, command, index, step]() noexcept {
                 command_ = command;
                 commandIndex_ = index;
                 commandStep_ = step;
             }),
             .focusable = false});
    }

    return made ? canvas.TryAddSlot(button, slot) : Move(made);
}

Result<void> SkyCarrierGraphicsMenu::AddIcon(ui::AnchorCanvas& canvas, const ui::CanvasSlot& slot,
                                             const SkyCarrierLetter& icon,
                                             SharedPtr<ui::Image>& image) noexcept {
    auto made = MakeElement(allocator_, image);
    if (made) {
        image->SetAssetBrush(ui::UiAssetKey{letters_.value});
        image->SetVisibility(ui::Visibility::HitTestInvisible);
        made = image->SetBrush(SkyCarrierPieceBrush(icon, icon.width, White));
    }

    return made ? canvas.TryAddSlot(image, slot) : Move(made);
}

Result<void> SkyCarrierGraphicsMenu::AddRule(ui::AnchorCanvas& canvas, const ui::CanvasSlot& slot,
                                             const LinearColor& color, float radius,
                                             SharedPtr<ui::Image>& rule) noexcept {
    auto made = MakeElement(allocator_, rule);
    if (made) {
        rule->SetVisibility(ui::Visibility::HitTestInvisible);
        made = rule->SetBrush(ui::Brush::RoundedBox(color, radius, LinearColor{}, 0.0f));
    }

    return made ? canvas.TryAddSlot(rule, slot) : Move(made);
}

Result<void> SkyCarrierGraphicsMenu::AddLine(ui::AnchorCanvas& canvas, usize count,
                                             const Vec2& anchor, float align,
                                             SkyCarrierHudLine& line) noexcept {
    return line.Build(allocator_, canvas, letters_, count, anchor, align);
}

void SkyCarrierGraphicsMenu::SetOpen(bool open) noexcept {
    open_ = open;
    // 적용하지 않고 닫은 값은 버린다.
    graphics_.Discard();
    // 창의 빈 곳을 눌러도 게임에 가지 않는 것은 입력 모드(UiOnly)가 맡는다.
    panel_->SetVisibility(open ? ui::Visibility::SelfHitTestInvisible : ui::Visibility::Collapsed);
}

void SkyCarrierGraphicsMenu::SetGearShown(bool shown) noexcept {
    const auto visibility = shown ? ui::Visibility::Visible : ui::Visibility::Collapsed;
    gear_->SetVisibility(visibility);
    const auto drawn = shown ? ui::Visibility::HitTestInvisible : ui::Visibility::Collapsed;
    gearIcon_->SetVisibility(drawn);
    gearGlass_->SetVisibility(drawn);
}

void SkyCarrierGraphicsMenu::ShowTab(SkyCarrierGraphicsTab tab) noexcept {
    tab_ = tab;
    FindRows();
    WriteTabs();
}

void SkyCarrierGraphicsMenu::FindRows() noexcept {
    const auto options = SkyCarrierGraphicsOptions();
    optionCount_ = 0;
    for (usize option = 0; option < options.Size() && optionCount_ < MaxRows; ++option) {
        if ((options[option].tab == tab_ || options[option].alsoIn == tab_) &&
            graphics_.IsShown(option)) {
            options_[optionCount_++] = option;
        }
    }
}

void SkyCarrierGraphicsMenu::Update() noexcept {
    Execute();
    MeasureFrame();
    WriteStats();
    // 적용한 값이 들어가기 전에 다시 쓰면 옛 값이 한 번 비친다.
    if (open_ && !graphics_.IsApplying()) {
        // 고른 값에 따라 다른 줄이 생기거나 사라진다.
        FindRows();
        WriteRows();
        WriteHint();
        WriteApply();
    }
}

void SkyCarrierGraphicsMenu::Execute() noexcept {
    const Command command = command_;
    command_ = Command::None;
    switch (command) {
    case Command::Toggle:
        SetOpen(!open_);
        break;
    case Command::Tab:
        ShowTab(static_cast<SkyCarrierGraphicsTab>(commandIndex_));
        break;
    case Command::Step:
        Step(commandIndex_, commandStep_);
        break;
    case Command::Reset:
        graphics_.StageReset();
        break;
    case Command::Apply:
        graphics_.Commit();
        break;
    case Command::Cancel:
        SetOpen(false);
        break;
    case Command::None:
        break;
    }
}

void SkyCarrierGraphicsMenu::Step(usize row, int32 step) noexcept {
    if (row >= optionCount_) {
        return;
    }

    const usize option = options_[row];
    const int32 count = static_cast<int32>(SkyCarrierGraphicsOptions()[option].choices.Size());
    const int32 selected = graphics_.Shown(option);
    // Custom에서는 첫 값이나 마지막 값으로 간다. 끝에서는 반대쪽으로 돈다.
    const int32 from = selected == SkyCarrierGraphics::Custom ? (step > 0 ? -1 : count) : selected;
    int32 choice = from;
    do {
        choice = (choice + step + count) % count;
    } while (!graphics_.IsOffered(option, static_cast<usize>(choice)));
    graphics_.Stage(option, static_cast<usize>(choice));
}

void SkyCarrierGraphicsMenu::MeasureFrame() noexcept {
    const uint64 now = platform::MonotonicNanoseconds();
    if (rateStart_ == 0) {
        rateStart_ = now;
        rateGenerated_ = screen_.Renderer().GeneratedFrames();
        return;
    }

    ++rateFrames_;
    if (now - rateStart_ >= RateNanoseconds) {
        const double perSecond = NanosecondsPerSecond / static_cast<double>(now - rateStart_);
        const uint64 generated = screen_.Renderer().GeneratedFrames();
        framesPerSecond_ = static_cast<float>(rateFrames_ * perSecond);
        shownPerSecond_ =
            static_cast<float>((rateFrames_ + (generated - rateGenerated_)) * perSecond);
        rateGenerated_ = generated;
        rateStart_ = now;
        rateFrames_ = 0;
    }
}

void SkyCarrierGraphicsMenu::WriteStats() noexcept {
    // 상수 서식과 자리수가 정해진 값이라 실패하지 않는다.
    char storage[SizesLetters + 8];
    FixedStringBuilder sizes{Span<char>(storage)};
    const IntVec2 render = screen_.SceneRenderSize();
    const IntVec2 output = screen_.OutputSize();
    (void)sizes.TryAppendFormat("render {}x{}   output {}x{}", render.x, render.y, output.x,
                                output.y);
    WriteOsd(sizes.View());
    (void)gearIcon_->SetRenderOpacity(open_ || gear_->IsHovered() ? 1.0f : 0.75f);
    if (!open_) {
        return;
    }

    char rateStorage[StatsLetters + 8];
    FixedStringBuilder rate{Span<char>(rateStorage)};
    AppendRate(rate, framesPerSecond_, shownPerSecond_);
    (void)rate.TryAppend("   ");
    AppendTime(rate, framesPerSecond_);
    const float right = PanelWidth - LabelX;
    stats_.Write(rate.View(), Vec2(right, StatsY),
                 SkyCarrierHudLook{&SkyCarrierCaptionFace, 0.42f, White, 0.6f});
    sizes_.Write(sizes.View(), Vec2(right, SizesY),
                 SkyCarrierHudLook{&SkyCarrierCaptionFace, 0.34f, Quiet, 0.5f});
}

void SkyCarrierGraphicsMenu::WriteOsd(StringView sizes) noexcept {
    const SkyCarrierOsd& osd = graphics_.Osd();
    const bool right = (osd.values[SkyCarrierOsd::Corner] & 1u) != 0;
    const bool bottom = (osd.values[SkyCarrierOsd::Corner] & 2u) != 0;
    // 오른쪽에는 옵션창이 열린다.
    const bool covered = open_ && right;
    const bool rate = !covered && osd.values[SkyCarrierOsd::FrameRate] != 0;
    const bool time = !covered && osd.values[SkyCarrierOsd::FrameTime] != 0;
    const bool size = !covered && osd.values[SkyCarrierOsd::Resolution] != 0;
    char storage[StatsLetters + 8];
    FixedStringBuilder text{Span<char>(storage)};
    if (rate) {
        AppendRate(text, framesPerSecond_, shownPerSecond_);
    }

    if (rate && time) {
        (void)text.TryAppend("   ");
    }

    if (time) {
        AppendTime(text, framesPerSecond_);
    }

    // 오른쪽 아래에서는 톱니 단추의 왼쪽에 선다. 한 줄만 있으면 그 줄이 구석에 붙는다.
    const Vec2 anchor(right ? 1.0f : 0.0f, bottom ? 1.0f : 0.0f);
    const float aside = right && bottom ? Margin + GearSize + OsdGap : Margin;
    const float x = right ? -aside : aside;
    const float edge = Margin + 0.5f * OsdStep;
    const float second = (rate || time) && size ? OsdStep : 0.0f;
    osdRate_.SetAnchor(anchor, anchor.x);
    osdRate_.Write(text.View(), Vec2(x, bottom ? -edge - second : edge),
                   SkyCarrierHudLook{&SkyCarrierCaptionFace, 0.46f, White, 0.6f});
    osdSizes_.SetAnchor(anchor, anchor.x);
    osdSizes_.Write(size ? sizes : StringView(), Vec2(x, bottom ? -edge : edge + second),
                    SkyCarrierHudLook{&SkyCarrierCaptionFace, 0.36f, Quiet, 0.5f});
}

void SkyCarrierGraphicsMenu::WriteTabs() noexcept {
    const usize selected = static_cast<usize>(tab_);
    // 붙어 있는 요소라 실패하지 않는다.
    (void)panel_->SetSlot(*tabMark_, TabSlot(selected));
    for (usize tab = 0; tab < SkyCarrierGraphicsTabCount; ++tab) {
        tabs_[tab].Write(SkyCarrierGraphicsTabName(static_cast<SkyCarrierGraphicsTab>(tab)),
                         Vec2(TabSlot(tab).offset.x, TabY),
                         SkyCarrierHudLook{&SkyCarrierCaptionFace, 0.36f,
                                           tab == selected ? White : Quiet, 1.0f});
    }
}

void SkyCarrierGraphicsMenu::WriteRows() noexcept {
    const auto options = SkyCarrierGraphicsOptions();
    const float middle = 0.5f * (PreviousX + NextX);
    for (usize index = 0; index < MaxRows; ++index) {
        Row& row = rows_[index];
        const bool used = index < optionCount_;
        const auto shown = used ? ui::Visibility::Visible : ui::Visibility::Collapsed;
        row.body->SetVisibility(shown);
        row.previous->SetVisibility(shown);
        row.next->SetVisibility(shown);
        const float y = RowTop + RowStep * static_cast<float>(index);
        const SkyCarrierHudLook look{&SkyCarrierCaptionFace, 0.40f, Quiet, 0.5f};
        if (!used) {
            row.label.Write(StringView(), Vec2(), look);
            row.value.Write(StringView(), Vec2(), look);
            continue;
        }

        const usize option = options_[index];
        const SkyCarrierGraphicsOption& described = options[option];
        row.label.Write(described.label, Vec2(LabelX, y), look);
        const int32 selected = graphics_.Shown(option);
        const bool pending = graphics_.IsPending(option);
        SkyCarrierHudLook value = look;
        value.color = pending ? Waiting : White;
        if (selected != SkyCarrierGraphics::Custom) {
            const usize choice = static_cast<usize>(selected);
            if (graphics_.Blocked(option, choice) != nullptr) {
                value.color = Gold;
            }

            char letters[ValueLetters];
            FixedStringBuilder label{Span<char>(letters)};
            graphics_.WriteLabel(option, choice, label);
            row.value.Write(label.View(), Vec2(middle, y), value);
            continue;
        }

        // 창 크기는 표에 없어도 지금 값을 보인다.
        StringView first(described.choices[0].assignments);
        bool sized = false;
        StringView name;
        StringView setting;
        while (NextSkyCarrierAssignment(first, name, setting)) {
            sized |= !pending && name == StringView("window.size");
        }

        char storage[ValueLetters];
        FixedStringBuilder text{Span<char>(storage)};
        const IntVec2 output = screen_.OutputSize();
        (void)text.TryAppendFormat("{} x {}", output.x, output.y);
        const StringView unlisted(graphics_.IsAssigned(option) ? "Custom" : "Default");
        row.value.Write(sized ? text.View() : unlisted, Vec2(middle, y), value);
    }
}

void SkyCarrierGraphicsMenu::WriteHint() noexcept {
    const char* const idle = graphics_.HasPending() ? WaitingHint : DefaultHint;
    const char* hint = idle;
    LinearColor color = Quiet;
    for (usize index = 0; index < optionCount_; ++index) {
        const Row& row = rows_[index];
        const usize option = options_[index];
        const int32 selected = graphics_.Shown(option);
        const char* const reason = selected != SkyCarrierGraphics::Custom
                                       ? graphics_.Blocked(option, static_cast<usize>(selected))
                                       : nullptr;
        const bool hovered =
            row.body->IsHovered() || row.previous->IsHovered() || row.next->IsHovered();
        // 쓸 수 없는 값의 이유는 커서가 다른 줄에 없으면 늘 보인다.
        if (hovered || (reason != nullptr && hint == idle)) {
            hint = reason != nullptr ? reason : SkyCarrierGraphicsOptions()[option].hint;
            color = reason != nullptr ? Gold : Quiet;
        }
    }

    hint_.Write(hint, Vec2(LabelX, HintY),
                SkyCarrierHudLook{&SkyCarrierCaptionFace, 0.36f, color, 0.4f});
}

void SkyCarrierGraphicsMenu::WriteApply() noexcept {
    const bool waiting = graphics_.HasPending();
    if (waiting == applyWaits_) {
        return;
    }

    applyWaits_ = waiting;
    // 상수 모양이라 실패하지 않는다.
    (void)applyFill_->SetBrush(ui::Brush::RoundedBox(waiting ? ApplyFill : ButtonFill,
                                                     0.5f * FootHeight, LinearColor{}, 0.0f));
}

} // namespace sandbox
