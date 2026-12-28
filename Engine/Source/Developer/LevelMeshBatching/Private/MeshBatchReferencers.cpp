// 바뀐 에셋에서 다시 묶을 prefab을 찾고, 묶음이 읽는 에셋을
// 찾는다(Docs/Design/Prefab/35-Pf9cMeshBatch.ko.md 16.43.4절).
#include <LevelMeshBatching/LevelMeshBatch.h>

#include <Core/Algorithms.h>
#include <Core/Guid.h>
#include <Core/Text/StringBuilder.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <Prefab/PrefabAsset.generated.h>
#include <PrefabEditor/PrefabAssetHooks.h>

namespace rocks {

namespace {

constexpr usize SourceTagTextBytes = 64;
// 레벨과 prefab이 다른 레벨과 prefab을 놓을 때 적는 의존이다.
constexpr uint32 PlacedKinds =
    DependencyKindBit(PackageDependencyKind::Hard) | DependencyKindBit(PackageDependencyKind::Soft);

// 내용이 묶음에 들어가는 에셋(레벨과 prefab)인지다.
bool HoldsMeshes(const AssetIndexEntry& entry) noexcept {
    return entry.type == GeneratedType<LevelAsset>::Id() ||
           entry.type == GeneratedType<PrefabAsset>::Id();
}

bool ContainsAsset(Span<const AssetId> assets, AssetId id) noexcept {
    for (const AssetId& asset : assets) {
        if (asset == id) {
            return true;
        }
    }

    return false;
}

Result<void> AddOnce(Array<AssetId>& assets, AssetId id) noexcept {
    return ContainsAsset(assets.View(), id) ? Result<void>::Success() : assets.TryPushBack(id);
}

} // namespace

Result<void> CollectMeshBatchesOf(Allocator& allocator, const AssetIndex& index, AssetId asset,
                                  Array<AssetId>& out) noexcept {
    out.Clear();
    Array<AssetId> reached(allocator);
    if (auto started = reached.TryPushBack(asset); !started) {
        return started;
    }

    Array<const AssetIndexEntry*> found(allocator);
    for (usize next = 0; next < reached.Size(); ++next) {
        // 이 레벨을 원본으로 하는 묶음이다. 원본은 의존이 아니라 태그로 적혀 있다(MB1).
        char storage[SourceTagTextBytes];
        FixedStringBuilder text{Span<char>(storage)};
        if (auto formatted = text.TryAppendFormat("{}", reached[next].value); !formatted) {
            return formatted;
        }

        found.Clear();
        if (auto tagged = index.FindByTag(PrefabMeshBatchSourceTagKey, text.View(), found);
            !tagged) {
            return tagged;
        }

        for (const AssetIndexEntry* entry : found) {
            auto added = AddOnce(out, entry->id);
            if (added) {
                added = AddOnce(reached, entry->id);
            }

            if (!added) {
                return added;
            }
        }

        // 이 에셋을 담은 레벨과 prefab도 모양이 바뀐다.
        found.Clear();
        if (auto referencers = index.Referencers(reached[next], PlacedKinds, found); !referencers) {
            return referencers;
        }

        for (const AssetIndexEntry* entry : found) {
            if (!HoldsMeshes(*entry)) {
                continue;
            }

            if (auto added = AddOnce(reached, entry->id); !added) {
                return added;
            }
        }
    }

    algo::Sort(out.View(), [](const AssetId& left, const AssetId& right) noexcept {
        return GuidLess(left.value, right.value);
    });
    return Result<void>::Success();
}

Result<void> CollectMeshBatchInputs(Allocator& allocator, const AssetIndex& index, AssetId asset,
                                    Array<AssetId>& out) noexcept {
    out.Clear();
    if (auto started = out.TryPushBack(asset); !started) {
        return started;
    }

    Array<const PackageDependencyEntry*> dependencies(allocator);
    for (usize next = 0; next < out.Size(); ++next) {
        const AssetId current = out[next];
        if (!index.FindById(current)) {
            continue;
        }

        // 묶음 prefab의 원본은 의존이 아니라 태그로 적혀 있다(MB1).
        if (const AssetId source = FindMeshBatchSource(index, current); !source.IsNull()) {
            if (auto added = AddOnce(out, source); !added) {
                return added;
            }
        }

        dependencies.Clear();
        if (auto read = index.Dependencies(current, PlacedKinds, dependencies); !read) {
            return read;
        }

        for (const PackageDependencyEntry* dependency : dependencies) {
            auto entry = index.FindById(dependency->asset);
            if (!entry || !HoldsMeshes(*entry.Value())) {
                continue;
            }

            if (auto added = AddOnce(out, dependency->asset); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

AssetId FindMeshBatchSource(const AssetIndex& index, AssetId prefab) noexcept {
    auto entry = index.FindById(prefab);
    if (!entry) {
        return AssetId{};
    }

    for (const PackageTag& tag : entry.Value()->tags) {
        if (tag.key.View() == PrefabMeshBatchSourceTagKey) {
            auto source = TryParseGuid(tag.value.View());
            return source ? AssetId{source.Value()} : AssetId{};
        }
    }

    return AssetId{};
}

} // namespace rocks
