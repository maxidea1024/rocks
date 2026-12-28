#pragma once

#include <IgnisCore/Texture/BakeTextureFilter.h>

#include <Core/Math/Color.h>
#include <GraphicsTypes/PixelFormat.h>
#include <Texture/TextureEnums.h>

namespace rocks {

struct TextureSamplerSettings;

} // namespace rocks

// 굽기 표본의 샘플러다(Docs/Design/Ignis 14.9.4절 "샘플러").
//
// 사용 예:
//   const BakeTextureSampler own =
//       MakeBakeTextureSampler(TextureCookSampler(texture, dimension, group), pixelFormat);
//   const LinearColor color = SampleBakeTexture(baked, own, uv, lod);
namespace rocks::bake_texture {

struct BakeTextureSampler {
    BakeTextureFilter filter = BakeTextureFilter::Bilinear;
    TextureAddress addressU = TextureAddress::Wrap;
    TextureAddress addressV = TextureAddress::Wrap;
    TextureAddress addressW = TextureAddress::Wrap;
    // Border 주소가 범위 밖에서 읽는 색이다(형식에 없는 성분은 채워 둔 값 — BakeBorderColor).
    LinearColor border = LinearColor(0.0f, 0.0f, 0.0f, 0.0f);
};

// 샘플러 filter의 굽기 대응이다: 이방성은 mip filter가 같은 등방 filter다(AnisotropicPoint →
// Bilinear, AnisotropicLinear → Trilinear — 결정 IGD47).
ROCKS_IGNIS_API BakeTextureFilter BakeFilterOf(TextureSamplerFilter filter) noexcept;

// Border 색을 형식 format으로 읽은 값이다. 형식에 없는 성분은 texel과 같이 G·B = 0, A = 1이다(예:
// BC4의 TransparentBlack은 (0, 0, 0, 1)).
ROCKS_IGNIS_API LinearColor BakeBorderColor(TextureBorderColor color,
                                            graphics::PixelFormat format) noexcept;

// 텍스처 자신의 샘플러(TextureCookSampler 또는 platformData.sampler)를 굽기 샘플러로 바꾼다.
// format은 텍스처의 저장 형식이다.
ROCKS_IGNIS_API BakeTextureSampler MakeBakeTextureSampler(const TextureSamplerSettings& settings,
                                                          graphics::PixelFormat format) noexcept;

// 공유 샘플러(SharedWrap·SharedClamp)다. 런타임은 World 그룹의 AnisotropicPoint라 Bilinear다.
ROCKS_IGNIS_API BakeTextureSampler SharedBakeTextureSampler(TextureAddress address) noexcept;

} // namespace rocks::bake_texture
