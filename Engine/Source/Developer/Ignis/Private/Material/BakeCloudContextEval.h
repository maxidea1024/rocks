#pragma once

#include "BakeCloudPlace.h"
#include "BakeContextField.h"
#include "BakeMaterialBatch.h"
#include "BakeMaterialSlot.h"

#include <Core/Containers/Span.h>
#include <Core/Result.h>

namespace rocks::material {

struct IrValue;

} // namespace rocks::material

namespace rocks::bake_material {

// 구름 표본점·관측 위치 값이다(14.13.4절). 오류: 구름 값이 아닌 field(InvalidArgument), 인자 폭이
// 다름(TypeMismatch).
Result<void> FillCloud(const BakeCloudPlace& place, BakeContextField field,
                       const material::IrValue& value, Span<const BakeMaterialSlot> arguments,
                       const BakeMaterialBatch& batch, BakeMaterialSlot out) noexcept;

} // namespace rocks::bake_material
