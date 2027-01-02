#include "LevelHlodLevels.h"

#include <LevelAssets/LevelHlodData.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>

#include "LevelEmbeddedLevels.h"

namespace rocks::level_detail {

namespace level_hlod_levels {

Result<const AssetIndexEntry*> FindEntry(const AssetIndex& index, AssetId asset) noexcept {
    using Out = Result<const AssetIndexEntry*>;
    auto found = index.FindById(asset);
    if (found) {
        return Out::Success(found.Value());
    }

    const bool absent =
        found.Error() == ErrorCode::NotFound || found.Error() == ErrorCode::AlreadyExists;
    return absent ? Out::Success(nullptr) : Out::Failure(found.Error());
}

} // namespace level_hlod_levels

bool TagPointsAt(const AssetIndexEntry& entry, StringView key, AssetId asset) noexcept {
    for (const PackageTag& tag : entry.tags) {
        if (tag.key.View() != key) {
            continue;
        }

        auto id = AssetId::TryParse(tag.value.View());
        if (id && id.Value() == asset) {
            return true;
        }
    }

    return false;
}

bool ReadsHlodData(const AssetIndexEntry& entry, AssetId data) noexcept {
    return data == LevelHlodDataId(entry.id) && IsStreamingLevelEntry(entry) &&
           TagPointsAt(entry, LevelHlodDataTagKey, data);
}

Result<LevelHlodEntries> FindLevelHlod(const AssetIndexEntry& entry,
                                       const AssetIndex& index) noexcept {
    using Out = Result<LevelHlodEntries>;
    LevelHlodEntries out;
    const AssetId data = LevelHlodDataId(entry.id);
    if (!ReadsHlodData(entry, data)) {
        return Out::Success(out);
    }

    auto found = level_hlod_levels::FindEntry(index, data);
    if (!found) {
        return Out::Failure(found.Error());
    }

    out.data = found.Value();
    if (out.data == nullptr) {
        return Out::Success(out);
    }

    for (const PackageTag& tag : out.data->tags) {
        if (tag.key.View() != HlodLevelTagKey) {
            continue;
        }

        auto id = AssetId::TryParse(tag.value.View());
        if (!id) {
            continue;
        }

        auto level = level_hlod_levels::FindEntry(index, id.Value());
        if (!level) {
            return Out::Failure(level.Error());
        }

        out.level = level.Value();
        break;
    }

    return Out::Success(out);
}

} // namespace rocks::level_detail
