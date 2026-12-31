#include <SkeletonView/RelatedAssetHistory.h>

#include "SkeletonViewLog.h"

#include <Core/Diagnostics/Log.h>

namespace rocks::editor {

void RelatedAssetHistory::Record(AssetId asset) noexcept {
    if (asset.IsNull() || (!assets_.IsEmpty() && assets_[0] == asset)) {
        return;
    }

    usize place = 0;
    while (place < assets_.Size() && !(assets_[place] == asset)) {
        ++place;
    }

    if (place == assets_.Size() && place < MaxAssets) {
        if (auto added = assets_.TryPushBack(asset); !added) {
            Log::Warning(LogSkeletonView,
                         "The list of recently opened related assets could not grow ({Error})",
                         ErrorCodeName(added.Error()));
        }
    }

    if (assets_.IsEmpty()) {
        return;
    }

    // 목록이 다 찼으면 가장 오래된 자리를 쓴다.
    if (place >= assets_.Size()) {
        place = assets_.Size() - 1;
    }

    for (; place > 0; --place) {
        assets_[place] = assets_[place - 1];
    }

    assets_[0] = asset;
    ++number_;
}

} // namespace rocks::editor
