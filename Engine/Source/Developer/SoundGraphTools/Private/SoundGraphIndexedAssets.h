#pragma once

#include <AssetDatabase/AssetIndex.h>
#include <Base/Guid.h>
#include <Core/Result.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>

namespace rocks::soundgraph {

// id가 색인에 있고 T인지다. 아니면 저장해도 참조 배열에 들지 않는다. 오류: 할당 실패.
template <class T>
Result<bool> IsIndexedAs(ObjectRegistry& registry, const AssetIndex& index,
                         const Guid& id) noexcept {
    auto entry = index.FindById(AssetId{id});
    if (!entry) {
        return Result<bool>::Success(false);
    }

    auto derived = registry.Types().IsA(entry.Value()->type, TypeIdOf<T>());
    if (!derived && derived.Error() != ErrorCode::OutOfMemory) {
        return Result<bool>::Success(false);
    }

    return derived;
}

} // namespace rocks::soundgraph
