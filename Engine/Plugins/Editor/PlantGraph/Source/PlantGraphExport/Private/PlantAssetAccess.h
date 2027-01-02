#pragma once

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Result.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <Object/SoftObjectRef.h>

// 에셋 객체를 빌려 읽고 고친다. 빌린 동안 body에서 에셋을 열지 않는다.
namespace rocks::plant {

template <class T, class Body>
Result<void> ReadPlantAsset(ObjectRegistry& registry, const ObjectAccessContext& access,
                            ObjectHandle object, Body&& body) noexcept {
    auto borrowed = registry.Resolve<T>(access, object);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    return value ? body(*value.Value()) : Result<void>::Failure(value.Error());
}

template <class T, class Body>
Result<void> EditPlantAsset(ObjectRegistry& registry, const ObjectAccessContext& access,
                            ObjectHandle object, Body&& body) noexcept {
    auto borrowed = registry.ResolveForWrite<T>(access, object);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    return value ? body(*value.Value()) : Result<void>::Failure(value.Error());
}

// reference의 패키지를 열고 그 객체를 찾는다. 이미 열었으면 그것을 쓴다. 오류: 여는 오류, 없는 객체
// NotFound, 꼭 T가 아니면 TypeMismatch.
template <class T>
Result<ObjectHandle> OpenPlantAsset(EditorPackageSet& packages,
                                    const SoftObjectRef<T>& reference) noexcept {
    auto package = packages.Open(reference.asset);
    if (!package) {
        return package;
    }

    auto object = packages.Registry().FindChild(packages.Access(), package.Value(),
                                                reference.objectPath.View());
    if (!object) {
        return object;
    }

    auto type = packages.Registry().AcquireType(packages.Access(), object.Value());
    if (!type) {
        return Result<ObjectHandle>::Failure(type.Error());
    }

    return type.Value().Id() == GeneratedType<T>::Id()
               ? Move(object)
               : Result<ObjectHandle>::Failure(ErrorCode::TypeMismatch);
}

} // namespace rocks::plant
