#include <HlodBuild/HlodStaleAssets.h>

#include <AssetDatabase/AssetIndex.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>

namespace rocks {

namespace {

using AssetNumbers = HashMap<AssetId, usize, SeededHash<AssetId>>;

// 지울 것끼리의 참조를 따라 참조하는 쪽부터 늘어놓는다.
class DeletionOrder {
public:
    explicit DeletionOrder(Allocator& allocator) noexcept
        : numbers_(allocator), entries_(allocator), users_(allocator) {
    }

    Result<void> Add(const AssetIndexEntry& entry) noexcept {
        if (numbers_.Find(entry.id) != nullptr) {
            return Result<void>::Success();
        }

        if (auto added = numbers_.Insert(entry.id, entries_.Size()); !added) {
            return Result<void>::Failure(added.Error());
        }

        if (auto added = entries_.TryPushBack(&entry); !added) {
            return added;
        }

        return users_.TryPushBack(0);
    }

    Result<void> Finish(Array<AssetId>& out) noexcept {
        for (const AssetIndexEntry* entry : entries_) {
            ForEachUsed(*entry, [&](usize used) noexcept { ++users_[used]; });
        }

        Array<usize> ready(entries_.GetAllocator());
        for (usize number = 0; number < entries_.Size(); ++number) {
            if (users_[number] == 0) {
                if (auto added = ready.TryPushBack(number); !added) {
                    return added;
                }
            }
        }

        // 도는 동안 뒤에 더해진다.
        Result<void> done = Result<void>::Success();
        for (usize next = 0; next < ready.Size() && done; ++next) {
            const AssetIndexEntry& entry = *entries_[ready[next]];
            done = out.TryPushBack(entry.id);
            ForEachUsed(entry, [&](usize used) noexcept {
                if (--users_[used] == 0 && done) {
                    done = ready.TryPushBack(used);
                }
            });
        }

        // 서로 돌아가며 참조하는 것은 지울 수 없다. 뒤에 두어 지우지 못했다고 알리게 한다.
        for (usize number = 0; number < entries_.Size() && done; ++number) {
            if (users_[number] != 0) {
                done = out.TryPushBack(entries_[number]->id);
            }
        }

        return done;
    }

private:
    template <class Visit>
    void ForEachUsed(const AssetIndexEntry& entry, Visit&& visit) const noexcept {
        for (const PackageDependencyEntry& dependency : entry.dependencies) {
            const usize* used = numbers_.Find(dependency.asset);
            if (used != nullptr && !(dependency.asset == entry.id)) {
                visit(*used);
            }
        }
    }

    AssetNumbers numbers_;
    Array<const AssetIndexEntry*> entries_;
    // 아직 늘어놓지 않은 참조의 수다.
    Array<usize> users_;
};

} // namespace

Result<void> ListHlodStaleAssets(Allocator& allocator, const AssetIndex& index, AssetId data,
                                 Span<const AssetId> kept, Array<AssetId>& out) noexcept {
    HashSet<AssetId, SeededHash<AssetId>> keptSet(allocator);
    for (const AssetId& asset : kept) {
        if (keptSet.Contains(asset)) {
            continue;
        }

        if (auto added = keptSet.Add(asset); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    Array<const AssetIndexEntry*> owned(allocator);
    if (auto listed = index.FindByOwner(data, owned); !listed) {
        return listed;
    }

    DeletionOrder order(allocator);
    for (const AssetIndexEntry* entry : owned) {
        const AssetOrphanReason reason = index.OrphanReason(*entry);
        const bool isListedNowhere =
            reason == AssetOrphanReason::NotListed || reason == AssetOrphanReason::OwnerNotImporter;
        if (!isListedNowhere || keptSet.Contains(entry->id)) {
            continue;
        }

        if (auto added = order.Add(*entry); !added) {
            return added;
        }
    }

    return order.Finish(out);
}

} // namespace rocks
