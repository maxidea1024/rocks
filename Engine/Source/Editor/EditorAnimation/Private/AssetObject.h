#pragma once

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

// asset의 패키지를 열고 대표 객체를 돌려준다. 이미 열려 있으면 그대로다. 오류: 없는 에셋 NotFound,
// 여는 오류.
inline Result<ObjectHandle> OpenAssetObject(EditorPackageSet& packages, AssetId asset) noexcept {
    auto package = packages.Open(asset);
    return package ? packages.Registry().FindChild(packages.Access(), package.Value(), StringView())
                   : Move(package);
}

} // namespace rocks::editor
