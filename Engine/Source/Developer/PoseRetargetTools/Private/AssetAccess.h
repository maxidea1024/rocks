#pragma once

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRegistry.h>
#include <PoseRetargetTools/ClipRetargetKind.h>

namespace rocks::clip_retarget {

// id의 패키지를 열고 타입이 type인 대표 에셋을 준다. 오류(failure 진단): EditorPackageSet::Open의
// 것, 타입이 다름 TypeMismatch.
Result<ObjectHandle> OpenAsset(EditorPackageSet& set, AssetId id, TypeId type,
                               AssetDiagnostic* failure) noexcept;

// 앞의 것과 같지만 타입을 고르지 않고 type에 알려 준다.
Result<ObjectHandle> OpenAnyAsset(EditorPackageSet& set, AssetId id, TypeId& type,
                                  AssetDiagnostic* failure) noexcept;

// kind의 대표 에셋의 타입이다.
TypeId RetargetAssetType(ClipRetargetKind kind) noexcept;

// 에셋을 빌려 body(const T&)를 부른다. body는 Result<void>를 돌려주고, 그 안에서 패키지를 열지
// 않는다. 오류: 빌리는 오류, body의 것.
template <class T, class Body>
Result<void> ReadAsset(EditorPackageSet& set, ObjectHandle asset, Body&& body) noexcept {
    auto borrowed = set.Registry().Resolve<T>(set.Access(), asset);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    const T& read = *value.Value();
    return body(read);
}

// 값을 고칠 때 쓴다. 나머지는 ReadAsset과 같다.
template <class T, class Body>
Result<void> EditAsset(EditorPackageSet& set, ObjectHandle asset, Body&& body) noexcept {
    auto borrowed = set.Registry().ResolveForWrite<T>(set.Access(), asset);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    return body(*value.Value());
}

} // namespace rocks::clip_retarget
