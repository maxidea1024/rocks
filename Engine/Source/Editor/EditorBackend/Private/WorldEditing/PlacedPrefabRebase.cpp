#include "PlacedPrefabRebase.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/EditorBackendLog.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/Transactions/ObjectRemap.h>
#include <EditorBackend/Transactions/ObjectReplaceScope.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Prefab/PrefabLevelPlacements.h>
#include <Prefab/PrefabSpawn.h>

namespace rocks::editor::detail {

PlacedPrefabRebase::PlacedPrefabRebase(Allocator& allocator, PrefabLevelPlacements& placements,
                                       PrefabPlacementSync& sync, WorldDocument& document,
                                       const EditorPackageSet& packages) noexcept
    : allocator_(allocator), placements_(placements), sync_(sync), document_(document),
      packages_(packages), held_(allocator), issues_(allocator),
      seenRestored_(placements.Prefabs().RestoredInstances()) {
}

bool PlacedPrefabRebase::IsDirty(AssetId prefab, void* user) noexcept {
    const auto& self = *static_cast<const PlacedPrefabRebase*>(user);
    const EditorPackageInfo* info = self.packages_.Find(prefab);
    return info != nullptr && info->dirty;
}

bool PlacedPrefabRebase::IsAnyReleased() const noexcept {
    for (const AssetId prefab : held_) {
        const EditorPackageInfo* info = packages_.Find(prefab);
        if (info == nullptr || !info->dirty) {
            return true;
        }
    }

    return false;
}

bool PlacedPrefabRebase::HasRequest() const noexcept {
    return isQueued_ || placements_.Prefabs().RestoredInstances() != seenRestored_ ||
           IsAnyReleased();
}

bool PlacedPrefabRebase::IsReady() const noexcept {
    return !isPaused_ && HasRequest() && document_.History().CheckIdle().IsOk();
}

void PlacedPrefabRebase::Tick(bool readOnly) noexcept {
    if (!HasRequest()) {
        return;
    }

    if (readOnly) {
        isQueued_ = false;
        held_.Clear();
        seenRestored_ = placements_.Prefabs().RestoredInstances();
        Log::Info(LogEditorBackend,
                  "The prefab instances of a read-only level are not updated to the saved prefabs");
        return;
    }

    if (!isPaused_) {
        Run();
    }
}

void PlacedPrefabRebase::Run() noexcept {
    TransactionHistory& history = document_.History();
    bool modified = false;
    {
        ObjectReplaceScope scope(history);
        if (!scope.IsOpen()) {
            return;
        }

        // 도는 동안 온 요청은 다음 프레임의 것이다.
        isQueued_ = false;
        held_.Clear();
        seenRestored_ = placements_.Prefabs().RestoredInstances();
        PrefabRebaseOptions options;
        options.issues = true;
        options.replaced = true;
        options.isHeld = &PlacedPrefabRebase::IsDirty;
        options.heldUser = this;
        Array<PrefabRebaseResult> results(allocator_);
        if (auto rebased =
                RebasePrefabWorldInstances(placements_, &sync_, {}, {}, options, results);
            !rebased) {
            Log::Warning(
                LogEditorBackend,
                "Some prefab instances could not be updated to the saved prefabs ({Error})",
                ErrorCodeName(rebased.Error()));
        }

        // 실패한 인스턴스가 있어도 이미 바뀐 것은 잇는다.
        Remap(results.View());
        NoteResults(results.View());
        for (const PrefabRebaseResult& result : results) {
            if (result.rebased || !(result.current == result.old)) {
                history.MarkPackages(Span<const ObjectHandle>(&result.level, 1));
                modified = true;
            }
        }
    }

    // 구간을 닫은 뒤에 알린다. 안에서 알리면 듣는 쪽이 잇기 전의 기록을 본다.
    if (modified) {
        history.NoteUnrecorded();
    }
}

void PlacedPrefabRebase::Remap(Span<const PrefabRebaseResult> results) noexcept {
    Array<ObjectReplacement> pairs(allocator_);
    Array<ObjectHandle> ended(allocator_);
    Result<void> made = Result<void>::Success();
    for (const PrefabRebaseResult& result : results) {
        if (made) {
            made = pairs.TryAppend(result.replaced.View());
        }

        if (made) {
            made = ended.TryAppend(result.ended.View());
        }
    }

    if (made && pairs.IsEmpty() && ended.IsEmpty()) {
        return;
    }

    TransactionHistory& history = document_.History();
    SelectionSet& selection = document_.Selection();
    if (made) {
        const ObjectRemapInput input{pairs.View(), ended.View(), {}};
        if (auto remapped = history.RemapObjects(input); !remapped) {
            made = Result<void>::Failure(remapped.Error());
        } else if (auto selected = selection.Remap(input); !selected) {
            made = Result<void>::Failure(selected.Error());
        }
    }

    if (!made) {
        // 죽은 객체를 쥔 기록을 남기지 않는다.
        history.RequestReset();
        (void)selection.ClearReinstanced();
        Log::Error(LogEditorBackend,
                   "The undo history could not follow the updated prefab instances ({Error}); it "
                   "was reset",
                   ErrorCodeName(made.Error()));
    }
}

void PlacedPrefabRebase::NoteResults(Span<const PrefabRebaseResult> results) noexcept {
    issues_.Clear();
    for (const PrefabRebaseResult& result : results) {
        if (!result.held.IsNull() && held_.Find(result.held) == Array<AssetId>::NotFound &&
            !held_.TryPushBack(result.held)) {
            // 목록에 없으면 풀려도 모른다. 막힌 동안 프레임마다 다시 본다.
            isQueued_ = true;
        }

        if (result.error != ErrorCode::None) {
            PlacedPrefabIssue issue;
            issue.key = result.key;
            (void)issues_.TryPushBack(issue);
        }
    }
}

} // namespace rocks::editor::detail
