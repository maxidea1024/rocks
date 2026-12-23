#pragma once

#include "BakeMaterialContextValues.h"

#include <Base/Types.h>

// 구름 용도의 문맥 값 규칙이다(Docs/Design/Ignis 14.13.4절의 테이블). 값의 기준은 구름 추적
// 셰이더의 공급이다(Fog/VolumetricCloudTrace.rsf — VolumetricCloudBeginInputs·
// VolumetricCloudUpdate). 표면 규칙은 ContextRule이다. 쓰는 쪽은 둘 다 BakeContextTable로 읽는다.
namespace rocks::bake_material {

// 문맥 값 index의 구름 규칙이다. 테이블 밖 번호는 Contract다. 인스턴스가 없으므로 instance는 늘
// 거짓이다.
BakeContextRule CloudContextRule(uint32 index) noexcept;

} // namespace rocks::bake_material
