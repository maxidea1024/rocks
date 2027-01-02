#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Math/Vector4.h>

namespace rocks {

// 컬렉션 하나의 지금 값을 셰이더 배치로 본 것이다(ParameterCollectionSubsystem::Constants —
// Docs/Design/MaterialSystem 9.8절). 배치는 FlattenParameterCollection의 것이다.
struct ParameterCollectionConstants {
    Span<const Vec4> vectors;
    // vectors의 자리 배치다(material::MaterialCollectionSignature — 9.9절).
    ContentHash layout;
    // float4의 비트가 하나라도 바뀌거나 에셋을 새로 읽으면 오른다.
    uint64 version = 0;
};

} // namespace rocks
