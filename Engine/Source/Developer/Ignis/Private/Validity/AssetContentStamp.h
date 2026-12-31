#pragma once

#include "AssetStamp.h"

namespace rocks::bake_validity {

// 에셋을 읽어 만든 값이 그대로인지 보는 판이다. 파일이 없는 파생 에셋(EditorPackageInfo::derived)은
// 원본을 고쳐도 자기 표식이 그대로라 원본의 표식도 함께 적는다.
struct AssetContentStamp {
    AssetStamp asset;
    // 파생 에셋이 아니거나 원본을 모르면 null이다.
    AssetId source;
    AssetStamp sourceStamp;

    friend bool operator==(const AssetContentStamp&, const AssetContentStamp&) noexcept = default;
};

// 색인의 원본에서 만드는 에셋인지다.
bool IsDerivedAsset(const EditorPackageSet& packages, AssetId asset) noexcept;

// 파생 에셋을 만드는 원본이다. 모르면 null이다.
AssetId DerivedAssetSource(const EditorPackageSet& packages, AssetId derived) noexcept;

// asset의 지금 판이다. 패키지를 열지 않는다. 게임 스레드에서 부른다.
AssetContentStamp ReadAssetContentStamp(const EditorPackageSet& packages, AssetId asset) noexcept;

} // namespace rocks::bake_validity
