#include <ToolElements/Controls/CommandBindingTable.h>

#include "CommandBindingRow.h"

#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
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
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Scrolling/ScrollView.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogBindingTable{"ToolElements.CommandBindingTable"};
constexpr StringView TokenKeybind = "keybind:";
constexpr StringView TokenContext = "context:";
constexpr StringView TokenUnbound = "unbound";
constexpr TextLiteral OkLabel = Loc("ToolElements.CommandBindingTable.OK", "OK");
constexpr TextLiteral CancelLabel = Loc("ToolElements.CommandBindingTable.Cancel", "Cancel");
// 범주 머리 화살표 크기다(모양 값 — 여백·간격은 테마 키 "CommandBindingTable.*").
constexpr Vec2 BindingArrowSize{16.0f, 16.0f};

// 앞뒤 따옴표를 떼고 정확 일치 여부를 돌려준다.
StringView Unquote(StringView value, bool& exact) noexcept {
    exact = value.ByteCount() >= 2 && value.Data()[0] == '"' &&
            value.Data()[value.ByteCount() - 1] == '"';
    return exact ? StringView(value.Data() + 1, value.ByteCount() - 2) : value;
}

// 토큰 값 부분이다(접두 뒤 — 따옴표면 떼고 exact를 참으로).
StringView TokenValue(StringView token, StringView prefix, bool& exact) noexcept {
    return Unquote(
        StringView(token.Data() + prefix.ByteCount(), token.ByteCount() - prefix.ByteCount()),
        exact);
}

// 범주가 빈 명령의 머리 행 이름이다.
constexpr TextLiteral DefaultCategoryText =
    Loc("ToolElements.CommandBindingTable.DefaultCategory", "General");
// 이름 툴팁이다(UE InputBindingEditorModule 420–425행 —
// "{0}\n\nDefault Primary: \"{1}\"\nDefault Secondary: \"{2}\""). chord 글자는 키 이름이라
// 번역하지 않는다.
constexpr TextLiteral NameToolTipText =
    Loc("ToolElements.CommandBindingTable.NameToolTip",
        "{Description}\n\nDefault Primary: \"{Primary}\"\nDefault Secondary: \"{Secondary}\"");

// 표에서 비교·검색할 글자를 element가 속한 창의 언어로 푼다(빈 문구는 빈 글자). 해석 실패는
// ResolveDisplayText가 Error 로그와 원문 패턴으로 남기므로 할당 실패만 오류다.
Result<void> ResolveTableText(const Element& element, const Text& text, String& out) noexcept {
    if (text.IsEmpty()) {
        out.Clear();
        return Result<void>::Success();
    }

    auto resolved = element.ResolveDisplayText(text, out);
    if (!resolved && resolved.Error() == ErrorCode::OutOfMemory) {
        return resolved;
    }

    return Result<void>::Success();
}

// 같은 범주·묶음인가(Text 같음 — 빈 Text 두 형태(기본 생성·빈 원문)는 모두 "없음"으로 같다).
bool SameGroup(const Text& a, const Text& b) noexcept {
    return (a.IsEmpty() && b.IsEmpty()) || a.IsIdentical(b);
}

// UE FChordSort 기본 글자다: 묶음이 있으면 묶음 이름, 없으면 자기 이름.
template <typename Command>
StringView SortText(const Command& command) noexcept {
    return command.bundle.IsEmpty() ? command.label.View() : command.bundle.View();
}

// a가 b 앞이면 true다(범주 → 기본 글자 → 이름, ASCII 대소문자 무시 — UE 77–126행 — 같으면 등록
// 순서). 글자는 그 창의 언어로 푼 것이다. 범주 글자가 같아도 범주 Text가 다르면 범주 그룹 순번으로
// 갈라 한 범주의 명령이 늘 이어지게 한다(머리 행 하나·접기 하나).
template <typename Command>
bool SortsBefore(const Command& a, const Command& b) noexcept {
    if (const int category = CompareIgnoringAsciiCase(a.category.View(), b.category.View());
        category != 0) {
        return category < 0;
    }

    if (a.categoryGroup != b.categoryGroup) {
        return a.categoryGroup < b.categoryGroup;
    }

    if (const int primary = CompareIgnoringAsciiCase(SortText(a), SortText(b)); primary != 0) {
        return primary < 0;
    }

    if (const int name = CompareIgnoringAsciiCase(a.label.View(), b.label.View()); name != 0) {
        return name < 0;
    }

    return a.order < b.order;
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

Result<SharedPtr<Button>> MakeTextButton(Allocator& allocator, const SharedPtr<TextShaper>& shaper,
                                         const Text& text, float fontSize, StringView styleName,
                                         ButtonStyleSource fallback,
                                         Delegate<void()>&& onClicked) noexcept {
    auto label = MakePlainLabel(allocator, shaper, text, fontSize);
    auto button = SharedPtr<Button>::TryMake(allocator, allocator);
    if (!label || !button) {
        return Result<SharedPtr<Button>>::Failure(ErrorCode::OutOfMemory);
    }

    label.Value()->SetVisibility(Visibility::HitTestInvisible);
    auto built = button.Value()->Construct({.content = label.Value(),
                                            .horizontalAlignment = StackAlignment::Center,
                                            .verticalAlignment = StackAlignment::Center,
                                            .onClicked = Move(onClicked)});
    if (built) {
        built = button.Value()->SetThemeStyle(styleName, fallback);
    }

    if (!built) {
        return Result<SharedPtr<Button>>::Failure(built.Error());
    }

    return Result<SharedPtr<Button>>::Success(button.Value());
}

} // namespace

CommandBindingTable::CommandBindingTable(Allocator& allocator, SharedPtr<TextShaper> shaper,
                                         Platform platform) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), platform_(platform),
      commands_(allocator), rows_(allocator), collapsed_(allocator), query_(allocator) {
}

CommandBindingTable::~CommandBindingTable() noexcept {
    if (bindings_ && changedHandle_.IsValid()) {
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
    // 범주 → UE FChordSort(묶음 이름 또는 자기 이름 → 이름) 순서로 둔다(UE 77–126·288행 — 지금
    // 문맥으로 푼 글자로, 같으면 등록 순서). 붙은 뒤 문맥이 다르면 ApplyTextContext가 다시
    // 정렬한다.
    for (const CommandSet* set : sets) {
        if (!set) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (const CommandInfo& info : set->Commands()) {
            auto added = commands_.TryPushBack({.set = set,
                                                .id = info.id,
                                                .order = commands_.Size(),
                                                .label = String(allocator_),
                                                .description = String(allocator_),
                                                .category = String(allocator_),
                                                .bundle = String(allocator_)});
            if (!added) {
                return added;
            }
        }
    }

    // 범주 그룹 순번을 매긴다(등록 순서로 처음 나온 범주 Text마다 새 순번).
    usize groups = 0;
    for (usize i = 0; i < commands_.Size(); ++i) {
        const CommandInfo* info = commands_[i].set->Find(commands_[i].id);
        commands_[i].categoryGroup = groups;
        bool seen = false;
        for (usize j = 0; info && j < i; ++j) {
            const CommandInfo* earlier = commands_[j].set->Find(commands_[j].id);
            if (earlier && SameGroup(earlier->category, info->category)) {
                commands_[i].categoryGroup = commands_[j].categoryGroup;
                seen = true;
                break;
            }
        }

        if (!seen) {
            ++groups;
        }
    }

    bool resolvedChanged = false;
    if (auto resolved = ResolveCommands(resolvedChanged); !resolved) {
        return resolved;
    }

    SortCommands();

    auto search = SharedPtr<SearchBox>::TryMake(allocator_, allocator_, shaper_, platform_);
    spacing_ = ResolveSpacing(nullptr);
    auto resetAll = SharedPtr<MenuAnchor>::TryMake(allocator_, allocator_);
    auto resetLabel = MakePlainLabel(allocator_, shaper_, BindingResetAllLabel, fontSize);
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
        built = resetAll.Value()->SetThemeStyle(ButtonStyleName, DefaultButtonStyle);
    }

    StackPanel::SlotArgs topSlots[2] = {
        {.size = Fill(1.0f), .align = StackAlignment::Center, .content = search.Value()},
        {.padding = spacing_.topGap, .align = StackAlignment::Center, .content = resetAll.Value()}};
    if (built) {
        built = top.Value()->Construct({.slots = Span<const StackPanel::SlotArgs>(topSlots, 2)});
    }

    if (built) {
        built = scroll.Value()->Construct({.content = list.Value()});
    }

    StackPanel::SlotArgs columnSlots[2] = {{.align = StackAlignment::Fill, .content = top.Value()},
                                           {.size = Fill(1.0f),
                                            .padding = spacing_.topGap,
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
                            : Result<DelegateHandle>::Failure(built.Error());
    if (!subscribed) {
        return Result<void>::Failure(subscribed.Error());
    }

    changedHandle_ = subscribed.Value();
    search_ = search.Value();
    resetAll_ = resetAll.Value();
    list_ = list.Value();
    column_ = column.Value();
    top_ = top.Value().Get();
    scroll_ = scroll.Value().Get();
    return Rebuild();
}

CommandBindingTable::Spacing
CommandBindingTable::ResolveSpacing(const UiHostServices* host) const noexcept {
    const auto margin = [this, host](const MetricKey<Vec4>& key) noexcept {
        return host ? host->Metric(key) : FindMetric(key);
    };
    const auto length = [this, host](const MetricKey<float>& key) noexcept {
        return host ? host->Metric(key) : FindMetric(key);
    };
    return {.row = margin(CommandBindingTableRowPaddingMetric),
            .header = margin(CommandBindingTableHeaderPaddingMetric),
            .chordGap = margin(CommandBindingTableChordGapMetric),
            .bundleIndent = length(CommandBindingTableBundleIndentMetric),
            .topGap = length(CommandBindingTableTopGapMetric)};
}

void CommandBindingTable::ApplyStyles(const UiHostServices& host) noexcept {
    Element::ApplyStyles(host);
    if (!list_ || !top_ || !scroll_ || !resetAll_) {
        return;
    }

    const Spacing next = ResolveSpacing(&host);
    if (next == spacing_) {
        return;
    }

    // 위 줄 간격은 그 두 칸에 바로 넣는다(행은 다시 짓지 않는다 — 편집 중인 칸·열린 팝업을 지킨다).
    Result<void> applied = Result<void>::Success();
    if (next.topGap != spacing_.topGap) {
        applied = top_->SetSlotPadding(*resetAll_, next.topGap);
        if (applied) {
            auto* column = static_cast<StackPanel*>(column_.Get());
            applied = column->SetSlotPadding(*scroll_, next.topGap);
        }
    }

    // 행 값이 바뀌면 행을 다시 지어 새 값으로 만든다(측정 중에 자식을 바꾸지 않게 다음 프레임에 —
    // Application 트리에 없어 미룰 수 없으면 ScheduleRebuild가 바로 짓는다).
    const bool rowsChanged = next.row != spacing_.row || next.header != spacing_.header ||
                             next.chordGap != spacing_.chordGap ||
                             next.bundleIndent != spacing_.bundleIndent;
    if (applied && rowsChanged) {
        // 다음 프레임의 재구성이 새 값을 읽는다.
        const Spacing previous = spacing_;
        spacing_ = next;
        applied = ScheduleRebuild();
        if (!applied) {
            spacing_ = previous;
        }
    }

    // 다 넣었을 때만 기억한다(실패하면 다음 revision에 다시 시도한다).
    if (applied) {
        spacing_ = next;
    } else {
        Log::Warning(LogBindingTable,
                     "The shortcut table theme spacing could not be applied: {Error}",
                     ErrorCodeName(applied.Error()));
    }
}

void CommandBindingTable::ApplyTextContext(const UiHostServices& host) noexcept {
    Element::ApplyTextContext(host);
    if (!list_) {
        return;
    }

    // 푼 글자가 같으면(처음 붙을 때 같은 문맥) 행을 그대로 둔다. 다르면 다시 정렬해 다음 프레임에
    // 짓는다(측정 중에 자식을 바꾸지 않는다 — 트리 밖이면 ScheduleRebuild가 바로 짓는다).
    // 일부만 풀고 실패해도 바뀐 글자는 정렬·다시 짓기에 넣는다(남은 명령은 이전 글자 — 경고).
    bool changed = false;
    const auto resolved = ResolveCommands(changed);
    if (!resolved) {
        Log::Warning(LogBindingTable,
                     "The shortcut table could not resolve every command in the new language: "
                     "{Error}",
                     ErrorCodeName(resolved.Error()));
    }

    if (!changed) {
        return;
    }

    SortCommands();
    if (auto scheduled = ScheduleRebuild(); !scheduled) {
        Log::Warning(LogBindingTable,
                     "The shortcut table could not be rebuilt for the new language: {Error}",
                     ErrorCodeName(scheduled.Error()));
    }
}

Result<void> CommandBindingTable::ResolveCommands(bool& changed) noexcept {
    changed = false;
    String scratch(allocator_);
    for (CommandRef& command : commands_) {
        const CommandInfo* info = command.set->Find(command.id);
        if (!info) {
            continue;
        }

        struct Field {
            const Text& text;
            String& resolved;
        };

        // 빈 범주는 머리 행과 같은 "General"로 푼다(context: 검색·정렬이 보이는 머리를 따른다).
        const Text defaultCategory = DefaultCategoryText;
        const Field fields[] = {
            {info->label, command.label},
            {info->description, command.description},
            {info->category.IsEmpty() ? defaultCategory : info->category, command.category},
            {info->bundle, command.bundle}};
        for (const Field& field : fields) {
            if (auto resolved = ResolveTableText(*this, field.text, scratch); !resolved) {
                return resolved;
            }

            if (scratch.View() == field.resolved.View()) {
                continue;
            }

            if (auto stored = field.resolved.TryAssign(scratch.View()); !stored) {
                return stored;
            }

            changed = true;
        }
    }

    return Result<void>::Success();
}

void CommandBindingTable::SortCommands() noexcept {
    // 안정 삽입 정렬이다(명령 수가 적다 — 같은 값은 등록 순서가 마지막 기준이다).
    for (usize i = 1; i < commands_.Size(); ++i) {
        for (usize at = i; at > 0 && SortsBefore(commands_[at], commands_[at - 1]); --at) {
            CommandRef moved = Move(commands_[at]);
            commands_[at] = Move(commands_[at - 1]);
            commands_[at - 1] = Move(moved);
        }
    }
}

bool CommandBindingTable::IsCollapsed(const Text& category) const noexcept {
    for (const Text& collapsed : collapsed_) {
        if (SameGroup(collapsed, category)) {
            return true;
        }
    }

    return false;
}

bool CommandBindingTable::Matches(const CommandRef& command,
                                  const CommandInfo& info) const noexcept {
    const CommandChords chords = bindings_->Chords(info);
    String primary(allocator_);
    String secondary(allocator_);
    auto formatted = FormatKeyChord(chords.primary, primary);
    if (formatted) {
        formatted = FormatKeyChord(chords.secondary, secondary);
    }

    if (!formatted) {
        // chord 글자를 못 만들면 chord 조건으로 거르지 못한다 — 숨기지 않고 알린다.
        Log::Warning(LogBindingTable,
                     "The shortcut text of '{Command}' could not be built: {Error}",
                     command.label.View(), ErrorCodeName(formatted.Error()));
        return true;
    }

    return ForEachToken(query_.View(), [&](StringView token) noexcept {
        if (EqualsIgnoringAsciiCase(token, TokenUnbound)) {
            return primary.IsEmpty() && secondary.IsEmpty();
        }

        if (token.StartsWith(TokenKeybind)) {
            bool exact = false;
            const StringView chord = TokenValue(token, TokenKeybind, exact);
            return exact ? EqualsIgnoringAsciiCase(primary.View(), chord) ||
                               EqualsIgnoringAsciiCase(secondary.View(), chord)
                         : primary.View().Contains(chord) || secondary.View().Contains(chord);
        }

        if (token.StartsWith(TokenContext)) {
            bool exact = false;
            const StringView category = TokenValue(token, TokenContext, exact);
            return exact ? EqualsIgnoringAsciiCase(command.category.View(), category)
                         : command.category.View().Contains(category);
        }

        return command.label.View().Contains(token) || command.description.View().Contains(token) ||
               primary.View().Contains(token) || secondary.View().Contains(token);
    });
}

Result<void> CommandBindingTable::Rebuild() noexcept {
    while (list_->ChildCount() > 0) {
        if (!list_->RemoveChild(*list_->ChildAt(0))) {
            // 지우지 못하면 같은 자식을 되풀이하지 않고 멈춘다.
            Log::Warning(LogBindingTable, "A shortcut table row could not be removed");
            return Result<void>::Failure(ErrorCode::NotFound);
        }
    }

    rows_.Clear();
    // 맞는 명령만 남기고, 맞는 명령이 있는 범주·묶음만 머리 행을 둔다. 범주·묶음의 같음은 Text
    // 같음이다(짓는 동안 셋이 바뀌지 않으므로 정의의 Text를 가리킨다).
    const Text* category = nullptr;
    const Text* bundle = nullptr;
    for (const CommandRef& command : commands_) {
        const CommandInfo* info = command.set->Find(command.id);
        if (!info || !Matches(command, *info)) {
            continue;
        }

        if (!category || !SameGroup(*category, info->category)) {
            category = &info->category;
            bundle = nullptr;
            auto added = AddCategoryRow(info->category);
            if (!added) {
                return added;
            }
        }

        if (IsCollapsed(info->category)) {
            continue;
        }

        // 묶음 없는 명령은 묶음 사이에 섞인다(UE FChordSort) — 그 뒤 같은 묶음이 다시 오면 머리를
        // 다시 둔다.
        if (info->bundle.IsEmpty()) {
            bundle = nullptr;
        } else if (!bundle || !SameGroup(*bundle, info->bundle)) {
            bundle = &info->bundle;
            auto added = AddBundleRow(info->bundle);
            if (!added) {
                return added;
            }
        }

        auto added = AddCommandRow(*command.set, *info);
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

Result<void> CommandBindingTable::AddCategoryRow(const Text& category) noexcept {
    // 범주 머리: 펼침 화살표 + 굵은 이름(UE 단축키 편집기 범주 행) — 누르면 접고 편다.
    auto arrow = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    const Text shown = category.IsEmpty() ? Text(DefaultCategoryText) : category.Clone();
    auto label = MakePlainLabel(allocator_, shaper_, shown, fontSize_);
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

    if (built) {
        built = button.Value()->Construct(
            {.content = content.Value(),
             .style = NoBorderButtonStyle(),
             .horizontalAlignment = StackAlignment::Start,
             .onClicked = Delegate<void()>::CreateLambda([this,
                                                          name = category.Clone()]() noexcept {
                 // 머리 행은 Rebuild로 바뀌므로 다음 프레임에 반영한다(누른 버튼을 지금 지우지
                 // 않는다).
                 if (auto set = SetCategoryExpanded(name, IsCollapsed(name)); !set) {
                     Log::Warning(LogBindingTable, "Toggling the shortcut category failed: {Error}",
                                  ErrorCodeName(set.Error()));
                 }
             })});
    }

    if (built) {
        built = button.Value()->SetSlotPlacement({.padding = spacing_.header});
    }

    if (!built) {
        return built;
    }

    return list_->TryAddSlot(button.Value(), {.alignment = StackAlignment::Fill});
}

Result<void> CommandBindingTable::AddBundleRow(const Text& bundle) noexcept {
    auto label = MakePlainLabel(allocator_, shaper_, bundle, fontSize_);
    if (!label) {
        return Result<void>::Failure(label.Error());
    }

    label.Value()->SetColor(ColorRef::FromTheme(ThemeSlot::ForegroundHover));
    auto placed = label.Value()->SetSlotPlacement(
        {.padding = {spacing_.bundleIndent, spacing_.row.y, 0, spacing_.row.w}});
    if (!placed) {
        return placed;
    }

    return list_->TryAddSlot(label.Value(), {.alignment = StackAlignment::Start});
}

Result<void> CommandBindingTable::AddCommandRow(const CommandSet& set,
                                                const CommandInfo& info) noexcept {
    auto name = MakePlainLabel(allocator_, shaper_, info.label, fontSize_);
    auto nameBox = SharedPtr<SizeBox>::TryMake(allocator_, allocator_);
    auto primary = SharedPtr<ChordEditBox>::TryMake(allocator_, allocator_, shaper_);
    auto secondary = SharedPtr<ChordEditBox>::TryMake(allocator_, allocator_, shaper_);
    auto reset = SharedPtr<ResetToDefaultButton>::TryMake(allocator_, allocator_, shaper_);
    auto line = SharedPtr<HorizontalStack>::TryMake(allocator_, allocator_);
    auto row = SharedPtr<CommandBindingRow>::TryMake(allocator_, allocator_);
    if (!name || !nameBox || !primary || !secondary || !reset || !line || !row) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // 이름 툴팁: UE 형식 그대로 — 설명 + 기본 주·보조 단축키 두 줄(없어도 빈 따옴표, UE 408–428행).
    // 설명은 Text라 툴팁이 그 창의 언어로 풀린다.
    String primaryKeys(allocator_);
    String secondaryKeys(allocator_);
    auto built = FormatKeyChord(info.defaults.primary, primaryKeys);
    if (built) {
        built = FormatKeyChord(info.defaults.secondary, secondaryKeys);
    }

    if (built) {
        const Text tip =
            NameToolTipText.Format({{"Description", BlankIfEmpty(info.description)},
                                    {"Primary", Text::FromValue(primaryKeys.View())},
                                    {"Secondary", Text::FromValue(secondaryKeys.View())}});
        built = SetTextToolTip(*name.Value(), allocator_, shaper_, tip);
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
        built = primary.Value()->Bind(*bindings_, set, info.id, CommandPrimarySlot);
    }

    if (built) {
        built = primary.Value()->SetSlotPlacement({.padding = spacing_.chordGap});
    }

    if (built) {
        built = secondary.Value()->Initialize(fontSize_);
    }

    if (built) {
        built = secondary.Value()->Bind(*bindings_, set, info.id, CommandSecondarySlot);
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
        built = row.Value()->Initialize(info.label, line.Value());
    }

    if (built) {
        built = row.Value()->SetSlotPlacement({.padding = spacing_.row});
    }

    if (built) {
        built = list_->TryAddSlot(row.Value(), {.alignment = StackAlignment::Start});
    }

    if (!built) {
        return built;
    }

    return rows_.TryPushBack(
        {&set, info.id, row.Value(), primary.Value(), secondary.Value(), reset.Value()});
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

Result<void> CommandBindingTable::SetCategoryExpanded(const Text& category,
                                                      bool expanded) noexcept {
    if (!list_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    for (usize i = 0; i < collapsed_.Size(); ++i) {
        if (SameGroup(collapsed_[i], category)) {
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

    if (auto stored = collapsed_.TryPushBack(category.Clone()); !stored) {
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

MenuAnchor* CommandBindingTable::ResetAllButton() const noexcept {
    return resetAll_.Get();
}

Button* CommandBindingTable::ResetAllConfirmButton() const noexcept {
    return resetAll_ && resetAll_->IsOpen() ? resetAllOk_.Get() : nullptr;
}

Result<SharedPtr<Element>> CommandBindingTable::MakeConfirmPanel() noexcept {
    // 확인 팝업이다(UE는 재시작 경고 OkCancel — Rocks는 바로 적용).
    auto question = MakePlainLabel(allocator_, shaper_, BindingResetAllQuestion, fontSize_);
    auto ok = MakeTextButton(allocator_, shaper_, OkLabel, fontSize_, PrimaryButtonStyleName,
                             PrimaryButtonStyle, Delegate<void()>::CreateLambda([this]() noexcept {
                                 ResetAll();
                                 resetAll_->Close();
                             }));
    auto cancel = MakeTextButton(
        allocator_, shaper_, CancelLabel, fontSize_, ButtonStyleName, DefaultButtonStyle,
        Delegate<void()>::CreateLambda([this]() noexcept { resetAll_->Close(); }));
    auto buttons = SharedPtr<HorizontalStack>::TryMake(allocator_, allocator_);
    auto column = SharedPtr<VerticalStack>::TryMake(allocator_, allocator_);
    auto panel = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    if (!question || !ok || !cancel || !buttons || !column || !panel) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::OutOfMemory);
    }

    // 간격은 자식 사이에만 둔다(칸 네 변 여백이면 간격이 반으로 나뉘고 바깥에도 붙는다).
    const float confirmGap = FindMetric(CommandBindingTableConfirmGapMetric);
    StackPanel::SlotArgs buttonSlots[2] = {
        {.align = StackAlignment::Center, .content = ok.Value()},
        {.align = StackAlignment::Center, .content = cancel.Value()}};
    auto built =
        buttons.Value()->Construct({.slots = Span<const StackPanel::SlotArgs>(buttonSlots, 2)});
    if (built) {
        built = buttons.Value()->SetSpacing(confirmGap);
    }

    StackPanel::SlotArgs columnSlots[2] = {
        {.align = StackAlignment::Start, .content = question.Value()},
        {.align = StackAlignment::End, .content = buttons.Value()}};
    if (built) {
        built =
            column.Value()->Construct({.slots = Span<const StackPanel::SlotArgs>(columnSlots, 2)});
    }

    if (built) {
        built = column.Value()->SetSpacing(confirmGap);
    }

    if (built) {
        built = panel.Value()->SetStyleBrush(
            FindStyle<MenuStyle>(MenuStyleName, DefaultMenuStyle()).background);
    }

    if (built) {
        built = panel.Value()->SetPadding(FindMetric(CommandBindingTableConfirmPaddingMetric));
    }

    if (built) {
        built = panel.Value()->TryAddChild(column.Value());
    }

    if (!built) {
        return Result<SharedPtr<Element>>::Failure(built.Error());
    }

    resetAllOk_ = ok.Value();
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
