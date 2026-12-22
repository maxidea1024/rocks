#include "EditorDerivedRecipes.h"

#include "EditorAssetSourceImpl.h"

#include <AssetCooker/CookProcessor.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/DerivedAssetResolve.h>
#include <AssetRuntime/DerivedAsset.h>
#include <Core/Algorithms.h>
#include <Core/Move.h>

// 에디터 소스의 저장하지 않은 레시피다(Docs/Design/AssetSystem 23.7절).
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

    const AssetIndex& index = *source_.config.index;
    if (auto checked =
            CheckDerivedAsset(index, source_.config.processors->DerivedGenerators(), recipe);
        !checked) {
        return Result<DerivedAssetUse>::Failure(checked.Error());
    }

    // 검사가 규칙을 보았으므로 id가 있다.
    const AssetId id = DerivedAssetId(recipe).Value();
    const usize at = PositionOf(id);
    if (!Holds(at, id)) {
        Row row(source_.allocator);
        row.id = id;
        if (auto assigned = row.recipe.TryAssign(recipe); !assigned) {
            return Result<DerivedAssetUse>::Failure(assigned.Error());
        }

        // 저장한 패키지가 이미 선언한 레시피면 가상 항목이 있어 다시 풀 것이 없다.
        const bool resolved = IsCurrent() && index.FindDerivedRecipe(id) != nullptr;
        if (auto inserted = rows_.TryInsert(Move(row), at); !inserted) {
            return Result<DerivedAssetUse>::Failure(inserted.Error());
        }

        stale_ = stale_ || !resolved;
    }

    // 먼저 센다(Refresh가 쓰지 않는 레시피를 뺀다). 실패하면 사용자 없는 레시피로 남아 다음에
    // 빠진다.
    ++rows_[at].users;
    if (auto refreshed = Refresh(); !refreshed) {
        --rows_[PositionOf(id)].users;
        return Result<DerivedAssetUse>::Failure(refreshed.Error());
    }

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

void EditorDerivedRecipes::DropUnused() noexcept {
    for (usize at = rows_.Size(); at-- > 0;) {
        if (rows_[at].users != 0 || HasPrepareHandle(rows_[at].id)) {
            continue;
        }

        // 줄이기라 할당하지 않는다.
        (void)rows_.TryRemoveAt(at);
        stale_ = true;
    }
}

} // namespace rocks
