#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/Allocator.h>
#include <Object/AssetId.h>

namespace rocks::render {

// 렌더러가 가진 파라미터 컬렉션 하나의 값이다(Docs/Design/MaterialSystem 9.9절).
// material::MaterialCollectionValues나 RenderParameterCollectionUpdate의 사본이다.
struct RenderMaterialCollectionValues {
    explicit RenderMaterialCollectionValues(Allocator& allocator) noexcept : values(allocator) {
    }

    AssetId collection;
    ContentHash layout;
    Array<Vec4> values;
    // 값이나 배치가 바뀔 때마다 새 번호다(장면이 가진 값만 쓴다 — 장면 안에서 겹치지 않는다).
    uint64 revision = 0;
};

} // namespace rocks::render
