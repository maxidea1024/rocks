#include <HlodBuild/HlodAssetHashes.h>

#include <AssetDatabase/AssetIndex.h>
#include <ContentHashing/ContentHasher.h>
#include <ContentHashing/DeriveGuid.h>
#include <Core/Algorithms.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashSet.h>

namespace rocks {

namespace {

void AddHash(ContentHasher& hasher, const AssetId& asset, const ContentHash& content) noexcept {
    hasher.Update(Span<const uint8>(GuidBytes(asset.value).View()));
    hasher.Update(Span<const uint8>(content.bytes));
}

} // namespace

HlodAssetHashes::HlodAssetHashes(Allocator& allocator, platform::FileSystem& files,
                                 AssetIndex& index) noexcept
    : allocator_(allocator), files_(files), index_(index), meshes_(allocator),
      materials_(allocator) {
}

Result<ContentHash> HlodAssetHashes::Mesh(const AssetId& mesh) noexcept {
    return Closure(mesh, DependencyKindBit(PackageDependencyKind::Build), meshes_);
}

Result<bool> HlodAssetHashes::IsMeshUnchanged(const AssetId& mesh) noexcept {
    const ContentHash* before = meshes_.Find(mesh);
    if (before == nullptr) {
        return Result<bool>::Success(true);
    }

    Known fresh(allocator_);
    auto now = Closure(mesh, DependencyKindBit(PackageDependencyKind::Build), fresh);
    return now ? Result<bool>::Success(now.Value() == *before) : Result<bool>::Failure(now.Error());
}

Result<ContentHash> HlodAssetHashes::Material(const AssetId& material) noexcept {
    return Closure(material,
                   DependencyKindBit(PackageDependencyKind::Hard) |
                       DependencyKindBit(PackageDependencyKind::Build),
                   materials_);
}

Result<ContentHash> HlodAssetHashes::Closure(const AssetId& asset, uint32 kinds,
                                             Known& known) noexcept {
    using Out = Result<ContentHash>;
    if (const ContentHash* found = known.Find(asset)) {
        return Out::Success(*found);
    }

    HashSet<AssetId, SeededHash<AssetId>> seen(allocator_);
    Array<AssetId> assets(allocator_);
    Array<const PackageDependencyEntry*> edges(allocator_);
    if (auto added = seen.Add(asset); !added) {
        return Out::Failure(added.Error());
    }

    if (auto added = assets.TryPushBack(asset); !added) {
        return Out::Failure(added.Error());
    }

    // 도는 동안 뒤에 더해진다. 순환해도 한 번씩만 든다.
    for (usize next = 0; next < assets.Size(); ++next) {
        edges.Clear();
        if (auto listed = index_.Dependencies(assets[next], kinds, edges); !listed) {
            return Out::Failure(listed.Error());
        }

        for (const PackageDependencyEntry* edge : edges) {
            if (seen.Contains(edge->asset)) {
                continue;
            }

            if (auto added = seen.Add(edge->asset); !added) {
                return Out::Failure(added.Error());
            }

            if (auto added = assets.TryPushBack(edge->asset); !added) {
                return Out::Failure(added.Error());
            }
        }
    }

    // 저장한 의존의 차례가 달라도 같은 해시가 나오게 한다.
    algo::Sort(assets.View(), [](const AssetId& left, const AssetId& right) noexcept {
        return GuidLess(left.value, right.value);
    });
    ContentHasher hasher;
    for (const AssetId& each : assets) {
        auto content = index_.ContentDigest(files_, each);
        if (!content) {
            return content;
        }

        AddHash(hasher, each, content.Value());
    }

    const ContentHash hash = hasher.Finish();
    if (auto added = known.Insert(asset, hash); !added) {
        return Out::Failure(added.Error());
    }

    return Out::Success(hash);
}

} // namespace rocks
