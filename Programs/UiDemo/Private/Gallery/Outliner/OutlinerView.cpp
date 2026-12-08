#include "OutlinerView.h"

#include "OutlinerRow.h"
#include "OutlinerRowSource.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <PlatformWindow/Clipboard.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/UiTimer.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Popups/MenuAnchor.h>

namespace rocks::ui::gallery {

namespace {

constexpr LogCategory LogOutliner{"UiDemo.Outliner"};
// UE SSceneOutliner 수치·문구다(26.11절).
constexpr StringView OutlinerSearchHint = "Search...";
constexpr float OutlinerEyeColumnWidth = 24.0f;
constexpr float OutlinerTypeColumnWidth = 120.0f;
constexpr Vec2 OutlinerSettingsIconSize{16, 16};
constexpr Vec4 OutlinerBarPadding{4, 4, 4, 4};
constexpr float OutlinerBarGap = 4.0f;
constexpr VectorImageKey OutlinerSettingsIcon = VectorImageKey::FromPath("Common/Settings");
// 미룬 이름 편집이 행을 기다리는 최대 프레임 수다(보이기 → 배치 → 다음 프레임이면 충분하다).
constexpr uint32 PendingRenameMaxFrames = 3;

// 실패한 결과를 원인과 함께 경고한다(버리지 않는다 — 조용한 실패 금지).
template <typename T>
void WarnOutlinerFailure(const Result<T>& result, StringView action) noexcept {
    if (!result) {
        Log::Warning(LogOutliner, "The outliner could not {Action}: {Error}", action,
                     ErrorCodeName(result.Error()));
    }
}

Platform DesktopClipboard() noexcept {
    return Platform{.readClipboardText = &platform::ReadClipboardText,
                    .writeClipboardText = &platform::WriteClipboardText};
}

} // namespace

OutlinerView::OutlinerView(Allocator& allocator, GalleryContext& context,
                           SharedPtr<TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), context_(context), shaper_(Move(shaper)),
      model_(allocator), footerText_(allocator), expandedBeforeFilter_(allocator) {
}

OutlinerView::~OutlinerView() noexcept {
    if (contextMenu_) {
        contextMenu_->DisconnectMenu();
    }

    if (settings_) {
        settings_->DisconnectMenu();
    }
}

Result<void> OutlinerView::Initialize() noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto seeded = model_.Seed();
    auto source = seeded
                      ? SharedPtr<OutlinerRowSource>::TryMake(allocator_, *this, context_, shaper_)
                      : Result<SharedPtr<OutlinerRowSource>>::Failure(seeded.Error());
    auto stack = SharedPtr<VerticalStack>::TryMake(allocator_, allocator_);
    auto footer = MakeText(context_, {}, NormalFont, ColorRef::FromTheme(ThemeSlot::White25));
    auto menu = MenuAnchor::MakeContextAnchor(allocator_);
    if (!source || !stack || !footer || !menu) {
        return Result<void>::Failure(!source ? source.Error() : ErrorCode::OutOfMemory);
    }

    source_ = source.Value();
    stack_ = stack.Value();
    footer_ = footer.Value();
    contextMenu_ = menu.Value();
    contextMenu_->SetMenuFactory(
        MenuAnchor::MenuFactory::CreateRaw(this, &OutlinerView::MakeContextMenu));
    auto built = BuildTopBar();
    if (built) {
        built = BuildHeader();
    }

    if (built) {
        built = BuildTree();
    }

    if (built) {
        built = stack_->TryAddSlot(footer_, {.before = OutlinerBarPadding.y,
                                             .after = OutlinerBarPadding.w,
                                             .crossBefore = OutlinerBarPadding.x,
                                             .crossAfter = OutlinerBarPadding.z});
    }

    if (built) {
        built = TryAddChild(stack_);
    }

    if (built) {
        built = TryAddChild(contextMenu_);
    }

    if (!built) {
        return built;
    }

    initialized_ = true;
    // 처음은 이름 오름차순, 모두 펼침이다(UE 기본 정렬·폴더 펼침).
    SetSortByName(true);
    if (auto expanded = tree_->ExpandAll(); !expanded) {
        Log::Warning(LogOutliner, "The outliner tree could not expand: {Error}",
                     ErrorCodeName(expanded.Error()));
    }

    UpdateFooter();
    return Result<void>::Success();
}

Result<void> OutlinerView::BuildTopBar() noexcept {
    auto bar = SharedPtr<HorizontalStack>::TryMake(allocator_, allocator_);
    auto search =
        SharedPtr<SearchBox>::TryMake(allocator_, allocator_, shaper_, DesktopClipboard());
    auto icon = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    auto settings = SharedPtr<MenuAnchor>::TryMake(allocator_, allocator_);
    if (!bar || !search || !icon || !settings) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    OutlinerView* self = this;
    auto ready = search.Value()->Initialize(
        {.hint = Text::FromValue(OutlinerSearchHint),
         .fontSize = NormalFontSize,
         .onTextChanged = Delegate<void(StringView)>::CreateLambda(
             [self](StringView text) noexcept { self->ApplyFilter(text); })});
    icon.Value()->SetDesiredSize(OutlinerSettingsIconSize);
    if (ready) {
        ready = icon.Value()->SetStyleBrush(
            StyleBrush::Svg(OutlinerSettingsIcon, OutlinerSettingsIconSize, ThemeSlot::Foreground));
    }

    if (ready) {
        ready = settings.Value()->Construct(
            {.content = icon.Value(),
             .makeMenu = MenuAnchor::MenuFactory::CreateRaw(this, &OutlinerView::MakeSettingsMenu),
             .placement = MenuPlacement::BelowRight});
    }

    if (ready) {
        ready = settings.Value()->SetThemeStyle(SimpleButtonStyleName, SimpleButtonStyle);
    }

    if (ready) {
        ready = bar.Value()->TryAddSlot(search.Value(), Fill(1));
    }

    if (ready) {
        ready = bar.Value()->TryAddSlot(
            settings.Value(), {.before = OutlinerBarGap, .alignment = StackAlignment::Center});
    }

    if (ready) {
        ready = stack_->TryAddSlot(bar.Value(), {.before = OutlinerBarPadding.y,
                                                 .after = OutlinerBarPadding.w,
                                                 .crossBefore = OutlinerBarPadding.x,
                                                 .crossAfter = OutlinerBarPadding.z});
    }

    if (!ready) {
        return ready;
    }

    search_ = search.Value();
    settings_ = settings.Value();
    return Result<void>::Success();
}

Result<void> OutlinerView::BuildHeader() noexcept {
    auto header = SharedPtr<HeaderRow>::TryMake(allocator_, allocator_, shaper_);
    if (!header) {
        return Result<void>::Failure(header.Error());
    }

    HeaderRow& row = *header.Value();
    auto ready = row.Initialize(NormalFontSize);
    if (ready) {
        auto added = row.AddColumn({.id = "Visible",
                                    .sizing = HeaderColumnSizing::Fixed,
                                    .width = OutlinerEyeColumnWidth,
                                    .sortable = false,
                                    .hideable = false});
        ready = added ? Result<void>::Success() : Result<void>::Failure(added.Error());
    }

    if (ready) {
        auto added = row.AddColumn({.id = "ItemLabel", .label = Text::FromValue("Item Label")});
        ready = added ? Result<void>::Success() : Result<void>::Failure(added.Error());
    }

    if (ready) {
        auto added = row.AddColumn({.id = "Type",
                                    .label = Text::FromValue("Type"),
                                    .sizing = HeaderColumnSizing::Fixed,
                                    .width = OutlinerTypeColumnWidth});
        ready = added ? Result<void>::Success() : Result<void>::Failure(added.Error());
    }

    if (ready) {
        ready = stack_->TryAddSlot(header.Value(), {});
    }

    if (!ready) {
        return ready;
    }

    OutlinerView* self = this;
    row.SetCanSelectColumns(true);
    row.SetOnSort(HeaderRow::SortRequest::CreateLambda(
        [self](usize column, ColumnSortMode mode) noexcept { self->ApplySort(column, mode); }));
    // 열 폭·보이기가 바뀌면 행이 칸을 다시 놓는다(행 자리는 그대로라 스스로 다시 놓지 않는다).
    row.SetOnColumnsChanged(Delegate<void()>::CreateLambda([self]() noexcept {
        if (!self->tree_) {
            return;
        }

        for (usize i = 0; i < self->tree_->RowCount(); ++i) {
            self->tree_->ChildAt(i)->InvalidateArrangement();
        }
    }));
    header_ = header.Value();
    return Result<void>::Success();
}

Result<void> OutlinerView::BuildTree() noexcept {
    auto tree = SharedPtr<TreeView>::TryMake(allocator_, allocator_, *source_);
    if (!tree) {
        return Result<void>::Failure(tree.Error());
    }

    TreeView& view = *tree.Value();
    auto ready = view.SetRowHeight(OutlinerRowHeight);
    if (ready) {
        ready = stack_->TryAddSlot(tree.Value(), Fill(1));
    }

    if (!ready) {
        return ready;
    }

    OutlinerView* self = this;
    view.SetSelectionMode(ListSelectionMode::Multi);
    view.SetOnSelectionChanged(
        Delegate<void()>::CreateLambda([self]() noexcept { self->UpdateFooter(); }));
    // 두 번 누르기: 폴더·World는 펼치기·접기(UE 폴더 항목), 액터는 아무것도 하지 않는다(26.11절).
    view.SetOnItemDoubleClicked(Delegate<void(uint64)>::CreateLambda([self](uint64 key) noexcept {
        const OutlinerItem* item = self->model_.Find(static_cast<uint32>(key));
        if (item && item->kind != OutlinerItemKind::Actor) {
            self->ToggleExpansion(key);
        }
    }));
    tree_ = tree.Value();
    // 막대 칸만큼 열 머리 오른쪽을 비워 머리와 행 칸을 맞춘다(UE SetAssociatedVerticalScrollBar).
    tree_->SetHeaderRow(header_);
    return Result<void>::Success();
}

OutlinerModel& OutlinerView::Model() noexcept {
    return model_;
}

TreeView* OutlinerView::Tree() const noexcept {
    return tree_.Get();
}

SearchBox* OutlinerView::Search() const noexcept {
    return search_.Get();
}

HeaderRow* OutlinerView::Header() const noexcept {
    return header_.Get();
}

MenuAnchor* OutlinerView::SettingsButton() const noexcept {
    return settings_.Get();
}

MenuAnchor* OutlinerView::ContextMenu() const noexcept {
    return contextMenu_.Get();
}

StringView OutlinerView::FooterText() const noexcept {
    return footerText_.View();
}

OutlinerRow* OutlinerView::RowFor(uint64 key) const noexcept {
    if (!tree_) {
        return nullptr;
    }

    for (usize i = 0; i < tree_->ChildCount(); ++i) {
        auto* row = ElementCast<OutlinerRow>(tree_->ChildAt(i));
        if (row && row->Key() == key) {
            return row;
        }
    }

    return nullptr;
}

uint64 OutlinerView::RowKeyAt(Vec2 window) const noexcept {
    if (!tree_) {
        return OutlinerNoItem;
    }

    for (usize i = 0; i < tree_->ChildCount(); ++i) {
        auto* row = ElementCast<OutlinerRow>(tree_->ChildAt(i));
        if (row && row->GetGeometry().Contains(window)) {
            return row->Key();
        }
    }

    return OutlinerNoItem;
}

void OutlinerView::ToggleVisibility(uint64 key) noexcept {
    const auto id = static_cast<uint32>(key);
    model_.SetHidden(id, !model_.IsHidden(id));
    RefreshTree();
}

void OutlinerView::ToggleExpansion(uint64 key) noexcept {
    if (!tree_) {
        return;
    }

    if (auto set = tree_->SetExpanded(key, !tree_->IsExpanded(key)); !set) {
        Log::Warning(LogOutliner, "Outliner item {Key} could not be expanded: {Error}", key,
                     ErrorCodeName(set.Error()));
    }
}

bool OutlinerView::ValidateName(uint64 key, StringView text, Text& error) noexcept {
    const StringView message = model_.ValidateName(static_cast<uint32>(key), text);
    if (message.IsEmpty()) {
        return true;
    }

    error = Text::FromValue(message);
    return false;
}

void OutlinerView::CommitRename(uint64 key, StringView text, TextCommitReason reason) noexcept {
    const OutlinerItem* item = model_.Find(static_cast<uint32>(key));
    // 취소(Esc·초점 잃음의 검사 실패)는 원래 이름으로 온다 — 바꿀 것이 없다.
    if (reason == TextCommitReason::Cleared || !item || item->label.View() == text) {
        return;
    }

    if (auto renamed = model_.Rename(static_cast<uint32>(key), text); !renamed) {
        Log::Warning(LogOutliner, "Outliner item {Key} could not be renamed: {Error}", key,
                     ErrorCodeName(renamed.Error()));
        return;
    }

    // 정렬 규칙대로 다시 놓고, 스크롤은 그대로 둔 채 그 항목이 보이게 한다(D5). 확정은 행 배치
    // 중(초점 잃음)에도 오므로 보이기는 다시 채운 다음 프레임에 한다.
    RefreshTree();
    pendingReveal_ = key;
    ScheduleDeferred();
}

void OutlinerView::BeginRename(uint32 user, bool deferred) noexcept {
    if (!tree_ || tree_->SelectedKeys().Size() != 1) {
        return;
    }

    const uint64 key = tree_->SelectedKeys()[0];
    if (key == model_.WorldId()) {
        return;
    }

    RevealKey(key);
    OutlinerRow* row = deferred ? nullptr : RowFor(key);
    if (row) {
        row->Label()->EnterEditingMode(user);
        return;
    }

    SchedulePendingRename(key, user);
}

void OutlinerView::SchedulePendingRename(uint64 key, uint32 user) noexcept {
    pendingRename_ = key;
    pendingRenameUser_ = user;
    pendingRenameFrames_ = 0;
    ScheduleDeferred();
}

void OutlinerView::ScheduleDeferred() noexcept {
    if (deferredTimer_) {
        return;
    }

    Application* app = Application::Find(*this);
    const SharedPtr<Element> self = Parent() ? Parent()->FindChild(this) : SharedPtr<Element>{};
    auto timer = app && self
                     ? app->StartFrameTimer(self, Delegate<void(double)>::CreateLambda(
                                                      [this](double) noexcept { RunDeferred(); }))
                     : Result<SharedPtr<UiTimer>>::Failure(ErrorCode::NotReady);
    if (!timer) {
        Log::Warning(LogOutliner, "The deferred outliner work could not be scheduled: {Error}",
                     ErrorCodeName(timer.Error()));
        pendingReveal_.Reset();
        pendingRename_.Reset();
        return;
    }

    deferredTimer_ = Move(timer.Value());
}

void OutlinerView::RunDeferred() noexcept {
    if (pendingReveal_) {
        const uint64 key = *pendingReveal_;
        pendingReveal_.Reset();
        RevealKey(key);
    }

    if (pendingRename_) {
        // 행은 다시 채운 뒤의 배치에서 생긴다 — 그때까지 프레임마다 본다.
        OutlinerRow* row = tree_ && !tree_->IsRefreshPending() ? RowFor(*pendingRename_) : nullptr;
        if (row) {
            pendingRename_.Reset();
            row->Label()->EnterEditingMode(pendingRenameUser_);
        } else if (++pendingRenameFrames_ > PendingRenameMaxFrames) {
            Log::Warning(LogOutliner, "Outliner item {Key} has no visible row to rename",
                         *pendingRename_);
            pendingRename_.Reset();
        }
    }

    if (!pendingReveal_ && !pendingRename_) {
        deferredTimer_.Reset();
    }
}

void OutlinerView::DeleteSelection() noexcept {
    if (!tree_) {
        return;
    }

    Array<uint64> keys(allocator_);
    if (!keys.TryAppend(tree_->SelectedKeys())) {
        Log::Warning(LogOutliner, "The outliner selection could not be copied for delete");
        return;
    }

    tree_->ClearSelection();
    for (const uint64 key : keys) {
        if (key == model_.WorldId()) {
            continue;
        }

        if (auto removed = model_.Remove(static_cast<uint32>(key)); !removed) {
            Log::Warning(LogOutliner, "Outliner item {Key} could not be deleted: {Error}", key,
                         ErrorCodeName(removed.Error()));
        }
    }

    RefreshTree();
}

void OutlinerView::CreateFolder(uint64 target, uint32 user) noexcept {
    if (!tree_) {
        return;
    }

    const OutlinerItem* owner = model_.Find(static_cast<uint32>(target));
    const uint32 parent =
        owner && owner->kind != OutlinerItemKind::Actor ? owner->id : model_.WorldId();
    auto folder = model_.AddFolder(parent);
    if (!folder) {
        Log::Warning(LogOutliner, "A folder could not be created: {Error}",
                     ErrorCodeName(folder.Error()));
        return;
    }

    WarnOutlinerFailure(tree_->SetExpanded(parent, true), "expand the new folder's parent");
    RefreshTree();
    tree_->ClearSelection();
    WarnOutlinerFailure(tree_->SetItemSelection(folder.Value(), true), "select the new folder");
    RevealKey(folder.Value());
    // 새 폴더는 바로 이름 편집이다(UE FCreateFolder) — 행은 다음 배치에서 생긴다.
    SchedulePendingRename(folder.Value(), user);
}

Result<void> OutlinerView::OpenContextMenu(Vec2 local, uint64 key, uint32 user) noexcept {
    if (!contextMenu_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    menuKey_ = key;
    menuUser_ = user;
    return contextMenu_->OpenAt(local, user, FocusCause::Pointer);
}

Result<SharedPtr<Element>> OutlinerView::MakeContextMenu() noexcept {
    auto context = MenuContext::ForElement(allocator_, *this, shaper_, *contextMenu_);
    if (!context) {
        return Result<SharedPtr<Element>>::Failure(context.Error());
    }

    MenuBuilder menu(context.Value(), contextMenu_.Get());
    const OutlinerItem* item =
        menuKey_ == OutlinerNoItem ? nullptr : model_.Find(static_cast<uint32>(menuKey_));
    const uint32 user = menuUser_;
    const uint64 key = menuKey_;
    OutlinerView* self = this;
    // 항목마다 새 동작을 만든다(Delegate는 항목이 가진다).
    const auto createFolder = [self, key, user]() noexcept {
        return Delegate<void()>::CreateLambda(
            [self, key, user]() noexcept { self->CreateFolder(key, user); });
    };
    const auto expandAll = [self]() noexcept {
        return Delegate<void()>::CreateLambda([self]() noexcept {
            WarnOutlinerFailure(self->tree_->ExpandAll(), "expand all items");
        });
    };
    const auto collapseAll = [self]() noexcept {
        return Delegate<void()>::CreateLambda([self]() noexcept { self->tree_->CollapseAll(); });
    };
    const auto rename = [self, user]() noexcept {
        return Delegate<void()>::CreateLambda(
            [self, user]() noexcept { self->BeginRename(user, true); });
    };
    const auto remove = [self]() noexcept {
        return Delegate<void()>::CreateLambda([self]() noexcept { self->DeleteSelection(); });
    };
    menu.BeginSection();
    if (!item || item->kind == OutlinerItemKind::World) {
        // World·빈 자리다.
        menu.AddEntry(Text::FromValue("Create Folder"), {.execute = createFolder()});
        if (item) {
            menu.AddSeparator();
            menu.AddEntry(Text::FromValue("Expand All"), {.execute = expandAll()});
            menu.AddEntry(Text::FromValue("Collapse All"), {.execute = collapseAll()});
        }
    } else if (item->kind == OutlinerItemKind::Folder) {
        menu.AddEntry(Text::FromValue("Rename"), {.execute = rename()}, KeyChord{input::Key::F2});
        menu.AddEntry(Text::FromValue("Delete"), {.execute = remove()},
                      KeyChord{input::Key::Delete});
        menu.AddSeparator();
        menu.AddEntry(Text::FromValue("Create Sub Folder"), {.execute = createFolder()});
        menu.AddEntry(Text::FromValue("Expand All"), {.execute = expandAll()});
        menu.AddEntry(Text::FromValue("Collapse All"), {.execute = collapseAll()});
    } else {
        menu.AddEntry(Text::FromValue("Rename"), {.execute = rename()}, KeyChord{input::Key::F2});
        menu.AddEntry(Text::FromValue("Delete"), {.execute = remove()},
                      KeyChord{input::Key::Delete});
        menu.AddSeparator();
        menu.AddEntry(Text::FromValue(model_.IsHidden(item->id) ? "Show" : "Hide"),
                      {.execute = Delegate<void()>::CreateLambda(
                           [self, key]() noexcept { self->ToggleVisibility(key); })});
    }

    auto panel = menu.MakePanel();
    if (!panel) {
        return Result<SharedPtr<Element>>::Failure(panel.Error());
    }

    return Result<SharedPtr<Element>>::Success(panel.Value());
}

Result<SharedPtr<Element>> OutlinerView::MakeSettingsMenu() noexcept {
    auto context = MenuContext::ForElement(allocator_, *this, shaper_, *settings_);
    if (!context) {
        return Result<SharedPtr<Element>>::Failure(context.Error());
    }

    OutlinerView* self = this;
    MenuBuilder menu(context.Value(), settings_.Get());
    menu.BeginSection();
    menu.AddEntry(Text::FromValue("Sort by Name"),
                  {.execute = Delegate<void()>::CreateLambda(
                       [self]() noexcept { self->SetSortByName(!self->model_.IsSorted()); }),
                   .isChecked = Delegate<bool()>::CreateLambda(
                       [self]() noexcept { return self->model_.IsSorted(); }),
                   .check = MenuCheckKind::Check});
    menu.AddEntry(Text::FromValue("Show Type Column"),
                  {.execute = Delegate<void()>::CreateLambda([self]() noexcept {
                       HeaderRow& header = *self->header_;
                       WarnOutlinerFailure(
                           header.SetColumnVisible(OutlinerTypeColumn,
                                                   !header.IsColumnVisible(OutlinerTypeColumn)),
                           "toggle the type column");
                   }),
                   .isChecked = Delegate<bool()>::CreateLambda([self]() noexcept {
                       return self->header_->IsColumnVisible(OutlinerTypeColumn);
                   }),
                   .check = MenuCheckKind::Check});
    auto panel = menu.MakePanel();
    if (!panel) {
        return Result<SharedPtr<Element>>::Failure(panel.Error());
    }

    return Result<SharedPtr<Element>>::Success(panel.Value());
}

void OutlinerView::ApplyFilter(StringView query) noexcept {
    if (!tree_) {
        return;
    }

    const bool wasFiltering = model_.IsFiltering();
    if (!wasFiltering && !query.IsEmpty()) {
        // 검색 전 펼침을 기억한다(지우면 되돌린다 — UE와 같다).
        expandedBeforeFilter_.Clear();
        for (const OutlinerItem& item : model_.Items()) {
            if (tree_->IsExpanded(item.id) && !expandedBeforeFilter_.TryPushBack(item.id)) {
                Log::Warning(LogOutliner, "The outliner expansion could not be remembered");
                break;
            }
        }
    }

    if (auto filtered = model_.SetFilter(query); !filtered) {
        Log::Warning(LogOutliner, "The outliner filter could not be applied: {Error}",
                     ErrorCodeName(filtered.Error()));
        return;
    }

    RefreshTree();
    if (model_.IsFiltering()) {
        WarnOutlinerFailure(tree_->ExpandAll(), "expand the filtered items");
    } else if (wasFiltering) {
        tree_->CollapseAll();
        for (const uint64 key : expandedBeforeFilter_) {
            WarnOutlinerFailure(tree_->SetExpanded(key, true), "restore an expanded item");
        }
    }

    WarnOutlinerFailure(tree_->SetScrollOffset(0), "scroll to the top");
}

void OutlinerView::ApplySort(usize column, ColumnSortMode mode) noexcept {
    if (column != OutlinerLabelColumn && column != OutlinerTypeColumn) {
        return;
    }

    const OutlinerSortColumn sortColumn =
        column == OutlinerTypeColumn ? OutlinerSortColumn::Type : OutlinerSortColumn::Label;
    model_.SetSort(true, sortColumn, mode != ColumnSortMode::Descending);
    WarnOutlinerFailure(header_->SetSortMode(OutlinerLabelColumn, column == OutlinerLabelColumn
                                                                      ? mode
                                                                      : ColumnSortMode::None),
                        "show the label sort");
    WarnOutlinerFailure(header_->SetSortMode(OutlinerTypeColumn, column == OutlinerTypeColumn
                                                                     ? mode
                                                                     : ColumnSortMode::None),
                        "show the type sort");
    RefreshTree();
}

void OutlinerView::SetSortByName(bool enabled) noexcept {
    model_.SetSort(enabled, OutlinerSortColumn::Label, true);
    WarnOutlinerFailure(header_->SetSortMode(OutlinerLabelColumn, enabled
                                                                      ? ColumnSortMode::Ascending
                                                                      : ColumnSortMode::None),
                        "show the label sort");
    WarnOutlinerFailure(header_->SetSortMode(OutlinerTypeColumn, ColumnSortMode::None),
                        "clear the type sort");
    RefreshTree();
}

void OutlinerView::RefreshTree() noexcept {
    if (tree_) {
        tree_->Refresh();
    }

    UpdateFooter();
}

void OutlinerView::RevealKey(uint64 key) noexcept {
    if (!tree_) {
        return;
    }

    // 거른 목록에 없거나 접힌 폴더 아래면 보일 행이 없다 — 실패가 아니다.
    if (auto found = tree_->FindIndex(key)) {
        WarnOutlinerFailure(tree_->ScrollIndexIntoView(found.Value()), "scroll to an item");
    }
}

void OutlinerView::UpdateFooter() noexcept {
    if (!footer_ || !tree_) {
        return;
    }

    const OutlinerActorCounts counts = model_.CountActors();
    uint32 selected = 0;
    for (const uint64 key : tree_->SelectedKeys()) {
        const OutlinerItem* item = model_.Find(static_cast<uint32>(key));
        selected += item && item->kind == OutlinerItemKind::Actor ? 1u : 0u;
    }

    // UE ActorBrowsingMode.cpp 354–383행 문구다.
    StringBuilder<> text(allocator_);
    Result<void> written = Result<void>::Success();
    if (!model_.IsFiltering()) {
        written = selected == 0
                      ? text.TryAppendFormat("{} actors", counts.shown)
                      : text.TryAppendFormat("{} actors ({} selected)", counts.shown, selected);
    } else if (counts.shown == 0) {
        written = text.TryAppendFormat("No matching actors ({} total)", counts.total);
    } else if (selected != 0) {
        written = text.TryAppendFormat("Showing {} of {} actors ({} selected)", counts.shown,
                                       counts.total, selected);
    } else {
        written = text.TryAppendFormat("Showing {} of {} actors", counts.shown, counts.total);
    }

    if (!written || !footerText_.TryAssign(text.View())) {
        Log::Warning(LogOutliner, "The outliner footer could not be formatted");
        return;
    }

    if (auto shown = context_.text.SetText(*footer_, footerText_.View(), NormalFont); !shown) {
        Log::Warning(LogOutliner, "The outliner footer could not be shown: {Error}",
                     ErrorCodeName(shown.Error()));
    }
}

KeyReply OutlinerView::OnKeyEvent(const KeyEvent& key) noexcept {
    if (key.input.type == input::InputEventType::KeyDown) {
        if (key.input.key == input::Key::F2) {
            BeginRename(key.user, false);
            return KeyReply::Handled();
        }

        if (key.input.key == input::Key::Delete) {
            DeleteSelection();
            return KeyReply::Handled();
        }
    }

    return Element::OnKeyEvent(key);
}

PointerReply OutlinerView::OnPointerEvent(const PointerEvent& event) noexcept {
    // 문맥 메뉴는 트리 영역(행·빈 자리)에서만 연다 — 검색 줄·열 머리·바닥 줄은 제 메뉴가 있다(UE
    // SSceneOutliner OnContextMenuOpening이 트리에 걸린다).
    if (!tree_ || event.source != PointerSource::Mouse ||
        event.button != input::MouseButton::Right ||
        (event.type != PointerEventType::Down && event.type != PointerEventType::Up) ||
        !tree_->GetGeometry().Contains(event.position)) {
        return Element::OnPointerEvent(event);
    }

    if (event.type == PointerEventType::Up) {
        // 누른 항목이 선택돼 있지 않으면 그것만 고른다(UE 오른쪽 누름 선택).
        const uint64 key = RowKeyAt(event.position);
        if (key != OutlinerNoItem && !tree_->IsSelected(key)) {
            tree_->ClearSelection();
            WarnOutlinerFailure(tree_->SetItemSelection(key, true), "select the pressed item");
        }

        AffineTransform2D inverse;
        if (GetGeometry().render.TryInverse(inverse)) {
            if (auto opened = OpenContextMenu(inverse.Apply(event.position), key, event.userId);
                !opened) {
                Log::Warning(LogOutliner, "The outliner menu could not open: {Error}",
                             ErrorCodeName(opened.Error()));
            }
        }
    }

    return {.handled = true};
}

Vec2 OutlinerView::ComputeDesiredSize(float) const noexcept {
    return stack_ ? stack_->GetDesiredSize() : Vec2{};
}

Result<void> OutlinerView::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!stack_) {
        return Result<void>::Success();
    }

    auto arranged =
        stack_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}));
    // 문맥 메뉴 자리 anchor는 원점에 크기 0이다(지점은 OpenAt이 준다 — 26.9절).
    if (arranged) {
        arranged =
            contextMenu_->ArrangeIfNeeded(geometry.MakeChild({}, {1, 0, 0, 1, 0, 0}, {}, {}));
    }

    return arranged;
}

} // namespace rocks::ui::gallery
