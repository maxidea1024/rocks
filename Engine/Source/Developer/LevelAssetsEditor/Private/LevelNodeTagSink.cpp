// 레벨 본문 노드 태그 모으기다(Docs/Design/Terrain 3.10.4절 TN4d).
#include <AssetRuntime/PackageTags.h>
#include <Base/Guid.h>
#include <Core/Algorithms.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <LevelAssetsEditor/LevelNodeTagSink.h>

namespace rocks {

namespace {

// 에셋 값 태그의 키 검사에 쓰는 값이다(색인 값은 id 글이라 늘 유효하다).
constexpr StringView NodeTagSinkAssetProbe = "asset";
// 파생 에셋 태그를 만드는 inline 버퍼다(넘치면 할당한다).
constexpr usize NodeTagSinkInlineBytes = 256;

struct NodeTagSinkKey {
    StringView key;
    StringView value;
    AssetId asset{};
};

bool NodeTagSinkLess(const LevelNodeTag& tag, const NodeTagSinkKey& input) noexcept {
    if (const int keys = StringView::CompareBytes(tag.key.View(), input.key); keys != 0) {
        return keys < 0;
    }

    if (const int values = StringView::CompareBytes(tag.value.View(), input.value); values != 0) {
        return values < 0;
    }

    return GuidLess(tag.asset.asset.value, input.asset.value);
}

} // namespace

Result<void> LevelNodeTagSink::Add(StringView key, StringView value) noexcept {
    return IsDerivedAssetTagKey(key) ? Result<void>::Failure(ErrorCode::InvalidArgument)
                                     : Insert(key, value, AssetId{}, value);
}

Result<void> LevelNodeTagSink::AddAsset(StringView key, AssetId asset) noexcept {
    if (asset.IsNull() || IsDerivedAssetTagKey(key)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Insert(key, StringView(), asset, NodeTagSinkAssetProbe);
}

Result<void> LevelNodeTagSink::AddDerivedAsset(const DerivedAssetRecipeView& recipe) noexcept {
    StringBuilder<NodeTagSinkInlineBytes> key(tags_.GetAllocator());
    StringBuilder<NodeTagSinkInlineBytes> indexed(tags_.GetAllocator());
    if (auto written = WriteDerivedAssetTag(recipe, key, indexed); !written) {
        return written;
    }

    return Insert(key.View(), recipe.value, recipe.source, indexed.View());
}

Result<void> LevelNodeTagSink::Insert(StringView key, StringView value, AssetId asset,
                                      StringView indexed) noexcept {
    const NodeTagSinkKey input{key, value, asset};
    const usize at = algo::LowerBound(tags_.View(), input, NodeTagSinkLess);
    if (at < tags_.Size() && tags_[at].key.View() == key && tags_[at].value.View() == value &&
        tags_[at].asset.asset == asset) {
        return Result<void>::Success();
    }

    // 형식 검사는 WritePackageTags와 같은 규칙이다(한 쌍을 써 보아 판정한다 — AssetTagSink::Add와
    // 같다). 이미 있는 태그는 검사를 지난 것이다.
    const PackageTagInput one[] = {{key, indexed}};
    if (auto written = WritePackageTags(tags_.GetAllocator(), one); !written) {
        return Result<void>::Failure(written.Error());
    }

    LevelNodeTag tag(tags_.GetAllocator());
    if (auto assigned = tag.key.TryAssign(key); !assigned) {
        return assigned;
    }

    if (auto assigned = tag.value.TryAssign(value); !assigned) {
        return assigned;
    }

    if (auto assigned = tag.asset.TryAssign(asset, StringView()); !assigned) {
        return assigned;
    }

    return tags_.TryInsert(Move(tag), at);
}

} // namespace rocks
