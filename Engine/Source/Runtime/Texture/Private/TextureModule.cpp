#include <Base/NumericLimits.h>
#include <Core/Module/ModuleEntry.h>
#include <GraphicsTypes/PixelFormat.h>
#include <Texture/Texture.h>
#include <Texture/Texture.module.generated.h>

// Texture 모듈의 진입점과 등록·값 검증 hook이다(Docs/Design/ModuleLoader.ko.md 3.2절, AssetSystem
// 12.8절). 시작할 일이 없다.
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, Texture)

namespace rocks {

using graphics::GetPixelFormatInfo;
using graphics::PixelFormat;
using graphics::PixelFormatFromNumber;
using graphics::PixelFormatKind;

Result<void> RegisterTextureTypes(ModuleRegistration& registration) noexcept {
    return generated::Texture::RegisterModuleTypes(registration);
}

uint32 TextureSourceTexelBytes(TextureSourceFormat format) noexcept {
    switch (format) {
    case TextureSourceFormat::Invalid:
        return 0;
    case TextureSourceFormat::G8:
        return 1;
    case TextureSourceFormat::GA8:
    case TextureSourceFormat::G16:
    case TextureSourceFormat::R16F:
        return 2;
    case TextureSourceFormat::GA16:
    case TextureSourceFormat::RGBA8:
    case TextureSourceFormat::R32F:
        return 4;
    case TextureSourceFormat::RGBA16:
    case TextureSourceFormat::RGBA16F:
        return 8;
    case TextureSourceFormat::RGBA32F:
        return 16;
    }

    return 0;
}

Result<void> TextureSource::Validate(const TextureSource& source) noexcept {
    if (source.format == TextureSourceFormat::Invalid) {
        return Result<void>::Success();
    }

    if (source.sizeX == 0 || source.sizeY == 0 || source.numSlices == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // mip 수는 긴 축(Volume이면 깊이 포함 — 여기서는 차원을 모르므로 slice도 본다)의 사슬 길이
    // 이하다(12.18 TP5a).
    uint32 longest = source.sizeX > source.sizeY ? source.sizeX : source.sizeY;
    longest = source.numSlices > longest ? source.numSlices : longest;
    uint32 chain = 1;
    while (longest > 1) {
        longest >>= 1;
        ++chain;
    }

    if (source.numMips == 0 || source.numMips > chain) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

uint64 TextureSourceBytes(TextureSourceFormat format, uint32 sizeX, uint32 sizeY, uint32 slices,
                          uint32 mips, bool volume) noexcept {
    // 넘치면 0이다(UE FGuardedInt64 — 각 축 32비트라 mip 하나의 곱은 texel 16 byte까지 넘치지 않을
    // 수 있지만 합과 큰 slice 수는 넘칠 수 있다).
    constexpr uint32 SizeBits = 32;
    const uint64 texel = TextureSourceTexelBytes(format);
    const uint64 limit = NumericLimits<uint64>::Max();
    uint64 total = 0;
    for (uint32 mip = 0; mip < mips; ++mip) {
        const uint64 shiftedX = mip < SizeBits ? sizeX >> mip : 0;
        const uint64 shiftedY = mip < SizeBits ? sizeY >> mip : 0;
        const uint64 shiftedZ = mip < SizeBits ? slices >> mip : 0;
        const uint64 x = shiftedX == 0 ? 1 : shiftedX;
        const uint64 y = shiftedY == 0 ? 1 : shiftedY;
        const uint64 z = !volume ? slices : (shiftedZ == 0 ? 1 : shiftedZ);
        const uint64 plane = x * y;
        if (texel != 0 && z != 0 && plane > limit / z / texel) {
            return 0;
        }

        const uint64 bytes = plane * z * texel;
        if (bytes > limit - total) {
            return 0;
        }

        total += bytes;
    }

    return total;
}

Result<void> TexturePlatformData::Validate(const TexturePlatformData& data) noexcept {
    // 0은 아직 쿠킹하지 않은 데이터다(에디터 패키지의 기본값 — 거리장 메타도 기본값 0이어야 한다).
    const TextureDistanceFieldMeta& field = data.distanceField;
    if (data.pixelFormat == 0) {
        return field.spread == 0 && field.contentSizeX == 0 && field.contentSizeY == 0
                   ? Result<void>::Success()
                   : Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 번호는 쿠킹 데이터의 저장 형식이다 — 모르는 번호와 색이 아닌 형식(깊이·다중 plane)은
    // 거부한다. 비압축 색과 블록 압축 색(BC·ASTC·ETC2 — AssetSystem 12.17.5)을 받는다.
    auto format = graphics::PixelFormatFromNumber(data.pixelFormat);
    const graphics::PixelFormatKind kind = format
                                               ? graphics::GetPixelFormatInfo(format.Value()).kind
                                               : graphics::PixelFormatKind::Unknown;
    if (kind != graphics::PixelFormatKind::Color && kind != graphics::PixelFormatKind::Compressed) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 거리장 메타(12.18 TP8): 거리장이면 R16F 한 mip의 2D이고 spread는 쿠킹 상한 이하, 크기는 원래
    // 크기 + 둘레 여백 둘이다. 거리장이 아니면 원래 크기 칸도 0이다.
    if (field.spread == 0) {
        if (field.contentSizeX != 0 || field.contentSizeY != 0) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        return Result<void>::Success();
    }

    const uint64 margin = uint64{field.spread} * 2;
    if (field.spread > TextureDistanceFieldMaxSpread ||
        data.dimension != TextureDimension::Texture2D || format.Value() != PixelFormat::R16Float ||
        data.numMips != 1 || field.contentSizeX == 0 || field.contentSizeY == 0 ||
        uint64{data.sizeX} != field.contentSizeX + margin ||
        uint64{data.sizeY} != field.contentSizeY + margin) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

} // namespace rocks
