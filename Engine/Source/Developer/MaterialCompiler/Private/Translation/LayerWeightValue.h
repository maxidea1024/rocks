#pragma once

#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <MaterialCompiler/MaterialIrValue.h>

// 칠 layer weight의 값이다(Docs/Design/Terrain 14.6.2절).
namespace rocks::material::detail {

class LoweringContext;

// layerName의 weight(Float 스칼라)를 out에 담는다. 규칙과 반환값은
// MaterialLoweringContext::StaticLayerWeight와 같다.
Result<bool> StaticLayerWeightValue(LoweringContext& context, StringView layerName,
                                    Optional<float> previewWeight, IrValueId& out) noexcept;

// weightmap을 읽는 텍스처 좌표다. 규칙은 MaterialLoweringContext::WeightmapTextureCoordinate와
// 같다.
Result<IrValueId> WeightmapTextureCoordinateValue(LoweringContext& context) noexcept;

// weightmap 텍스처 값을 uv에서 샘플한다(공유 Clamp sampler, view mip bias 있음 — LowerTextures).
Result<IrValueId> SampleWeightmap(LoweringContext& context, IrValueId texture,
                                  IrValueId uv) noexcept;

} // namespace rocks::material::detail
