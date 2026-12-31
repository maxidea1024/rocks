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

    return ShowInFolder(keys.View());
}

AssetId AssetBrowserView::IndexedAssetAt(usize at) const noexcept {
    auto path = ParseLogicalPath(allocator_, model_.ItemAt(at).path.View());
    if (!path) {
        return AssetId{};
    }

    auto found = session_.Service().Index().FindByPath(path.Value());
    return found ? found.Value()->id : AssetId{};
}

bool AssetBrowserView::CheckTypeFilterBrowse(bool required) noexcept {
    // 첫 에셋의 형식만 보이는 필터가 둘째를 가리면 필터를 푼다(UE DisableFiltersThatHideItems).
    for (usize first = 0; first < model_.ItemCount(); ++first) {
        const AssetId asset = IndexedAssetAt(first);
        if (asset.IsNull()) {
            continue;
        }

        const uint32 type = model_.ItemAt(first).type;
        for (usize second = first + 1; second < model_.ItemCount(); ++second) {
            const AssetBrowserItem& item = model_.ItemAt(second);
            const bool mixed = item.folder == model_.ItemAt(first).folder && item.type != type;
            const AssetId other = mixed ? IndexedAssetAt(second) : AssetId{};
            if (other.IsNull()) {
                continue;
            }

            const StringView typeName = model_.Type(type).name.View();
            SetTypeFilter(typeName, true);
            const AssetId both[] = {asset, other};
            Array<AssetId> selected(allocator_);
            browsing_->NoteActive(*this);
            const bool cleared =
                IsTypeFilterEnabled(typeName) && browsing_->ShowAssets(both).IsOk() &&
                typeFilter_.IsEmpty() && browsing_->SelectedAssets(selected).IsOk() &&
                selected.Size() == 2 && selected.Contains(asset) && selected.Contains(other);
            if (!cleared) {
                Log::Error(LogAssetBrowser,
                           "Shell self-test check failed: browsing to two assets clears a type "
                           "filter that hides the second");
            }

            SetTypeFilter(typeName, false);
            return cleared;
        }
    }

    if (required) {
        Log::Error(LogAssetBrowser, "Shell self-test check failed: a folder has two indexed assets "
                                    "of different types");
        return false;
    }

    Log::Info(LogAssetBrowser, "The Asset Browser type filter browse check is skipped (no folder "
                               "has two indexed assets of different types)");
    return true;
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

    // 보기 모델의 색인된 에셋을 고른다: 첫 에셋, 같은 폴더의 둘째, 다른 폴더의 에셋, 엔진
    // 에셋(여러 에셋 보이기 — 36장 36.3절 20). 셸 서비스로 찾아간다(Inspector·Outliner의 찾아가기와
    // 같은 경로).
    const auto indexedAt = [this](usize at) noexcept { return IndexedAssetAt(at); };
    const auto inEngine = [this](uint32 folder) noexcept {
        const AssetBrowserFolder* found =
            folder != AssetBrowserNoFolder ? model_.Folder(folder) : nullptr;
        return found != nullptr && found->engineOwned;
    };
    AssetId asset{};
    usize assetAt = 0;
    for (usize at = 0; at < model_.ItemCount() && asset.IsNull(); ++at) {
        asset = indexedAt(at);
        assetAt = at;
    }

    expect(!asset.IsNull(), "the Asset Browser model has an indexed asset to browse to");
    if (asset.IsNull()) {
        return passed;
    }

    const uint32 folder = model_.ItemAt(assetAt).folder;
    AssetId sibling{};
    AssetId elsewhere{};
    AssetId engineAsset = inEngine(folder) ? asset : AssetId{};
    for (usize at = 0; at < model_.ItemCount(); ++at) {
        const uint32 itemFolder = model_.ItemAt(at).folder;
        const bool same = itemFolder == folder;
        const bool engine = inEngine(itemFolder);
        const bool wanted =
            at != assetAt && ((same && sibling.IsNull()) || (!same && elsewhere.IsNull()) ||
                              (engine && engineAsset.IsNull()));
        const AssetId id = wanted ? indexedAt(at) : AssetId{};
        if (id.IsNull()) {
            continue;
        }

        sibling = same && sibling.IsNull() ? id : sibling;
        elsewhere = !same && elsewhere.IsNull() ? id : elsewhere;
        engineAsset = engine && engineAsset.IsNull() ? id : engineAsset;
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

    passed = CheckTypeFilterBrowse(false) && passed;

    // 다른 폴더의 에셋은 고르지 않는다(36.6절 31 — 첫 에셋의 폴더만 보인다).
    if (elsewhere.IsNull()) {
        Log::Info(LogAssetBrowser, "The Asset Browser two-folder browse check is skipped (no "
                                   "indexed asset in another folder)");
    } else {
        const AssetId apart[] = {asset, elsewhere};
        selected.Clear();
        expect(browsing_->ShowAssets(apart).IsOk() && browsing_->SelectedAssets(selected).IsOk() &&
                   selected.Size() == 1 && selected[0] == asset,
               "browsing to assets of two folders selects only those of the first folder");
    }

    // 엔진 콘텐츠를 숨긴 채 엔진 에셋을 찾아가면 Show Engine Content가 켜진다(UE
    // PrepareToSyncItems). 끝나면 검사 전 설정으로 되돌린다.
    if (engineAsset.IsNull() || engineOnly_) {
        Log::Info(LogAssetBrowser, "The Asset Browser engine content browse check is skipped (no "
                                   "indexed engine asset or an engine-only browser)");
    } else {
        const bool showEngine = showEngine_;
        SetShowEngineContent(false);
        const AssetId engineOnly[] = {engineAsset};
        selected.Clear();
        expect(!showEngine_ && browsing_->ShowAssets(engineOnly).IsOk() && showEngine_ &&
                   browsing_->SelectedAssets(selected).IsOk() && selected.Size() == 1 &&
                   selected[0] == engineAsset,
               "browsing to an engine asset turns Show Engine Content on and selects it");
        SetShowEngineContent(showEngine);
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
