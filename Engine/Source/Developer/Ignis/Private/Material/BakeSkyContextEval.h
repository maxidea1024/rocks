#pragma once

#include "BakeContextField.h"
#include "BakeMaterialBatch.h"
#include "BakeMaterialSlot.h"
#include "BakeSkyPlace.h"
#include "BakeSupplyState.h"

#include <Core/Containers/Span.h>
#include <Core/Result.h>

namespace rocks::material {

struct IrValue;

} // namespace rocks::material

namespace rocks::bake_material {

// 출처가 Sky인 문맥 값 하나의 칸을 채운다(Docs/Design/Ignis 14.14.4·14.14.5절). BakeSkySupply가
// 자리와 칸 폭을 검사한 뒤 부른다. 오류: 하늘 값이 아닌 field, barycentrics 없음(InvalidArgument),
// 인자가 없거나 폭이 다름(TypeMismatch).
Result<void> FillSky(const BakeSupplyState& state, const BakeSkyPlace& place,
                     BakeContextField field, const material::IrValue& value,
                     Span<const BakeMaterialSlot> arguments, const BakeMaterialBatch& batch,
                     BakeMaterialSlot out) noexcept;

} // namespace rocks::bake_material
