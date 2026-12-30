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

// object가 든 에셋의 id다. 오류: 없는 객체, 이 집합이 연 패키지의 객체가 아님 NotFound.
inline Result<AssetId> AssetOfObject(EditorPackageSet& packages, ObjectHandle object) noexcept {
    const auto package = packages.Registry().GetOutermost(packages.Access(), object);
    if (!package) {
        return Result<AssetId>::Failure(package.Error());
    }

    const EditorPackageInfo* const info = packages.FindByPackage(package.Value());
    return info != nullptr ? Result<AssetId>::Success(info->id)
                           : Result<AssetId>::Failure(ErrorCode::NotFound);
}

// object를 고치는 편집을 EditRecorded가 받아 줄 패키지인지다. 거절할 것이면 화면이 미리 끈다.
inline bool IsWritableObject(EditorPackageSet& packages, ObjectHandle object) noexcept {
    const auto package = packages.Registry().GetOutermost(packages.Access(), object);
    const EditorPackageInfo* const info =
        package ? packages.FindByPackage(package.Value()) : nullptr;
    return info != nullptr && !info->readOnly && !info->writeProtected;
}

} // namespace rocks::editor
