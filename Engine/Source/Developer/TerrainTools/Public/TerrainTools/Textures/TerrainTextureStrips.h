#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Result.h>
#include <Terrain/TerrainAllocator.h>
#include <Texture/TextureSource.h>
#include <TextureTools/TextureLinearDecode.h>
#include <TextureTools/TextureSourceConvert.h>

namespace rocks {

// 한 번에 푸는 texel 수다(한 줄은 넘을 수 있다). RGBA32F라 이 수의 16배 byte가 든다.
inline constexpr uint32 TerrainTextureStripTexels = 1u << 20;

// 텍스처 원본의 mip 0을 몇 줄씩 선형으로 풀어 위에서부터 write(Span<const LinearColor>)에 넘긴다.
// 큰 텍스처도 메모리를 적게 쓴다. 붓 그림, spline 변조, 패치 텍스처가 함께 쓴다(Docs/Design/Terrain
// 8.9.4절, 8.12.3절, 15.5절). bulk는 원본 bulk byte 전체다.
//
// 사용 예:
//   const auto keep = [&](Span<const LinearColor> texels) noexcept { ... };
//   auto decoded = DecodeTerrainTextureStrips(source, gamma, bulk, keep);
//
// 오류: 원본이 없으면 NotFound, bulk가 짧으면 CorruptData, DecodeTextureSourceLinear의 오류.
template <class Write>
Result<void> DecodeTerrainTextureStrips(const TextureSource& source, TextureSourceGamma gamma,
                                        Span<const uint8> bulk, Write& write) noexcept {
    if (source.format == TextureSourceFormat::Invalid || source.sizeX == 0 || source.sizeY == 0) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const usize rowBytes = usize{TextureSourceTexelBytes(source.format)} * source.sizeX;
    if (bulk.Size() < rowBytes * source.sizeY) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    Allocator& allocator = TerrainAllocator();
    const uint32 stripRows = math::Max(TerrainTextureStripTexels / source.sizeX, 1u);
    Array<LinearColor> texels(allocator);
    for (uint32 row = 0; row < source.sizeY; row += stripRows) {
        TextureSource strip;
        strip.format = source.format;
        strip.sizeX = source.sizeX;
        strip.sizeY = math::Min(stripRows, source.sizeY - row);
        strip.numSlices = 1;
        const Span<const uint8> bytes(bulk.Data() + rowBytes * row, rowBytes * strip.sizeY);
        if (auto decoded = DecodeTextureSourceLinear(allocator, strip, gamma, bytes, texels);
            !decoded) {
            return Result<void>::Failure(decoded.Error());
        }

        write(texels.View());
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
