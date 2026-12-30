#pragma once

#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRegistry.h>

namespace rocks::detail {

// T 객체의 에셋 id다(null handle이면 null id). 오류: Resolve의 오류.
template <class T>
Result<AssetId> ResolvedAssetId(ObjectRegistry& registry, const ObjectAccessContext& access,
                                ObjectHandle object) noexcept {
    if (object.IsNull()) {
        return Result<AssetId>::Success(AssetId{});
    }

    auto resolved = registry.Resolve<T>(access, object);
    if (!resolved) {
        return Result<AssetId>::Failure(resolved.Error());
    }

    auto value = resolved.Value().Get();
    if (!value) {
        return Result<AssetId>::Failure(value.Error());
    }

    return Result<AssetId>::Success(value.Value()->Id());
}

} // namespace rocks::detail
