#pragma once

#include <Core/Result.h>
#include <MaterialCompiler/MaterialIrValue.h>

namespace rocks::material::detail {

class LoweringContext;

// shading model 둘을 섞은 값이다(UE CompileShadingModelBlendFunction): weight ≥ 0.5면 layer, 아니면
// base다. BlendAttributes 노드와 공개 lowering 문맥이 함께 쓴다.
Result<IrValueId> BlendShadingModelValue(LoweringContext& context, IrValueId base, IrValueId layer,
                                         IrValueId weight) noexcept;

} // namespace rocks::material::detail
