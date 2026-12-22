#pragma once

#include "BakeTextureMip.h"
#include "BakeTextureSampler.h"

#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <Core/Memory/Allocator.h>
#include <MaterialCompiler/MaterialIrType.h>

// CPU 표본에 쓰는 텍스처 하나다(Docs/Design/Ignis 14.9.4절 "자료"): mip 사슬 전체의 RGBA32F 선형
// texel과 자기 샘플러를 담는다. BuildBakeTexture가 만들고, 만든 뒤에는 여러 스레드가 읽기만 한다.
namespace rocks::bake_texture {

struct BakeTexture {
    explicit BakeTexture(Allocator& allocator) noexcept : mips(allocator), texels(allocator) {
    }

    BakeTexture(BakeTexture&&) noexcept = default;
    BakeTexture& operator=(BakeTexture&&) noexcept = default;

    material::IrTextureKind kind = material::IrTextureKind::Texture2D;
    // 배열은 층 수, cube는 6, cube 배열은 6 × cube 수, 그 밖은 1이다(모든 mip이 같다).
    uint32 slices = 1;
    Array<BakeTextureMip> mips;
    // mip 순, slice(Texture3D는 깊이) 순, 행 우선이다.
    Array<LinearColor> texels;
    BakeTextureSampler sampler;

    // mip의 texel 하나다. plane은 slice 번호(Texture3D는 깊이 번호)다. 범위는 부르는 쪽이 지킨다.
    const LinearColor& Texel(const BakeTextureMip& mip, uint32 plane, uint32 x,
                             uint32 y) const noexcept {
        return texels[mip.firstTexel + (static_cast<usize>(plane) * mip.sizeY + y) * mip.sizeX + x];
    }
};

} // namespace rocks::bake_texture
