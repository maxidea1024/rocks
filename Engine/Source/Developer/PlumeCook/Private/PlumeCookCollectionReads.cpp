#include "PlumeCookCollectionReads.h"

#include <AssetRuntime/PackageFormat.h>
#include <AssetRuntime/PackageReader.h>
#include <AssetRuntime/PackageTags.h>
#include <Meta/GeneratedType.h>
#include <Object/AssetId.h>
#include <Plume/PlumeScript.generated.h>
#include <Plume/PlumeScript.h>
#include <PlumeSchema/PlumeCollectionReads.h>
#include <PlumeSchema/PlumeCollectionTags.h>

// 시스템 쿠킹의 컬렉션 읽기 따라가기다(Docs/Design/Plume/12-GameplayIntegration/
// 12.11-Pu11a1CollectionCompile.ko.md 12.11.9절).
namespace rocks {

namespace {

// 항목 하나의 읽기 태그를 모으고 표지가 있는지 답한다.
Result<bool> CookReadEntryTags(const AssetIndexEntry& entry, Allocator& allocator,
                               Array<String>& spaces) noexcept {
    bool marked = false;
    for (const PackageTag& tag : entry.tags) {
        if (tag.key.View() == PlumeCollectionReadVersionTagKey) {
            marked = true;
            continue;
        }

        if (tag.key.View() != PlumeCollectionReadTagKey) {
            continue;
        }

        if (auto added = AddPlumeCollectionSpace(tag.value.View(), allocator, spaces); !added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    return Result<bool>::Success(marked);
}

} // namespace

Result<void> CollectPlumeCookCollectionReads(const AssetIndexEntry& entry, const AssetIndex& index,
                                             PlumeCookCollectionReads& out) noexcept {
    Allocator& allocator = out.spaces.GetAllocator();
    out.spaces.Clear();
    out.allMarked = true;
    Array<const AssetIndexEntry*> visited(allocator);
    Array<const AssetIndexEntry*> pending(allocator);
    if (!visited.TryPushBack(&entry) || !pending.TryPushBack(&entry)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const TypeId script = GeneratedType<PlumeScript>::Id();
    while (!pending.IsEmpty()) {
        const AssetIndexEntry* next = pending.TryPopBack().Value();
        auto marked = CookReadEntryTags(*next, allocator, out.spaces);
        if (!marked) {
            return Result<void>::Failure(marked.Error());
        }

        out.allMarked = out.allMarked && marked.Value();
        for (const PackageDependencyEntry& dependency : next->dependencies) {
            if (dependency.kind != PackageDependencyKind::Build) {
                continue;
            }

            auto found = index.FindById(dependency.asset);
            if (!found) {
                if (found.Error() == ErrorCode::NotFound ||
                    found.Error() == ErrorCode::AlreadyExists) {
                    continue;
                }

                return Result<void>::Failure(found.Error());
            }

            const AssetIndexEntry* target = found.Value();
            if (target->type != script) {
                continue;
            }

            bool seen = false;
            for (const AssetIndexEntry* earlier : visited) {
                seen = seen || earlier == target;
            }

            if (seen) {
                continue;
            }

            if (!visited.TryPushBack(target) || !pending.TryPushBack(target)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }
    }

    SortPlumeCollectionReads(out.spaces);
    return Result<void>::Success();
}

} // namespace rocks
