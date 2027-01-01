#pragma once

#include <AssetRuntime/PackageTags.h>
#include <Core/Text/StringView.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <LevelAssetsEditor/LevelNodeTags.h>

namespace rocks::level_detail {

// 레벨, prefab, 패키지의 저장이 스스로 내는 태그의 키인지다. hook이 낼 수 없다.
inline bool IsReservedLevelTagKey(StringView key) noexcept {
    return key.StartsWith(LevelReservedTagPrefix) || key.StartsWith(PrefabReservedTagPrefix) ||
           key.StartsWith(AssetBundleTagPrefix) || key == LevelLightingDataTagKey ||
           key == LevelHlodDataTagKey || key == HlodLevelTagKey;
}

} // namespace rocks::level_detail
