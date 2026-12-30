#pragma once

#include <Core/Text/StringView.h>

namespace rocks::material::detail {

// Custom HLSL code가 텍스처 인자 name의 mip이나 크기, texel을 직접 다루는가다(Docs/Design/
// TextureStreaming 5.8.1절). 괜찮은 쓰임은 셋뿐이고, 그 밖의 쓰임이 하나라도 있으면 참이다.
//   name.Sample(샘플러, uv)
//   name.SampleBias(샘플러, uv, bias)
//   name.SampleGrad(샘플러, uv, ddx, ddy)
// 인자가 더 있으면 texel 단위의 offset이나 mip 하한이라 장치 텍스처의 mip을 기준으로 한다. 모르는
// 쓰임이 조용히 흐려지지 않도록 확실한 것만 괜찮다고 본다.
ROCKS_MATERIALCOMPILER_API bool UsesTextureMips(StringView code, StringView name) noexcept;

} // namespace rocks::material::detail
