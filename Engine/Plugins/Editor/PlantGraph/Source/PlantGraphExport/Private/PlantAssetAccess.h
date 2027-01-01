#pragma once

#include <Core/Result.h>
#include <Object/ObjectRegistry.h>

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

} // namespace rocks::plant
