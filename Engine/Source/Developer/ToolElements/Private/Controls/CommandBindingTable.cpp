#include <Core/Diagnostics/Log.h>
#include <ToolElements/Controls/CommandBindingTable.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Popups/ToolTip.h>
#include <UiFramework/Scrolling/ScrollView.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogBindingTable{"ToolElements.CommandBindingTable"};
constexpr StringView TokenKeybind = "keybind:";
constexpr StringView TokenContext = "context:";
constexpr StringView TokenUnbound = "unbound";
constexpr StringView OkLabel = "OK";
constexpr StringView CancelLabel = "Cancel";
// 행·머리 여백이다(디테일 행 높이에 맞춘 견본 값).
constexpr Vec4 BindingRowPadding{4.0f, 1.0f, 4.0f, 1.0f};
constexpr Vec4 BindingHeaderPadding{4.0f, 4.0f, 4.0f, 2.0f};
constexpr float BindingBundleIndent = 12.0f;
constexpr float BindingTopGap = 4.0f;
constexpr Vec2 BindingArrowSize{16.0f, 16.0f};
constexpr Vec4 BindingConfirmPadding{8.0f, 6.0f, 8.0f, 6.0f};
constexpr float BindingConfirmGap = 6.0f;

// 앞뒤 따옴표를 떼고 정확 일치 여부를 돌려준다.
StringView Unquote(StringView value, bool& exact) noexcept {
    exact = value.ByteCount() >= 2 && value.Data()[0] == '"' &&
            value.Data()[value.ByteCount() - 1] == '"';
    return exact ? StringView(value.Data() + 1, value.ByteCount() - 2) : value;
}

bool EqualsIgnoreCase(StringView a, StringView b) noexcept {
    return a.ByteCount() == b.ByteCount() && a.StartsWith(b);
}

// 공백으로 낱말을 나눈다(따옴표 안 공백은 낱말 안 — keybind:"Ctrl+Shift S" 같은 입력).
template <typename Visit>
bool ForEachToken(StringView query, Visit&& visit) noexcept {
    usize at = 0;
    while (at < query.ByteCount()) {
        while (at < query.ByteCount() && query.Data()[at] == ' ') {
            ++at;
        }

        const usize start = at;
        bool quoted = false;
        while (at < query.ByteCount() && (quoted || query.Data()[at] != ' ')) {
            if (query.Data()[at] == '"') {
                quoted = !quoted;
            }

            ++at;
        }

        if (at > start && !visit(StringView(query.Data() + start, at - start))) {
            return false;
        }
    }

    return true;
}

Result<SharedPtr<Element>> MakeTextButton(Allocator& allocator, TextShaper& shaper, StringView text,
                                          float fontSize, const ButtonStyle& style,
                                          Delegate<void()>&& onClicked) noexcept {
    auto label = MakePlainLabel(allocator, shaper, text, fontSize);
    auto button = SharedPtr<Button>::TryMake(allocator, allocator);
    if (!label || !button) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::OutOfMemory);
    }

    label.Value()->SetVisibility(Visibility::HitTestInvisible);
    auto built = button.Value()->Construct({.content = label.Value(),
                                            .style = style,
                                            .horizontalAlignment = StackAlignment::Center,
                                            .verticalAlignment = StackAlignment::Center,
                                            .onClicked = Move(onClicked)});
    if (!built) {
        return Result<SharedPtr<Element>>::Failure(built.Error());
    }

    return Result<SharedPtr<Element>>::Success(button.Value());
}

} // namespace

CommandBindingTable::CommandBindingTable(Allocator& allocator, SharedPtr<TextShaper> shaper,
                                         Platform platform) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), platform_(platform),
      commands_(allocator), rows_(allocator), collapsed_(allocator), query_(allocator) {
}

CommandBindingTable::~CommandBindingTable() noexcept {
    if (bindings_ && changedHandle_ != 0) {
        bindings_->RemoveOnChanged(changedHandle_);
    }
}

Result<void> CommandBindingTable::Initialize(float fontSize, BindingManager& bindings,
                                             Span<const CommandSet* const> sets,
                                             float nameMinWidth) noexcept {
    if (column_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_ || sets.IsEmpty() || !math::IsFinite(fontSize) || fontSize <= 0 ||
        !math::IsFinite(nameMinWidth) || nameMinWidth < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    fontSize_ = fontSize;
    nameMinWidth_ = nameMinWidth;
    bindings_ = &bindings;
    // 범주 → 묶음 → 이름 순서로 둔다(UE 77–126·288행). 같으면 등록 순서다(안정 삽입).
    for (const CommandSet* set : sets) {
        if (!set) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (const CommandInfo& info : set->Commands()) {
            usize at = commands_.Size();
            while (at > 0) {
                const CommandInfo& before = *commands_[at - 1].info;
                const int category =
                    StringView::CompareBytes(before.category.View(), info.category.View());
                const int bundle =
                    StringView::CompareBytes(before.bundle.View(), info.bundle.View());
                const int label = StringView::CompareBytes(before.label.View(), info.label.View());
                const bool after = category < 0 || (category == 0 && bundle < 0) ||
                                   (category == 0 && bundle == 0 && label <= 0);
                if (after) {
                    break;
                }

                --at;
            }

            auto inserted = commands_.TryInsert({set, &info}, at);
            if (!inserted) {
                return inserted;
            }
        }
    }

    auto search = SharedPtr<SearchBox>::TryMake(allocator_, allocator_, shaper_, platform_);
    auto resetAll = SharedPtr<MenuAnchor>::TryMake(allocator_, allocator_);
    auto resetLabel = MakePlainLabel(allocator_, *shaper_, BindingResetAllLabel, fontSize);
    auto top = SharedPtr<HorizontalStack>::TryMake(allocator_, allocator_);
    auto list = SharedPtr<VerticalStack>::TryMake(allocator_, allocator_);
    auto scroll = SharedPtr<ScrollView>::TryMake(allocator_, allocator_);
    auto column = SharedPtr<VerticalStack>::TryMake(allocator_, allocator_);
    if (!search || !resetAll || !resetLabel || !top || !list || !scroll || !column) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto built = search.Value()->Initialize(
        {.fontSize = fontSize,
         .delayChanges = false,
         .onTextChanged =
             Delegate<void(StringView)>::CreateLambda([this](StringView text) noexcept {
                 if (auto stored = query_.TryAssign(text); !stored) {
                     Log::Warning(LogBindingTable, "The shortcut search text could not be stored");
                     return;
                 }

                 if (auto rebuilt = Rebuild(); !rebuilt) {
                     Log::Warning(LogBindingTable,
                                  "The shortcut table could not be rebuilt: {Error}",
                                  ErrorCodeName(rebuilt.Error()));
                 }
             })});
    resetLabel.Value()->SetVisibility(Visibility::HitTestInvisible);
    if (built) {
        built =
            resetAll.Value()->Construct({.content = resetLabel.Value(),
                                         .makeMenu = MenuAnchor::MenuFactory::CreateLambda(
                                             [this]() noexcept { return MakeConfirmPanel(); })});
    }

    if (built) {
        built = resetAll.Value()->SetStyle(DefaultButtonStyle());
    }

    StackPanel::SlotArgs topSlots[2] = {
        {.size = Fill(1.0f), .align = StackAlignment::Center, .content = search.Value()},
        {.padding = BindingTopGap, .align = StackAlignment::Center, .content = resetAll.Value()}};
    if (built) {
        built = top.Value()->Construct({.slots = Span<const StackPanel::SlotArgs>(topSlots, 2)});
    }

    if (built) {
        built = scroll.Value()->Construct({.content = list.Value()});
    }

    StackPanel::SlotArgs columnSlots[2] = {{.align = StackAlignment::Fill, .content = top.Value()},
                                           {.size = Fill(1.0f),
                                            .padding = BindingTopGap,
                                            .align = StackAlignment::Fill,
                                            .content = scroll.Value()}};
    if (built) {
        built =
            column.Value()->Construct({.slots = Span<const StackPanel::SlotArgs>(columnSlots, 2)});
    }

    if (built) {
        built = TryAddChild(column.Value());
    }

    auto subscribed = built ? bindings.AddOnChanged(BindingManager::ChangedHandler::CreateLambda(
                                  [this]() noexcept { RefreshRows(); }))
                            : Result<uint64>::Failure(built.Error());
    if (!subscribed) {
        return Result<void>::Failure(subscribed.Error());
    }

    changedHandle_ = subscribed.Value();
    search_ = search.Value();
    resetAll_ = resetAll.Value();
    list_ = list.Value();
    column_ = column.Value();
    return Rebuild();
}

bool CommandBindingTable::IsCollapsed(StringView category) const noexcept {
    for (const String& name : collapsed_) {
        if (name.View() == category) {
            return true;
        }
    }

    return false;
}

bool CommandBindingTable::Matches(const CommandRef& command) const noexcept {
    const CommandInfo& info = *command.info;
    const CommandChords chords = bindings_->Chords(info);
    String primary(allocator_);
    String secondary(allocator_);
    (void)FormatKeyChord(chords.primary, primary);
    (void)FormatKeyChord(chords.secondary, secondary);
    return ForEachToken(query_.View(), [&](StringView token) noexcept {
        if (EqualsIgnoreCase(token, TokenUnbound)) {
            return primary.IsEmpty() && secondary.IsEmpty();
        }

        if (token.StartsWith(TokenKeybind)) {
            bool exact = false;
            const StringView chord =
                Unquote(StringView(token.Data() + TokenKeybind.ByteCount(),
                                   token.ByteCount() - TokenKeybind.ByteCount()),
                        exact);
            return exact ? EqualsIgnoreCase(primary.View(), chord) ||
                               EqualsIgnoreCase(secondary.View(), chord)
                         : primary.View().Contains(chord) || secondary.View().Contains(chord);
        }

        if (token.StartsWith(TokenContext)) {
            bool exact = false;
            const StringView category =
                Unquote(StringView(token.Data() + TokenContext.ByteCount(),
                                   token.ByteCount() - TokenContext.ByteCount()),
                        exact);
            return info.category.View().Contains(category);
        }

        return info.label.View().Contains(token) || info.description.View().Contains(token) ||
               primary.View().Contains(token) || secondary.View().Contains(token);
    });
}

Result<void> CommandBindingTable::Rebuild() noexcept {
    while (list_->ChildCount() > 0) {
        (void)list_->RemoveChild(*list_->ChildAt(0));
    }

    rows_.Clear();
    // 맞는 명령만 남기고, 맞는 명령이 있는 범주·묶음만 머리 행을 둔다.
    Optional<StringView> category;
    Optional<StringView> bundle;
    for (const CommandRef& command : commands_) {
        if (!Matches(command)) {
            continue;
        }

        const StringView commandCategory = command.info->category.View();
        if (!category || category.Value() != commandCategory) {
            category = commandCategory;
            bundle.Reset();
            auto added = AddCategoryRow(commandCategory);
            if (!added) {
                return added;
            }
        }

        if (IsCollapsed(commandCategory)) {
            continue;
        }

        const StringView commandBundle = command.info->bundle.View();
        if (!commandBundle.IsEmpty() && (!bundle || bundle.Value() != commandBundle)) {
            bundle = commandBundle;
            auto added = AddBundleRow(commandBundle);
            if (!added) {
                return added;
            }
        }

        auto added = AddCommandRow(command);
        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> CommandBindingTable::ScheduleRebuild() noexcept {
    Application* app = Application::Find(*this);
    SharedPtr<Element> self = !app       ? SharedPtr<Element>{}
                              : Parent() ? Parent()->FindChild(this)
                                         : app->GetRoot();
    if (!app || self.Get() != this) {
        return Rebuild();
    }

    if (rebuildTimer_) {
        return Result<void>::Success();
    }

    auto timer = app->StartFrameTimer(
        self, Delegate<void(double)>::CreateLambda([this](double) noexcept {
            rebuildTimer_.Reset();
            if (auto rebuilt = Rebuild(); !rebuilt) {
                Log::Warning(LogBindingTable, "The shortcut table could not be rebuilt: {Error}",
                             ErrorCodeName(rebuilt.Error()));
            }
        }));
    if (!timer) {
        return Result<void>::Failure(timer.Error());
    }

    rebuildTimer_ = Move(timer.Value());
    return Result<void>::Success();
}

Result<void> CommandBindingTable::AddCategoryRow(StringView category) noexcept {
    // 범주 머리: 펼침 화살표 + 굵은 이름(UE 단축키 편집기 범주 행) — 누르면 접고 편다.
    auto arrow = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    auto label =
        MakePlainLabel(allocator_, *shaper_, category.IsEmpty() ? "General" : category, fontSize_);
    auto content = SharedPtr<HorizontalStack>::TryMake(allocator_, allocator_);
    auto button = SharedPtr<Button>::TryMake(allocator_, allocator_);
    if (!arrow || !label || !content || !button) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    arrow.Value()->SetDesiredSize(BindingArrowSize);
    arrow.Value()->SetVisibility(Visibility::HitTestInvisible);
    label.Value()->SetVisibility(Visibility::HitTestInvisible);
    auto built = arrow.Value()->SetStyleBrush(StyleBrush::SvgForeground(
        IsCollapsed(category) ? icons::CaretRight : icons::CaretDown, BindingArrowSize));
    StackPanel::SlotArgs slots[2] = {{.align = StackAlignment::Center, .content = arrow.Value()},
                                     {.align = StackAlignment::Center, .content = label.Value()}};
    if (built) {
        built = content.Value()->Construct({.slots = Span<const StackPanel::SlotArgs>(slots, 2)});
    }

    String name(allocator_);
    if (built) {
        built = name.TryAssign(category);
    }

    if (built) {
        built = button.Value()->Construct(
            {.content = content.Value(),
             .style = NoBorderButtonStyle(),
             .horizontalAlignment = StackAlignment::Start,
             .onClicked = Delegate<void()>::CreateLambda([this, name = Move(name)]() noexcept {
                 // 머리 행은 Rebuild로 바뀌므로 다음 프레임에 반영한다(누른 버튼을 지금 지우지
                 // 않는다).
                 if (auto set = SetCategoryExpanded(name.View(), IsCollapsed(name.View())); !set) {
                     Log::Warning(LogBindingTable, "Toggling the shortcut category failed: {Error}",
                                  ErrorCodeName(set.Error()));
                 }
             })});
    }

    if (built) {
        built = button.Value()->SetSlotPlacement({.padding = BindingHeaderPadding});
    }

    if (!built) {
        return built;
    }

    return list_->TryAddSlot(button.Value(), {.alignment = StackAlignment::Fill});
}

Result<void> CommandBindingTable::AddBundleRow(StringView bundle) noexcept {
    auto label = MakePlainLabel(allocator_, *shaper_, bundle, fontSize_);
    if (!label) {
        return Result<void>::Failure(label.Error());
    }

    label.Value()->SetColor(ColorRef::FromTheme(ThemeSlot::ForegroundHover));
    auto placed = label.Value()->SetSlotPlacement(
        {.padding = {BindingBundleIndent, BindingRowPadding.y, 0, BindingRowPadding.w}});
    if (!placed) {
        return placed;
    }

    return list_->TryAddSlot(label.Value(), {.alignment = StackAlignment::Start});
}

Result<void> CommandBindingTable::AddCommandRow(const CommandRef& command) noexcept {
    const CommandInfo& info = *command.info;
    auto name = MakePlainLabel(allocator_, *shaper_, info.label.View(), fontSize_);
    auto nameBox = SharedPtr<SizeBox>::TryMake(allocator_, allocator_);
    auto primary = SharedPtr<ChordEditBox>::TryMake(allocator_, allocator_, shaper_);
    auto secondary = SharedPtr<ChordEditBox>::TryMake(allocator_, allocator_, shaper_);
    auto reset = SharedPtr<ResetToDefaultButton>::TryMake(allocator_, allocator_, shaper_);
    auto line = SharedPtr<HorizontalStack>::TryMake(allocator_, allocator_);
    if (!name || !nameBox || !primary || !secondary || !reset || !line) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // 이름 툴팁: 설명 + 기본 단축키(UE 408–428행).
    String tip(allocator_);
    auto built = tip.TryAppend(info.description.View());
    String defaults(allocator_);
    if (built) {
        built = FormatKeyChord(info.defaults.primary, defaults);
    }

    if (built && !defaults.IsEmpty()) {
        built = tip.TryAppend(" (Default: ");
        if (built) {
            built = tip.TryAppend(defaults.View());
        }

        if (built && info.defaults.secondary != KeyChord{}) {
            built = tip.TryAppend(", ");
            if (built) {
                built = FormatKeyChord(info.defaults.secondary, tip);
            }
        }

        if (built) {
            built = tip.TryAppend(")");
        }
    }

    if (built && !tip.IsEmpty()) {
        TextShaper* shaper = shaper_.Get();
        Allocator* allocator = &allocator_;
        built = name.Value()->SetToolTipFactory(Element::ToolTipFactory::CreateLambda(
            [shaper, allocator, tip = Move(tip)]() noexcept -> Result<SharedPtr<Element>> {
                auto label = MakePlainLabel(*allocator, *shaper, tip.View(),
                                            DefaultToolTipStyle().text.font.size);
                auto box = SharedPtr<ToolTip>::TryMake(*allocator, *allocator);
                if (!label || !box) {
                    return Result<SharedPtr<Element>>::Failure(ErrorCode::OutOfMemory);
                }

                auto constructed = box.Value()->Construct({.text = label.Value()});
                if (!constructed) {
                    return Result<SharedPtr<Element>>::Failure(constructed.Error());
                }

                return Result<SharedPtr<Element>>::Success(box.Value());
            }));
    }

    if (built) {
        built = nameBox.Value()->SetSizeRange(
            {nameMinWidth_, 0.0f}, {NumericLimits<float>::Max(), NumericLimits<float>::Max()});
    }

    if (built) {
        built = nameBox.Value()->TryAddChild(name.Value());
    }

    if (built) {
        built = primary.Value()->Initialize(fontSize_);
    }

    if (built) {
        built = primary.Value()->Bind(*bindings_, *command.set, info.id, CommandPrimarySlot);
    }

    if (built) {
        built = primary.Value()->SetSlotPlacement({.padding = BindingChordGap});
    }

    if (built) {
        built = secondary.Value()->Initialize(fontSize_);
    }

    if (built) {
        built = secondary.Value()->Bind(*bindings_, *command.set, info.id, CommandSecondarySlot);
    }

    if (built) {
        built = reset.Value()->Initialize();
    }

    if (!built) {
        return built;
    }

    reset.Value()->SetKeepSlot(true);
    reset.Value()->SetDiffers(bindings_->DiffersFromDefault(info));
    BindingManager* bindings = bindings_;
    const Guid id = info.id;
    reset.Value()->SetOnReset(Delegate<void()>::CreateLambda(
        [bindings, id]() noexcept { (void)bindings->RestoreDefault(id); }));
    StackPanel::SlotArgs slots[4] = {
        {.align = StackAlignment::Center, .content = nameBox.Value()},
        {.align = StackAlignment::Center, .content = primary.Value()},
        {.align = StackAlignment::Center, .content = secondary.Value()},
        {.align = StackAlignment::Center, .content = reset.Value()}};
    built = line.Value()->Construct({.slots = Span<const StackPanel::SlotArgs>(slots, 4)});
    if (built) {
        built = line.Value()->SetSlotPlacement({.padding = BindingRowPadding});
    }

    if (built) {
        built = list_->TryAddSlot(line.Value(), {.alignment = StackAlignment::Start});
    }

    if (!built) {
        return built;
    }

    return rows_.TryPushBack(
        {command.set, info.id, primary.Value(), secondary.Value(), reset.Value()});
}

void CommandBindingTable::RefreshRows() noexcept {
    for (const CommandRow& row : rows_) {
        row.primary->Refresh();
        row.secondary->Refresh();
        if (const CommandInfo* info = row.set->Find(row.command)) {
            row.reset->SetDiffers(bindings_->DiffersFromDefault(*info));
        }
    }
}

Result<void> CommandBindingTable::SetSearchText(StringView text) noexcept {
    if (!search_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto set = search_->SetText(text);
    if (set) {
        set = query_.TryAssign(text);
    }

    if (!set) {
        return set;
    }

    return Rebuild();
}

Result<void> CommandBindingTable::SetCategoryExpanded(StringView category, bool expanded) noexcept {
    if (!list_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    for (usize i = 0; i < collapsed_.Size(); ++i) {
        if (collapsed_[i].View() == category) {
            if (!expanded) {
                return Result<void>::Success();
            }

            (void)collapsed_.TryRemoveAt(i);
            return ScheduleRebuild();
        }
    }

    if (expanded) {
        return Result<void>::Success();
    }

    String name(allocator_);
    auto stored = name.TryAssign(category);
    if (stored) {
        stored = collapsed_.TryPushBack(Move(name));
    }

    if (!stored) {
        return stored;
    }

    return ScheduleRebuild();
}

Span<const CommandBindingTable::CommandRow> CommandBindingTable::VisibleRows() const noexcept {
    return rows_.View();
}

const CommandBindingTable::CommandRow* CommandBindingTable::FindRow(Guid command) const noexcept {
    for (const CommandRow& row : rows_) {
        if (row.command == command) {
            return &row;
        }
    }

    return nullptr;
}

void CommandBindingTable::ResetAll() noexcept {
    if (bindings_) {
        bindings_->RestoreAllDefaults();
    }
}

Result<SharedPtr<Element>> CommandBindingTable::MakeConfirmPanel() noexcept {
    // 확인 팝업이다(UE는 재시작 경고 OkCancel — Rocks는 바로 적용).
    auto question = MakePlainLabel(allocator_, *shaper_, BindingResetAllQuestion, fontSize_);
    auto ok = MakeTextButton(allocator_, *shaper_, OkLabel, fontSize_, PrimaryButtonStyle(),
                             Delegate<void()>::CreateLambda([this]() noexcept {
                                 ResetAll();
                                 resetAll_->Close();
                             }));
    auto cancel =
        MakeTextButton(allocator_, *shaper_, CancelLabel, fontSize_, DefaultButtonStyle(),
                       Delegate<void()>::CreateLambda([this]() noexcept { resetAll_->Close(); }));
    auto buttons = SharedPtr<HorizontalStack>::TryMake(allocator_, allocator_);
    auto column = SharedPtr<VerticalStack>::TryMake(allocator_, allocator_);
    auto panel = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    if (!question || !ok || !cancel || !buttons || !column || !panel) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::OutOfMemory);
    }

    StackPanel::SlotArgs buttonSlots[2] = {{.align = StackAlignment::Center, .content = ok.Value()},
                                           {.padding = BindingConfirmGap * 0.5f,
                                            .align = StackAlignment::Center,
                                            .content = cancel.Value()}};
    auto built =
        buttons.Value()->Construct({.slots = Span<const StackPanel::SlotArgs>(buttonSlots, 2)});
    StackPanel::SlotArgs columnSlots[2] = {
        {.align = StackAlignment::Start, .content = question.Value()},
        {.padding = BindingConfirmGap * 0.5f,
         .align = StackAlignment::End,
         .content = buttons.Value()}};
    if (built) {
        built =
            column.Value()->Construct({.slots = Span<const StackPanel::SlotArgs>(columnSlots, 2)});
    }

    if (built) {
        built = panel.Value()->SetStyleBrush(DefaultMenuStyle().background);
    }

    if (built) {
        built = panel.Value()->SetPadding(BindingConfirmPadding);
    }

    if (built) {
        built = panel.Value()->TryAddChild(column.Value());
    }

    if (!built) {
        return Result<SharedPtr<Element>>::Failure(built.Error());
    }

    return Result<SharedPtr<Element>>::Success(panel.Value());
}

AccessibleRole CommandBindingTable::GetAccessibleRole() const noexcept {
    return AccessibleRole::List;
}

Vec2 CommandBindingTable::ComputeDesiredSize(float) const noexcept {
    return column_ ? column_->GetDesiredSize() : Vec2{};
}

Result<void> CommandBindingTable::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!column_) {
        return Result<void>::Success();
    }

    return column_->ArrangeIfNeeded(GetGeometry().MakeChild(geometry.size, {}, {}, {}));
}

} // namespace rocks::ui
