#pragma once

#include "../Private/Texture/BakeTexture.h"

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Graphics/Device.h>
#include <MaterialCompiler/MaterialIrType.h>
#include <Texture/TextureEnums.h>

// WARP 대조 경우의 텍스처다(Docs/Design/Ignis 14.9.4절 "WARP 대조"). 같은 float texel로 CPU
// BakeTexture와 GPU 텍스처를 만든다. texel은 [0, 1] 안 1 / 256 배수의 의사 난수이고 mip·면마다 값이
// 달라, 잘못 고른 mip이나 면이 값으로 드러난다.
//
// 사용 예:
//   bake_texture::BakeTexture texels(allocator);
//   MakeWarpBakeTexture(description, seed, texels);
//   auto texture = CreateWarpTexture(allocator, device, description, texels);
namespace rocks::bake_material_warp {

struct WarpTexture {
    material::IrTextureKind kind = material::IrTextureKind::Texture2D;
    // mip 0 크기다(cube는 sizeX = sizeY, depth는 Texture3D만).
    uint32 sizeX = 4;
    uint32 sizeY = 4;
    uint32 depth = 1;
    // Texture2DArray의 층 수, TextureCubeArray의 cube 수다(그 밖 1).
    uint32 layers = 1;
    uint32 mips = 1;
    // 참이면 R32F(단일 채널 — Border 색 규칙 확인), 거짓이면 RGBA32F다.
    bool singleChannel = false;
    TextureSamplerFilter filter = TextureSamplerFilter::Bilinear;
    // 세 축이 같은 주소 방식을 쓴다.
    TextureAddress address = TextureAddress::Wrap;
    TextureBorderColor border = TextureBorderColor::TransparentBlack;
};

// description의 CPU 자료를 out에 만든다(자기 샘플러 포함). seed가 texel을 정한다. 오류: 할당 실패.
Result<void> MakeWarpBakeTexture(const WarpTexture& description, uint32 seed,
                                 bake_texture::BakeTexture& out) noexcept;

// 같은 texel의 GPU 텍스처다(기본 샘플러 = 자기 샘플러). 오류: 할당·장치 오류.
Result<graphics::TextureHandle> CreateWarpTexture(Allocator& allocator, graphics::Device& device,
                                                  const WarpTexture& description,
                                                  const bake_texture::BakeTexture& texels) noexcept;

// 공유 샘플러의 GPU 값이다: 굽기가 쓰는 등방 filter(Bilinear)다. 런타임은 AnisotropicPoint지만
// 이방성은 대조하지 않는다(결정 IGD47).
graphics::SamplerDesc WarpSharedSampler(graphics::AddressMode address) noexcept;

} // namespace rocks::bake_material_warp
