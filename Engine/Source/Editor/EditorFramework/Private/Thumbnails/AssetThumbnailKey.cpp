#include "AssetThumbnailKey.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/PackageReader.h>
#include <Core/Containers/Span.h>
#include <Core/Text/Path.h>
#include <ContentHashing/ContentHasher.h>

namespace rocks::editor {

namespace {

// 키를 만드는 규칙과 파일 형식의 판이다. 바꾸면 모든 그림을 다시 만든다.
constexpr uint32 AssetThumbnailKeyVersion = 1;
// 그림에 보이는 내용을 정하는 의존이다(편집기 전용 참조와 임포트 소유는 그림과 상관없다).
constexpr uint32 AssetThumbnailDependencyKinds = DependencyKindBit(PackageDependencyKind::Hard) |
                                                 DependencyKindBit(PackageDependencyKind::Build);

bool IdBefore(const AssetId& left, const AssetId& right) noexcept {
    return left.value.high != right.value.high ? left.value.high < right.value.high
                                               : left.value.low < right.value.low;
}

// id 순 배열에서 asset이 들어갈 자리다. 이미 있으면 found가 참이다.
usize FindPlace(const Array<AssetId>& sorted, AssetId asset, bool& found) noexcept {
    usize first = 0;
    usize last = sorted.Size();
    while (first < last) {
        const usize middle = first + (last - first) / 2;
        if (IdBefore(sorted[middle], asset)) {
            first = middle + 1;
        } else {
            last = middle;
        }
    }

    found = first < sorted.Size() && sorted[first] == asset;
    return first;
}

// 값을 낮은 byte부터 넣는다(기계의 byte 순서와 무관).
template <typename T>
void HashInteger(ContentHasher& hasher, T value) noexcept {
    uint8 bytes[sizeof(T)];
    for (usize at = 0; at < sizeof(T); ++at) {
        bytes[at] = static_cast<uint8>(static_cast<uint64>(value) >> (at * 8));
    }

    hasher.Update(Span<const uint8>(bytes, sizeof(T)));
}

void HashAsset(ContentHasher& hasher, const AssetIndex& index, AssetId asset) noexcept {
    HashInteger(hasher, asset.value.high);
    HashInteger(hasher, asset.value.low);
    const auto entry = index.FindById(asset);
    HashInteger(hasher, static_cast<uint8>(entry ? 1 : 0));
    if (entry) {
        const ContentHash& digest = entry.Value()->fingerprint.digest;
        hasher.Update(Span<const uint8>(digest.bytes, ContentHash::Bytes));
        if (entry.Value()->derived) {
            // 파일이 없어 지문이 비어 있다. 내용은 레시피가 정한다.
            const ContentHash& recipe = entry.Value()->contentHash;
            hasher.Update(Span<const uint8>(recipe.bytes, ContentHash::Bytes));
        }
    }
}

} // namespace

Result<ContentHash> MakeAssetThumbnailKey(const AssetIndex& index, AssetId asset,
                                          uint32 painterVersion, Array<AssetId>& closure,
                                          const AssetThumbnailKeyOptions& options) noexcept {
    closure.Clear();
    const auto target = index.FindById(asset);
    if (!target) {
        return Result<ContentHash>::Failure(target.Error());
    }

    const TypeId targetType = target.Value()->type;

    ContentHasher hasher;
    HashInteger(hasher, AssetThumbnailKeyVersion);
    HashInteger(hasher, painterVersion);
    // 대상을 따로 넣는다. 서로를 가리키는 두 에셋은 닿는 집합이 같지만 그림이 다르다.
    HashInteger(hasher, asset.value.high);
    HashInteger(hasher, asset.value.low);
    if (options.isSnapshot) {
        return Result<ContentHash>::Success(hasher.Finish());
    }

    Array<AssetId> pending(closure.GetAllocator());
    Array<const PackageDependencyEntry*> dependencies(closure.GetAllocator());
    Array<AssetId> references(closure.GetAllocator());
    Result<void> stored = pending.TryPushBack(asset);
    if (stored && !options.subject.IsNull()) {
        stored = pending.TryPushBack(options.subject);
    }

    while (stored && !pending.IsEmpty()) {
        const AssetId current = pending[pending.Size() - 1];
        (void)pending.TryRemoveAt(pending.Size() - 1);
        bool found = false;
        const usize place = FindPlace(closure, current, found);
        if (found) {
            continue;
        }

        stored = closure.TryInsert(current, place);
        const EditorPackageInfo* const open =
            options.packages != nullptr ? options.packages->Find(current) : nullptr;
        if (stored && open != nullptr && open->dirty) {
            stored = options.packages->References(current, references);
            for (usize at = 0; stored && at < references.Size(); ++at) {
                stored = pending.TryPushBack(references[at]);
            }
        }

        const auto entry = index.FindById(current);
        if (!stored || !entry) {
            continue;
        }

        const uint32 kinds =
            options.followsSoft && entry.Value()->type == targetType
                ? AssetThumbnailDependencyKinds | DependencyKindBit(PackageDependencyKind::Soft)
                : AssetThumbnailDependencyKinds;
        dependencies.Clear();
        stored = index.Dependencies(current, kinds, dependencies);
        for (usize at = 0; stored && at < dependencies.Size(); ++at) {
            stored = pending.TryPushBack(dependencies[at]->asset);
        }
    }

    if (!stored) {
        closure.Clear();
        return Result<ContentHash>::Failure(stored.Error());
    }

    if (options.showsName) {
        const auto name = Path::FileName(target.Value()->path.View(), PathStyle::Posix);
        if (!name) {
            closure.Clear();
            return Result<ContentHash>::Failure(name.Error());
        }

        const StringView text = name.Value();
        HashInteger(hasher, static_cast<uint64>(text.ByteCount()));
        hasher.Update(
            Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()));
    }

    HashInteger(hasher, options.subject.value.high);
    HashInteger(hasher, options.subject.value.low);
    for (const AssetId& reached : closure) {
        HashAsset(hasher, index, reached);
    }

    return Result<ContentHash>::Success(hasher.Finish());
}

ContentHash MixAssetThumbnailEdit(const ContentHash& key, AssetId asset, uint64 version) noexcept {
    ContentHasher hasher;
    hasher.Update(Span<const uint8>(key.bytes, ContentHash::Bytes));
    HashInteger(hasher, asset.value.high);
    HashInteger(hasher, asset.value.low);
    HashInteger(hasher, version);
    return hasher.Finish();
}

} // namespace rocks::editor
