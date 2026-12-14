#include "AssetBrowserView.h"
#include "../AssetBrowserLog.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Controls/SearchBox.h>

// Asset Browser의 셸 에셋 브라우저 연결 몫이다(Docs/Design/RocksStrata 29장 ST6b3d 세부 5 — UE
// IContentBrowserSingleton::GetSelectedAssets·SyncBrowserToAssets).
namespace rocks::editor {

namespace {

// Import Content 오류 검사 대상이다(색인에 없는 폴더와 엔진 콘텐츠 뿌리).
constexpr StringView AssetBrowserMissingImportFolder = "/Game/SelfTestMissingImportFolder";
constexpr StringView AssetBrowserEngineImportFolder = "/Engine";

} // namespace

void AssetBrowserView::SetBrowsing(ShellAssetBrowsing* browsing, PanelHost* host,
                                   StringView panel) noexcept {
    if (browsing_ != nullptr) {
        browsing_->RemoveProvider(*this);
        browsing_ = nullptr;
    }

    if (browsing == nullptr) {
        return;
    }

    if (auto set = browsing->AddProvider(*this, host, panel); !set) {
        Log::Warning(LogAssetBrowser,
                     "This Asset Browser does not serve Use Selected and Browse to Asset ({Error})",
                     ErrorCodeName(set.Error()));
        return;
    }

    browsing_ = browsing;
}

SharedPtr<ui::Element> AssetBrowserView::SearchField() const noexcept {
    return search_;
}

ui::PointerReply AssetBrowserView::OnPreviewPointerDown(const ui::PointerEvent& event) noexcept {
    // 사람이 이 보기를 쓴다 — 셸의 주 브라우저가 된다(UE 주 Content Browser와 같다).
    if (browsing_ != nullptr) {
        browsing_->NoteActive(*this);
    }

    // F2가 이름을 바꿀 쪽이다(마지막으로 누른 곳이 폴더 트리면 지금 폴더 — 36장 36.3절 1). 메뉴
    // 항목은 이 표지를 보지 않고 대상을 직접 받는다.
    pointerInTree_ = folders_ && folders_->GetGeometry().Contains(event.position);
    return Element::OnPreviewPointerDown(event);
}

Result<void> AssetBrowserView::SelectedAssets(Array<AssetId>& out) noexcept {
    const ui::ListView* view = AssetView();
    if (view == nullptr) {
        return Result<void>::Success();
    }

    const AssetIndex& index = session_.Service().Index();
    // 보기 순서(정렬된 줄)대로 넘긴다 — 사람이 보는 차례와 같다. 폴더 카드는 뺀다.
    for (const uint64 key : shown_) {
        if (!view->IsSelected(key)) {
            continue;
        }

        const AssetBrowserViewEntry entry = model_.FindEntryByViewKey(key);
        if (!entry.IsValid() || entry.folder) {
            continue;
        }

        auto path = ParseLogicalPath(allocator_, model_.ItemAt(entry.index).path.View());
        if (!path) {
            return Result<void>::Failure(path.Error());
        }

        auto found = index.FindByPath(path.Value());
        if (!found) {
            // 모델이 색인보다 뒤졌다(사라진 에셋) — 고른 것에서 뺀다.
            continue;
        }

        if (auto pushed = out.TryPushBack(found.Value()->id); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> AssetBrowserView::ShowAssets(Span<const AssetId> assets) noexcept {
    // 색인 항목 포인터는 다시 만들기 너머로 쥐지 않는다 — 경로를 복사한다.
    Array<String> paths(allocator_);
    for (const AssetId asset : assets) {
        auto found = session_.Service().Index().FindById(asset);
        if (!found) {
            continue;
        }

        String path(allocator_);
        if (auto copied = path.TryAssign(found.Value()->path.View()); !copied) {
            return copied;
        }

        if (auto kept = paths.TryPushBack(Move(path)); !kept) {
            return kept;
        }
    }

    // 목록에 없는 경로가 있으면 모델을 한 번 다시 만든다(새로 저장한 에셋).
    const auto keysOf = [this, &paths](Array<uint64>& out) noexcept -> Result<bool> {
        out.Clear();
        bool missing = false;
        for (const String& path : paths) {
            const uint64 key = model_.FindViewKeyByPath(path.View());
            missing = missing || key == 0;
            if (key == 0) {
                continue;
            }

            if (auto kept = out.TryPushBack(key); !kept) {
                return Result<bool>::Failure(kept.Error());
            }
        }

        return Result<bool>::Success(missing);
    };
    Array<uint64> keys(allocator_);
    auto missing = keysOf(keys);
    if (missing && missing.Value()) {
        RebuildIfStale();
        missing = keysOf(keys);
    }

    if (!missing) {
        return Result<void>::Failure(missing.Error());
    }

    if (keys.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    ShowInFolder(keys.View());
    return Result<void>::Success();
}

bool AssetBrowserView::CheckBrowsing() noexcept {
    if (browsing_ == nullptr) {
        // 셸이 서비스를 넘기지 않았거나 걸기가 실패했다 — 실패 경고는 SetBrowsing이 남겼다.
        Log::Info(LogAssetBrowser, "The Asset Browser browsing checks are skipped (not a shell "
                                   "provider)");
        return true;
    }

    bool passed = true;
    const auto expect = [&passed](bool condition, StringView check) noexcept {
        if (!condition) {
            Log::Error(LogAssetBrowser, "Shell self-test check failed: {Check}", check);
            passed = false;
        }
    };

    // 보기 모델의 첫 에셋을 셸 서비스로 찾아간다(Inspector의 찾아가기와 같은 경로).
    const AssetIndex& index = session_.Service().Index();
    // 같은 폴더의 둘째 에셋도 찾는다(여러 에셋 보이기 — 36장 36.3절 20).
    AssetId asset{};
    AssetId sibling{};
    uint32 folder = 0;
    for (usize at = 0; at < model_.ItemCount() && sibling.IsNull(); ++at) {
        if (!asset.IsNull() && model_.ItemAt(at).folder != folder) {
            continue;
        }

        auto path = ParseLogicalPath(allocator_, model_.ItemAt(at).path.View());
        if (!path) {
            continue;
        }

        auto found = index.FindByPath(path.Value());
        if (!found) {
            continue;
        }

        if (asset.IsNull()) {
            asset = found.Value()->id;
            folder = model_.ItemAt(at).folder;
        } else {
            sibling = found.Value()->id;
        }
    }

    expect(!asset.IsNull(), "the Asset Browser model has an indexed asset to browse to");
    if (asset.IsNull()) {
        return passed;
    }

    // 셸에 브라우저가 여럿이어도 이 보기를 쓰게 주 브라우저로 올린다(사람이 누른 것과 같다).
    browsing_->NoteActive(*this);
    expect(browsing_->Primary() == static_cast<AssetBrowsingProvider*>(this),
           "the shell asset browsing service has this view as its primary browser");
    expect(browsing_->ShowAsset(asset).IsOk(), "the shell browses to an asset");
    Array<AssetId> selected(allocator_);
    expect(browsing_->SelectedAssets(selected).IsOk() && selected.Size() == 1 &&
               selected[0] == asset,
           "the shell reads the browsed asset as the only selected asset");
    expect(!browsing_->ShowAsset(AssetId{}).IsOk(), "browsing to an unknown asset fails");
    // 여럿: 색인에 없는 id는 건너뛰고 같은 폴더의 에셋은 함께 고른다.
    const AssetId withUnknown[] = {AssetId{}, asset};
    selected.Clear();
    expect(browsing_->ShowAssets(withUnknown).IsOk() &&
               browsing_->SelectedAssets(selected).IsOk() && selected.Size() == 1 &&
               selected[0] == asset,
           "browsing to assets skips an unknown asset");
    if (sibling.IsNull()) {
        Log::Info(LogAssetBrowser, "The Asset Browser multiple browse check is skipped (no folder "
                                   "has two indexed assets)");
    } else {
        const AssetId pair[] = {sibling, asset};
        selected.Clear();
        expect(browsing_->ShowAssets(pair).IsOk() && browsing_->SelectedAssets(selected).IsOk() &&
                   selected.Size() == 2 && selected.Contains(asset) && selected.Contains(sibling),
               "browsing to two assets of one folder selects both");
    }

    // 엔진 콘텐츠를 숨긴 채 엔진 에셋을 찾아가면 Show Engine Content가 켜진다(UE
    // PrepareToSyncItems). 검사는 엔진 콘텐츠를 켠 채 돌므로 끝에 켠 상태가 그대로다.
    AssetId engineAsset{};
    for (usize at = 0; at < model_.ItemCount() && engineAsset.IsNull(); ++at) {
        if (model_.Folder(model_.ItemAt(at).folder)->mount != AssetMount::Engine) {
            continue;
        }

        auto path = ParseLogicalPath(allocator_, model_.ItemAt(at).path.View());
        if (!path) {
            continue;
        }

        if (auto found = index.FindByPath(path.Value()); found) {
            engineAsset = found.Value()->id;
        }
    }

    if (engineAsset.IsNull() || engineOnly_) {
        Log::Info(LogAssetBrowser, "The Asset Browser engine content browse check is skipped (no "
                                   "indexed engine asset or an engine-only browser)");
    } else {
        SetShowEngineContent(false);
        const AssetId engineOnly[] = {engineAsset};
        selected.Clear();
        expect(!showEngine_ && browsing_->ShowAssets(engineOnly).IsOk() && showEngine_ &&
                   browsing_->SelectedAssets(selected).IsOk() && selected.Size() == 1 &&
                   selected[0] == engineAsset,
               "browsing to an engine asset turns Show Engine Content on and selects it");
        SetShowEngineContent(true);
    }

    // Import Content 대상 검사다(36장 36.4절 — 파일 대화상자를 열지 않는 오류 길만).
    expect(browsing_->ImportInto(AssetBrowserMissingImportFolder).Error() == ErrorCode::NotFound,
           "importing into an unknown folder fails with NotFound");
    expect(browsing_->ImportInto(AssetBrowserEngineImportFolder).Error() ==
               ErrorCode::InvalidArgument,
           "importing into /Engine fails with InvalidArgument");
    return passed;
}

} // namespace rocks::editor
