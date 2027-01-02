#include "ToolBarContent.h"

#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <ToolElements/ToolBars/ToolBar.h>
#include <ToolElements/ToolBars/ToolBarButton.h>
#include <ToolElements/ToolBars/ToolBarSeparator.h>
#include <ToolElements/ToolBars/ToolBarSplitButton.h>
#include <UiCore/PaintList.h>
#include <UiCore/UiHostServices.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogToolBar{"ToolElements.ToolBar"};
// 스타일을 다시 지을 때 초점을 옮겨 줄 사용자다(ClippingRow 정리와 같은 사용자 0).
constexpr uint32 ToolBarFocusUser = 0;
// 위젯 이름의 색이다. 스타일이 전경색을 물려받게 두면 옆 단추 글자와 같은 색으로 쓴다(이름은 단추
// 밖에 있어 단추의 전경색을 받지 못한다).
ColorRef WidgetLabelColor(const ToolBarStyle& style) noexcept {
    const ColorRef inherited{ColorSource::Foreground};
    return style.label.color == inherited ? style.button.normalForeground : style.label.color;
}

// 넘침 버튼 접근 이름이다(Docs/Design/UiToolkit 32.4절).
constexpr TextLiteral OverflowAccessibleName = Loc("ToolElements.ToolBar.More", "More");

// 종류의 등록 이름과 기본 스타일이다(UE FToolBarBuilder "ToolBar"·FSlimHorizontalToolBarBuilder
// "SlimToolBar").
StringView KindStyleName(ToolBarKind kind) noexcept {
    return kind == ToolBarKind::Normal ? ToolBarStyleName : SlimToolBarStyleName;
}

const ToolBarStyle& KindDefaultStyle(ToolBarKind kind) noexcept {
    return kind == ToolBarKind::Normal ? DefaultToolBarStyle() : DefaultSlimToolBarStyle();
}

// 좌우만 남긴 여백이다(UE EMultiBlockLocation::ToHorizontalMargin — 버튼 칸).
Vec4 HorizontalOnly(Vec4 padding) noexcept {
    return {padding.x, 0.0f, padding.z, 0.0f};
}

// 블록 실행 delegate다(넘침 메뉴 항목 — 블록을 공유 소유해 메뉴가 툴바보다 오래 살아도 안전하다).
Delegate<void()> BlockExecute(const SharedPtr<ToolBarBlock>& block) noexcept {
    return Delegate<void()>::CreateLambda([block]() noexcept {
        if (block->kind == ToolBarBlockKind::Toggle && block->onToggled.IsBound()) {
            const bool checked = block->isChecked.IsBound() && block->isChecked.Execute();
            block->onToggled.Execute(!checked);
            return;
        }

        block->execute.ExecuteIfBound();
    });
}

} // namespace

ToolBar::ToolBar(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), styleName_(allocator),
      blocks_(allocator), cells_(allocator), styleNames_(allocator) {
}

Result<void> ToolBar::Initialize(InitArgs&& args) noexcept {
    if (row_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args.blocks || !shaper_ ||
        (args.noIndent && !args.noIndent->IsEmpty() &&
         args.noIndent->Size() != args.blocks->Size()) ||
        (args.styleNames && !args.styleNames->IsEmpty() &&
         args.styleNames->Size() != args.blocks->Size())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto named = styleName_.TryAssign(args.styleName); !named) {
        return named;
    }

    kind_ = args.kind;
    explicitStyle_ = static_cast<bool>(args.style);
    style_ = args.style ? *args.style : KindDefaultStyle(args.kind);
    labelVisibility_ = args.labelVisibility;
    commands_ = Move(args.commands);
    auto row = SharedPtr<ClippingRow>::TryMake(allocator_, allocator_);
    if (!row) {
        return Result<void>::Failure(row.Error());
    }

    row_ = row.Value();
    row_->SetOnClippedCleanup(
        Delegate<void(usize)>::CreateLambda([this](usize index) noexcept { CloseClipped(index); }));
    for (usize i = 0; i < args.blocks->Size(); ++i) {
        const SharedPtr<ToolBarBlock>& block = (*args.blocks)[i];
        BlockCell cell{.noIndent =
                           args.noIndent && !args.noIndent->IsEmpty() && (*args.noIndent)[i]};
        const bool joinsNext = i + 1 < args.blocks->Size() && (*args.blocks)[i + 1]->settings;
        auto element = MakeBlockElement(block, joinsNext, cell);
        if (!element) {
            return Result<void>::Failure(element.Error());
        }

        auto added = row_->TryAddItem(element.Value());
        if (added) {
            added = row_->SetItemRule(i, block->resize);
        }

        if (added) {
            added = blocks_.TryPushBack(block);
        }

        if (added) {
            added = cells_.TryPushBack(Move(cell));
        }

        // 칸 스타일 이름은 활성 스타일 집합을 볼 수 있을 때(ApplyStyles) 찾는다 — 그 전에는 툴바
        // 스타일로 짓는다.
        if (added) {
            String name(allocator_);
            if (args.styleNames && !args.styleNames->IsEmpty()) {
                name = Move((*args.styleNames)[i]);
            }

            added = styleNames_.TryPushBack(Move(name));
        }

        if (!added) {
            return added;
        }
    }

    args.blocks->Clear();
    if (args.styleNames) {
        args.styleNames->Clear();
    }

    auto overflow = MakeOverflowButton();
    if (!overflow) {
        return overflow;
    }

    return Element::TryAddChild(row_);
}

Result<SharedPtr<Element>> ToolBar::MakeBlockElement(const SharedPtr<ToolBarBlock>& block,
                                                     bool joinsNext, BlockCell& cell) noexcept {
    using ElementResult = Result<SharedPtr<Element>>;
    const ToolBarStyle& style = CellStyle(cell);
    const bool showLabel = ResolveToolBarLabelVisibility(
        block->labelVisibility ? block->labelVisibility : labelVisibility_, style, block->label);
    switch (block->kind) {
    case ToolBarBlockKind::Button:
    case ToolBarBlockKind::Toggle: {
        auto button = SharedPtr<ToolBarButton>::TryMake(allocator_, allocator_, shaper_);
        if (!button) {
            return ElementResult::Failure(button.Error());
        }

        auto made = button.Value()->Initialize({.block = block,
                                                .kind = kind_,
                                                .style = &style,
                                                .showLabel = showLabel,
                                                .commands = commands_});
        if (made) {
            // 선택지 콤보가 뒤에 붙으면 오른쪽 여백을 버린다(둘이 맞닿는다).
            Vec4 padding = HorizontalOnly(style.buttonPadding);
            padding.z = joinsNext ? 0.0f : padding.z;
            made = button.Value()->SetSlotPlacement({.padding = padding});
        }

        return made ? ElementResult::Success(button.Value()) : ElementResult::Failure(made.Error());
    }
    case ToolBarBlockKind::ComboButton: {
        if (block->split) {
            auto pair = SharedPtr<ToolBarSplitButton>::TryMake(allocator_, allocator_, shaper_);
            if (!pair) {
                return ElementResult::Failure(pair.Error());
            }

            auto made = pair.Value()->Initialize({.block = block,
                                                  .kind = kind_,
                                                  .style = &style,
                                                  .showLabel = showLabel,
                                                  .commands = commands_});
            if (made) {
                made = pair.Value()->SetSlotPlacement({.padding = style.comboButtonPadding});
            }

            return made ? ElementResult::Success(pair.Value())
                        : ElementResult::Failure(made.Error());
        }

        auto combo = SharedPtr<ToolBarComboButton>::TryMake(allocator_, allocator_, shaper_);
        if (!combo) {
            return ElementResult::Failure(combo.Error());
        }

        auto made = combo.Value()->Initialize(
            {.block = block,
             .kind = kind_,
             .style = &style,
             .comboStyle = block->settings ? &style.settingsComboButton : nullptr,
             .showLabel = showLabel && !block->settings,
             .hasDownArrow = block->downArrow,
             .focusable = kind_ == ToolBarKind::Normal});
        if (made) {
            made = combo.Value()->SetSlotPlacement(
                {.padding = block->settings ? style.settingsComboButtonPadding
                                            : style.comboButtonPadding});
        }

        return made ? ElementResult::Success(combo.Value()) : ElementResult::Failure(made.Error());
    }
    case ToolBarBlockKind::Separator: {
        auto separator = SharedPtr<ToolBarSeparator>::TryMake(allocator_, allocator_);
        if (!separator) {
            return ElementResult::Failure(separator.Error());
        }

        auto made = separator.Value()->SetStyle(style_);
        return made ? ElementResult::Success(separator.Value())
                    : ElementResult::Failure(made.Error());
    }
    case ToolBarBlockKind::Spacer:
    case ToolBarBlockKind::Stretch: {
        // 폭만 있는 칸이다.
        auto space = SharedPtr<Frame>::TryMake(allocator_, allocator_);
        if (!space) {
            return ElementResult::Failure(space.Error());
        }

        auto made = space.Value()->SetStyleBrush(StyleBrush::None());
        if (!made) {
            return ElementResult::Failure(made.Error());
        }

        space.Value()->SetDesiredSize(
            {block->kind == ToolBarBlockKind::Spacer ? style.raisedChildrenRightPadding : 0.0f,
             0.0f});
        space.Value()->SetVisibility(Visibility::HitTestInvisible);
        if (block->isVisible.IsBound()) {
            made = space.Value()->BindVisibility(
                Delegate<Visibility()>::CreateLambda([block]() noexcept {
                    return block->isVisible.Execute() ? Visibility::HitTestInvisible
                                                      : Visibility::Collapsed;
                }));
        }

        return made ? ElementResult::Success(space.Value()) : ElementResult::Failure(made.Error());
    }
    case ToolBarBlockKind::Widget: {
        if (!block->widget || !block->widget->IsBound()) {
            return ElementResult::Failure(ErrorCode::InvalidArgument);
        }

        auto widget = block->widget->Execute(allocator_);
        if (!widget || !widget.Value()) {
            return ElementResult::Failure(widget ? ErrorCode::InvalidArgument : widget.Error());
        }

        // 라벨이 있으면 위젯 왼쪽에 툴바 글자 스타일로 두고, 위젯과는 widgetLabelPadding만큼 띄운다
        // (UE SWidgetBlock 214–222행 — 32.2절).
        SharedPtr<Element> element = widget.Value();
        if (!block->label.IsEmpty()) {
            auto label = MakePlainLabel(allocator_, shaper_, block->label, style.label.font.size);
            auto padded = SharedPtr<Frame>::TryMake(allocator_, allocator_);
            auto row = SharedPtr<HorizontalStack>::TryMake(allocator_, allocator_);
            if (!label || !padded || !row) {
                return ElementResult::Failure(ErrorCode::OutOfMemory);
            }

            label.Value()->SetColor(WidgetLabelColor(style));
            label.Value()->SetVisibility(Visibility::HitTestInvisible);
            // 여백용 Frame은 바탕을 그리지 않는다(Frame 기본 brush는 흰 상자다).
            auto built = padded.Value()->SetStyleBrush(StyleBrush::None());
            if (built) {
                built = padded.Value()->SetPadding(style.widgetLabelPadding);
            }

            if (built) {
                built = padded.Value()->TryAddChild(label.Value());
            }

            StackPanel::SlotArgs slots[2] = {
                {.align = StackAlignment::Center, .content = padded.Value()},
                {.align = StackAlignment::Center, .content = widget.Value()}};
            if (built) {
                built =
                    row.Value()->Construct({.slots = Span<const StackPanel::SlotArgs>(slots, 2)});
            }

            if (!built) {
                return ElementResult::Failure(built.Error());
            }

            cell.labelFrame = padded.Value();
            cell.label = label.Value();
            element = row.Value();
        }

        // 위젯 칸 여백이다(UE SWidgetBlock 106행 — bNoIndent면 BlockPadding, 아니면 Indented).
        auto made = element->SetSlotPlacement(
            {.padding = cell.noIndent ? style.blockPadding : style.indentedBlockPadding});
        return made ? ElementResult::Success(element) : ElementResult::Failure(made.Error());
    }
    }

    return ElementResult::Failure(ErrorCode::InvalidArgument);
}

Result<void> ToolBar::MakeOverflowButton() noexcept {
    auto block = SharedPtr<ToolBarBlock>::TryMake(allocator_);
    auto combo = SharedPtr<ToolBarComboButton>::TryMake(allocator_, allocator_, shaper_);
    if (!block || !combo) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    ToolBarBlock& data = *block.Value();
    data.kind = ToolBarBlockKind::ComboButton;
    data.icon = style_.wrapButton.expandBrush.vectorImage;
    data.toolTip = ToolBarWrapButtonToolTip;

    auto fill = SharedPtr<MenuFill>::TryMake(
        allocator_, MenuFill::CreateLambda(
                        [this](MenuBuilder& menu) noexcept { return FillOverflowMenu(menu); }));
    if (!fill) {
        return Result<void>::Failure(fill.Error());
    }

    data.fill = fill.Value();
    // wrap 콤보가 없으면 콤보 스타일에 툴바 버튼 스타일(바탕 없음·선택 색)을 덮는다(UE
    // SClippingHorizontalBox 486–493행).
    ComboButtonStyle comboStyle = style_.comboButton;
    if (style_.wrapButton.comboButton) {
        comboStyle = *style_.wrapButton.comboButton;
    } else {
        comboStyle.button = style_.button;
    }

    auto made = combo.Value()->Initialize({.block = block.Value(),
                                           .kind = kind_,
                                           .style = &style_,
                                           .comboStyle = &comboStyle,
                                           .showLabel = false,
                                           .hasDownArrow = style_.wrapButton.hasDownArrow,
                                           .focusable = true,
                                           .iconSize = style_.wrapButton.expandBrush.imageSize.x,
                                           .accessibleName = OverflowAccessibleName});
    if (!made) {
        return made;
    }

    SharedPtr<Element> slot = combo.Value();
    // 넘침 버튼 앞 구분선이다(UE SClippingHorizontalBox 515–548행 — wrap 값, 없으면 툴바 값).
    const ToolBarWrapButtonStyle& wrap = style_.wrapButton;
    if (wrap.includeSeparator) {
        auto separator = SharedPtr<ToolBarSeparator>::TryMake(allocator_, allocator_);
        auto group = SharedPtr<HorizontalStack>::TryMake(allocator_, allocator_);
        if (!separator || !group) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        auto look = separator.Value()->SetLook(
            wrap.separatorBrush ? *wrap.separatorBrush : style_.separator,
            wrap.separatorThickness ? *wrap.separatorThickness : style_.separatorThickness,
            wrap.separatorPadding ? *wrap.separatorPadding : style_.separatorPadding);
        StackPanel::SlotArgs slots[2] = {{.content = separator.Value()},
                                         {.align = StackAlignment::Fill, .content = combo.Value()}};
        if (look) {
            look = group.Value()->Construct({.slots = Span<const StackPanel::SlotArgs>(slots, 2)});
        }

        if (!look) {
            return look;
        }

        slot = group.Value();
    }

    auto set = row_->SetOverflowButton(slot, wrap.padding, combo.Value());
    if (!set) {
        return set;
    }

    overflow_ = combo.Value();
    overflowSlot_ = Move(slot);
    return set;
}

void ToolBar::RestyleBlocks() noexcept {
    // 열린 메뉴(콤보·넘침)를 먼저 닫는다 — 닫기가 초점을 앵커로 돌리므로 그 뒤에 초점을 읽어 같은
    // 자리의 새 요소로 옮긴다.
    for (usize i = 0; i < blocks_.Size(); ++i) {
        CloseClipped(i);
    }

    CloseClipped(IndexNone);
    Application* app = Application::Find(*this);
    const SharedPtr<Element> focus = app ? app->GetFocus(ToolBarFocusUser) : SharedPtr<Element>{};
    const FocusCause cause = app ? app->GetFocusCause(ToolBarFocusUser) : FocusCause{};
    const auto keepFocus = [&](bool focused, Element& target) noexcept {
        if (focused && app) {
            (void)app->SetFocus(ToolBarFocusUser, target, cause);
        }
    };

    // 블록마다 온전하다 — 다시 짓지 못한 블록은 옛 요소로 남기고 다음 블록으로 간다.
    for (usize i = 0; i < blocks_.Size(); ++i) {
        if (blocks_[i]->kind == ToolBarBlockKind::Widget) {
            if (auto restyled = RestyleWidgetCell(i); !restyled) {
                Log::Warning(LogToolBar,
                             "Toolbar widget block {Index} could not take the new style: {Error}",
                             i, ErrorCodeName(restyled.Error()));
            }

            continue;
        }

        Element* old = BlockElement(i);
        const bool focused = focus && old && focus->IsWithin(*old);
        BlockCell cell{.noIndent = cells_[i].noIndent, .style = cells_[i].style};
        const bool joinsNext = i + 1 < blocks_.Size() && blocks_[i + 1]->settings;
        auto element = MakeBlockElement(blocks_[i], joinsNext, cell);
        auto replaced = element ? row_->ReplaceItem(i, element.Value())
                                : Result<void>::Failure(element.Error());
        if (!replaced) {
            Log::Warning(LogToolBar,
                         "Toolbar block {Index} could not be rebuilt with the new style and keeps "
                         "its old look: {Error}",
                         i, ErrorCodeName(replaced.Error()));
            continue;
        }

        keepFocus(focused, *element.Value());
    }

    const bool overflowFocused = focus && overflowSlot_ && focus->IsWithin(*overflowSlot_);
    if (auto made = MakeOverflowButton(); !made) {
        Log::Warning(LogToolBar,
                     "The toolbar overflow button could not be rebuilt with the new style and "
                     "keeps its old look: {Error}",
                     ErrorCodeName(made.Error()));
    } else if (overflow_) {
        keepFocus(overflowFocused, *overflow_);
    }
}

Result<void> ToolBar::RestyleWidgetCell(usize index) noexcept {
    Element* element = BlockElement(index);
    if (!element || index >= cells_.Size()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const BlockCell& cell = cells_[index];
    auto done = element->SetSlotPlacement({.padding = cell.noIndent
                                                          ? CellStyle(cell).blockPadding
                                                          : CellStyle(cell).indentedBlockPadding});
    if (!done || !cell.label || !cell.labelFrame) {
        return done;
    }

    cell.label->SetColor(WidgetLabelColor(CellStyle(cell)));
    done = cell.labelFrame->SetPadding(CellStyle(cell).widgetLabelPadding);
    if (done) {
        done = BindPlainLabel(*cell.label, shaper_, BlankIfEmpty(blocks_[index]->label),
                              CellStyle(cell).label.font.size);
    }

    return done;
}

void ToolBar::ApplyStyles(const UiHostServices& host) noexcept {
    Element::ApplyStyles(host);
    // 배치 중에는 블록·메뉴·초점을 바꾸지 않는다 — 메뉴를 닫거나 블록을 떼면 지금 자식을 순회 중인
    // 조상(팝업 층을 든 Overlay)의 자식 배열이 바뀐다. 값만 적고 다음 프레임 시작에 다시 짓는다.
    if (row_ && FindStyles(host)) {
        ScheduleRestyle();
    }
}

bool ToolBar::FindStyles(const UiHostServices& host) noexcept {
    bool changed = false;
    if (!explicitStyle_) {
        // 이름을 정한 툴바는 그 항목을, 없으면(Warning) 종류 항목을 따른다.
        const ToolBarStyle* named =
            styleName_.IsEmpty() ? nullptr : host.FindStyle<ToolBarStyle>(styleName_.View());
        const bool missing = !styleName_.IsEmpty() && named == nullptr;
        if (missing && !reportedMissingStyle_) {
            Log::Warning(LogToolBar,
                         "The toolbar names the style '{Name}', which the active style set does "
                         "not have; the default toolbar style is used",
                         styleName_.View());
        }

        reportedMissingStyle_ = missing;
        const ToolBarStyle& next =
            named != nullptr
                ? *named
                : FindStyle<ToolBarStyle>(KindStyleName(kind_), KindDefaultStyle(kind_));
        const bool scheduled = pendingStyle_ && restyle_;
        if (!(scheduled ? next == *pendingStyle_ : next == style_)) {
            pendingStyle_ = next;
            changed = true;
        }
    }

    // 칸 스타일은 명시 스타일 툴바도 이름으로 다시 찾는다(테마·밀도 바뀜 — 44.4.1 1).
    for (usize i = 0; i < cells_.Size() && i < styleNames_.Size(); ++i) {
        if (styleNames_[i].IsEmpty()) {
            continue;
        }

        BlockCell& cell = cells_[i];
        const ToolBarStyle* found = host.FindStyle<ToolBarStyle>(styleNames_[i].View());
        if (!found && !cell.reportedMissing) {
            Log::Warning(LogToolBar,
                         "Toolbar block {Index} names the style '{Name}', which the active style "
                         "set does not have; the toolbar style is used",
                         i, styleNames_[i].View());
        }

        cell.reportedMissing = found == nullptr;
        // 예약이 실제로 걸렸을 때만 대기 값과 비교한다(툴바 스타일과 같다 — 다시 붙음·예약 실패
        // 뒤에는 대기 값이 적용되지 않았다).
        const bool scheduled = cell.pendingCellStyle && restyle_;
        const Optional<ToolBarStyle>& current = scheduled ? cell.pendingStyle : cell.style;
        const bool same = found ? (current && *current == *found) : !current;
        if (same) {
            continue;
        }

        cell.pendingStyle = found ? Optional<ToolBarStyle>(*found) : Optional<ToolBarStyle>();
        cell.pendingCellStyle = true;
        changed = true;
    }

    return changed;
}

const ToolBarStyle& ToolBar::CellStyle(const BlockCell& cell) const noexcept {
    return cell.style ? *cell.style : style_;
}

void ToolBar::ScheduleRestyle() noexcept {
    if (restyle_) {
        return;
    }

    Application* app = Application::Find(*this);
    const SharedPtr<Element> self = !app       ? SharedPtr<Element>{}
                                    : Parent() ? Parent()->FindChild(this)
                                               : app->GetRoot();
    if (!app || self.Get() != this) {
        Log::Warning(LogToolBar, "The toolbar style change could not be scheduled because the "
                                 "toolbar is not in an application tree");
        return;
    }

    auto timer = app->StartFrameTimer(
        self, Delegate<void(double)>::CreateLambda([this](double) noexcept { RunRestyle(); }));
    if (!timer) {
        Log::Warning(LogToolBar, "The toolbar style change could not be scheduled: {Error}",
                     ErrorCodeName(timer.Error()));
        return;
    }

    restyle_ = Move(timer.Value());
}

void ToolBar::OnUiHostServicesChanged() noexcept {
    restyle_.Reset();
    pendingStyle_.Reset();
    // 칸 대기도 버린다 — 새 스타일 집합에서 다시 찾는다. 없는 이름은 새 집합에서 다시 알린다.
    for (BlockCell& cell : cells_) {
        cell.pendingCellStyle = false;
        cell.pendingStyle.Reset();
        cell.reportedMissing = false;
    }

    Element::OnUiHostServicesChanged();
    // 처음 붙은 툴바는 열린 메뉴도 초점도 없어 바로 다시 지을 수 있다. 미루면 셸이 툴바를 다시 지을
    // 때마다 기본 모양이 한 프레임 보인다.
    const UiHostServices* const host = FindUiHostServices();
    if (row_ && host != nullptr && !foundStyles_) {
        foundStyles_ = true;
        if (FindStyles(*host)) {
            RunRestyle();
        }
    }
}

void ToolBar::RunRestyle() noexcept {
    restyle_.Reset();
    bool changed = false;
    if (pendingStyle_) {
        ToolBarStyle next = *pendingStyle_;
        pendingStyle_.Reset();
        if (!(next == style_)) {
            style_ = next;
            changed = true;
        }
    }

    for (BlockCell& cell : cells_) {
        if (!cell.pendingCellStyle) {
            continue;
        }

        cell.pendingCellStyle = false;
        const bool same =
            cell.pendingStyle ? (cell.style && *cell.style == *cell.pendingStyle) : !cell.style;
        if (!same) {
            cell.style = cell.pendingStyle;
            changed = true;
        }

        cell.pendingStyle.Reset();
    }

    if (!changed) {
        return;
    }

    RestyleBlocks();
    InvalidateLayout();
    InvalidatePaint();
}

void ToolBar::CloseClipped(usize index) noexcept {
    if (index == IndexNone) {
        if (overflow_ && overflow_->IsOpen()) {
            overflow_->Close();
        }

        return;
    }

    Element* const element = BlockElement(index);
    auto* const pair = ElementCast<ToolBarSplitButton>(element);
    if (auto* combo = pair ? pair->Combo() : ElementCast<ToolBarComboButton>(element);
        combo && combo->IsOpen()) {
        combo->Close();
    }
}

ToolBarKind ToolBar::Kind() const noexcept {
    return kind_;
}

const ToolBarStyle& ToolBar::Style() const noexcept {
    return style_;
}

usize ToolBar::BlockCount() const noexcept {
    return blocks_.Size();
}

const ToolBarBlock* ToolBar::BlockAt(usize index) const noexcept {
    return index < blocks_.Size() ? blocks_[index].Get() : nullptr;
}

Element* ToolBar::BlockElement(usize index) const noexcept {
    return row_ ? row_->ItemAt(index) : nullptr;
}

StringView ToolBar::BlockStyleName(usize index) const noexcept {
    return index < styleNames_.Size() ? styleNames_[index].View() : StringView{};
}

const ToolBarStyle& ToolBar::BlockStyle(usize index) const noexcept {
    return index < cells_.Size() ? CellStyle(cells_[index]) : style_;
}

bool ToolBar::IsBlockClipped(usize index) const noexcept {
    return row_ && row_->IsClipped(index);
}

bool ToolBar::IsOverflowing() const noexcept {
    return row_ && row_->IsOverflowing();
}

ToolBarComboButton* ToolBar::OverflowButton() const noexcept {
    return overflow_.Get();
}

Result<void> ToolBar::FillOverflowMenu(MenuBuilder& menu) const noexcept {
    for (usize i = 0; i < blocks_.Size(); ++i) {
        const SharedPtr<ToolBarBlock>& block = blocks_[i];
        if (!IsBlockClipped(i) || !block->resize.appearsInOverflow) {
            continue;
        }

        // 보이기 묶음으로 숨은 블록은 넘침 메뉴에도 넣지 않는다.
        if (block->isVisible.IsBound() && !block->isVisible.Execute()) {
            continue;
        }

        switch (block->kind) {
        case ToolBarBlockKind::Separator:
            menu.AddSeparator();
            break;
        case ToolBarBlockKind::Spacer:
        case ToolBarBlockKind::Stretch:
            break;
        case ToolBarBlockKind::ComboButton:
            // 이름 없는 콤보도 빈 글자 행으로 넣는다(무효 Text는 메뉴 레이블을 묶지 못한다).
            menu.AddSubMenu(
                BlankIfEmpty(block->OverflowLabel()),
                MenuFill::CreateLambda([fill = block->fill](MenuBuilder& sub) noexcept {
                    return fill && fill->IsBound() ? fill->Execute(sub) : Result<void>::Success();
                }),
                MenuAction{.execute = block->split ? BlockExecute(block) : Delegate<void()>(),
                           .canExecute =
                               block->canExecute.IsBound()
                                   ? Delegate<bool()>::CreateLambda([shared = block]() noexcept {
                                         return shared->canExecute.Execute();
                                     })
                                   : Delegate<bool()>(),
                           .isChecked = Delegate<bool()>::CreateLambda([shared = block]() noexcept {
                               return shared->isChecked.IsBound() && shared->isChecked.Execute();
                           }),
                           .check = block->check,
                           .icon = block->ShownIcon(),
                           .toolTip = block->toolTip.Clone(),
                           .overlayIcon = block->overlayIcon,
                           .overlayColor = block->overlayColor});
            break;
        case ToolBarBlockKind::Widget: {
            auto widget = block->widget && block->widget->IsBound()
                              ? block->widget->Execute(allocator_)
                              : Result<SharedPtr<Element>>::Failure(ErrorCode::InvalidArgument);
            if (!widget) {
                return Result<void>::Failure(widget.Error());
            }

            // 메뉴에서는 라벨 없이 넣는다(UE SWidgetBlock — 빈 라벨, 들여쓰기 없음).
            menu.AddWidget(Text(), widget.Value());
            break;
        }
        case ToolBarBlockKind::Button:
        case ToolBarBlockKind::Toggle: {
            if (block->command && commands_) {
                menu.AddCommand(*block->command, *commands_, block->check, block->ShownIcon());
                break;
            }

            if (block->label.IsEmpty()) {
                // UE FToolBarButtonBlock::CreateMenuEntry(97–126행)도 라벨 없는 동작은 뺀다.
                Log::Warning(
                    LogToolBar,
                    "Toolbar block {Index} has no label and is left out of the overflow menu", i);
                break;
            }

            SharedPtr<ToolBarBlock> shared = block;
            const ToolBarOverlay overlay = block->ShownOverlay();
            MenuAction action{
                .execute = BlockExecute(shared),
                .canExecute = Delegate<bool()>::CreateLambda([shared]() noexcept {
                    return !shared->canExecute.IsBound() || shared->canExecute.Execute();
                }),
                .isChecked = Delegate<bool()>::CreateLambda([shared]() noexcept {
                    return shared->isChecked.IsBound() && shared->isChecked.Execute();
                }),
                .check =
                    block->kind == ToolBarBlockKind::Toggle ? MenuCheckKind::Check : block->check,
                .icon = block->icon,
                .toolTip = block->toolTip.Clone(),
                .describe = Delegate<Text()>::CreateLambda([shared]() noexcept {
                    return shared->describe.IsBound() ? shared->describe.Execute() : Text();
                }),
                .overlayIcon = overlay.icon,
                .overlayColor = overlay.color};
            // 메뉴는 열 때마다 지으므로 지금 글이면 된다.
            menu.AddEntry(block->ShownLabel(), Move(action));
            break;
        }
        }
    }

    return Result<void>::Success();
}

usize ToolBar::NextFocusableBlock(usize from, int32 step) const noexcept {
    const usize count = blocks_.Size();
    usize index = from;
    for (usize tried = 0; tried + 1 < count; ++tried) {
        if (step > 0) {
            if (index + 1 >= count) {
                return IndexNone;
            }

            ++index;
        } else {
            if (index == 0) {
                return IndexNone;
            }

            --index;
        }

        Element* element = BlockElement(index);
        if (!element || IsBlockClipped(index) || !element->SupportsKeyboardFocus() ||
            !element->IsEnabled() || element->GetVisibility() == Visibility::Collapsed ||
            element->GetVisibility() == Visibility::Hidden) {
            continue;
        }

        return index;
    }

    return IndexNone;
}

bool ToolBar::OnPreviewKeyChord(uint32 user, const input::InputEvent& event,
                                KeyChord chord) noexcept {
    const bool up = event.key == input::Key::Up;
    const bool down = event.key == input::Key::Down;
    Application* app = Application::Find(*this);
    if (event.type != input::InputEventType::KeyDown || (!up && !down) || !app) {
        return Element::OnPreviewKeyChord(user, event, chord);
    }

    // ↑·↓는 이전·다음 블록이다(UE SMultiBoxWidget::OnKeyDown, MultiBox.cpp 1887–1900행). 초점이
    // 버튼· 콤보 블록 자신에 있을 때만 받는다 — 위젯 칸 안(검색 제안·숫자 칸)은 그 위젯이 받는다.
    // 끝 블록이면 받지 않아 일반 방향 이동이 툴바 밖으로 옮긴다(UE ToNextFocusedPath).
    const auto focus = app->GetFocus(user);
    for (usize i = 0; focus && i < blocks_.Size(); ++i) {
        Element* element = BlockElement(i);
        const ToolBarBlockKind kind = blocks_[i]->kind;
        if (!element || focus.Get() != element ||
            (kind != ToolBarBlockKind::Button && kind != ToolBarBlockKind::Toggle &&
             kind != ToolBarBlockKind::ComboButton)) {
            continue;
        }

        const usize next = NextFocusableBlock(i, up ? -1 : 1);
        if (next == IndexNone) {
            break;
        }

        (void)app->SetFocus(user, *BlockElement(next), FocusCause::Navigation);
        return true;
    }

    return Element::OnPreviewKeyChord(user, event, chord);
}

AccessibleRole ToolBar::GetAccessibleRole() const noexcept {
    return AccessibleRole::Toolbar;
}

Vec2 ToolBar::ComputeDesiredSize(float) const noexcept {
    const Vec2 inner = row_ ? row_->GetDesiredSize() : Vec2{};
    // 칸이 없는 툴바는 바탕 여백도 두지 않는다(상태 표시줄의 빈 구획이 접힌다 — 44.4.3 1).
    if (inner.x <= 0.0f) {
        return {};
    }

    return {inner.x + style_.backgroundPadding.x + style_.backgroundPadding.z,
            inner.y + style_.backgroundPadding.y + style_.backgroundPadding.w};
}

Result<void> ToolBar::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!row_) {
        return Result<void>::Success();
    }

    // 예약하지 못한 스타일 바뀜은 배치 뒤에 다시 예약한다(ClippingRow 정리와 같은 자리).
    if (pendingStyle_ && !restyle_) {
        ScheduleRestyle();
    }

    const Vec4 padding = style_.backgroundPadding;
    const Vec2 inner{math::Max(0.0f, geometry.size.x - padding.x - padding.z),
                     math::Max(0.0f, geometry.size.y - padding.y - padding.w)};
    return row_->ArrangeIfNeeded(
        GetGeometry().MakeChild(inner, {1, 0, 0, 1, padding.x, padding.y}, {}, {}));
}

Result<void> ToolBar::OnPaint(PaintList& list, int32 layer) const noexcept {
    if (style_.background.mode == BrushMode::None) {
        return Result<void>::Success();
    }

    return list.TryAddBrush(GetGeometry(),
                            style_.background.Resolve(list.Theme(), list.ColorContext()),
                            LinearColor{1, 1, 1, 1}, layer);
}

} // namespace rocks::ui
