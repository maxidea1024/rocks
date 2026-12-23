#pragma once

#include "BakeMaterialContextValues.h"

#include <Base/Types.h>

// 하늘 용도의 문맥 값 규칙이다(Docs/Design/Ignis 14.14.4절의 테이블). 표면 규칙에서 카메라, 화면,
// 대기, 시간만 바꾼다. 쓰는 쪽은 BakeContextTable로 읽는다.
namespace rocks::bake_material {

// 문맥 값 index의 하늘 규칙이다. 테이블 밖 번호는 Contract다. isStaticSky는 Static sky light인가다.
// 그때만 시간 0이 정확한 값이다.
BakeContextRule SkyContextRule(uint32 index, bool isStaticSky) noexcept;

} // namespace rocks::bake_material
