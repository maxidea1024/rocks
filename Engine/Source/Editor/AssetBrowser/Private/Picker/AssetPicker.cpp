#include "AssetPicker.h"

#include "../Model/AssetBrowserAssetLookup.h"
#include "../AssetBrowserLog.h"
#include "../Views/AssetBrowserAssetRow.h"
#include "../Views/AssetBrowserAssetSource.h"
#include "../Views/AssetBrowserClipboard.h"
#include "../Views/AssetBrowserDragStart.h"
#include "../Views/AssetBrowserScrollPanel.h"
#include "../Views/AssetBrowserTexts.h"
#include "../Views/AssetBrowserViewMetrics.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/DragDrop/AssetDragOperation.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>
#include <UiCore/KeyEvent.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Lists/TileView.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// 부모 사슬을 따라 올라가는 상한이다(형식 등록부 순환 방어 — 종류 등록부와 같은 값).
constexpr uint32 PickerBaseWalkLimit = 64;
// 검색 줄·바닥줄 여백이다(Asset Browser 막대와 같은 값).
constexpr float PickerBarPadding = 4.0f;

ui::StackSlot PickerPaddedSlot() noexcept {
    return {.before = PickerBarPadding,
            .after = PickerBarPadding,
            .crossBefore = PickerBarPadding,
            .crossAfter = PickerBarPadding};
}

void WarnPicker(const Result<void>& result, StringView action) noexcept {
    if (!result) {
        Log::Warning(LogAssetBrowser, "The asset picker could not {Action} ({Error})", action,
                     ErrorCodeName(result.Error()));
    }
}

} // namespace

AssetPicker::AssetPicker(Allocator& allocator, EditorAssetSession& session, TypeRegistry* types,
                         const AssetKindRegistry* kinds, SharedPtr<ui::TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), session_(session), types_(types), kinds_(kinds),
      shaper_(Move(shaper)), model_(allocator), allowed_(allocator), cells_(allocator),
      search_(allocator), shown_(allocator), shownIds_(allocator) {
}

AssetPicker::~AssetPicker() noexcept = default;

Result<void> AssetPicker::Initialize(AssetPickerConfig&& config) noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!allowed_.TryAppend(config.types)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    config_ = Move(config);
    // 빌린 span은 Initialize 뒤로 쥐지 않는다(복사본 allowed_를 쓴다).
    config_.types = {};
    if (auto built = BuildParts(); !built) {
        return built;
    }

    if (config_.refresh != nullptr) {
        auto token = SharedPtr<LifetimeToken>::TryMake(allocator_);
        if (!token) {
            return Result<void>::Failure(token.Error());
        }

        token_ = Move(token.Value());
        *config_.refresh =
            AssetPickerRefresh::CreateWeakLambda(token_, [this]() noexcept { RefreshList(); });
        config_.refresh = nullptr;
    }

    initialized_ = true;
    Rebuild();
    if (!config_.initialSelection.IsNull()) {
        if (auto selected = SelectAsset(config_.initialSelection); !selected) {
            // 처음 고름이 목록에 없으면(걸러짐·사라짐) 고르지 않는다(UE와 같다).
            Log::Info(LogAssetBrowser, "The asset picker initial selection is not listed ({Error})",
                      ErrorCodeName(selected.Error()));
        }
    }

    return Result<void>::Success();
}

Result<void> AssetPicker::BuildParts() noexcept {
    const AssetBrowserViewMode mode = config_.view == AssetPickerViewMode::Tile
                                          ? AssetBrowserViewMode::Tiles
                                          : AssetBrowserViewMode::List;
    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto search =
        SharedPtr<ui::SearchBox>::TryMake(allocator_, allocator_, shaper_, AssetBrowserClipboard());
    auto source = SharedPtr<AssetBrowserAssetSource>::TryMake(allocator_, *this, mode);
    auto panel = SharedPtr<AssetBrowserScrollPanel>::TryMake(allocator_, allocator_);
    auto footer = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    if (!stack || !search || !source || !panel || !footer) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    source_ = source.Value();
    Result<SharedPtr<ui::ListView>> view =
        Result<SharedPtr<ui::ListView>>::Failure(ErrorCode::OutOfMemory);
    if (mode == AssetBrowserViewMode::Tiles) {
        auto tiles = SharedPtr<ui::TileView>::TryMake(allocator_, allocator_, *source_);
        if (tiles) {
            const AssetTileMetrics metrics = AssetTileMetricsOf(ThumbnailSize());
            auto sized = tiles.Value()->SetTileWidth(metrics.Width(), false);
            if (sized) {
                sized = tiles.Value()->SetRowHeight(metrics.Height());
            }

            view = sized ? Result<SharedPtr<ui::ListView>>::Success(tiles.Value())
                         : Result<SharedPtr<ui::ListView>>::Failure(sized.Error());
        }
    } else {
        auto list = SharedPtr<ui::ListView>::TryMake(allocator_, allocator_, *source_);
        if (list) {
            auto sized = list.Value()->SetRowHeight(AssetBrowserListRowHeight);
            view = sized ? Result<SharedPtr<ui::ListView>>::Success(list.Value())
                         : Result<SharedPtr<ui::ListView>>::Failure(sized.Error());
        }
    }

    if (!view) {
        return Result<void>::Failure(view.Error());
    }

    AssetPicker* self = this;
    auto ready = search.Value()->Initialize(
        {.fontSize = ui::NormalFontSize,
         .onTextChanged = Delegate<void(StringView)>::CreateLambda(
             [self](StringView text) noexcept { self->SetSearch(text); })});
    if (ready) {
        ready = stack.Value()->TryAddSlot(search.Value(), PickerPaddedSlot());
    }

    if (ready) {
        ready = panel.Value()->Initialize(view.Value(), *view.Value());
    }

    if (ready) {
        ready = stack.Value()->TryAddSlot(panel.Value(), ui::Fill(1));
    }

    if (ready) {
        ready = stack.Value()->TryAddSlot(footer.Value(), PickerPaddedSlot());
    }

    if (ready) {
        ready = TryAddChild(stack.Value());
    }

    if (!ready) {
        return ready;
    }

    ui::ListView& list = *view.Value();
    // 타일은 카드를 스스로 칠한다.
    if (mode == AssetBrowserViewMode::Tiles) {
        list.SetRowPainting(ui::ListRowPainting::TextColor);
    } else {
        list.SetRowStyle(AssetListRowStyle());
    }

    list.SetSelectionMode(config_.selection == AssetPickerSelectionMode::Single
                              ? ui::ListSelectionMode::Single
                              : ui::ListSelectionMode::Multi);
    list.SetOnSelectionChanged(
        Delegate<void(ui::SelectionCause)>::CreateLambda([self](ui::SelectionCause) noexcept {
            self->UpdateFooter();
            if (!self->selecting_) {
                self->Notify(self->config_.onSelected);
            }
        }));
    list.SetOnItemDoubleClicked(
        Delegate<void(uint64)>::CreateLambda([self](uint64) noexcept { self->Confirm(); }));
    if (config_.allowDragging) {
        list.SetOnRowDragDetected(
            ui::ListView::RowDragHandler::CreateRaw(this, &AssetPicker::BeginAssetDrag));
    }

    footer.Value()->SetColor(ui::ColorRef{ui::ColorSource::SubduedForeground});
    stack_ = stack.Value();
    searchBox_ = search.Value();
    view_ = view.Value();
    panel_ = panel.Value();
    footer_ = footer.Value();
    return Result<void>::Success();
}

void AssetPicker::Rebuild() noexcept {
    kindsRevision_ = kinds_ != nullptr ? kinds_->Revision() : 0;
    if (auto rebuilt = model_.Rebuild(session_, types_, kinds_); !rebuilt) {
        Log::Warning(LogAssetBrowser, "The asset picker could not read the asset index ({Error})",
                     ErrorCodeName(rebuilt.Error()));
    }

    CollectAllowedCells();
    Refresh();
}

void AssetPicker::RebuildIfStale() noexcept {
    // 색인이나 종류 등록부(형식 칸·이름·아이콘)가 바뀌었으면 다시 짓는다.
    if (initialized_ && (model_.Revision() != session_.Revision() ||
                         (kinds_ != nullptr && kinds_->Revision() != kindsRevision_))) {
        Rebuild();
    }
}

void AssetPicker::CollectAllowedCells() noexcept {
    cells_.Clear();
    if (allowed_.IsEmpty()) {
        return;
    }

    for (uint32 cell = 0; cell < model_.TypeCount(); ++cell) {
        // 형식 칸 타입에서 부모로 올라가며 허용 타입을 찾는다(파생 포함 — UE bRecursiveClasses).
        TypeId current = model_.Type(cell).id;
        bool matched = false;
        for (uint32 step = 0; !matched && step < PickerBaseWalkLimit && current != TypeId{};
             ++step) {
            for (const TypeId& type : allowed_) {
                matched = matched || type == current;
            }

            if (matched || types_ == nullptr) {
                break;
            }

            auto lease = types_->Acquire(current);
            if (!lease) {
                break;
            }

            current = lease.Value().Schema().baseType;
        }

        if (matched && !cells_.TryPushBack(cell)) {
            Log::Warning(LogAssetBrowser, "The asset picker type filter could not be built");
            cells_.Clear();
            return;
        }
    }
}

void AssetPicker::Refresh() noexcept {
    if (!view_) {
        return;
    }

    Array<uint64> selected(allocator_);
    if (!selected.TryAppend(view_->SelectedKeys())) {
        Log::Warning(LogAssetBrowser, "The asset picker selection could not be kept");
    }

    shown_.Clear();
    shownIds_.Clear();
    // 허용 타입이 있는데 맞는 형식 칸이 없으면 빈 목록이다(빈 typeCells는 "거르지 않음"이다).
    if (allowed_.IsEmpty() || !cells_.IsEmpty()) {
        const AssetBrowserQuery query{.folder = AssetBrowserNoFolder,
                                      .search = search_.View(),
                                      .typeCells = cells_.View(),
                                      .flat = true,
                                      .showEngine = true};
        Array<uint64> collected(allocator_);
        if (auto done = model_.Collect(query, collected); !done) {
            Log::Warning(LogAssetBrowser, "The asset picker items could not be collected ({Error})",
                         ErrorCodeName(done.Error()));
        }

        for (const uint64 key : collected) {
            // 임시 항목(색인에 없음)과 더 거르기가 뺀 에셋은 보이지 않는다.
            const AssetId id = AssetIdOf(key);
            if (id.IsNull() || (config_.filter.IsBound() && !config_.filter.Execute(id))) {
                continue;
            }

            if (!shown_.TryPushBack(key) || !shownIds_.TryPushBack(id)) {
                Log::Warning(LogAssetBrowser, "The asset picker list could not be built");
                shown_.Clear();
                shownIds_.Clear();
                break;
            }
        }
    }

    selecting_ = true;
    view_->Refresh();
    view_->ClearSelection();
    for (const uint64 key : selected) {
        if (view_->FindIndex(key)) {
            WarnPicker(view_->SetItemSelection(key, true), "keep the selection");
        }
    }

    selecting_ = false;
    UpdateFooter();
    // 목록에서 빠진 에셋의 고름이 사라졌으면 알린다(쓰는 쪽이 지워진 에셋을 쥐고 있지 않게 — Open
    // Level 대화상자의 Open 단추).
    if (view_->SelectedKeys().Size() != selected.Size()) {
        Notify(config_.onSelected);
    }
}

void AssetPicker::RefreshList() noexcept {
    RebuildIfStale();
    Refresh();
}

ui::PointerReply AssetPicker::BeginAssetDrag(uint64 key, const ui::PointerEvent&) noexcept {
    if (!view_) {
        return {};
    }

    const bool isSelected = view_->IsSelected(key);
    Array<AssetDragItem> items(allocator_);
    StringView name;
    for (const uint64 shownKey : shown_) {
        const AssetBrowserViewEntry entry = model_.FindEntryByViewKey(shownKey);
        const bool isDragged = isSelected ? view_->IsSelected(shownKey) : shownKey == key;
        if (!isDragged || !entry.IsValid()) {
            continue;
        }

        const AssetBrowserItem& item = model_.ItemAt(entry.index);
        if (!items.TryPushBack(
                {.path = item.path.View(), .asset = item.id, .type = model_.Type(item.type).id})) {
            Log::Warning(LogAssetBrowser, "The asset picker could not start a drag");
            return {};
        }

        name = item.Name();
    }

    return StartAssetDrag(allocator_, shaper_, items.View(), name);
}

AssetId AssetPicker::AssetIdOf(uint64 key) const noexcept {
    return FindAssetOfViewKey(model_, key);
}

bool AssetPicker::IsUnsaved(AssetId asset) const noexcept {
    return HasUnsavedChanges(session_, asset);
}

void AssetPicker::UpdateFooter() noexcept {
    if (!footer_ || !view_) {
        return;
    }

    const auto count = static_cast<int64>(shown_.Size());
    const auto selected = static_cast<int64>(view_->SelectedKeys().Size());
    const Text text = selected == 0 ? Text::Format(AssetBrowserFooterText, {{"Count", count}})
                                    : Text::Format(AssetBrowserFooterSelectedText,
                                                   {{"Count", count}, {"Selected", selected}});
    WarnPicker(ui::BindPlainLabel(*footer_, shaper_, text, ui::NormalFontSize),
               "show the item count");
}

void AssetPicker::Notify(const AssetPickerCallback& callback) const noexcept {
    if (!callback.IsBound()) {
        return;
    }

    Array<AssetId> ids(allocator_);
    if (auto collected = SelectedAssets(ids); !collected) {
        WarnPicker(collected, "report the selection");
        return;
    }

    callback.Execute(ids.View());
}

Result<void> AssetPicker::SelectedAssets(Array<AssetId>& out) const noexcept {
    if (!view_) {
        return Result<void>::Success();
    }

    for (usize at = 0; at < shown_.Size(); ++at) {
        if (view_->IsSelected(shown_[at])) {
            if (auto pushed = out.TryPushBack(shownIds_[at]); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

void AssetPicker::SetSearch(StringView text) noexcept {
    if (search_.View() == text) {
        return;
    }

    if (!search_.TryAssign(text)) {
        Log::Warning(LogAssetBrowser, "The asset picker search could not be applied");
        return;
    }

    RefreshList();
}

Result<void> AssetPicker::SelectAsset(AssetId id) noexcept {
    if (!view_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    for (usize at = 0; at < shownIds_.Size(); ++at) {
        if (shownIds_[at] != id) {
            continue;
        }

        selecting_ = true;
        view_->ClearSelection();
        auto selected = view_->SetItemSelection(shown_[at], true);
        selecting_ = false;
        if (!selected) {
            return selected;
        }

        UpdateFooter();
        return view_->ScrollIndexIntoView(static_cast<uint32>(at));
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

void AssetPicker::Confirm() noexcept {
    if (view_ && !view_->SelectedKeys().IsEmpty()) {
        Notify(config_.onConfirmed);
    }
}

SharedPtr<ui::Element> AssetPicker::SearchField() const noexcept {
    return searchBox_;
}

SharedPtr<ui::Element> AssetPicker::FocusDelegate() const noexcept {
    if (config_.focusSearch && searchBox_) {
        return searchBox_;
    }

    return view_;
}

StringView AssetPicker::FolderLabel(uint32) const noexcept {
    return {};
}

StringView AssetPicker::FolderTypeName() const noexcept {
    return {};
}

Text AssetPicker::TypeText(const AssetBrowserType& type) const noexcept {
    return type.displayName.Clone();
}

StringView AssetPicker::TypeLabel(const AssetBrowserType& type) const noexcept {
    return type.label.View();
}

ui::ListView* AssetPicker::AssetView() const noexcept {
    return view_.Get();
}

ui::HeaderRow* AssetPicker::Header() const noexcept {
    return nullptr;
}

bool AssetPicker::ValidateName(uint64, StringView, Text&) const noexcept {
    return false;
}

void AssetPicker::CommitRename(uint64, StringView, ui::TextCommitReason) noexcept {
}

ui::DragOverReply AssetPicker::DragOverFolder(uint64, const ui::DragEvent&) noexcept {
    return ui::DragOverReply::Unhandled;
}

void AssetPicker::LeaveFolder(const ui::DragEvent&) noexcept {
}

bool AssetPicker::DropOnFolder(uint64, const ui::DragEvent&) noexcept {
    return false;
}

ui::KeyReply AssetPicker::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    // Enter는 확정이다(UE OnAssetEnterPressed — 검색 상자·목록에서 올라온 것).
    if (key.input.type == input::InputEventType::KeyDown && !key.input.repeat &&
        key.input.key == input::Key::Enter && view_ && !view_->SelectedKeys().IsEmpty()) {
        Confirm();
        return ui::KeyReply::Handled();
    }

    return Element::OnKeyEvent(key);
}

Vec2 AssetPicker::ComputeDesiredSize(float) const noexcept {
    return stack_ ? stack_->GetDesiredSize() : Vec2{};
}

Result<void> AssetPicker::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    RebuildIfStale();
    if (!stack_) {
        return Result<void>::Success();
    }

    return stack_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}));
}

} // namespace rocks::editor
