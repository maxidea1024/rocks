#include "BakeExtractCache.h"

#include "../../IgnisAllocator.h"

namespace rocks {

namespace BakeExtractCache_cpp {

namespace {

using bake_extract::AssetChange;
using bake_extract::AssetChanges;

// 달라진 에셋을 읽은 것인지다.
bool IsStale(const Array<AssetId>& dependencies, const AssetChanges& changes) noexcept {
    for (const AssetId& asset : dependencies) {
        if (changes.Contains(asset)) {
            return true;
        }
    }

    return false;
}

bool HasVanished(const AssetId& asset, const AssetChanges& changes) noexcept {
    const AssetChange* change = changes.Find(asset);
    return change != nullptr && *change == AssetChange::Vanished;
}

// 슬롯이 가리키는 에셋이 사라졌는지다. 주인을 다시 열면 그 슬롯은 빈다.
bool HasLostReference(const Array<AssetId>& slots, const AssetChanges& changes) noexcept {
    for (const AssetId& asset : slots) {
        if (HasVanished(asset, changes)) {
            return true;
        }
    }

    return false;
}

bool HasLostReference(const bake_material::BakeMaterialValues& values,
                      const AssetChanges& changes) noexcept {
    return HasLostReference(values.slotTextures, changes) ||
           HasVanished(values.overriddenProfile, changes);
}

template <typename T>
uint64 BytesOf(const Array<T>& values) noexcept {
    return static_cast<uint64>(values.Size()) * sizeof(T);
}

uint64 LodBytes(const StaticMeshBuildResult& lod) noexcept {
    return BytesOf(lod.positions) + BytesOf(lod.normals) + BytesOf(lod.tangents) +
           BytesOf(lod.binormalSigns) + BytesOf(lod.texCoords) + BytesOf(lod.colors) +
           BytesOf(lod.indices);
}

uint64 LodBytes(const Array<StaticMeshBuildResult>& lods) noexcept {
    uint64 bytes = 0;
    for (const StaticMeshBuildResult& lod : lods) {
        bytes += LodBytes(lod);
    }

    return bytes;
}

uint64 BuildBytes(const bake_extract::MeshBuild& mesh) noexcept {
    return LodBytes(mesh.lods) + LodBytes(mesh.reductionBase);
}

uint64 BuildBytes(const bake_extract::BentMeshBuild& mesh) noexcept {
    return LodBytes(mesh.lods);
}

// 먼저 버릴 것의 키와 크기, 그리고 모두 더한 크기다.
template <typename K>
struct LargestItem {
    K key{};
    uint64 bytes = 0;
    uint64 total = 0;
    // 다시 짓는 데 오래 걸려서 나중에 버릴 것이다.
    bool isCostly = false;
};

bool IsCostly(const bake_extract::MeshBuild& mesh) noexcept {
    return mesh.isAssembly || mesh.isDisplaced;
}

// 휜 모양은 간직한 곧은 메시를 다시 휘기만 하면 된다.
bool IsCostly(const bake_extract::BentMeshBuild&) noexcept {
    return false;
}

bool IsDroppedBefore(uint64 bytes, bool isCostly, uint64 otherBytes, bool isOtherCostly) noexcept {
    return isCostly != isOtherCostly ? isOtherCostly : bytes > otherBytes;
}

template <typename K, typename V>
LargestItem<K> FindLargest(const bake_extract::KeptItems<K, V>& items) noexcept {
    LargestItem<K> largest;
    items.Items().ForEach([&](const K& key, const V& value) noexcept {
        const uint64 bytes = BuildBytes(value);
        largest.total += bytes;
        const bool isCostly = IsCostly(value);
        if (bytes != 0 && (largest.bytes == 0 ||
                           IsDroppedBefore(bytes, isCostly, largest.bytes, largest.isCostly))) {
            largest.bytes = bytes;
            largest.isCostly = isCostly;
            largest.key = key;
        }
    });
    return largest;
}

} // namespace

} // namespace BakeExtractCache_cpp

BakeExtractCache::BakeExtractCache() noexcept
    : meshes(detail::IgnisAllocator()), bentMeshes(detail::IgnisAllocator()),
      textures(detail::IgnisAllocator()), materials(detail::IgnisAllocator()),
      translations(detail::IgnisAllocator()), materialTextures(detail::IgnisAllocator()),
      stamps(detail::IgnisAllocator()) {
}

BakeExtractCache::~BakeExtractCache() = default;

Result<void> BakeExtractCache::Begin(const EditorPackageSet& packages) noexcept {
    using namespace BakeExtractCache_cpp;
    made = bake_extract::ExtractMadeCounts{};
    AssetChanges changes(detail::IgnisAllocator());
    if (auto begun = stamps.Begin(packages, changes); !begun) {
        return begun;
    }

    if (changes.IsEmpty()) {
        return Result<void>::Success();
    }

    const auto isStale = [&](const auto&, const auto& value) noexcept {
        return IsStale(value.dependencies, changes);
    };
    meshes.DropIf([&](const AssetId&, const bake_extract::MeshBuild& mesh) noexcept {
        return IsStale(mesh.dependencies, changes) || HasLostReference(mesh.slotMaterials, changes);
    });
    bentMeshes.DropIf(isStale);
    textures.DropIf(isStale);
    materials.DropIf([&](const ContentHash&, const bake_extract::MaterialBuild& build) noexcept {
        return IsStale(build.dependencies, changes) ||
               (build.values && HasLostReference(*build.values, changes));
    });
    materialTextures.DropIf(isStale);
    return Result<void>::Success();
}

void BakeExtractCache::Trim(uint64 maxBytes) noexcept {
    using namespace BakeExtractCache_cpp;
    while (true) {
        const LargestItem<AssetId> mesh = FindLargest(meshes);
        const LargestItem<ContentHash> bent = FindLargest(bentMeshes);
        if (mesh.total + bent.total <= maxBytes) {
            break;
        }

        if (bent.bytes == 0 || (mesh.bytes != 0 && !IsDroppedBefore(bent.bytes, bent.isCostly,
                                                                    mesh.bytes, mesh.isCostly))) {
            (void)meshes.Take(mesh.key);
        } else {
            (void)bentMeshes.Take(bent.key);
        }
    }

    HashMap<ContentHash, bool, SeededHash<ContentHash>> used(detail::IgnisAllocator());
    bool isListed = true;
    materials.Items().ForEach(
        [&](const ContentHash&, const bake_extract::MaterialBuild& material) noexcept {
            isListed = isListed && used.InsertOrAssign(material.translationKey, true).IsOk();
        });
    if (!isListed) {
        return;
    }

    translations.DropIf([&](const ContentHash& key,
                            const UniquePtr<bake_extract::MaterialTranslationRecord>&) noexcept {
        return !used.Contains(key);
    });
}

} // namespace rocks
