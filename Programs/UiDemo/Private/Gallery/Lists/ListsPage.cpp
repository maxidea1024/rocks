#include "ListsPage.h"

#include "ColumnRow.h"
#include "NumberRow.h"

#include "../../DemoLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiWindowHost/Text/FontTextShaper.h>

namespace rocks::ui::gallery {

namespace {

// 칸 사이·설정 칸 폭·보기 칸 최소 높이다.
constexpr float ListsPanelGap = 8.0f;
constexpr float ListsSettingsWidth = 220.0f;
constexpr float ListsViewMinHeight = 120.0f;
constexpr float ListsColumnsMinHeight = 160.0f;
// 위(세 보기) 칸이 아래 열 머리 목록보다 차지하는 비율이다.
constexpr float ListsTopWeight = 2.0f;
// 설정 칸 항목 사이다.
constexpr float ListsSettingGap = 4.0f;

// 선택 방식 콤보다(UE ESelectionMode — None·Single·SingleToggle·Multi).
constexpr const char* SelectionModeNames[] = {"None", "Single", "Single Toggle", "Multi"};
constexpr ListSelectionMode SelectionModes[] = {ListSelectionMode::None, ListSelectionMode::Single,
                                                ListSelectionMode::SingleToggle,
                                                ListSelectionMode::Multi};
constexpr int32 DefaultSelectionMode = 1;
// Scroll Into View 정렬 콤보다(UE EScrollIntoViewAlignment).
constexpr const char* AlignmentNames[] = {"Nearest", "Start", "Center", "End"};
constexpr ScrollIntoViewAlignment Alignments[] = {
    ScrollIntoViewAlignment::Nearest, ScrollIntoViewAlignment::Start,
    ScrollIntoViewAlignment::Center, ScrollIntoViewAlignment::End};
// 휠 배수 콤보다(UE WheelScrollMultiplier).
constexpr const char* WheelNames[] = {"1x", "2x", "4x"};
constexpr float WheelMultipliers[] = {1.0f, 2.0f, 4.0f};
// 열 머리 목록 열이다(ColumnTableColumn 순서).
constexpr StringView ColumnIds[ColumnTableColumnCount] = {"Name", "Value", "Kind"};
// 열 머리 글자다(열 id는 식별자라 따로 둔다).
constexpr TextLiteral ColumnLabels[ColumnTableColumnCount] = {
    Loc("Gallery.Lists.ColumnName", "Name"), Loc("Gallery.Lists.ColumnValue", "Value"),
    Loc("Gallery.Lists.ColumnKind", "Kind")};

void WarnListsFailure(const Result<void>& result, StringView action) noexcept {
    if (!result) {
        Log::Warning(LogUiDemo, "The Lists tab could not {Action}: {Error}", action,
                     ErrorCodeName(result.Error()));
    }
}

// 설정 부품이 고름·바뀜을 넘기는 함수다(델리게이트가 견본 포인터와 함수만 잡게 — 인라인 크기).
using ChoiceAction = void (*)(ListsSample&, int32);
using ToggleAction = void (*)(ListsSample&, bool);

// 이름 목록 콤보다. 고르면 apply(견본, 번호)다.
Result<SharedPtr<ComboBox>> MakeChoice(GalleryContext& context, Span<const char* const> names,
                                       int32 selected, ListsSample* sample,
                                       ChoiceAction apply) noexcept {
    auto combo = SharedPtr<ComboBox>::TryMake(context.allocator, context.allocator);
    if (!combo) {
        return combo;
    }

    auto built = combo.Value()->Construct(
        {.count = names.Size(),
         .selected = selected,
         .makeOption = ComboBox::MakeOption::CreateLambda(
             [target = &context, names](usize index, bool) noexcept -> Result<SharedPtr<Element>> {
                 auto text = MakeText(*target, names[index]);
                 if (!text) {
                     return Result<SharedPtr<Element>>::Failure(text.Error());
                 }

                 return Result<SharedPtr<Element>>::Success(text.Value());
             }),
         .onSelectionChanged = Delegate<void(int32, SelectionCause)>::CreateLambda(
             [sample, apply](int32 index, SelectionCause) noexcept {
                 if (index >= 0) {
                     apply(*sample, index);
                 }
             })});
    if (!built) {
        return Result<SharedPtr<ComboBox>>::Failure(built.Error());
    }

    return combo;
}

// 레이블 붙은 체크 상자다. 바뀌면 apply(견본, 켬)다.
Result<SharedPtr<CheckBox>> MakeToggle(GalleryContext& context, StringView label, bool checked,
                                       ListsSample* sample, ToggleAction apply) noexcept {
    auto check = SharedPtr<CheckBox>::TryMake(context.allocator, context.allocator);
    auto text = MakeText(context, label);
    if (!check || !text) {
        return Result<SharedPtr<CheckBox>>::Failure(!check ? check.Error() : text.Error());
    }

    auto built = check.Value()->SetState(checked ? CheckState::Checked : CheckState::Unchecked);
    if (built) {
        built = check.Value()->TryAddChild(text.Value());
    }

    if (!built) {
        return Result<SharedPtr<CheckBox>>::Failure(built.Error());
    }

    check.Value()->SetOnChanged(
        Delegate<void(CheckState)>::CreateLambda([sample, apply](CheckState state) noexcept {
            apply(*sample, state == CheckState::Checked);
        }));
    return check;
}

// 설정 칸의 막대 상태를 세 보기에 준다(38장).
void ApplyScrollBars(ListsSample& sample) noexcept {
    const bool show = sample.showBar && sample.showBar->GetState() == CheckState::Checked;
    const bool always =
        sample.alwaysShowBar && sample.alwaysShowBar->GetState() == CheckState::Checked;
    const bool overlay = sample.overlayBar && sample.overlayBar->GetState() == CheckState::Checked;
    for (usize i = 0; i < sample.ViewCount(); ++i) {
        ListView& view = *sample.ViewAt(i);
        view.SetShowScrollbar(show);
        WarnListsFailure(view.SetScrollBarVisibility(always ? ScrollBarVisibility::Always
                                                            : ScrollBarVisibility::Auto),
                         "change the scroll bar visibility");
        view.SetScrollBarPlacement(overlay ? ScrollBarPlacement::Overlay
                                           : ScrollBarPlacement::Reserve);
    }
}

void ApplySelectionMode(ListsSample& sample, int32 index) noexcept {
    for (usize i = 0; i < sample.ViewCount(); ++i) {
        sample.ViewAt(i)->SetSelectionMode(SelectionModes[index]);
    }
}

void ApplyAlignment(ListsSample& sample, int32 index) noexcept {
    for (usize i = 0; i < sample.ViewCount(); ++i) {
        sample.ViewAt(i)->SetScrollIntoViewAlignment(Alignments[index]);
    }
}

void ApplyWheel(ListsSample& sample, int32 index) noexcept {
    for (usize i = 0; i < sample.ViewCount(); ++i) {
        WarnListsFailure(sample.ViewAt(i)->SetWheelMultiplier(WheelMultipliers[index]),
                         "change the wheel multiplier");
    }
}

void ApplySelectOnNavigation(ListsSample& sample, bool on) noexcept {
    for (usize i = 0; i < sample.ViewCount(); ++i) {
        sample.ViewAt(i)->SetSelectOnNavigation(on);
    }
}

void ApplySelectOnSpace(ListsSample& sample, bool on) noexcept {
    for (usize i = 0; i < sample.ViewCount(); ++i) {
        sample.ViewAt(i)->SetSelectOnSpace(on);
    }
}

void ApplyScrollBarToggle(ListsSample& sample, bool) noexcept {
    ApplyScrollBars(sample);
}

// 상태 글자다: 세 보기(목록·타일·트리)의 고른 수와 항목 수.
void UpdateStatus(GalleryContext& context, ListsSample& sample) noexcept {
    if (!sample.status || !sample.list || !sample.tiles || !sample.tree) {
        return;
    }

    StringBuilder<> text(context.allocator);
    auto formatted = text.TryAppendFormat(
        "Selected: {} / {} / {} · Items: {}", sample.list->SelectedKeys().Size(),
        sample.tiles->SelectedKeys().Size(), sample.tree->SelectedKeys().Size(),
        sample.numbers.Size());
    if (formatted) {
        formatted = context.text.SetText(*sample.status, text.View(), SmallFont);
    }

    WarnListsFailure(formatted, "update its status");
}

// content를 오목 바탕 틀에 담는다(보기 칸 경계가 보이게).
Result<SharedPtr<Element>> Recess(GalleryContext& context,
                                  const SharedPtr<Element>& content) noexcept {
    auto frame = SharedPtr<Frame>::TryMake(context.allocator, context.allocator);
    if (!frame) {
        return Result<SharedPtr<Element>>::Failure(frame.Error());
    }

    auto built = frame.Value()->Construct({.content = content});
    if (built) {
        built = frame.Value()->SetStyleBrush(StyleBrush::Color(ThemeSlot::Recessed));
    }

    if (!built) {
        return Result<SharedPtr<Element>>::Failure(built.Error());
    }

    return Result<SharedPtr<Element>>::Success(frame.Value());
}

} // namespace

Result<ListsPage> BuildListsPage(GalleryContext& context) noexcept {
    Allocator& allocator = context.allocator;
    auto made = SharedPtr<ListsSample>::TryMake(allocator, allocator);
    if (!made) {
        return Result<ListsPage>::Failure(made.Error());
    }

    ListsSample& sample = *made.Value();
    ListsSample* self = made.Value().Get();
    GalleryContext* ctx = &context;
    BuildStatus status;
    for (int32 i = 0; i < NumberItemInitialCount; ++i) {
        auto added = sample.numbers.Add();
        status.Take(added, "Lists items");
    }

    auto tabled = sample.table.Initialize();
    status.Take(tabled, "Lists table");

    // 세 숫자 보기(UE 1563–1615행)다.
    auto listSource = SharedPtr<NumberSource>::TryMake(allocator, sample.numbers, context, false);
    auto tileSource = SharedPtr<NumberSource>::TryMake(allocator, sample.numbers, context, false);
    auto treeSource = SharedPtr<NumberSource>::TryMake(allocator, sample.numbers, context, true);
    if (status.Take(listSource) && status.Take(tileSource) && status.Take(treeSource)) {
        sample.listSource = listSource.Value();
        sample.tileSource = tileSource.Value();
        sample.treeSource = treeSource.Value();
        auto list = SharedPtr<ListView>::TryMake(
            allocator, allocator, SharedPtr<TableRowSource>(sample.listSource).ToSharedRef());
        auto tiles = SharedPtr<TileView>::TryMake(
            allocator, allocator, SharedPtr<TableRowSource>(sample.tileSource).ToSharedRef());
        auto tree = SharedPtr<TreeView>::TryMake(
            allocator, allocator, SharedPtr<TableRowSource>(sample.treeSource).ToSharedRef());
        if (status.Take(list) && status.Take(tiles) && status.Take(tree)) {
            sample.list = list.Value();
            sample.tiles = tiles.Value();
            sample.tree = tree.Value();
            auto sized = sample.tiles->SetTileWidth(NumberTileWidth);
            for (usize i = 0; sized && i < sample.ViewCount(); ++i) {
                ListView& view = *sample.ViewAt(i);
                sized = view.SetRowHeight(NumberRowHeight);
                view.SetSelectionMode(SelectionModes[DefaultSelectionMode]);
            }

            status.Take(sized, "Lists row height");
            // 세 보기 어디서 골라도 상태 글자를 맞춘다.
            for (usize i = 0; i < sample.ViewCount(); ++i) {
                sample.ViewAt(i)->SetOnSelectionChanged(
                    Delegate<void(SelectionCause)>::CreateLambda(
                        [ctx, self](SelectionCause) noexcept { UpdateStatus(*ctx, *self); }));
            }
        }
    }

    // 열 머리 목록(UE SHeaderRow + SMultiColumnTableRow)이다.
    auto shaper = SharedPtr<FontTextShaper>::TryMake(allocator, allocator, context.text);
    if (status.Take(shaper, "Lists header shaper")) {
        auto header = SharedPtr<HeaderRow>::TryMake(allocator, allocator, shaper.Value());
        if (status.Take(header)) {
            sample.header = header.Value();
            auto ready = sample.header->Initialize(NormalFontSize);
            for (usize i = 0; ready && i < ColumnTableColumnCount; ++i) {
                auto column = sample.header->AddColumn(
                    {.id = ColumnIds[i], .label = ColumnLabels[i], .hideable = i != 0});
                ready = column ? Result<void>::Success() : Result<void>::Failure(column.Error());
            }

            status.Take(ready, "Lists header");
        }
    }

    if (status.Ok()) {
        auto columnSource =
            SharedPtr<ColumnSource>::TryMake(allocator, sample.table, context, *sample.header);
        if (status.Take(columnSource)) {
            sample.columnSource = columnSource.Value();
            auto columns = SharedPtr<ListView>::TryMake(
                allocator, allocator, SharedPtr<TableRowSource>(sample.columnSource).ToSharedRef());
            if (status.Take(columns)) {
                sample.columns = columns.Value();
                auto sized = sample.columns->SetRowHeight(NumberRowHeight);
                status.Take(sized, "Lists column rows");
                sample.columns->SetSelectionMode(ListSelectionMode::Multi);
                // 막대 칸만큼 머리 오른쪽을 비운다(38장).
                sample.columns->SetHeaderRow(sample.header);
                sample.header->SetCanSelectColumns(true);
                sample.header->SetOnSort(HeaderRow::SortRequest::CreateLambda(
                    [self](usize column, ColumnSortMode mode) noexcept {
                        for (usize i = 0; i < ColumnTableColumnCount; ++i) {
                            WarnListsFailure(self->header->SetSortMode(
                                                 i, i == column ? mode : ColumnSortMode::None),
                                             "show the sort mode");
                        }

                        self->table.Sort(static_cast<ColumnTableColumn>(column), mode);
                        self->columns->Refresh();
                    }));
                sample.header->SetOnColumnsChanged(
                    Delegate<void()>::CreateLambda([self]() noexcept {
                        for (usize i = 0; i < self->columns->RowCount(); ++i) {
                            self->columns->ChildAt(i)->InvalidateArrangement();
                        }
                    }));
            }
        }
    }

    // 왼쪽 단추(UE Add·Remove)다.
    auto add = MakeTextButton(context, "Add");
    auto remove = MakeTextButton(context, "Remove");
    auto expandAll = MakeTextButton(context, "Expand All");
    auto collapseAll = MakeTextButton(context, "Collapse All");
    if (status.Take(add) && status.Take(remove) && status.Take(expandAll) &&
        status.Take(collapseAll)) {
        // 트리 모두 펼치기·접기(16.5절 — UE STreeView SetItemExpansion 일괄)다.
        sample.expandAll = expandAll.Value();
        sample.collapseAll = collapseAll.Value();
        sample.expandAll->SetOnClicked(Delegate<void()>::CreateLambda(
            [self]() noexcept { WarnListsFailure(self->tree->ExpandAll(), "expand the tree"); }));
        sample.collapseAll->SetOnClicked(
            Delegate<void()>::CreateLambda([self]() noexcept { self->tree->CollapseAll(); }));
        sample.add = add.Value();
        sample.remove = remove.Value();
        sample.add->SetOnClicked(Delegate<void()>::CreateLambda([ctx, self]() noexcept {
            WarnListsFailure(self->numbers.Add(), "add an item");
            self->RefreshViews();
            UpdateStatus(*ctx, *self);
        }));
        sample.remove->SetOnClicked(Delegate<void()>::CreateLambda([ctx, self]() noexcept {
            // 빈 목록에서는 뺄 것이 없다(UE는 빈 배열에서 난수 자리를 고른다).
            if (self->numbers.Size() == 0) {
                return;
            }

            WarnListsFailure(self->numbers.RemoveMiddle(), "remove an item");
            self->RefreshViews();
            UpdateStatus(*ctx, *self);
        }));
    }

    // 오른쪽 설정 칸(39.2절)이다.
    auto selection =
        MakeChoice(context, SelectionModeNames, DefaultSelectionMode, self, ApplySelectionMode);
    auto alignment = MakeChoice(context, AlignmentNames, 0, self, ApplyAlignment);
    auto wheel = MakeChoice(context, WheelNames, 0, self, ApplyWheel);
    auto selectOnNavigation =
        MakeToggle(context, "Select On Navigation", true, self, ApplySelectOnNavigation);
    // UE HandleSpacebarSelection 기본 거짓(26.10절).
    auto selectOnSpace = MakeToggle(context, "Select On Space", false, self, ApplySelectOnSpace);
    auto showBar = MakeToggle(context, "Show Scroll Bar", true, self, ApplyScrollBarToggle);
    auto alwaysShowBar =
        MakeToggle(context, "Always Show Scroll Bar", false, self, ApplyScrollBarToggle);
    auto overlayBar = MakeToggle(context, "Overlay Scroll Bar", false, self, ApplyScrollBarToggle);
    auto scrollToLast = MakeTextButton(context, "Scroll To Last");
    auto scrollToStart = MakeTextButton(context, "Scroll To Start");
    auto scrollToEnd = MakeTextButton(context, "Scroll To End");
    auto statusLabel = MakeText(context, {}, SmallFont, ColorRef::Specified(LabelColor));
    if (status.Take(selection) && status.Take(alignment) && status.Take(wheel) &&
        status.Take(selectOnNavigation) && status.Take(selectOnSpace) && status.Take(showBar) &&
        status.Take(alwaysShowBar) && status.Take(overlayBar) && status.Take(scrollToLast) &&
        status.Take(scrollToStart) && status.Take(scrollToEnd) && status.Take(statusLabel)) {
        sample.selection = selection.Value();
        sample.alignment = alignment.Value();
        sample.wheel = wheel.Value();
        sample.selectOnNavigation = selectOnNavigation.Value();
        sample.selectOnSpace = selectOnSpace.Value();
        sample.showBar = showBar.Value();
        sample.alwaysShowBar = alwaysShowBar.Value();
        sample.overlayBar = overlayBar.Value();
        sample.scrollToLast = scrollToLast.Value();
        sample.scrollToStart = scrollToStart.Value();
        sample.scrollToEnd = scrollToEnd.Value();
        sample.status = statusLabel.Value();
        sample.scrollToLast->SetOnClicked(Delegate<void()>::CreateLambda([self]() noexcept {
            if (self->numbers.Size() == 0) {
                return;
            }

            const auto last = static_cast<uint32>(self->numbers.Size() - 1);
            for (usize i = 0; i < self->ViewCount(); ++i) {
                WarnListsFailure(self->ViewAt(i)->ScrollIndexIntoView(last),
                                 "scroll to the last item");
            }
        }));
        sample.scrollToStart->SetOnClicked(Delegate<void()>::CreateLambda([self]() noexcept {
            for (usize i = 0; i < self->ViewCount(); ++i) {
                WarnListsFailure(self->ViewAt(i)->SetScrollOffset(0), "scroll to the start");
            }
        }));
        sample.scrollToEnd->SetOnClicked(Delegate<void()>::CreateLambda([self]() noexcept {
            for (usize i = 0; i < self->ViewCount(); ++i) {
                WarnListsFailure(self->ViewAt(i)->ScrollToEnd(), "scroll to the end");
            }
        }));
    }

    if (!status.Ok()) {
        return Result<ListsPage>::Failure(status.Error());
    }

    UpdateStatus(context, sample);
    // 배치: [단추 | 세 보기 | 설정] 위, 열 머리 목록 아래.
    auto root = SharedPtr<VerticalStack>::TryMake(allocator, allocator);
    auto top = SharedPtr<HorizontalStack>::TryMake(allocator, allocator);
    auto buttons = SharedPtr<VerticalStack>::TryMake(allocator, allocator);
    auto views = SharedPtr<VerticalStack>::TryMake(allocator, allocator);
    auto settings = SharedPtr<VerticalStack>::TryMake(allocator, allocator);
    auto table = SharedPtr<VerticalStack>::TryMake(allocator, allocator);
    if (!status.Take(root) || !status.Take(top) || !status.Take(buttons) || !status.Take(views) ||
        !status.Take(settings) || !status.Take(table)) {
        return Result<ListsPage>::Failure(status.Error());
    }

    Result<void> built = buttons.Value()->TryAddSlot(sample.add, {.after = ListsSettingGap});
    if (built) {
        built = buttons.Value()->TryAddSlot(sample.remove, {.after = ListsSettingGap});
    }

    if (built) {
        built = buttons.Value()->TryAddSlot(sample.expandAll, {.after = ListsSettingGap});
    }

    if (built) {
        built = buttons.Value()->TryAddSlot(sample.collapseAll, {});
    }

    const SharedPtr<Element> viewElements[] = {sample.list, sample.tiles, sample.tree};
    for (const SharedPtr<Element>& view : viewElements) {
        if (!built) {
            break;
        }

        auto framed = Recess(context, view);
        built = framed ? views.Value()->TryAddSlot(framed.Value(), {.rule = StackSizeRule::Fill,
                                                                    .minSize = ListsViewMinHeight,
                                                                    .after = ListsSettingGap})
                       : Result<void>::Failure(framed.Error());
    }

    // 설정 칸: 제목 + 부품 차례.
    struct Setting {
        StringView title;
        SharedPtr<Element> control;
    };
    const Setting entries[] = {
        {"Selection Mode", sample.selection},
        {{}, sample.selectOnNavigation},
        {{}, sample.selectOnSpace},
        {{}, sample.showBar},
        {{}, sample.alwaysShowBar},
        {{}, sample.overlayBar},
        {"Scroll Into View", sample.alignment},
        {{}, sample.scrollToLast},
        {{}, sample.scrollToStart},
        {{}, sample.scrollToEnd},
        {"Wheel Multiplier", sample.wheel},
        {{}, sample.status},
    };
    for (const Setting& entry : entries) {
        if (built && !entry.title.IsEmpty()) {
            auto title = MakeSectionTitle(context, entry.title);
            built = title ? settings.Value()->TryAddSlot(title.Value(), {.before = ListsSettingGap,
                                                                         .after = ListsSettingGap})
                          : Result<void>::Failure(title.Error());
        }

        if (built) {
            built = settings.Value()->TryAddSlot(entry.control, {.after = ListsSettingGap});
        }
    }

    if (built) {
        built = top.Value()->TryAddSlot(buttons.Value(), {.after = ListsPanelGap});
    }

    if (built) {
        built = top.Value()->TryAddSlot(views.Value(),
                                        {.rule = StackSizeRule::Fill, .after = ListsPanelGap});
    }

    if (built) {
        built = top.Value()->TryAddSlot(
            settings.Value(), {.minSize = ListsSettingsWidth, .maxSize = ListsSettingsWidth});
    }

    if (built) {
        built = table.Value()->TryAddSlot(sample.header, {});
    }

    if (built) {
        built = table.Value()->TryAddSlot(sample.columns, {.rule = StackSizeRule::Fill});
    }

    auto tableFrame =
        built ? Recess(context, table.Value()) : Result<SharedPtr<Element>>::Failure(built.Error());
    if (built && tableFrame) {
        built = root.Value()->TryAddSlot(
            top.Value(),
            {.rule = StackSizeRule::Fill, .weight = ListsTopWeight, .after = ListsPanelGap});
    } else if (built) {
        built = Result<void>::Failure(tableFrame.Error());
    }

    if (built) {
        built = root.Value()->TryAddSlot(
            tableFrame.Value(), {.rule = StackSizeRule::Fill, .minSize = ListsColumnsMinHeight});
    }

    auto padded = built
                      ? PadContent(context, root.Value(),
                                   Vec4{ListsPanelGap, ListsPanelGap, ListsPanelGap, ListsPanelGap})
                      : Result<SharedPtr<Element>>::Failure(built.Error());
    if (!padded) {
        return Result<ListsPage>::Failure(padded.Error());
    }

    return Result<ListsPage>::Success({made.Value(), padded.Value()});
}

} // namespace rocks::ui::gallery
