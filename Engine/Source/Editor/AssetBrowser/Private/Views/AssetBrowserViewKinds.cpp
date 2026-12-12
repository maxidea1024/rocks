#include "AssetBrowserView.h"

#include "../AssetBrowserCommands.h"
#include "../AssetBrowserLog.h"

#include <AssetBrowser/AssetBrowserIds.h>
#include <Core/Diagnostics/Log.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/AssetReferenceText.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Popups/MenuAnchor.h>

// Asset Browser 본체의 종류 등록부 검사다(Docs/Design/RocksStrata 33장 33.5절 — ST8d1): 등록된
// 종류마다 형식 칸이 있고, 종류가 있는 에셋 폴더를 목록 보기로 찍고(형식 칸 표시 이름), Filters
// 메뉴(범주 하위 메뉴)를 열어 찍는다.
namespace rocks::editor {

namespace {

// 목록 보기 형식 칸 캡처 파일이다(Saved/RocksStrata).
constexpr StringView KindsCaptureFileName = "AssetBrowserKinds.ppm";
// Filters 메뉴 캡처 파일이다.
constexpr StringView FiltersCaptureFileName = "AssetBrowserFilters.ppm";
// 종류 에셋 항목 메뉴 캡처 파일과 메뉴를 여는 보기 안 자리다(33.14절 5).
constexpr StringView ItemMenuCaptureFileName = "AssetBrowserItemMenu.ppm";
constexpr Vec2 ItemMenuCaptureOffset{120.0f, 80.0f};

// root 아래에서 글자가 label인 메뉴 줄이다(없으면 null).
const ui::MenuRow* FindKindsMenuRow(const ui::Element& root, StringView label) noexcept {
    if (const auto* row = ui::ElementCast<ui::MenuRow>(&root); row && row->LabelText() == label) {
        return row;
    }

    for (usize i = 0; i < root.ChildCount(); ++i) {
        if (const ui::MenuRow* found = FindKindsMenuRow(*root.ChildAt(i), label)) {
            return found;
        }
    }

    return nullptr;
}

} // namespace

bool AssetBrowserView::CheckKinds(const PanelSelfCheckContext& context) noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView check) noexcept {
        if (!condition) {
            Log::Error(LogAssetBrowser, "Shell self-test check failed: {Check}", check);
            passed = false;
        }

        return condition;
    };

    if (kinds_ == nullptr) {
        Log::Info(LogAssetBrowser, "The Asset Browser kind checks are skipped without a registry");
        return true;
    }

    // 등록된 종류마다 형식 칸이 있다(색인에 없어도 — STD149).
    for (usize at = 0; at < kinds_->Count(); ++at) {
        bool found = false;
        for (usize index = 0; index < model_.TypeCount(); ++index) {
            const AssetBrowserType& type = model_.Type(static_cast<uint32>(index));
            found = found || (type.id == kinds_->At(at).type && type.hasKind);
        }

        expect(found, "every registered asset kind has a type cell");
    }

    // 종류가 있는 첫 에셋의 폴더를 목록으로 본다(형식 칸이 표시 이름이다).
    const AssetBrowserItem* kinded = nullptr;
    for (usize at = 0; kinded == nullptr && at < model_.ItemCount(); ++at) {
        const AssetBrowserItem& item = model_.ItemAt(at);
        if (model_.Type(item.type).hasKind) {
            kinded = &item;
        }
    }

    if (!expect(kinded != nullptr, "an indexed asset has a registered kind")) {
        return passed;
    }

    const AssetBrowserType& type = model_.Type(kinded->type);
    expect(!type.label.IsEmpty() && TypeLabel(type) == type.label.View(),
           "the type column shows the kind display name");
    Navigate(kinded->folder, true);
    SetViewMode(AssetBrowserViewMode::List);
    if (context.capture.IsBound()) {
        expect(context.capture.Execute(KindsCaptureFileName),
               "the Asset Browser list with kind names is captured");
    }

    expect(filters_->Open().IsOk() && filters_->MenuContent() != nullptr,
           "the Filters menu opens with category submenus");
    if (context.capture.IsBound()) {
        expect(context.capture.Execute(FiltersCaptureFileName),
               "the Asset Browser Filters menu is captured");
    }

    filters_->Close();

    // 종류 메뉴와 Copy Reference다(33.11절 6): 에셋 하나를 고르면 그 종류 메뉴이고 참조 글은
    // `<도구 이름>'<경로>'`다. 폴더 카드만 고르면 기본 메뉴이고 참조 글이 없다.
    ui::ListView* view = AssetView();
    view->ClearSelection();
    expect(view->SetItemSelection(kinded->viewKey, true).IsOk(), "a kinded asset can be selected");
    String expectedMenu(allocator_);
    String menu(allocator_);
    expect(kinds_->MenuName(type.id, expectedMenu).IsOk() && SelectionKindMenu(menu) &&
               menu.View() == expectedMenu.View(),
           "a selected kinded asset opens its kind context menu");
    menuKey_ = kinded->viewKey;
    auto kindMenu = MakeContextMenu();
    expect(kindMenu.IsOk(), "the kind context menu is built");
    menuKey_ = 0;
    // Reference Viewer...다(33.14절 5): 종류 메뉴가 물려받은 Explore 묶음에 있고 기본 단축키는
    // Shift+Alt+R이다. 셸 열기 연결이 있으면 켜진다.
    expect(kindMenu.IsOk() &&
               FindKindsMenuRow(*kindMenu.Value(),
                                AssetBrowserReferenceViewerCommandText.Source()) != nullptr,
           "the asset context menu has Reference Viewer...");
    expect(ShortcutOf(AssetBrowserReferenceViewerCommand) == AssetBrowserReferenceViewerChord,
           "Reference Viewer... is bound to Shift+Alt+R");
    if (browsing_ != nullptr && browsing_->CanShowReferences()) {
        expect(CanShowSelectionReferences(), "Reference Viewer... is enabled for a selected asset");
    }

    if (context.capture.IsBound()) {
        expect(OpenContextMenu(ItemMenuCaptureOffset, kinded->viewKey, 0).IsOk(),
               "the asset context menu opens");
        expect(context.capture.Execute(ItemMenuCaptureFileName),
               "the asset context menu is captured");
        contextMenu_->Close();
        menuKey_ = 0;
    }

    String expectedReference(allocator_);
    String reference(allocator_);
    expect(FormatAssetReference(type.name.View(), kinded->path.View(), expectedReference).IsOk() &&
               SelectionReferenceText(reference) && reference.View() == expectedReference.View(),
           "Copy Reference writes the tool name and the quoted path");

    const uint32 folder = kinded->folder;
    const uint32 parent = model_.Folder(folder)->parent;
    if (parent != AssetBrowserNoFolder) {
        Navigate(parent, true);
        view = AssetView();
        view->ClearSelection();
        expect(view->SetItemSelection(model_.Folder(folder)->viewKey, true).IsOk(),
               "a folder card can be selected");
        expect(!SelectionKindMenu(menu) && !SelectionReferenceText(reference),
               "a folder card opens the item menu without references");
        expect(!CanShowSelectionReferences(),
               "Reference Viewer... is disabled when only a folder card is selected");
        view->ClearSelection();
    }

    return passed;
}

} // namespace rocks::editor
