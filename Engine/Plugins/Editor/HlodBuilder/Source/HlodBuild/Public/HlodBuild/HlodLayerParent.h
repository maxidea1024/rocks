#pragma once

#include <Object/AssetId.h>

namespace rocks {

// 층과 그 부모다(HlodLayerAsset::parentLayer). 부모가 비었으면 마지막 단계다.
struct HlodLayerParent {
    AssetId layer;
    AssetId parent;
};

} // namespace rocks
