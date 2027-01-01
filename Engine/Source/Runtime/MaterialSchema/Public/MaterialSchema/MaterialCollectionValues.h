#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Math/Vector4.h>
#include <Object/AssetId.h>

namespace rocks::material {

// 머티리얼이 참조하는 파라미터 컬렉션 하나의 기본값이다(Docs/Design/MaterialSystem 9.9절). 장면에
// 그 컬렉션의 값(RenderParameterCollectionUpdate)이 없을 때 그리기가 읽는다(UE
// FMaterialParameterCollectionInstanceResource의 기본 자원).
struct MaterialCollectionValues {
    // 비면 컬렉션이 없는 자리다. 그 자리를 읽는 머티리얼은 그리지 않는다.
    AssetId collection;
    // values의 자리 배치다(MaterialCollectionSignature). 쿠킹한 머티리얼의 배치와 다르면
    // 그리지 않는다.
    ContentHash layout;
    // 빌린 값이다. 받는 쪽(렌더러, UI 렌더러)이 복사한다.
    Span<const Vec4> values;
};

} // namespace rocks::material
