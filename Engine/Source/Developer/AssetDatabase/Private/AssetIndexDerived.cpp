#include "AssetIndexCopyEntry.h"

#include <AssetDatabase/AssetIndex.h>
#include <Core/Algorithms.h>
#include <Core/Assert.h>
#include <Core/Move.h>

// 색인의 가상 항목과 선언 간선이다(Docs/Design/AssetSystem 24.4절).
namespace rocks {

namespace {

// 두 결과의 항목이 같은가다. 내용은 id(레시피)와 해시(생성기 판)에서 정해진다.
bool SameDerivedEntries(const Array<AssetIndexEntry>& left,
                        const Array<AssetIndexEntry>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (!(left[index].id == right[index].id) || left[index].mount != right[index].mount ||
            !(left[index].contentHash == right[index].contentHash)) {
            return false;
        }
    }

    return true;
}

// id가 있거나 들어갈 자리다(id 순).
usize DerivedPosition(const Array<AssetIndexEntry>& entries, AssetId id) noexcept {
    return algo::LowerBound(entries.View(), id,
                            [](const AssetIndexEntry& entry, AssetId key) noexcept {
                                return GuidLess(entry.id.value, key.value);
                            });
}

bool SameDerivedEdges(const Array<DerivedAssetEdge>& left,
                      const Array<DerivedAssetEdge>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        const DerivedAssetEdge& a = left[index];
        const DerivedAssetEdge& b = right[index];
        if (!(a.declarer == b.declarer) || !(a.derived == b.derived) || a.problem != b.problem ||
            !(a.tag.View() == b.tag.View())) {
            return false;
        }
    }

    return true;
}

} // namespace

const AssetIndexEntry* AssetIndex::FindDerived(AssetId id) const noexcept {
    const usize at = DerivedPosition(derivedEntries_, id);
    return at < derivedEntries_.Size() && derivedEntries_[at].id == id ? &derivedEntries_[at]
                                                                       : nullptr;
}

const DerivedAssetRecipe* AssetIndex::FindDerivedRecipe(AssetId id) const noexcept {
    const AssetIndexEntry* entry = FindDerived(id);
    return entry == nullptr ? nullptr
                            : &derivedRecipes_[static_cast<usize>(entry - derivedEntries_.Data())];
}

Span<const DerivedAssetEdge> AssetIndex::DerivedAssetsOf(AssetId declarer) const noexcept {
    const usize first = algo::LowerBound(derivedEdges_.View(), declarer,
                                         [](const DerivedAssetEdge& edge, AssetId key) noexcept {
                                             return GuidLess(edge.declarer.value, key.value);
                                         });
    usize count = 0;
    while (first + count < derivedEdges_.Size() &&
           derivedEdges_[first + count].declarer == declarer) {
        ++count;
    }

    return derivedEdges_.View().Slice(first, count);
}

void AssetIndex::SetDerivedAssets(Array<AssetIndexEntry>&& entries,
                                  Array<DerivedAssetRecipe>&& recipes,
                                  Array<DerivedAssetEdge>&& edges) noexcept {
    ROCKS_ASSERT(entries.Size() == recipes.Size());
    if (SameDerivedEntries(derivedEntries_, entries) && SameDerivedEdges(derivedEdges_, edges)) {
        return;
    }

    derivedEntries_ = Move(entries);
    derivedRecipes_ = Move(recipes);
    derivedEdges_ = Move(edges);
    ++derivedRevision_;
}

Result<void> AssetIndex::InsertDerivedAsset(AssetIndexEntry&& entry,
                                            DerivedAssetRecipe&& recipe) noexcept {
    const usize count = derivedEntries_.Size();
    const usize at = DerivedPosition(derivedEntries_, entry.id);
    ROCKS_ASSERT(at == count || !(derivedEntries_[at].id == entry.id));
    if (auto reserved = derivedEntries_.TryEnsureCapacity(count + 1); !reserved) {
        return reserved;
    }

    if (auto reserved = derivedRecipes_.TryEnsureCapacity(count + 1); !reserved) {
        return reserved;
    }

    // 자리를 잡았으므로 둘 다 실패하지 않는다.
    (void)derivedEntries_.TryInsert(Move(entry), at);
    (void)derivedRecipes_.TryInsert(Move(recipe), at);
    ++derivedRevision_;
    return Result<void>::Success();
}

void AssetIndex::RemoveUnsavedDerivedAsset(AssetId id) noexcept {
    const usize at = DerivedPosition(derivedEntries_, id);
    if (at == derivedEntries_.Size() || !(derivedEntries_[at].id == id)) {
        return;
    }

    for (const DerivedAssetEdge& edge : derivedEdges_) {
        if (edge.derived == id) {
            return;
        }
    }

    // 줄이기라 할당하지 않는다.
    (void)derivedEntries_.TryRemoveAt(at);
    (void)derivedRecipes_.TryRemoveAt(at);
    ++derivedRevision_;
}

Result<void> AssetIndex::CopyDerivedTo(AssetIndex& out) const noexcept {
    if (&out == this) {
        return Result<void>::Success();
    }

    Allocator& allocator = *out.allocator_;
    Array<AssetIndexEntry> entries(allocator);
    Array<DerivedAssetRecipe> recipes(allocator);
    Array<DerivedAssetEdge> edges(allocator);
    if (auto reserved = entries.TryReserve(derivedEntries_.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = recipes.TryReserve(derivedRecipes_.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = edges.TryReserve(derivedEdges_.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < derivedEntries_.Size(); ++index) {
        AssetIndexEntry entry(allocator);
        DerivedAssetRecipe recipe(allocator);
        if (auto copied =
                asset_index_detail::CopyIndexEntry(allocator, derivedEntries_[index], entry);
            !copied) {
            return copied;
        }

        if (auto copied = recipe.TryAssign(derivedRecipes_[index].View()); !copied) {
            return copied;
        }

        (void)entries.TryPushBack(Move(entry));
        (void)recipes.TryPushBack(Move(recipe));
    }

    for (const DerivedAssetEdge& from : derivedEdges_) {
        DerivedAssetEdge edge(allocator);
        edge.declarer = from.declarer;
        edge.derived = from.derived;
        edge.problem = from.problem;
        if (auto copied = edge.tag.TryAssign(from.tag.View()); !copied) {
            return copied;
        }

        (void)edges.TryPushBack(Move(edge));
    }

    out.derivedEntries_ = Move(entries);
    out.derivedRecipes_ = Move(recipes);
    out.derivedEdges_ = Move(edges);
    out.derivedRevision_ = derivedRevision_;
    return Result<void>::Success();
}

} // namespace rocks
