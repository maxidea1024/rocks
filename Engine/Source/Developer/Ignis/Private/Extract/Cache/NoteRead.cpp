#include "NoteRead.h"

#include "../ExtractGame.h"
#include "../ExtractState.h"
#include "BakeExtractCache.h"

#include <AssetDatabase/EditorPackageSet.h>

namespace rocks::bake_extract {

namespace NoteRead_cpp {

namespace {

bool IsListed(const Array<AssetId>& assets, AssetId asset) noexcept {
    for (const AssetId& listed : assets) {
        if (listed == asset) {
            return true;
        }
    }

    return false;
}

Result<void> NoteAsset(BakeAssetStamps& stamps, const EditorPackageSet& packages, AssetId asset,
                       Array<AssetId>& dependencies) noexcept {
    if (IsListed(dependencies, asset)) {
        return Result<void>::Success();
    }

    if (auto noted = stamps.NoteContent(packages, asset); !noted) {
        return noted;
    }

    return dependencies.TryPushBack(asset);
}

} // namespace

} // namespace NoteRead_cpp

Result<void> NoteRead(ExtractState& state, const ExtractGame& game, AssetId asset,
                      Array<AssetId>& dependencies) noexcept {
    using namespace NoteRead_cpp;
    if (state.cache == nullptr) {
        return Result<void>::Success();
    }

    if (asset.IsNull()) {
        return Result<void>::Success();
    }

    BakeAssetStamps& stamps = state.cache->stamps;
    if (auto noted = NoteAsset(stamps, game.packages, asset, dependencies); !noted) {
        return noted;
    }

    const EditorPackageInfo* info = game.packages.Find(asset);
    if (info == nullptr) {
        return Result<void>::Success();
    }

    for (const PackageUnresolvedImport& import : info->openUnresolved) {
        if (auto noted = NoteAsset(stamps, game.packages, import.target, dependencies); !noted) {
            return noted;
        }
    }

    return Result<void>::Success();
}

Result<void> NoteReferences(ExtractState& state, const ExtractGame& game,
                            Span<const AssetId> assets) noexcept {
    if (state.cache == nullptr) {
        return Result<void>::Success();
    }

    for (const AssetId& asset : assets) {
        if (asset.IsNull()) {
            continue;
        }

        if (auto noted = state.cache->stamps.NoteReference(game.packages, asset); !noted) {
            return noted;
        }
    }

    return Result<void>::Success();
}

Result<void> NoteKept(ExtractState& state, Span<const AssetId> dependencies) noexcept {
    return state.usedAssets.TryAppend(dependencies);
}

} // namespace rocks::bake_extract
