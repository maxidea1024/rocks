#include "BakeTextureBuild.h"

#include <IgnisCore/Texture/BakeCube.h>

#include <Platform/Memory.h>
#include <TextureTools/TextureLinearDecode.h>

namespace rocks::bake_texture {

namespace bake_texture_build_file {

namespace {

// RGBA32F texel 하나의 float 수다.
constexpr usize RgbaFloats = 4;

// 인코더 채널 배치가 ASTC 노멀(X = R, Y = A)인지다. 이 swizzle을 쓰는 배치는 그것뿐이다
// (TextureFormatSelect).
bool IsNormalLa(TextureSwizzle r, TextureSwizzle g, TextureSwizzle b, TextureSwizzle a) noexcept {
    return r == TextureSwizzle::R && g == TextureSwizzle::A && b == TextureSwizzle::Zero &&
           a == TextureSwizzle::One;
}

// ASTC 노멀 배치의 Y를 G로 옮긴다(Normal 샘플 종류 풀기가 RG를 읽는다).
void MoveNormalLa(Array<LinearColor>& texels) noexcept {
    for (LinearColor& texel : texels) {
        texel = LinearColor(texel.r, texel.a, 0.0f, 1.0f);
    }
}

// mip 하나의 texel을 뒤에 붙인다. slices는 slice 수, sizeZ는 깊이다(하나는 1이다).
Result<void> AddMip(uint32 sizeX, uint32 sizeY, uint32 sizeZ, BakeTexture& out) noexcept {
    BakeTextureMip mip;
    mip.sizeX = sizeX;
    mip.sizeY = sizeY;
    mip.sizeZ = sizeZ;
    mip.firstTexel = out.texels.Size();
    return out.mips.TryPushBack(mip);
}

// RGBA32F 선형 byte를 texel로 옮긴다.
Result<void> AppendLinear(Span<const uint8> bytes, Array<LinearColor>& out) noexcept {
    constexpr usize TexelBytes = RgbaFloats * sizeof(float);
    const usize first = out.Size();
    if (auto resized = out.TryResize(first + bytes.Size() / TexelBytes); !resized) {
        return resized;
    }

    for (usize index = first; index < out.Size(); ++index) {
        float channels[RgbaFloats];
        platform::MemoryCopy(channels, bytes.Data() + (index - first) * TexelBytes, TexelBytes);
        out[index] = LinearColor(channels[0], channels[1], channels[2], channels[3]);
    }

    return Result<void>::Success();
}

Result<void> BuildFromSource(Allocator& allocator, const BakeTextureSource& source,
                             const BakeTextureInput& input, const BakeTextureOptions& options,
                             BakeTexture& out, BakeTextureFailure& failure) noexcept {
    TextureBuildResult built(allocator);
    const TextureCompositeSource composite{input.compositeBytes.View()};
    if (auto done = BuildTextureLinear(allocator, source.settings, input.bytes.View(), built, {},
                                       source.composite ? &composite : nullptr, options.channels);
        !done) {
        return failure.Report(done.Error(), built.failure.code);
    }

    const usize mips = options.firstMipOnly ? 1 : source.mips;
    if (built.mips.Size() < mips) {
        failure.Set();
        return Result<void>::Success();
    }

    usize texels = 0;
    for (usize index = 0; index < mips; ++index) {
        texels += built.mips[index].bytes.Size() / (RgbaFloats * sizeof(float));
    }

    if (auto reserved = out.texels.TryReserve(texels); !reserved) {
        return reserved;
    }

    out.slices = built.numSlices;
    for (usize index = 0; index < mips; ++index) {
        // 옮긴 mip은 바로 비워 두 벌이 함께 사는 시간을 줄인다.
        TextureBuiltMip& mip = built.mips[index];
        if (auto added = AddMip(mip.sizeX, mip.sizeY, mip.sizeZ, out); !added) {
            return added;
        }

        if (auto copied = AppendLinear(mip.bytes.View(), out.texels); !copied) {
            return copied;
        }

        mip.bytes = Array<uint8>(allocator);
    }

    if (options.channels == TextureLinearChannels::Stored &&
        IsNormalLa(built.swizzle[0], built.swizzle[1], built.swizzle[2], built.swizzle[3])) {
        MoveNormalLa(out.texels);
    }

    return Result<void>::Success();
}

Result<void> DecodeCooked(Allocator& allocator, const BakeTextureSource& source,
                          const BakeTextureInput& input, const BakeTextureOptions& options,
                          BakeTexture& out, BakeTextureFailure& failure) noexcept {
    const TexturePlatformData& platform = source.platform;
    const bool stored = options.channels == TextureLinearChannels::Stored;
    TexturePlatformData data(allocator);
    data.dimension = platform.dimension;
    data.pixelFormat = platform.pixelFormat;
    data.srgb = platform.srgb;
    data.numSlices = platform.numSlices;
    if (!stored) {
        data.swizzleR = platform.swizzleR;
        data.swizzleG = platform.swizzleG;
        data.swizzleB = platform.swizzleB;
        data.swizzleA = platform.swizzleA;
    }

    if (auto copied = data.mips.TryAppend(platform.mips.View()); !copied) {
        return copied;
    }

    const bool volume = platform.dimension == TextureDimension::Volume;
    const uint32 mips = options.firstMipOnly ? 1 : source.mips;
    out.slices = source.slices;
    usize offset = 0;
    Array<LinearColor> texels(allocator);
    for (uint32 index = 0; index < mips; ++index) {
        const TextureMipData& mip = platform.mips[index];
        const usize size = static_cast<usize>(mip.byteSize);
        auto bytes = input.bytes.View().TrySlice(offset, size);
        if (!bytes) {
            return failure.Report(bytes.Error());
        }

        if (auto decoded = DecodeTexturePlatformMip(allocator, data, index, bytes.Value(), texels);
            !decoded) {
            return failure.Report(decoded.Error());
        }

        if (auto added = AddMip(mip.sizeX, mip.sizeY, volume ? mip.sizeZ : 1, out); !added) {
            return added;
        }

        if (auto appended = out.texels.TryAppend(texels.View()); !appended) {
            return appended;
        }

        offset += size;
    }

    if (stored &&
        IsNormalLa(platform.swizzleR, platform.swizzleG, platform.swizzleB, platform.swizzleA)) {
        MoveNormalLa(out.texels);
    }

    return Result<void>::Success();
}

// 표본 함수가 믿는 모양인지다: 크기가 0이 아니고, cube는 정사각형이고 면 수가 6의 배수이고, texel
// 수가 mip 크기와 맞는다(손상된 쿠킹 데이터를 거른다).
bool ValidShape(const BakeTexture& texture) noexcept {
    using material::IrTextureKind;
    const bool cube = texture.kind == IrTextureKind::TextureCube;
    const bool cubeArray = texture.kind == IrTextureKind::TextureCubeArray;
    const bool sliced = cube || cubeArray || texture.kind == IrTextureKind::Texture2DArray;
    if (texture.mips.IsEmpty() || texture.slices == 0 || (!sliced && texture.slices != 1) ||
        (cube && texture.slices != BakeCubeFaces) ||
        (cubeArray && texture.slices % BakeCubeFaces != 0)) {
        return false;
    }

    usize texels = 0;
    for (const BakeTextureMip& mip : texture.mips) {
        if (mip.sizeX == 0 || mip.sizeY == 0 || mip.sizeZ == 0 || mip.firstTexel != texels ||
            ((cube || cubeArray) && mip.sizeX != mip.sizeY)) {
            return false;
        }

        texels += static_cast<usize>(mip.sizeX) * mip.sizeY * mip.sizeZ * texture.slices;
    }

    return texels == texture.texels.Size();
}

} // namespace

} // namespace bake_texture_build_file

Result<void> BuildBakeTexture(Allocator& allocator, const BakeTextureSource& source,
                              const BakeTextureInput& input, const BakeTextureOptions& options,
                              BakeTexture& out, BakeTextureFailure& failure) noexcept {
    using namespace bake_texture_build_file;
    out = BakeTexture(allocator);
    out.kind = source.kind;
    out.sampler = source.sampler;
    auto made = source.cooked ? DecodeCooked(allocator, source, input, options, out, failure)
                              : BuildFromSource(allocator, source, input, options, out, failure);
    if (!made || failure.failed) {
        return made;
    }

    if (!ValidShape(out)) {
        failure.Set();
    }

    return Result<void>::Success();
}

} // namespace rocks::bake_texture
