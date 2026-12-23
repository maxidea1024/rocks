#include "EditorDerivedRecipes.h"

#include "EditorAssetSourceImpl.h"

#include <AssetCooker/CookProcessor.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/DerivedAssetResolve.h>
#include <AssetRuntime/DerivedAsset.h>
#include <Core/Algorithms.h>
#include <Core/Move.h>

// 에디터 소스의 저장하지 않은 레시피다(Docs/Design/AssetSystem 24.7절).
namespace rocks {

EditorDerivedRecipes::EditorDerivedRecipes(EditorAssetSource::Impl& source) noexcept
    : source_(source), declarations_(source.allocator), rows_(source.allocator) {
}

Result<DerivedAssetUse>
EditorDerivedRecipes::Acquire(const DerivedAssetRecipeView& recipe) noexcept {
    if (!detail::OnEditorSourceThread(source_)) {
        return Result<DerivedAssetUse>::Failure(ErrorCode::WrongThread);
    }

    // 준비 통지 안에서는 색인을 바꾸지 않는다(Inline이면 쿠킹이 같은 색인을 읽는 중이다).
    if (source_.inListener) {
        return Result<DerivedAssetUse>::Failure(ErrorCode::WrongContext);
    }

    auto derived = DerivedAssetId(recipe);
    if (!derived) {
        return Result<DerivedAssetUse>::Failure(derived.Error());
    }

    if (auto refreshed = Refresh(); !refreshed) {
        return Result<DerivedAssetUse>::Failure(refreshed.Error());
    }

    const AssetId id = derived.Value();
    const usize at = PositionOf(id);
    const bool held = Holds(at, id);
    Row row(source_.allocator);
    row.id = id;
    if (!held) {
        // 색인을 바꾼 뒤에는 실패하지 않게 먼저 자리를 잡는다.
        if (auto assigned = row.recipe.TryAssign(recipe); !assigned) {
            return Result<DerivedAssetUse>::Failure(assigned.Error());
        }

        if (auto reserved = rows_.TryEnsureCapacity(rows_.Size() + 1); !reserved) {
            return Result<DerivedAssetUse>::Failure(reserved.Error());
        }
    }

    // 색인이 최신이므로 이 레시피만 넣는다. 저장한 패키지가 이미 선언했으면 그대로다. 쥐고 있던
    // 레시피도 그 사이 디스크의 에셋과 id가 겹쳤으면 여기서 거부된다.
    AssetIndex& index = *source_.config.index;
    if (auto added = AddDerivedAsset(index, source_.config.processors->DerivedGenerators(), recipe);
        !added) {
        return Result<DerivedAssetUse>::Failure(added.Error());
    }

    derivedRevision_ = index.DerivedRevision();
    if (!held) {
        (void)rows_.TryInsert(Move(row), at);
    }

    ++rows_[at].users;
    return Result<DerivedAssetUse>::Success(MakeUse(*this, id));
}

Result<void> EditorDerivedRecipes::Refresh() noexcept {
    DropUnused();
    if (IsCurrent()) {
        return Result<void>::Success();
    }

    Array<DerivedAssetRecipeView> unsaved(source_.allocator);
    if (auto reserved = unsaved.TryReserve(rows_.Size()); !reserved) {
        return reserved;
    }

    for (const Row& row : rows_) {
        (void)unsaved.TryPushBack(row.recipe.View());
    }

    AssetIndex& index = *source_.config.index;
    if (auto resolved = ResolveDerivedAssets(index, source_.config.processors->DerivedGenerators(),
                                             unsaved.View(), declarations_);
        !resolved) {
        stale_ = true;
        return resolved;
    }

    revision_ = index.Revision();
    derivedRevision_ = index.DerivedRevision();
    stale_ = false;
    return Result<void>::Success();
}

usize EditorDerivedRecipes::UseCount() const noexcept {
    usize count = 0;
    for (const Row& row : rows_) {
        count += row.users;
    }

    return count;
}

void EditorDerivedRecipes::Release(AssetId id) noexcept {
    detail::RequireEditorSourceThread(source_);
    const usize at = PositionOf(id);
    if (!Holds(at, id) || rows_[at].users == 0) {
        Log::Fatal(detail::LogEditorAssetSource,
                   "EditorAssetSource got an unknown derived asset use {Id}", id);
    }

    // 색인은 다음 Refresh가 맞춘다. 준비 통지 안에서 놓아도 된다.
    --rows_[at].users;
}

usize EditorDerivedRecipes::PositionOf(AssetId id) const noexcept {
    return algo::LowerBound(rows_.View(), id, [](const Row& row, AssetId key) noexcept {
        return GuidLess(row.id.value, key.value);
    });
}

bool EditorDerivedRecipes::Holds(usize at, AssetId id) const noexcept {
    return at < rows_.Size() && rows_[at].id == id;
}

bool EditorDerivedRecipes::IsCurrent() const noexcept {
    const AssetIndex& index = *source_.config.index;
    return !stale_ && revision_ == index.Revision() && derivedRevision_ == index.DerivedRevision();
}

bool EditorDerivedRecipes::HasPrepareHandle(AssetId id) const noexcept {
    for (const EditorPrepareHandleSlot& slot : source_.handles) {
        if (slot.live && slot.asset == id) {
            return true;
        }
    }

    return false;
}

bool EditorDerivedRecipes::IsSourceOfRow(AssetId id) const noexcept {
    for (const Row& row : rows_) {
        if (row.recipe.source == id) {
            return true;
        }
    }

    return false;
}

void EditorDerivedRecipes::DropUnused() noexcept {
    AssetIndex& index = *source_.config.index;
    // 색인이 바뀌었으면 어차피 모두 다시 푼다.
    const bool current = IsCurrent();
    bool dropped = true;
    while (dropped) {
        // 하나를 빼면 그 원본인 레시피도 뺄 수 있게 되므로 더 없을 때까지 돈다.
        dropped = false;
        for (usize at = rows_.Size(); at-- > 0;) {
            const AssetId id = rows_[at].id;
            if (rows_[at].users != 0 || HasPrepareHandle(id) || IsSourceOfRow(id)) {
                continue;
            }

            // 줄이기라 할당하지 않는다.
            (void)rows_.TryRemoveAt(at);
            dropped = true;
            if (current) {
                index.RemoveUnsavedDerivedAsset(id);
            }
        }
    }

    if (current) {
        derivedRevision_ = index.DerivedRevision();
    }
}

} // namespace rocks
