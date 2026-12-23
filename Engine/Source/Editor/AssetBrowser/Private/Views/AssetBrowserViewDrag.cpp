#include "AssetBrowserView.h"

#include "../Actions/AssetBrowserActions.h"
#include "../Actions/AssetBrowserDropVerdict.h"
#include "../AssetBrowserLog.h"
#include "AssetBrowserScrollPanel.h"

#include <Core/Diagnostics/Log.h>
#include <EditorFramework/DragDrop/AssetDragOperation.h>
#include <Localization/Loc.h>
#include <UiCore/DragEvent.h>
#include <UiCore/OsFileDragOperation.h>
#include <UiFramework/Lists/ListView.h>

// Asset Browser 본체의 끌어 옮기기 부분이다(Docs/Design/RocksStrata 22.5절 ST8a5c 1·2·3): 자산 보기
// 행 끌기 시작, 폴더 트리 행·폴더 카드·자산 판의 놓을 곳 판정과 놓기(OS 파일 끌기는 임포트 —
// 23.5절 세부 5).
namespace rocks::editor {

namespace {

constexpr TextLiteral DragItemsText =
    Loc("AssetBrowser.Drag.Items", "{Count, plural, one {# item} other {# items}}");

} // namespace

ui::PointerReply AssetBrowserView::BeginAssetDrag(uint64 key, const ui::PointerEvent&) noexcept {
    const ui::ListView* view = AssetView();
    // 새 에셋·새 폴더 이름 짓는 중엔 끌지 않는다(임시 항목은 아직 없다 — 33.12절 5, 36.3절 3).
    if (!view || !actions_ || actions_->IsBusy() || createKey_ != 0 || folderCreateKey_ != 0) {
        return {};
    }

    // 보기 순서(정렬된 줄)대로 모은다 — 누른 항목이 선택에 없으면 그것만이다.
    const bool selection = view->IsSelected(key);
    const auto dragged = [&](uint64 shownKey) noexcept {
        return selection ? view->IsSelected(shownKey) : shownKey == key;
    };
    // 끄는 폴더들이다(그 아래 항목은 폴더와 함께 옮겨지므로 따로 싣지 않는다 — UE도 뺀다, ST8a5c
    // 리뷰 권장 3: 검색 보기에서 폴더와 그 안 항목을 같이 고른 경우).
    Array<uint32> folders(allocator_);
    for (const uint64 shownKey : shown_) {
        const AssetBrowserViewEntry entry = model_.FindEntryByViewKey(shownKey);
        if (dragged(shownKey) && entry.IsValid() && entry.folder &&
            !folders.TryPushBack(entry.index)) {
            Log::Warning(LogAssetBrowser,
                         "The Asset Browser could not start a drag (out of memory)");
            return {};
        }
    }

    Array<AssetDragItem> items(allocator_);
    StringView name;
    for (const uint64 shownKey : shown_) {
        if (!dragged(shownKey)) {
            continue;
        }

        const AssetBrowserViewEntry entry = model_.FindEntryByViewKey(shownKey);
        if (!entry.IsValid()) {
            return {};
        }

        // 마운트 뿌리 카드는 끌 수 없다(22.5절 ST8a5c 1).
        const uint32 container =
            entry.folder ? model_.Folder(entry.index)->parent : model_.ItemAt(entry.index).folder;
        if (entry.folder && container == AssetBrowserNoFolder) {
            return {};
        }

        bool nested = false;
        for (const uint32 folder : folders) {
            nested = nested || model_.IsBelow(container, folder);
        }

        if (nested) {
            continue;
        }

        // 다른 창이 받을 수 있게 id와 타입도 싣는다(폴더는 0이다).
        AssetDragItem item{.path = PathOfKey(shownKey)};
        if (!entry.folder) {
            item.asset = AssetIdOf(shownKey);
            item.type = model_.Type(model_.ItemAt(entry.index).type).id;
        }

        if (!items.TryPushBack(item)) {
            Log::Warning(LogAssetBrowser,
                         "The Asset Browser could not start a drag (out of memory)");
            return {};
        }

        name =
            entry.folder ? model_.Folder(entry.index)->Name() : model_.ItemAt(entry.index).Name();
    }

    if (items.IsEmpty()) {
        return {};
    }

    const Text label =
        items.Size() == 1
            ? Text::FromValue(name)
            : Text::Format(DragItemsText, {{"Count", static_cast<int64>(items.Size())}});
    auto operation = SharedPtr<AssetDragOperation>::TryMake(allocator_, allocator_, shaper_);
    auto ready = operation ? operation.Value()->Initialize(items.View(), label.Clone())
                           : Result<void>::Failure(operation.Error());
    if (!ready) {
        Log::Warning(LogAssetBrowser, "The Asset Browser could not start a drag ({Error})",
                     ErrorCodeName(ready.Error()));
        return {};
    }

    return ui::PointerReply{.handled = true, .beginDrag = operation.Value()};
}

uint32 AssetBrowserView::DropFolderOfKey(uint64 key, bool& asset) const noexcept {
    const AssetBrowserViewEntry entry = model_.FindEntryByViewKey(key);
    asset = entry.IsValid() && !entry.folder;
    // 이름 짓는 중인 임시 폴더는 아직 없다 — 놓을 곳이 아니다(36장 36.3절 3).
    return entry.IsValid() && entry.folder && !model_.Folder(entry.index)->pending
               ? entry.index
               : AssetBrowserNoFolder;
}

ui::DragOverReply AssetBrowserView::DragOverFolder(uint64 key,
                                                   const ui::DragEvent& event) noexcept {
    bool asset = false;
    const uint32 folder = DropFolderOfKey(key, asset);
    if (const auto* files = ui::DragOperationCast<ui::OsFileDragOperation>(event.operation.Get())) {
        // 에셋 위는 자산 판이 지금 폴더로 받는다(bubble). 폴더 행이 받으면 bubble이 여기서 멈춰
        // 판은 Over·Leave를 받지 못하므로 판 강조를 지운다(UiToolkit 36.2.2 — 활성 강조는 하나).
        if (asset) {
            return ui::DragOverReply::Unhandled;
        }

        ResetAreaDropHints();
        return DragFilesOver(folder, *files);
    }

    auto* operation = ui::DragOperationCast<AssetDragOperation>(event.operation.Get());
    if (!operation) {
        return ui::DragOverReply::Unhandled;
    }

    // 에셋 위는 놓을 곳이 아니다(목록으로 올라간다 — 판정 없음).
    if (asset) {
        operation->SetVerdict(ui::DragOverReply::Unhandled);
        return ui::DragOverReply::Unhandled;
    }

    // 항목마다 옮김·복사를 따로 보고 UE 문구를 장식에 보인다(36장 36.3절 21). 동작 중이면
    // 받지 않는다(이유 글 없음 — 끝나면 다음 OnDragOver가 다시 정한다).
    if (!actions_ || actions_->IsBusy()) {
        operation->SetVerdict(ui::DragOverReply::Reject);
        return ui::DragOverReply::Reject;
    }

    AssetBrowserDropVerdict judged =
        AssetBrowserDropVerdict::Judge(model_, operation->Paths(), folder);
    const ui::DragOverReply verdict =
        judged.accepted ? ui::DragOverReply::Accept : ui::DragOverReply::Reject;
    operation->SetVerdict(verdict, Move(judged.hint));
    return verdict;
}

void AssetBrowserView::LeaveFolder(const ui::DragEvent& event) noexcept {
    if (auto* operation = ui::DragOperationCast<AssetDragOperation>(event.operation.Get())) {
        operation->SetVerdict(ui::DragOverReply::Unhandled);
    }

    LeaveArea(event);
}

bool AssetBrowserView::DropOnFolder(uint64 key, const ui::DragEvent& event) noexcept {
    if (event.operation && event.operation->IsA<ui::OsFileDragOperation>()) {
        bool asset = false;
        const uint32 folder = DropFolderOfKey(key, asset);
        return !asset && DropFiles(folder, event);
    }

    auto* operation = ui::DragOperationCast<AssetDragOperation>(event.operation.Get());
    if (!operation || DragOverFolder(key, event) != ui::DragOverReply::Accept) {
        return false;
    }

    // 바로 옮기지 않고 놓은 자리에 Move Here·Copy Here 메뉴를 연다(36장 STD189 — UE
    // HandleDragDropOnItem).
    bool asset = false;
    const uint32 folder = DropFolderOfKey(key, asset);
    ui::AffineTransform2D inverse;
    if (!GetGeometry().render.TryInverse(inverse)) {
        Log::Warning(LogAssetBrowser,
                     "The Asset Browser drop menu could not open (the panel transform cannot be "
                     "inverted)");
        return true;
    }

    if (auto opened = OpenDropMenu(inverse.Apply(event.pointer.position), folder,
                                   operation->Paths(), event.pointer.userId);
        !opened) {
        Log::Warning(LogAssetBrowser, "The Asset Browser drop menu could not open ({Error})",
                     ErrorCodeName(opened.Error()));
    }

    return true;
}

ui::DragOverReply AssetBrowserView::DragOverArea(const ui::DragEvent& event) noexcept {
    const auto* files = ui::DragOperationCast<ui::OsFileDragOperation>(event.operation.Get());
    return files ? DragFilesOver(CurrentFolder(), *files) : ui::DragOverReply::Unhandled;
}

void AssetBrowserView::LeaveArea(const ui::DragEvent& event) noexcept {
    if (event.operation && event.operation->IsA<ui::OsFileDragOperation>()) {
        ShowDropFooter(0);
    }
}

bool AssetBrowserView::DropOnArea(const ui::DragEvent& event) noexcept {
    return event.operation && event.operation->IsA<ui::OsFileDragOperation>() &&
           DropFiles(CurrentFolder(), event);
}

void AssetBrowserView::ResetAreaDropHints() noexcept {
    if (tilePanel_) {
        tilePanel_->ResetDropHint();
    }

    if (listPanel_) {
        listPanel_->ResetDropHint();
    }
}

} // namespace rocks::editor
