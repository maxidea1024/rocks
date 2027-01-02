#pragma once

#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Math/Vector4.h>
#include <Object/AssetId.h>

namespace rocks::render {

// 장면이 쓰는 파라미터 컬렉션 하나의 값을 통째로 바꾼다(Docs/Design/MaterialSystem 9.9절). 받은
// 값은 장면이 없어질 때까지 남고, 그 컬렉션을 읽는 머티리얼이 머티리얼의 기본값 대신 읽는다.
// layout이 머티리얼의 배치와 다르면 그 머티리얼은 기본값을 읽는다. 장면이 복사한다(packet arena
// 수명).
//
// 사용 예:
//   const RenderParameterCollectionUpdate update{collectionAsset, constants.layout,
//                                                constants.vectors};
//   changes.parameterCollectionUpdates = Span<const RenderParameterCollectionUpdate>(&update, 1);
struct RenderParameterCollectionUpdate {
    AssetId collection;
    ContentHash layout;
    Span<const Vec4> values;
};

} // namespace rocks::render
