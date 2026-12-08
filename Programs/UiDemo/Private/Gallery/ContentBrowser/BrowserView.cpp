#include "BrowserView.h"

#include "BrowserAssetRow.h"
#include "BrowserAssetSource.h"
#include "BrowserDetails.h"
#include "BrowserFolderRow.h"
#include "BrowserFolderSource.h"
#include "BrowserScrollPanel.h"
#include "../GalleryWindow.h"
#include "../SampleNames.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Text/Path.h>
#include <Core/Text/StringBuilder.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/Controls/Breadcrumb.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiCore/DragEvent.h>
#include <UiCore/OsFileDragOperation.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/Splitter.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Lists/TileView.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Scrolling/ScrollView.h>

namespace rocks::ui::gallery {

namespace {

constexpr LogCategory LogBrowser{"UiDemo.ContentBrowser"};
// UE SContentBrowser 수치·문구다(26.12절).
constexpr float BrowserSourcesFraction = 0.18f;
constexpr float BrowserTileWidth = 122.0f;
constexpr float BrowserTileHeight = 164.0f;
constexpr float BrowserListRowHeight = 22.0f;
constexpr float BrowserNameColumnWidth = 300.0f;
constexpr float BrowserTypeColumnWidth = 110.0f;
constexpr float BrowserPathColumnWidth = 360.0f;
constexpr float BrowserColumnMinimumWidth = 40.0f;
constexpr Vec2 BrowserToolIconSize{16, 16};
constexpr Vec4 BrowserBarPadding{4, 4, 4, 4};
constexpr float BrowserBarGap = 4.0f;
constexpr StringView SearchHintPrefix = "Search ";
constexpr StringView AssetFileExtension = ".rasset";
constexpr StringView ContentFolderName = "Content";
constexpr VectorImageKey BackIcon = VectorImageKey::FromPath("Common/ChevronLeft");
constexpr VectorImageKey ForwardIcon = VectorImageKey::FromPath("Common/ChevronRight");
// 미룬 이름 편집이 행을 기다리는 최대 프레임 수다.
constexpr uint32 BrowserRenameMaxFrames = 3;
// 끌어 놓은 파일 이름이 겹칠 때 붙여 보는 번호(_1, _2, ...)의 상한이다.
constexpr uint32 BrowserNameSuffixLimit = 10000;

// 실패한 결과를 원인과 함께 경고한다(버리지 않는다 — 조용한 실패 금지).
template <typename T>
void WarnBrowserFailure(const Result<T>& result, StringView action) noexcept {
    if (!result) {
        Log::Warning(LogBrowser, "The content browser could not {Action}: {Error}", action,
                     ErrorCodeName(result.Error()));
    }
}

Platform BrowserClipboard() noexcept {
    return Platform{.readClipboardText = &platform::ReadClipboardText,
                    .writeClipboardText = &platform::WriteClipboardText};
}

StackSlot PaddedSlot() noexcept {
    return {.before = BrowserBarPadding.y,
            .after = BrowserBarPadding.w,
            .crossBefore = BrowserBarPadding.x,
            .crossAfter = BrowserBarPadding.z};
}

} // namespace

BrowserView::BrowserView(Allocator& allocator, GalleryContext& context,
                         SharedPtr<TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), context_(context), shaper_(Move(shaper)),
      model_(allocator), footerText_(allocator), query_(allocator), shown_(allocator),
      history_(allocator) {
}

BrowserView::~BrowserView() noexcept {
    MenuAnchor* anchors[] = {add_.Get(), settings_.Get(), filters_.Get(), contextMenu_.Get()};
    for (MenuAnchor* anchor : anchors) {
        if (anchor) {
            anchor->DisconnectMenu();
        }
    }
}

Result<void> BrowserView::Initialize() noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto seeded = model_.Seed();
    if (!seeded) {
        return seeded;
    }

    auto stack = SharedPtr<VerticalStack>::TryMake(allocator_, allocator_);
    auto menu = MenuAnchor::MakeContextAnchor(allocator_);
    if (!stack || !menu) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    stack_ = stack.Value();
    contextMenu_ = menu.Value();
    contextMenu_->SetMenuFactory(
        MenuAnchor::MenuFactory::CreateRaw(this, &BrowserView::MakeContextMenu));
    auto built = BuildToolbar();
    if (built) {
        built = BuildSources();
    }

    if (built) {
        built = BuildAssetPanel();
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
    WarnBrowserFailure(header_->SetSortMode(BrowserNameColumn, ColumnSortMode::Ascending),
                       "show the name sort");
    SetViewMode(BrowserViewMode::Tiles);
    Navigate(model_.ContentId(), true);
    return Result<void>::Success();
}

Result<SharedPtr<Button>> BrowserView::MakeIconButton(VectorImageKey icon) noexcept {
    auto frame = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    auto button = SharedPtr<Button>::TryMake(allocator_, allocator_);
    if (!frame || !button) {
        return Result<SharedPtr<Button>>::Failure(ErrorCode::OutOfMemory);
    }

    frame.Value()->SetDesiredSize(BrowserToolIconSize);
    auto ready = frame.Value()->SetStyleBrush(
        StyleBrush::Svg(icon, BrowserToolIconSize, ThemeSlot::Foreground));
    if (ready) {
        ready = button.Value()->Construct({.content = frame.Value(),
                                           .style = SimpleButtonStyle(),
                                           .horizontalAlignment = StackAlignment::Center,
                                           .verticalAlignment = StackAlignment::Center});
    }

    return ready ? Move(button) : Result<SharedPtr<Button>>::Failure(ready.Error());
}

Result<SharedPtr<MenuAnchor>> BrowserView::MakeTextMenu(StringView label,
                                                        const ButtonStyle& style) noexcept {
    auto text = MakeText(context_, label);
    auto anchor = SharedPtr<MenuAnchor>::TryMake(allocator_, allocator_);
    if (!text || !anchor) {
        return Result<SharedPtr<MenuAnchor>>::Failure(ErrorCode::OutOfMemory);
    }

    auto ready = anchor.Value()->Construct({.content = text.Value()});
    if (ready) {
        ready = anchor.Value()->SetStyle(style);
    }

    return ready ? Move(anchor) : Result<SharedPtr<MenuAnchor>>::Failure(ready.Error());
}

Result<void> BrowserView::BuildToolbar() noexcept {
    auto bar = SharedPtr<HorizontalStack>::TryMake(allocator_, allocator_);
    auto add = MakeTextMenu("Add", PrimaryButtonStyle());
    auto import = MakeTextButton(context_, "Import", DefaultButtonStyle());
    auto saveAll = MakeTextButton(context_, "Save All", DefaultButtonStyle());
    auto back = MakeIconButton(BackIcon);
    auto forward = MakeIconButton(ForwardIcon);
    auto path = SharedPtr<Breadcrumb>::TryMake(allocator_, allocator_, shaper_);
    auto settings = MakeTextMenu("Settings", SimpleButtonStyle());
    if (!bar || !add || !import || !saveAll || !back || !forward || !path || !settings) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto ready = path.Value()->Initialize(NormalFontSize);
    BrowserView* self = this;
    add.Value()->SetMenuFactory(
        MenuAnchor::MenuFactory::CreateRaw(this, &BrowserView::MakeAddMenu));
    settings.Value()->SetMenuFactory(
        MenuAnchor::MenuFactory::CreateRaw(this, &BrowserView::MakeSettingsMenu));
    settings.Value()->SetPlacement(MenuPlacement::BelowRight);
    import.Value()->SetOnClicked(
        Delegate<void()>::CreateLambda([self]() noexcept { self->Import(); }));
    saveAll.Value()->SetOnClicked(
        Delegate<void()>::CreateLambda([self]() noexcept { self->SaveAll(); }));
    back.Value()->SetOnClicked(
        Delegate<void()>::CreateLambda([self]() noexcept { (void)self->Back(); }));
    forward.Value()->SetOnClicked(
        Delegate<void()>::CreateLambda([self]() noexcept { (void)self->Forward(); }));
    path.Value()->SetOnCrumbClicked(Delegate<void(uint64)>::CreateLambda(
        [self](uint64 folder) noexcept { self->Navigate(static_cast<uint32>(folder), true); }));
    const SharedPtr<Element> fixed[] = {add.Value(), import.Value(), saveAll.Value(), back.Value(),
                                        forward.Value()};
    for (const SharedPtr<Element>& part : fixed) {
        if (ready) {
            ready = bar.Value()->TryAddSlot(
                part, {.after = BrowserBarGap, .alignment = StackAlignment::Center});
        }
    }

    if (ready) {
        ready = bar.Value()->TryAddSlot(
            path.Value(), {.rule = StackSizeRule::Fill, .alignment = StackAlignment::Center});
    }

    if (ready) {
        ready = bar.Value()->TryAddSlot(
            settings.Value(), {.before = BrowserBarGap, .alignment = StackAlignment::Center});
    }

    if (ready) {
        ready = stack_->TryAddSlot(bar.Value(), PaddedSlot());
    }

    if (!ready) {
        return ready;
    }

    add_ = add.Value();
    import_ = import.Value();
    saveAll_ = saveAll.Value();
    back_ = back.Value();
    forward_ = forward.Value();
    path_ = path.Value();
    settings_ = settings.Value();
    return Result<void>::Success();
}

Result<void> BrowserView::BuildSources() noexcept {
    auto source = SharedPtr<BrowserFolderSource>::TryMake(allocator_, *this, context_);
    auto splitter = SharedPtr<Splitter>::TryMake(allocator_, allocator_);
    if (!source || !splitter) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    folderSource_ = source.Value();
    auto tree = SharedPtr<TreeView>::TryMake(allocator_, allocator_, *folderSource_);
    if (!tree) {
        return Result<void>::Failure(tree.Error());
    }

    auto ready = tree.Value()->SetRowHeight(BrowserFolderRowHeight);
    splitter.Value()->SetOrientation(StackDirection::Horizontal);
    if (ready) {
        ready = splitter.Value()->AddSlot(tree.Value(), {.value = BrowserSourcesFraction});
    }

    if (ready) {
        ready = stack_->TryAddSlot(splitter.Value(), Fill(1));
    }

    if (!ready) {
        return ready;
    }

    BrowserView* self = this;
    // 트리에서 고르면 그 폴더로 간다(본체가 고른 것은 다시 가지 않는다).
    tree.Value()->SetOnSelectionChanged(Delegate<void()>::CreateLambda([self]() noexcept {
        if (self->syncingFolders_) {
            return;
        }

        const Optional<uint64> key = self->folders_->SelectedKey();
        if (key && *key != self->current_) {
            self->Navigate(static_cast<uint32>(*key), true);
        }
    }));
    folders_ = tree.Value();
    splitter_ = splitter.Value();
    return Result<void>::Success();
}

Result<void> BrowserView::BuildAssetPanel() noexcept {
    auto right = SharedPtr<VerticalStack>::TryMake(allocator_, allocator_);
    auto filterBar = SharedPtr<HorizontalStack>::TryMake(allocator_, allocator_);
    auto filters = MakeTextMenu("Filters", SimpleButtonStyle());
    auto search =
        SharedPtr<SearchBox>::TryMake(allocator_, allocator_, shaper_, BrowserClipboard());
    auto tileSource = SharedPtr<BrowserAssetSource>::TryMake(allocator_, *this, context_, shaper_,
                                                             BrowserViewMode::Tiles);
    auto listSource = SharedPtr<BrowserAssetSource>::TryMake(allocator_, *this, context_, shaper_,
                                                             BrowserViewMode::List);
    auto listColumn = SharedPtr<VerticalStack>::TryMake(allocator_, allocator_);
    auto tilePanel = SharedPtr<BrowserScrollPanel>::TryMake(allocator_, allocator_);
    auto listPanel = SharedPtr<BrowserScrollPanel>::TryMake(allocator_, allocator_);
    auto details = SharedPtr<BrowserDetails>::TryMake(allocator_, allocator_, context_, shaper_);
    auto listScroll =
        SharedPtr<ScrollView>::TryMake(allocator_, allocator_, StackDirection::Horizontal);
    auto header = SharedPtr<HeaderRow>::TryMake(allocator_, allocator_, shaper_);
    auto footer = MakeText(context_, {}, NormalFont, ColorRef::FromTheme(ThemeSlot::White25));
    if (!right || !filterBar || !filters || !search || !tileSource || !listSource || !listColumn ||
        !listScroll || !tilePanel || !listPanel || !details || !header || !footer) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    tileSource_ = tileSource.Value();
    listSource_ = listSource.Value();
    auto tiles = SharedPtr<TileView>::TryMake(allocator_, allocator_, *tileSource_);
    auto list = SharedPtr<ListView>::TryMake(allocator_, allocator_, *listSource_);
    if (!tiles || !list) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    BrowserView* self = this;
    auto ready = search.Value()->Initialize(
        {.fontSize = NormalFontSize,
         .onTextChanged =
             Delegate<void(StringView)>::CreateLambda([self](StringView text) noexcept {
                 if (!self->query_.TryAssign(text)) {
                     Log::Warning(LogBrowser, "The content browser search could not be stored");
                     return;
                 }

                 self->RefreshAssets();
             })});
    filters.Value()->SetMenuFactory(
        MenuAnchor::MenuFactory::CreateRaw(this, &BrowserView::MakeFiltersMenu));
    if (ready) {
        ready = filterBar.Value()->TryAddSlot(
            filters.Value(), {.after = BrowserBarGap, .alignment = StackAlignment::Center});
    }

    if (ready) {
        ready = filterBar.Value()->TryAddSlot(search.Value(), Fill(1));
    }

    if (ready) {
        ready = header.Value()->Initialize(NormalFontSize, SplitterResizeMode::Independent);
    }

    const HeaderColumnArgs columns[] = {
        {.id = "Name",
         .label = Text::FromValue("Name"),
         .sizing = HeaderColumnSizing::Manual,
         .width = BrowserNameColumnWidth,
         .minWidth = BrowserColumnMinimumWidth,
         .hideable = false},
        {.id = "Type",
         .label = Text::FromValue("Type"),
         .sizing = HeaderColumnSizing::Manual,
         .width = BrowserTypeColumnWidth,
         .minWidth = BrowserColumnMinimumWidth},
        {.id = "Path",
         .label = Text::FromValue("Path"),
         .sizing = HeaderColumnSizing::Manual,
         .width = BrowserPathColumnWidth,
         .minWidth = BrowserColumnMinimumWidth},
    };
    for (const HeaderColumnArgs& column : columns) {
        if (ready) {
            auto added = header.Value()->AddColumn(column);
            ready = added ? Result<void>::Success() : Result<void>::Failure(added.Error());
        }
    }

    if (ready) {
        tiles.Value()->SetSelectionOverlayEnabled(false);
        ready = tiles.Value()->SetTileWidth(BrowserTileWidth, false);
    }

    if (ready) {
        ready = tiles.Value()->SetRowHeight(BrowserTileHeight);
    }

    if (ready) {
        ready = list.Value()->SetRowHeight(BrowserListRowHeight);
    }

    if (ready) {
        ready = listColumn.Value()->TryAddSlot(header.Value(), {});
    }

    if (ready) {
        ready = listColumn.Value()->TryAddSlot(list.Value(), Fill(1));
    }

    if (ready) {
        ready = right.Value()->TryAddSlot(filterBar.Value(), PaddedSlot());
    }

    if (ready) {
        ready = tilePanel.Value()->Initialize(tiles.Value(), *tiles.Value());
    }

    if (ready) {
        ready = right.Value()->TryAddSlot(tilePanel.Value(), Fill(1));
    }

    if (ready) {
        // 열 너비의 합이 보이는 영역을 넘으면 머리와 행을 함께 가로로 스크롤한다.
        ready = listScroll.Value()->TryAddChild(listColumn.Value());
    }

    if (ready) {
        ready = listPanel.Value()->Initialize(listScroll.Value(), *list.Value());
    }

    if (ready) {
        ready = right.Value()->TryAddSlot(listPanel.Value(), Fill(1));
    }

    if (ready) {
        ready = right.Value()->TryAddSlot(footer.Value(), PaddedSlot());
    }

    if (ready) {
        ready = splitter_->AddSlot(right.Value(), {.value = 1.0f - BrowserSourcesFraction});
    }

    if (ready) {
        ready = details.Value()->Initialize();
    }

    if (!ready) {
        return ready;
    }

    header.Value()->SetCanSelectColumns(true);
    header.Value()->SetOnGetColumnContentWidth(
        HeaderRow::ColumnContentWidthQuery::CreateLambda([self](usize column) noexcept {
            return BrowserAssetRow::MeasureListColumn(*self, self->context_, column);
        }));
    header.Value()->SetOnSort(HeaderRow::SortRequest::CreateLambda(
        [self](usize column, ColumnSortMode mode) noexcept { self->ApplySort(column, mode); }));
    header.Value()->SetOnColumnsChanged(Delegate<void()>::CreateLambda([self]() noexcept {
        for (usize i = 0; i < self->list_->RowCount(); ++i) {
            self->list_->ChildAt(i)->InvalidateArrangement();
        }
    }));
    ListView* views[] = {tiles.Value().Get(), list.Value().Get()};
    for (ListView* view : views) {
        view->SetSelectionMode(ListSelectionMode::Multi);
        view->SetOnSelectionChanged(Delegate<void()>::CreateLambda([self]() noexcept {
            if (!self->switchingView_) {
                self->UpdateFooter();
            }
        }));
        // 두 번 누르기: 폴더면 그 폴더로 간다(자산은 편집기가 없어 아무것도 하지 않는다).
        view->SetOnItemDoubleClicked(
            Delegate<void(uint64)>::CreateLambda([self](uint64 key) noexcept {
                const BrowserItem* item = self->model_.Find(static_cast<uint32>(key));
                if (item && item->folder) {
                    self->Navigate(item->id, true);
                }
            }));
    }

    filters_ = filters.Value();
    search_ = search.Value();
    tiles_ = tiles.Value();
    tilePanel_ = tilePanel.Value();
    listPanel_ = listPanel.Value();
    // 자산 판은 폴더 행이 받지 않은 자리에 놓인 OS 파일을 지금 폴더로 받는다(36.10절 DT3).
    BrowserScrollPanel* const panels[] = {tilePanel_.Get(), listPanel_.Get()};
    for (BrowserScrollPanel* panel : panels) {
        panel->SetFileDrop(BrowserScrollPanel::CanDropFiles::CreateLambda([this]() noexcept {
                               const BrowserItem* current = model_.Find(current_);
                               return current && current->folder && current_ != model_.RootId();
                           }),
                           BrowserScrollPanel::DropFilesHandler::CreateLambda(
                               [this](Span<const String> paths) noexcept {
                                   return DropFiles(paths, BrowserNoItem);
                               }));
        panel->SetClearDropFolder(
            BrowserScrollPanel::ClearDropFolder::CreateLambda([this]() noexcept {
                // 바뀌었는지는 쓰지 않는다(바뀌면 그 행이 다시 그린다).
                (void)SetOsFileDropFolder(BrowserNoItem);
            }));
    }

    details_ = details.Value();
    list_ = list.Value();
    listScroll_ = listScroll.Value();
    header_ = header.Value();
    footer_ = footer.Value();
    return Result<void>::Success();
}

BrowserModel& BrowserView::Model() noexcept {
    return model_;
}

const SharedPtr<BrowserDetails>& BrowserView::Details() const noexcept {
    return details_;
}

void BrowserView::SetDetailsDock(DockManager* dock) noexcept {
    detailsDock_ = dock;
}

TreeView* BrowserView::FolderTree() const noexcept {
    return folders_.Get();
}

ListView* BrowserView::AssetView() const noexcept {
    if (mode_ == BrowserViewMode::Tiles) {
        return tiles_.Get();
    }

    return list_.Get();
}

DropHintState BrowserView::AssetDropHint() const noexcept {
    const auto& panel = mode_ == BrowserViewMode::Tiles ? tilePanel_ : listPanel_;
    return panel ? panel->DropHint() : DropHintState::None;
}

DragOverReply BrowserView::OsFileDragOverFolder(const DragEvent& event, uint32 id, bool tree,
                                                bool inside) noexcept {
    if (!event.operation || !event.operation->IsA<OsFileDragOperation>()) {
        return DragOverReply::Unhandled;
    }

    const BrowserItem* item = model_.Find(id);
    if (inside && item && item->folder && id != model_.RootId()) {
        // 바뀌었는지는 쓰지 않는다(바뀌면 해당 행이 다시 그린다).
        (void)SetOsFileDropFolder(id, tree);
        return DragOverReply::Accept;
    }

    // 폴더 카드 밖(타일 여백)·자산 카드·가상 루트다 — 이 행 강조를 지우고 위로 넘긴다.
    OsFileDragLeaveFolder(id, tree);
    return DragOverReply::Unhandled;
}

void BrowserView::OsFileDragLeaveFolder(uint32 id, bool tree) noexcept {
    if (IsOsFileDropTarget(id, tree)) {
        // 강조를 지운다(바뀌면 해당 행이 다시 그린다).
        (void)SetOsFileDropFolder(BrowserNoItem);
    }
}

bool BrowserView::OsFileDropOnFolder(const DragEvent& event, uint32 id, bool tree,
                                     bool inside) noexcept {
    const auto* files = DragOperationCast<OsFileDragOperation>(event.operation.Get());
    if (!files || OsFileDragOverFolder(event, id, tree, inside) != DragOverReply::Accept) {
        return false;
    }

    // 놓으면 강조를 지운다(바뀌면 해당 행이 다시 그린다).
    (void)SetOsFileDropFolder(BrowserNoItem);
    return DropFiles(files->Paths(), id);
}

ScrollBar* BrowserView::AssetScrollBar() const noexcept {
    return mode_ == BrowserViewMode::Tiles ? tilePanel_->Bar() : listPanel_->Bar();
}

HeaderRow* BrowserView::Header() const noexcept {
    return header_.Get();
}

Breadcrumb* BrowserView::Path() const noexcept {
    return path_.Get();
}

SearchBox* BrowserView::Search() const noexcept {
    return search_.Get();
}

MenuAnchor* BrowserView::AddButton() const noexcept {
    return add_.Get();
}

MenuAnchor* BrowserView::FiltersButton() const noexcept {
    return filters_.Get();
}

MenuAnchor* BrowserView::SettingsButton() const noexcept {
    return settings_.Get();
}

MenuAnchor* BrowserView::ContextMenu() const noexcept {
    return contextMenu_.Get();
}

Button* BrowserView::ImportButton() const noexcept {
    return import_.Get();
}

Button* BrowserView::SaveAllButton() const noexcept {
    return saveAll_.Get();
}

Button* BrowserView::BackButton() const noexcept {
    return back_.Get();
}

Button* BrowserView::ForwardButton() const noexcept {
    return forward_.Get();
}

StringView BrowserView::FooterText() const noexcept {
    return footerText_.View();
}

uint32 BrowserView::CurrentFolder() const noexcept {
    return current_;
}

BrowserViewMode BrowserView::ViewMode() const noexcept {
    return mode_;
}

Span<const uint32> BrowserView::Shown() const noexcept {
    return shown_.View();
}

BrowserAssetRow* BrowserView::AssetRowFor(uint64 key) const noexcept {
    ListView* view = AssetView();
    if (!view) {
        return nullptr;
    }

    for (usize i = 0; i < view->ChildCount(); ++i) {
        auto* row = ElementCast<BrowserAssetRow>(view->ChildAt(i));
        if (row && row->Key() == key) {
            return row;
        }
    }

    return nullptr;
}

uint64 BrowserView::AssetKeyAt(Vec2 window) const noexcept {
    ListView* view = AssetView();
    if (!view) {
        return BrowserNoItem;
    }

    for (usize i = 0; i < view->ChildCount(); ++i) {
        auto* row = ElementCast<BrowserAssetRow>(view->ChildAt(i));
        if (row && row->GetGeometry().Contains(window)) {
            return row->Key();
        }
    }

    return BrowserNoItem;
}

uint32 BrowserView::OsFileDropFolder() const noexcept {
    return osFileDropFolder_;
}

bool BrowserView::IsOsFileDropTarget(uint64 key, bool tree) const noexcept {
    return osFileDropFolder_ != BrowserNoItem && key == osFileDropFolder_ &&
           tree == osFileDropTree_;
}

bool BrowserView::SetOsFileDropFolder(uint32 folder, bool tree) noexcept {
    if (osFileDropFolder_ == folder && osFileDropTree_ == tree) {
        return false;
    }

    const uint32 previous = osFileDropFolder_;
    osFileDropFolder_ = folder;
    osFileDropTree_ = tree;
    // 폴더 행이 놓을 곳이면 자산 판 강조를 끈다(활성 강조는 실제 대상 하나 — 36.2.2).
    BrowserScrollPanel* const panels[] = {tilePanel_.Get(), listPanel_.Get()};
    for (BrowserScrollPanel* panel : panels) {
        if (panel) {
            panel->SetDropHintSuppressed(folder != BrowserNoItem);
        }
    }

    ListView* views[] = {AssetView(), folders_.Get()};
    for (ListView* view : views) {
        if (!view) {
            continue;
        }

        for (usize i = 0; i < view->ChildCount(); ++i) {
            Element* child = view->ChildAt(i);
            const auto* asset = ElementCast<BrowserAssetRow>(child);
            const auto* tree = ElementCast<BrowserFolderRow>(child);
            const uint64 key = asset ? asset->Key() : tree ? tree->Key() : BrowserNoItem;
            if (key == previous || key == folder) {
                child->InvalidatePaint();
            }
        }
    }

    return true;
}

void BrowserView::Navigate(uint32 folder, bool record) noexcept {
    const BrowserItem* target = model_.Find(folder);
    if (!target || !target->folder) {
        Log::Warning(LogBrowser, "Content browser folder {Folder} does not exist", folder);
        return;
    }

    if (record) {
        // 이동마다 앞 이력을 자른다(UE 이력).
        while (!history_.IsEmpty() && historyIndex_ + 1 < history_.Size()) {
            (void)history_.TryRemoveAt(history_.Size() - 1);
        }

        if (history_.IsEmpty() || history_[history_.Size() - 1] != folder) {
            if (auto pushed = history_.TryPushBack(folder); !pushed) {
                Log::Warning(LogBrowser, "The content browser history could not grow");
            }
        }

        historyIndex_ = history_.IsEmpty() ? 0 : history_.Size() - 1;
    }

    current_ = folder;
    // 트리: 조상을 펼치고 그 폴더를 고른 뒤 보이게 한다.
    Array<uint32> path(allocator_);
    if (auto found = model_.PathTo(folder, path); found) {
        for (usize i = 0; i + 1 < path.Size(); ++i) {
            WarnBrowserFailure(folders_->SetExpanded(path[i], true), "expand a parent folder");
        }
    } else {
        WarnBrowserFailure(found, "find the folder path");
    }

    syncingFolders_ = true;
    folders_->ClearSelection();
    WarnBrowserFailure(folders_->SetItemSelection(folder, true), "select the folder");
    syncingFolders_ = false;
    auto index = folders_->FindIndex(folder);
    WarnBrowserFailure(index, "find the folder row");
    if (index) {
        WarnBrowserFailure(folders_->ScrollIndexIntoView(index.Value()), "scroll to the folder");
    }

    SyncPath();
    StringBuilder<> hint(allocator_);
    if (hint.TryAppend(SearchHintPrefix) && hint.TryAppend(target->name.View())) {
        WarnBrowserFailure(search_->Box()->Editor().SetHintText(Text::FromValue(hint.View())),
                           "show the search hint");
    } else {
        Log::Warning(LogBrowser, "The content browser search hint could not be formatted");
    }

    tiles_->ClearSelection();
    list_->ClearSelection();
    RefreshAssets();
    UpdateHistoryButtons();
}

bool BrowserView::Back() noexcept {
    // 지워진 폴더는 건너뛴다(PruneHistory가 빼지만 이력과 모델이 어긋나도 막는다).
    for (usize i = historyIndex_; i > 0 && i <= history_.Size(); --i) {
        if (model_.Find(history_[i - 1])) {
            historyIndex_ = i - 1;
            Navigate(history_[historyIndex_], false);
            return true;
        }
    }

    return false;
}

bool BrowserView::Forward() noexcept {
    for (usize i = historyIndex_ + 1; i < history_.Size(); ++i) {
        if (model_.Find(history_[i])) {
            historyIndex_ = i;
            Navigate(history_[historyIndex_], false);
            return true;
        }
    }

    return false;
}

void BrowserView::PruneHistory() noexcept {
    usize kept = 0;
    usize index = 0;
    for (usize i = 0; i < history_.Size(); ++i) {
        const uint32 folder = history_[i];
        const bool alive = model_.Find(folder) != nullptr;
        const bool repeated = kept > 0 && history_[kept - 1] == folder;
        if (alive && !repeated) {
            history_[kept++] = folder;
        }

        // 지금 자리는 그 자리까지 남은 마지막 항목이다.
        if (i == historyIndex_) {
            index = kept > 0 ? kept - 1 : 0;
        }
    }

    while (history_.Size() > kept) {
        if (auto removed = history_.TryRemoveAt(history_.Size() - 1); !removed) {
            Log::Warning(LogBrowser, "The content browser history could not shrink: {Error}",
                         ErrorCodeName(removed.Error()));
            break;
        }
    }

    historyIndex_ =
        history_.IsEmpty() ? 0 : (index < history_.Size() ? index : history_.Size() - 1);
    UpdateHistoryButtons();
}

void BrowserView::UpdateHistoryButtons() noexcept {
    back_->SetEnabled(historyIndex_ > 0);
    forward_->SetEnabled(historyIndex_ + 1 < history_.Size());
}

void BrowserView::SyncPath() noexcept {
    path_->ClearCrumbs();
    Array<uint32> path(allocator_);
    if (!model_.PathTo(current_, path)) {
        Log::Warning(LogBrowser, "The content browser path could not be built");
        return;
    }

    for (const uint32 id : path) {
        const BrowserItem* folder = model_.Find(id);
        if (folder && !path_->PushCrumb(folder->name.View(), id)) {
            Log::Warning(LogBrowser, "A path crumb could not be added");
            return;
        }
    }
}

void BrowserView::SetViewMode(BrowserViewMode mode) noexcept {
    ListView* previous = AssetView();
    const bool changed = mode != mode_;
    const Optional<uint64> anchor =
        changed && previous ? previous->RangeAnchorKey() : Optional<uint64>{};
    switchingView_ = changed;
    mode_ = mode;
    tilePanel_->SetVisibility(mode == BrowserViewMode::Tiles ? Visibility::Visible
                                                             : Visibility::Collapsed);
    listPanel_->SetVisibility(mode == BrowserViewMode::List ? Visibility::Visible
                                                            : Visibility::Collapsed);
    if (changed && previous) {
        ListView* current = AssetView();
        current->ClearSelection();
        for (const uint64 key : previous->SelectedKeys()) {
            WarnBrowserFailure(current->SetItemSelection(key, true), "restore the selection");
        }
    }

    // 타일 보기는 Name 오름차순이다 — 그 밖의 정렬은 되돌린다(D14).
    if (mode == BrowserViewMode::Tiles &&
        (sortColumn_ != BrowserSortColumn::Name || !sortAscending_)) {
        ApplySort(BrowserNameColumn, ColumnSortMode::Ascending);
        if (anchor) {
            WarnBrowserFailure(AssetView()->SetRangeAnchorKey(*anchor),
                               "restore the selection anchor");
        }

        switchingView_ = false;
        return;
    }

    RefreshAssets();
    if (anchor) {
        WarnBrowserFailure(AssetView()->SetRangeAnchorKey(*anchor), "restore the selection anchor");
    }

    switchingView_ = false;
}

void BrowserView::ApplySort(usize column, ColumnSortMode mode) noexcept {
    sortColumn_ = column == BrowserTypeColumn   ? BrowserSortColumn::Type
                  : column == BrowserPathColumn ? BrowserSortColumn::Path
                                                : BrowserSortColumn::Name;
    sortAscending_ = mode != ColumnSortMode::Descending;
    const usize sorted[] = {BrowserNameColumn, BrowserTypeColumn, BrowserPathColumn};
    for (const usize index : sorted) {
        WarnBrowserFailure(
            header_->SetSortMode(index, index == column ? mode : ColumnSortMode::None),
            "show the column sort");
    }

    RefreshAssets();
}

void BrowserView::SetFilter(usize filterIndex, bool enabled) noexcept {
    if (filterIndex >= browser_types::FilterableCount) {
        return;
    }

    const uint32 bit = 1u << filterIndex;
    typeMask_ = enabled ? (typeMask_ | bit) : (typeMask_ & ~bit);
    RefreshAssets();
}

bool BrowserView::IsFilterEnabled(usize filterIndex) const noexcept {
    return filterIndex < browser_types::FilterableCount && ((typeMask_ >> filterIndex) & 1u) != 0;
}

void BrowserView::RefreshAssets() noexcept {
    if (!tiles_ || !list_) {
        return;
    }

    if (auto collected =
            model_.Collect(current_, query_.View(), typeMask_, sortColumn_, sortAscending_, shown_);
        !collected) {
        Log::Warning(LogBrowser, "The content browser items could not be collected: {Error}",
                     ErrorCodeName(collected.Error()));
    }

    tiles_->Refresh();
    list_->Refresh();
    UpdateFooter();
}

void BrowserView::RefreshFolders() noexcept {
    folders_->Refresh();
}

void BrowserView::RevealAsset(uint64 key) noexcept {
    ListView* view = AssetView();
    // 걸러져 보이지 않는 항목은 보일 행이 없다 — 실패가 아니다.
    if (auto index = view ? view->FindIndex(key) : Result<uint32>::Failure(ErrorCode::NotFound)) {
        WarnBrowserFailure(view->ScrollIndexIntoView(index.Value()), "scroll to an item");
    }
}

void BrowserView::UpdateFooter() noexcept {
    ListView* view = AssetView();
    if (!footer_ || !view) {
        return;
    }

    const usize count = shown_.Size();
    const usize selected = view->SelectedKeys().Size();
    if (details_ && !switchingView_) {
        const BrowserItem* item =
            selected == 1 ? model_.Find(static_cast<uint32>(view->SelectedKeys()[0])) : nullptr;
        StringBuilder<> path(allocator_);
        if (item && !model_.AppendFolderPath(item->id, path)) {
            Log::Warning(LogBrowser, "The selected asset path could not be shown");
        }

        if (auto shownDetails = details_->Show(item, path.View(), selected); !shownDetails) {
            Log::Warning(LogBrowser, "The selected asset details could not be shown: {Error}",
                         ErrorCodeName(shownDetails.Error()));
        }
    }

    // UE SAssetView::GetAssetCountText(6020–6045행) 문구다.
    StringBuilder<> text(allocator_);
    Result<void> written = Result<void>::Success();
    if (selected == 0) {
        written = count == 1 ? text.TryAppend("1 item") : text.TryAppendFormat("{} items", count);
    } else {
        written = count == 1 ? text.TryAppendFormat("1 item ({} selected)", selected)
                             : text.TryAppendFormat("{} items ({} selected)", count, selected);
    }

    if (!written || !footerText_.TryAssign(text.View())) {
        Log::Warning(LogBrowser, "The content browser footer could not be formatted");
        return;
    }

    if (auto shownText = context_.text.SetText(*footer_, footerText_.View(), NormalFont);
        !shownText) {
        Log::Warning(LogBrowser, "The content browser footer could not be shown: {Error}",
                     ErrorCodeName(shownText.Error()));
    }
}

bool BrowserView::ValidateName(uint64 key, StringView text, Text& error) noexcept {
    StringBuilder<> scratch(allocator_);
    const StringView message = model_.ValidateName(static_cast<uint32>(key), text, scratch);
    if (message.IsEmpty()) {
        return true;
    }

    error = Text::FromValue(message);
    return false;
}

void BrowserView::CommitRename(uint64 key, StringView text, TextCommitReason reason) noexcept {
    const BrowserItem* item = model_.Find(static_cast<uint32>(key));
    if (reason == TextCommitReason::Cleared || !item || item->name.View() == text) {
        return;
    }

    const bool folder = item->folder;
    if (auto renamed = model_.Rename(static_cast<uint32>(key), text); !renamed) {
        Log::Warning(LogBrowser, "Content browser item {Key} could not be renamed: {Error}", key,
                     ErrorCodeName(renamed.Error()));
        return;
    }

    if (folder) {
        RefreshFolders();
        SyncPath();
    }

    // 확정은 행 배치 중(초점 잃음)에도 오므로 보이기는 다시 채운 다음 프레임에 한다.
    RefreshAssets();
    pendingReveal_ = key;
    ScheduleDeferred();
}

void BrowserView::BeginRename(uint32 user, bool deferred) noexcept {
    ListView* view = AssetView();
    if (!view || view->SelectedKeys().Size() != 1) {
        return;
    }

    const uint64 key = view->SelectedKeys()[0];
    // 고정 폴더(All·Content)는 이름을 바꾸지 않는다.
    if (model_.IsFixed(static_cast<uint32>(key))) {
        return;
    }

    RevealAsset(key);
    BrowserAssetRow* row = deferred ? nullptr : AssetRowFor(key);
    if (row) {
        row->Label()->EnterEditingMode(user);
        return;
    }

    SchedulePendingRename(key, user);
}

void BrowserView::SchedulePendingRename(uint64 key, uint32 user) noexcept {
    pendingRename_ = key;
    pendingRenameUser_ = user;
    pendingRenameFrames_ = 0;
    ScheduleDeferred();
}

void BrowserView::ScheduleDeferred() noexcept {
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
        Log::Warning(LogBrowser,
                     "The deferred content browser work could not be scheduled: {Error}",
                     ErrorCodeName(timer.Error()));
        pendingReveal_.Reset();
        pendingRename_.Reset();
        return;
    }

    deferredTimer_ = Move(timer.Value());
}

void BrowserView::RunDeferred() noexcept {
    if (pendingReveal_) {
        const uint64 key = *pendingReveal_;
        pendingReveal_.Reset();
        RevealAsset(key);
    }

    if (pendingRename_) {
        // 행은 다시 채운 뒤의 배치에서 생긴다 — 그때까지 프레임마다 본다.
        ListView* view = AssetView();
        BrowserAssetRow* row =
            view && !view->IsRefreshPending() ? AssetRowFor(*pendingRename_) : nullptr;
        if (row) {
            pendingRename_.Reset();
            row->Label()->EnterEditingMode(pendingRenameUser_);
        } else if (++pendingRenameFrames_ > BrowserRenameMaxFrames) {
            Log::Warning(LogBrowser, "Content browser item {Key} has no visible row to rename",
                         *pendingRename_);
            pendingRename_.Reset();
        }
    }

    if (!pendingReveal_ && !pendingRename_) {
        deferredTimer_.Reset();
    }
}

void BrowserView::CreateItem(const BrowserAssetType& type, uint32 user) noexcept {
    auto created = model_.Create(current_, type);
    if (!created) {
        Log::Warning(LogBrowser, "A {Type} could not be created: {Error}", type.name,
                     ErrorCodeName(created.Error()));
        return;
    }

    if (&type == &browser_types::Folder) {
        RefreshFolders();
    }

    RefreshAssets();
    ListView* view = AssetView();
    view->ClearSelection();
    WarnBrowserFailure(view->SetItemSelection(created.Value(), true), "select the new item");
    RevealAsset(created.Value());
    // 새 항목은 바로 이름 편집이다 — 행은 다음 배치에서 생긴다.
    SchedulePendingRename(created.Value(), user);
}

void BrowserView::Import() noexcept {
    // 견본에는 파일 대화상자가 없다 — 지금 폴더에 Texture를 더한다(26.12절).
    auto created = model_.Create(current_, browser_types::Texture);
    if (!created) {
        Log::Warning(LogBrowser, "The import could not add a texture: {Error}",
                     ErrorCodeName(created.Error()));
        return;
    }

    const BrowserItem* item = model_.Find(created.Value());
    Log::Info(LogBrowser, "Import added {Name} (the sample has no file dialog)",
              item ? item->name.View() : StringView{});
    RefreshAssets();
    ListView* view = AssetView();
    view->ClearSelection();
    WarnBrowserFailure(view->SetItemSelection(created.Value(), true), "select the import");
    RevealAsset(created.Value());
}

bool BrowserView::DropFiles(Span<const String> paths, uint32 folder) noexcept {
    const uint32 destination = folder == BrowserNoItem ? current_ : folder;
    const BrowserItem* target = model_.Find(destination);
    if (!target || !target->folder || destination == model_.RootId()) {
        return false;
    }

    uint32 last = BrowserNoItem;
    usize imported = 0;
    for (const String& path : paths) {
        const StringView text = path.View();
        const auto fileName = Path::FileName(text);
        const auto baseName = Path::BaseFileName(text);
        const auto extensionPart = Path::Extension(text);
        if (!fileName || !baseName || !extensionPart || fileName.Value().IsEmpty()) {
            Log::Warning(LogBrowser, "A dropped path has no file name and was skipped: {Path}",
                         text);
            continue;
        }

        // 점으로 시작하는 이름(".config")은 이름 전체를 쓰고 확장자가 없다고 본다.
        const bool dotName = baseName.Value().IsEmpty();
        const StringView stem = dotName ? fileName.Value() : baseName.Value();
        const StringView extension = dotName ? StringView{} : extensionPart.Value();
        const auto is = [extension](StringView value) noexcept {
            return CompareNamesNoCase(extension, value) == 0;
        };
        const BrowserAssetType* type = nullptr;
        if (is("png") || is("jpg") || is("jpeg") || is("tga") || is("bmp") || is("webp")) {
            type = &browser_types::Texture;
        } else if (is("fbx") || is("gltf") || is("glb") || is("obj")) {
            type = &browser_types::StaticMesh;
        } else if (is("wav") || is("ogg") || is("mp3") || is("flac")) {
            type = &browser_types::Sound;
        } else if (is("ttf") || is("otf")) {
            type = &browser_types::Font;
        } else if (is("csv")) {
            type = &browser_types::DataTable;
        } else if (is("json")) {
            type = &browser_types::DataAsset;
        }

        if (!type) {
            if (extension.IsEmpty()) {
                Log::Warning(LogBrowser,
                             "A dropped file has no extension and is shown as a data asset: {Path}",
                             text);
            } else {
                Log::Warning(LogBrowser,
                             "A dropped file has an unknown extension '{Extension}' and is shown "
                             "as a data asset: {Path}",
                             extension, text);
            }

            type = &browser_types::DataAsset;
        }

        auto created = model_.Create(destination, *type);
        if (!created) {
            Log::Warning(LogBrowser, "A dropped showcase item could not be created: {Error}",
                         ErrorCodeName(created.Error()));
            continue;
        }

        StringBuilder<> name(allocator_);
        StringBuilder<> error(allocator_);
        bool renamed = false;
        for (uint32 suffix = 0; suffix < BrowserNameSuffixLimit; ++suffix) {
            name.Clear();
            const auto built =
                suffix == 0 ? name.TryAppend(stem) : name.TryAppendFormat("{}_{}", stem, suffix);
            if (!built) {
                break;
            }

            if (model_.ValidateName(created.Value(), name.View(), error).IsEmpty()) {
                renamed = static_cast<bool>(model_.Rename(created.Value(), name.View()));
                break;
            }
        }

        if (!renamed) {
            Log::Warning(LogBrowser, "A dropped showcase item could not be named: {Path}", text);
            WarnBrowserFailure(model_.Remove(created.Value()), "remove the unnamed dropped item");
            continue;
        }

        last = created.Value();
        ++imported;
    }

    if (last != BrowserNoItem) {
        if (destination != current_) {
            Navigate(destination, true);
        } else {
            RefreshAssets();
        }

        ListView* view = AssetView();
        view->ClearSelection();
        WarnBrowserFailure(view->SetItemSelection(last, true), "select the dropped item");
        RevealAsset(last);
    }

    Log::Info(LogBrowser, "Added {Count} showcase items from dropped files", imported);
    return imported != 0;
}

void BrowserView::SaveAll() noexcept {
    model_.SaveAll();
    RefreshAssets();
}

void BrowserView::DeleteSelection() noexcept {
    ListView* view = AssetView();
    if (!view || view->SelectedKeys().IsEmpty()) {
        return;
    }

    Array<uint64> keys(allocator_);
    Array<uint32> currentPath(allocator_);
    if (!keys.TryAppend(view->SelectedKeys()) || !model_.PathTo(current_, currentPath)) {
        Log::Warning(LogBrowser, "The content browser selection could not be copied for delete");
        return;
    }

    view->ClearSelection();
    bool folderRemoved = false;
    for (const uint64 key : keys) {
        const BrowserItem* item = model_.Find(static_cast<uint32>(key));
        // 고정 폴더(All·Content)는 지우지 않는다(메뉴에서도 꺼져 있다). 앞 폴더와 함께 이미 지워진
        // 항목은 건너뛴다.
        if (!item || model_.IsFixed(item->id)) {
            continue;
        }

        folderRemoved = folderRemoved || item->folder;
        if (auto removed = model_.Remove(static_cast<uint32>(key)); !removed) {
            Log::Warning(LogBrowser, "Content browser item {Key} could not be deleted: {Error}",
                         key, ErrorCodeName(removed.Error()));
        }
    }

    if (folderRemoved) {
        RefreshFolders();
        PruneHistory();
    }

    // 지금 폴더가 지워졌으면 남은 가장 가까운 조상으로 간다.
    if (!model_.Find(current_)) {
        for (usize i = currentPath.Size(); i > 0; --i) {
            if (model_.Find(currentPath[i - 1])) {
                Navigate(currentPath[i - 1], true);
                return;
            }
        }
    }

    RefreshAssets();
}

Result<void> BrowserView::OpenContextMenu(Vec2 local, uint64 key, uint32 user) noexcept {
    menuKey_ = key;
    menuUser_ = user;
    return contextMenu_->OpenAt(local, user, FocusCause::Pointer);
}

void BrowserView::CopyToClipboard(StringView text) noexcept {
    if (auto written = platform::WriteClipboardText(text); !written) {
        Log::Warning(LogBrowser, "The clipboard could not be written: {Error}",
                     ErrorCodeName(written.Error()));
    }
}

Result<SharedPtr<Element>> BrowserView::MakeAddMenu() noexcept {
    auto context = MenuContext::ForElement(allocator_, *this, shaper_, *add_);
    if (!context) {
        return Result<SharedPtr<Element>>::Failure(context.Error());
    }

    BrowserView* self = this;
    MenuBuilder menu(context.Value(), add_.Get());
    menu.BeginSection();
    // 메뉴를 연 사용자가 새 항목의 이름 편집 초점을 받는다(Add 버튼을 누른 사용자).
    const uint32 user = add_->ActivatingUser();
    menu.AddEntry(Text::FromValue("New Folder"),
                  {.execute = Delegate<void()>::CreateLambda([self, user]() noexcept {
                       self->CreateItem(browser_types::Folder, user);
                   })});
    menu.BeginSection(Text::FromValue("Create Basic Asset"));
    for (const BrowserAssetType* type : browser_types::Creatable) {
        menu.AddEntry(Text::FromValue(type->name),
                      {.execute = Delegate<void()>::CreateLambda(
                           [self, type, user]() noexcept { self->CreateItem(*type, user); }),
                       .icon = type->icon});
    }

    auto panel = menu.MakePanel();
    return panel ? Result<SharedPtr<Element>>::Success(panel.Value())
                 : Result<SharedPtr<Element>>::Failure(panel.Error());
}

Result<SharedPtr<Element>> BrowserView::MakeFiltersMenu() noexcept {
    auto context = MenuContext::ForElement(allocator_, *this, shaper_, *filters_);
    if (!context) {
        return Result<SharedPtr<Element>>::Failure(context.Error());
    }

    BrowserView* self = this;
    MenuBuilder menu(context.Value(), filters_.Get());
    menu.BeginSection(Text::FromValue("Filters"));
    for (usize i = 0; i < browser_types::FilterableCount; ++i) {
        menu.AddEntry(Text::FromValue(browser_types::Filterable[i]->name),
                      {.execute = Delegate<void()>::CreateLambda(
                           [self, i]() noexcept { self->SetFilter(i, !self->IsFilterEnabled(i)); }),
                       .isChecked = Delegate<bool()>::CreateLambda(
                           [self, i]() noexcept { return self->IsFilterEnabled(i); }),
                       .check = MenuCheckKind::Check});
    }

    auto panel = menu.MakePanel();
    return panel ? Result<SharedPtr<Element>>::Success(panel.Value())
                 : Result<SharedPtr<Element>>::Failure(panel.Error());
}

Result<SharedPtr<Element>> BrowserView::MakeSettingsMenu() noexcept {
    auto context = MenuContext::ForElement(allocator_, *this, shaper_, *settings_);
    if (!context) {
        return Result<SharedPtr<Element>>::Failure(context.Error());
    }

    BrowserView* self = this;
    MenuBuilder menu(context.Value(), settings_.Get());
    menu.BeginSection(Text::FromValue("View Type"));
    const auto mode = [self](BrowserViewMode value) noexcept -> MenuAction {
        return {.execute = Delegate<void()>::CreateLambda(
                    [self, value]() noexcept { self->SetViewMode(value); }),
                .isChecked = Delegate<bool()>::CreateLambda(
                    [self, value]() noexcept { return self->mode_ == value; }),
                .check = MenuCheckKind::Radio};
    };
    menu.AddEntry(Text::FromValue("Tiles"), mode(BrowserViewMode::Tiles));
    menu.AddEntry(Text::FromValue("List"), mode(BrowserViewMode::List));
    menu.BeginSection(Text::FromValue("Panels"));
    menu.AddEntry(Text::FromValue("Details"),
                  {.execute = Delegate<void()>::CreateLambda([self]() noexcept {
                       if (!self->detailsDock_) {
                           return;
                       }

                       using Tabs = GalleryWindow;
                       if (self->detailsDock_->IsOpen(Tabs::DetailsTab)) {
                           WarnBrowserFailure(self->detailsDock_->CloseTab(Tabs::DetailsTab),
                                              "close the details panel");
                       } else {
                           WarnBrowserFailure(self->detailsDock_->Dock(
                                                  Tabs::DetailsTab, Tabs::BrowserAssetsTab,
                                                  DockSide::Right, Tabs::BrowserDetailsFraction),
                                              "open the details panel");
                       }
                   }),
                   .isChecked = Delegate<bool()>::CreateLambda([self]() noexcept {
                       return self->detailsDock_ &&
                              self->detailsDock_->IsOpen(GalleryWindow::DetailsTab);
                   }),
                   .check = MenuCheckKind::Check});
    auto panel = menu.MakePanel();
    return panel ? Result<SharedPtr<Element>>::Success(panel.Value())
                 : Result<SharedPtr<Element>>::Failure(panel.Error());
}

Result<SharedPtr<Element>> BrowserView::MakeContextMenu() noexcept {
    auto context = MenuContext::ForElement(allocator_, *this, shaper_, *contextMenu_);
    if (!context) {
        return Result<SharedPtr<Element>>::Failure(context.Error());
    }

    BrowserView* self = this;
    const uint32 user = menuUser_;
    const BrowserItem* item =
        menuKey_ == BrowserNoItem ? nullptr : model_.Find(static_cast<uint32>(menuKey_));
    MenuBuilder menu(context.Value(), contextMenu_.Get());
    menu.BeginSection();
    if (!item) {
        // 빈 자리: 새 폴더와 Add 메뉴의 자산 항목이다.
        menu.AddEntry(Text::FromValue("New Folder"),
                      {.execute = Delegate<void()>::CreateLambda([self, user]() noexcept {
                           self->CreateItem(browser_types::Folder, user);
                       })});
        menu.AddSeparator();
        for (const BrowserAssetType* type : browser_types::Creatable) {
            menu.AddEntry(Text::FromValue(type->name),
                          {.execute = Delegate<void()>::CreateLambda(
                               [self, type, user]() noexcept { self->CreateItem(*type, user); }),
                           .icon = type->icon});
        }
    } else {
        // 고정 폴더(All·Content)는 이름 바꾸기·지우기가 꺼져 있다.
        const bool fixed = model_.IsFixed(item->id);
        const auto editable = [fixed]() noexcept {
            return Delegate<bool()>::CreateLambda([fixed]() noexcept { return !fixed; });
        };
        menu.AddEntry(Text::FromValue("Rename"),
                      {.execute = Delegate<void()>::CreateLambda(
                           [self, user]() noexcept { self->BeginRename(user, true); }),
                       .canExecute = editable()},
                      KeyChord{input::Key::F2});
        menu.AddEntry(Text::FromValue("Delete"),
                      {.execute = Delegate<void()>::CreateLambda(
                           [self]() noexcept { self->DeleteSelection(); }),
                       .canExecute = editable()},
                      KeyChord{input::Key::Delete});
        menu.AddSeparator();
        if (item->folder) {
            menu.AddEntry(Text::FromValue("Save All"),
                          {.execute = Delegate<void()>::CreateLambda(
                               [self]() noexcept { self->SaveAll(); })});
        } else {
            const uint32 id = item->id;
            menu.AddEntry(Text::FromValue("Show in Folder View"),
                          {.execute = Delegate<void()>::CreateLambda([self, id]() noexcept {
                               self->Navigate(self->model_.ParentOf(id), true);
                               ListView* view = self->AssetView();
                               WarnBrowserFailure(view->SetItemSelection(id, true),
                                                  "select the shown item");
                               self->RevealAsset(id);
                           })});
            menu.AddEntry(
                Text::FromValue("Copy Reference"),
                {.execute = Delegate<void()>::CreateLambda([self, id]() noexcept {
                     // Material'/Game/StarterContent/Materials/M_Brick.M_Brick' 꼴이다.
                     const BrowserItem* asset = self->model_.Find(id);
                     StringBuilder<> text(self->allocator_);
                     if (asset && text.TryAppend(asset->type->name) && text.TryAppend("'") &&
                         self->model_.AppendFolderPath(id, text) &&
                         text.TryAppendFormat("/{}.{}'", asset->name.View(), asset->name.View())) {
                         self->CopyToClipboard(text.View());
                     }
                 })});
            menu.AddEntry(
                Text::FromValue("Copy File Path"),
                {.execute = Delegate<void()>::CreateLambda([self, id]() noexcept {
                     // 프로젝트 기준 Content/.../이름.rasset이다.
                     Array<uint32> path(self->allocator_);
                     const BrowserItem* asset = self->model_.Find(id);
                     StringBuilder<> text(self->allocator_);
                     if (!asset || !self->model_.PathTo(asset->parent, path) ||
                         !text.TryAppend(ContentFolderName)) {
                         return;
                     }

                     for (usize i = 2; i < path.Size(); ++i) {
                         const BrowserItem* folder = self->model_.Find(path[i]);
                         if (!folder || !text.TryAppend("/") ||
                             !text.TryAppend(folder->name.View())) {
                             return;
                         }
                     }

                     if (text.TryAppendFormat("/{}{}", asset->name.View(), AssetFileExtension)) {
                         self->CopyToClipboard(text.View());
                     }
                 })});
        }
    }

    auto panel = menu.MakePanel();
    return panel ? Result<SharedPtr<Element>>::Success(panel.Value())
                 : Result<SharedPtr<Element>>::Failure(panel.Error());
}

KeyReply BrowserView::OnKeyEvent(const KeyEvent& key) noexcept {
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

PointerReply BrowserView::OnPointerEvent(const PointerEvent& event) noexcept {
    ListView* view = AssetView();
    if (!view || event.source != PointerSource::Mouse ||
        event.button != input::MouseButton::Right ||
        (event.type != PointerEventType::Down && event.type != PointerEventType::Up) ||
        !view->GetGeometry().Contains(event.position)) {
        return Element::OnPointerEvent(event);
    }

    if (event.type == PointerEventType::Up) {
        // 누른 항목이 선택돼 있지 않으면 그것만 고른다.
        const uint64 key = AssetKeyAt(event.position);
        if (key != BrowserNoItem && !view->IsSelected(key)) {
            view->ClearSelection();
            WarnBrowserFailure(view->SetItemSelection(key, true), "select the pressed item");
        }

        AffineTransform2D inverse;
        if (GetGeometry().render.TryInverse(inverse)) {
            if (auto opened = OpenContextMenu(inverse.Apply(event.position), key, event.userId);
                !opened) {
                Log::Warning(LogBrowser, "The content browser menu could not open: {Error}",
                             ErrorCodeName(opened.Error()));
            }
        }
    }

    return {.handled = true};
}

Vec2 BrowserView::ComputeDesiredSize(float) const noexcept {
    return stack_ ? stack_->GetDesiredSize() : Vec2{};
}

Result<void> BrowserView::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!stack_) {
        return Result<void>::Success();
    }

    auto arranged =
        stack_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}));
    if (arranged) {
        arranged =
            contextMenu_->ArrangeIfNeeded(geometry.MakeChild({}, {1, 0, 0, 1, 0, 0}, {}, {}));
    }

    return arranged;
}

} // namespace rocks::ui::gallery
