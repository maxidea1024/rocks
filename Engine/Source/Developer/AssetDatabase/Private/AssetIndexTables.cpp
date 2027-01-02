#include "IndexOrder.h"
#include "IndexSlot.h"
#include "IndexTablesEdit.h"

#include <AssetDatabase/AssetIndexTables.h>
#include <Core/Algorithms.h>
#include <Core/Assert.h>

namespace rocks {

using asset_index_detail::IndexReference;
using asset_index_detail::IndexSlot;
using asset_index_detail::IndexTablesEdit;

namespace AssetIndexTables_cpp {

namespace {

constexpr usize MinBuckets = 16;

Span<IndexReference> ReferencesOf(AssetIndexEntry& entry) noexcept {
    return static_cast<IndexSlot&>(entry).references.View();
}

usize CountReferences(Span<AssetIndexEntry* const> entries) noexcept {
    usize count = 0;
    for (AssetIndexEntry* entry : entries) {
        count += ReferencesOf(*entry).Size();
    }

    return count;
}

Result<void> KeepOwned(Span<AssetIndexEntry* const> entries,
                       Array<AssetIndexEntry*>& out) noexcept {
    for (AssetIndexEntry* entry : entries) {
        if (asset_index_detail::HasOtherOwner(*entry)) {
            if (auto pushed = out.TryPushBack(entry); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace

} // namespace AssetIndexTables_cpp

AssetIndexTables::AssetIndexTables(Allocator& allocator) noexcept
    : allocator_(&allocator), byPath_(allocator), byId_(allocator), byOwner_(allocator),
      buckets_(allocator) {
}

AssetIndexTables::~AssetIndexTables() {
    Clear();
}

void AssetIndexTables::Clear() noexcept {
    for (AssetIndexEntry* entry : byPath_) {
        IndexSlot::Destroy(*allocator_, entry);
    }

    byPath_.Clear();
    byId_.Clear();
    byOwner_.Clear();
    for (IndexReference*& bucket : buckets_) {
        bucket = nullptr;
    }

    referenceCount_ = 0;
}

void AssetIndexTables::Swap(AssetIndexTables& other) noexcept {
    ROCKS_ASSERT(allocator_ == other.allocator_);
    const auto swap = [](auto& left, auto& right) noexcept {
        auto held = Move(left);
        left = Move(right);
        right = Move(held);
    };
    swap(byPath_, other.byPath_);
    swap(byId_, other.byId_);
    swap(byOwner_, other.byOwner_);
    swap(buckets_, other.buckets_);
    swap(referenceCount_, other.referenceCount_);
}

Result<void> AssetIndexTables::FindReferencers(AssetId target, uint32 kinds,
                                               Array<const AssetIndexEntry*>& out) const noexcept {
    if (buckets_.IsEmpty()) {
        return Result<void>::Success();
    }

    const usize first = out.Size();
    const IndexReference* reference =
        buckets_[static_cast<usize>(SeededHash<AssetId>{}(target)) & (buckets_.Size() - 1)];
    for (; reference != nullptr; reference = reference->next) {
        if (reference->target == target && (reference->kinds & kinds) != 0) {
            if (auto pushed = out.TryPushBack(reference->from); !pushed) {
                return pushed;
            }
        }
    }

    algo::Sort(out.View().Slice(first, out.Size() - first),
               [](const AssetIndexEntry* left, const AssetIndexEntry* right) noexcept {
                   return asset_index_detail::CompareIndexPath(*left, *right) < 0;
               });
    return Result<void>::Success();
}

Result<void> AssetIndexTables::Plan(Span<AssetIndexEntry* const> removed,
                                    Array<AssetIndexEntry>& added, IndexTablesEdit& edit) noexcept {
    using namespace AssetIndexTables_cpp;
    ROCKS_ASSERT(edit.allocator == allocator_ && edit.added.IsEmpty());
    if (auto copied = edit.removed.TryAppend(removed); !copied) {
        return copied;
    }

    if (auto reserved = edit.added.TryReserve(added.Size()); !reserved) {
        return reserved;
    }

    for (AssetIndexEntry& entry : added) {
        auto slot = IndexSlot::TryMake(*allocator_, Move(entry));
        if (!slot) {
            return Result<void>::Failure(slot.Error());
        }

        (void)edit.added.TryPushBack(slot.Value());
    }

    if (auto planned = edit.byPath.Plan(byPath_, removed, edit.added.View(),
                                        &asset_index_detail::CompareIndexPath);
        !planned) {
        return planned;
    }

    if (auto planned = edit.byId.Plan(byId_, removed, edit.added.View(),
                                      &asset_index_detail::CompareIndexIdPath);
        !planned) {
        return planned;
    }

    Array<AssetIndexEntry*> removedOwned(*allocator_);
    Array<AssetIndexEntry*> addedOwned(*allocator_);
    if (auto kept = KeepOwned(removed, removedOwned); !kept) {
        return kept;
    }

    if (auto kept = KeepOwned(edit.added.View(), addedOwned); !kept) {
        return kept;
    }

    if (auto planned = edit.byOwner.Plan(byOwner_, removedOwned.View(), addedOwned.View(),
                                         &asset_index_detail::CompareIndexOwnerPath);
        !planned) {
        return planned;
    }

    edit.referenceCount =
        referenceCount_ - CountReferences(removed) + CountReferences(edit.added.View());
    if (edit.referenceCount <= buckets_.Size()) {
        return Result<void>::Success();
    }

    usize size = MinBuckets;
    while (size < edit.referenceCount * 2) {
        size *= 2;
    }

    return edit.buckets.TryResize(size);
}

void AssetIndexTables::Apply(IndexTablesEdit& edit) noexcept {
    for (AssetIndexEntry* entry : edit.removed) {
        Unlink(*entry);
    }

    edit.byPath.Apply(byPath_);
    edit.byId.Apply(byId_);
    edit.byOwner.Apply(byOwner_);
    if (edit.buckets.IsEmpty()) {
        for (AssetIndexEntry* entry : edit.added) {
            Link(*entry);
        }
    } else {
        buckets_ = Move(edit.buckets);
        for (AssetIndexEntry* entry : byPath_) {
            Link(*entry);
        }
    }

    referenceCount_ = edit.referenceCount;
    edit.added.Clear();
    for (AssetIndexEntry* entry : edit.removed) {
        IndexSlot::Destroy(*allocator_, entry);
    }

    edit.removed.Clear();
}

IndexReference** AssetIndexTables::BucketOf(AssetId target) noexcept {
    return &buckets_[static_cast<usize>(SeededHash<AssetId>{}(target)) & (buckets_.Size() - 1)];
}

void AssetIndexTables::Link(AssetIndexEntry& entry) noexcept {
    for (IndexReference& reference : AssetIndexTables_cpp::ReferencesOf(entry)) {
        IndexReference** bucket = BucketOf(reference.target);
        reference.next = *bucket;
        reference.link = bucket;
        if (reference.next != nullptr) {
            reference.next->link = &reference.next;
        }

        *bucket = &reference;
    }
}

void AssetIndexTables::Unlink(AssetIndexEntry& entry) noexcept {
    for (IndexReference& reference : AssetIndexTables_cpp::ReferencesOf(entry)) {
        *reference.link = reference.next;
        if (reference.next != nullptr) {
            reference.next->link = reference.link;
        }
    }
}

} // namespace rocks
