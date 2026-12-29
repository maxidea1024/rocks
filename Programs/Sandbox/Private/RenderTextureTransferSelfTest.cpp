#include "RenderTextureTransferSelfTest.h"

#include <Core/Containers/Array.h>
#include <Platform/Memory.h>
#include <stdio.h>

namespace sandbox {

namespace {

using namespace rocks;
using namespace rocks::graphics;

// 배열의 층, volume의 깊이다.
constexpr uint32 ArrayLayers = 3;
constexpr uint32 VolumeDepth = 4;
// 사각형을 올릴 때 원본 행 사이에 넣는 빈 texel 수와 그 자리의 byte다(올라가면 안 된다).
constexpr uint32 PaddingTexels = 2;
constexpr uint8 PaddingByte = 0xEE;

uint32 failures = 0;
const char* backendName = "";

void Check(bool condition, const char* what) noexcept {
    if (!condition) {
        ++failures;
        printf("  [FAIL] %s render texture transfer: %s\n", backendName, what);
    }
}

constexpr PixelFormat Formats[] = {
    PixelFormat::R8Unorm,        PixelFormat::RG8Unorm,     PixelFormat::RGBA8Unorm,
    PixelFormat::RGBA8UnormSrgb, PixelFormat::R16Float,     PixelFormat::RG16Float,
    PixelFormat::RGBA16Float,    PixelFormat::R32Float,     PixelFormat::RG32Float,
    PixelFormat::RGBA32Float,    PixelFormat::RGB10A2Unorm, PixelFormat::R32Sint,
    PixelFormat::R32Uint,
};

struct ShapeRow {
    const char* name;
    TextureDimension dimension;
    uint32 width;
    uint32 height;
    uint32 depth;
    uint32 arraySize;
    PixelFormatCaps caps;
};

constexpr ShapeRow Shapes[] = {
    {"2D", TextureDimension::Texture2D, 16, 6, 1, 1, PixelFormatCaps::None},
    {"2D array", TextureDimension::Texture2DArray, 8, 8, 1, ArrayLayers, PixelFormatCaps::None},
    {"cube", TextureDimension::TextureCube, 8, 8, 1, 1, PixelFormatCaps::TextureCube},
    {"volume", TextureDimension::Texture3D, 8, 6, VolumeDepth, 1, PixelFormatCaps::Texture3D},
};

// 이미지마다 다른 무늬다. byte가 0x10에서 0x3F 사이라 float 형식에서 NaN이나 비정규 수가 되지
// 않는다(표준 읽기 조합으로 바꿔 읽는 장치도 같은 byte를 준다).
uint8 PatternByte(uint32 seed, usize index) noexcept {
    return static_cast<uint8>(0x10u + (seed * 11u + static_cast<uint32>(index) * 7u) % 0x30u);
}

bool FillPattern(Array<uint8>& out, uint64 bytes, uint32 seed) noexcept {
    if (!out.TryResize(static_cast<usize>(bytes))) {
        return false;
    }

    for (usize index = 0; index < out.Size(); ++index) {
        out[index] = PatternByte(seed, index);
    }

    return true;
}

uint32 ImageSeed(uint32 level, uint32 layer) noexcept {
    return level * 17u + layer + 1u;
}

// 이미지 한 장을 비동기로 읽어 expected와 견준다.
bool ImageIs(Device& device, TextureHandle texture, uint32 level, uint32 layer,
             Span<const uint8> expected, Allocator& allocator) noexcept {
    auto request = device.RequestReadback(texture, level, layer);
    if (!request) {
        printf("    mip %u layer %u readback failed (%s)\n", level, layer,
               ErrorCodeName(request.Error()));
        return false;
    }

    const ReadbackHandle handle = request.Value().handle;
    Array<uint8> read(allocator);
    bool same = false;
    if (request.Value().bytes != expected.Size()) {
        printf("    mip %u layer %u readback is %llu bytes, expected %llu\n", level, layer,
               static_cast<unsigned long long>(request.Value().bytes),
               static_cast<unsigned long long>(expected.Size()));
    } else if (read.TryResize(expected.Size()) && device.WaitFence(request.Value().completion)) {
        auto copied = device.TryReadback(handle, read.View());
        same = copied && copied.Value();
        for (usize index = 0; same && index < read.Size(); ++index) {
            if (read[index] != expected[index]) {
                printf("    mip %u layer %u byte %llu is 0x%02x, expected 0x%02x\n", level, layer,
                       static_cast<unsigned long long>(index), read[index], expected[index]);
                same = false;
            }
        }
    }

    device.ReleaseReadback(handle);
    return same;
}

// 모든 이미지에 다른 무늬를 올린 뒤 하나씩 읽는다. 이어서 마지막 층의 사각형만 바꾸고, 그 이미지는
// 사각형만, 나머지 이미지는 그대로인지 본다.
bool RunImages(Device& device, TextureHandle texture, const TextureDesc& desc,
               Allocator& allocator) noexcept {
    const uint32 texelBytes = GetPixelFormatInfo(desc.format).blockBytes;
    Array<uint8> pattern(allocator);
    for (uint32 level = 0; level < desc.mipLevels; ++level) {
        const uint32 width = MipExtent(desc.width, level);
        const uint32 height = MipExtent(desc.height, level);
        const uint64 rowBytes = uint64{width} * texelBytes;
        for (uint32 layer = 0; layer < TextureMipImageCount(desc, level); ++layer) {
            if (!FillPattern(pattern, rowBytes * height, ImageSeed(level, layer))) {
                return false;
            }

            const TextureRegion2D whole{0, 0, width, height, layer};
            auto updated =
                device.UpdateTextureRegion(texture, level, whole, rowBytes, pattern.View());
            if (!updated) {
                printf("    mip %u layer %u upload failed (%s)\n", level, layer,
                       ErrorCodeName(updated.Error()));
                return false;
            }
        }
    }

    const uint32 lastLayer = TextureMipImageCount(desc, 0) - 1;
    const TextureRegion2D corner{1, 2, 3, 2, lastLayer};
    const uint64 cornerRow = uint64{corner.width} * texelBytes;
    const uint64 cornerPitch = uint64{corner.width + PaddingTexels} * texelBytes;
    const uint32 cornerSeed = 40;
    Array<uint8> padded(allocator);
    if (!padded.TryResize(static_cast<usize>(cornerPitch * corner.height))) {
        return false;
    }

    for (usize index = 0; index < padded.Size(); ++index) {
        const usize column = index % static_cast<usize>(cornerPitch);
        const usize row = index / static_cast<usize>(cornerPitch);
        padded[index] = column < cornerRow
                            ? PatternByte(cornerSeed, row * static_cast<usize>(cornerRow) + column)
                            : PaddingByte;
    }

    if (!device.UpdateTextureRegion(texture, 0, corner, cornerPitch, padded.View())) {
        return false;
    }

    for (uint32 level = 0; level < desc.mipLevels; ++level) {
        const uint64 rowBytes = uint64{MipExtent(desc.width, level)} * texelBytes;
        const uint64 bytes = rowBytes * MipExtent(desc.height, level);
        for (uint32 layer = 0; layer < TextureMipImageCount(desc, level); ++layer) {
            if (!FillPattern(pattern, bytes, ImageSeed(level, layer))) {
                return false;
            }

            if (level == 0 && layer == lastLayer) {
                for (uint32 row = 0; row < corner.height; ++row) {
                    platform::MemoryCopy(pattern.Data() +
                                             static_cast<usize>((corner.y + row) * rowBytes +
                                                                uint64{corner.x} * texelBytes),
                                         padded.Data() + static_cast<usize>(row * cornerPitch),
                                         static_cast<usize>(cornerRow));
                }
            }

            if (!ImageIs(device, texture, level, layer, pattern.View(), allocator)) {
                return false;
            }
        }
    }

    // mip 전체 갱신도 render target을 받는다.
    const auto imageBytes =
        static_cast<usize>(TextureMipBytes(desc, 0) / TextureMipImageCount(desc, 0));
    return FillPattern(pattern, TextureMipBytes(desc, 0), 50) &&
           device.UpdateTexture(texture, 0, pattern.View()).IsOk() &&
           ImageIs(device, texture, 0, lastLayer,
                   Span<const uint8>(pattern.Data() + lastLayer * imageBytes, imageBytes),
                   allocator);
}

void RunFormat(Device& device, PixelFormat format, Allocator& allocator) noexcept {
    const PixelFormatCaps caps = device.GetPixelFormatCaps(format);
    if (!HasPixelFormatCaps(caps, PixelFormatCaps::RenderTarget)) {
        return;
    }

    for (const ShapeRow& shape : Shapes) {
        if (!HasPixelFormatCaps(caps, shape.caps)) {
            continue;
        }

        TextureDesc desc;
        desc.dimension = shape.dimension;
        desc.width = shape.width;
        desc.height = shape.height;
        desc.depth = shape.depth;
        desc.arraySize = shape.arraySize;
        desc.format = format;
        desc.usage = TextureUsage::RenderTarget;
        desc.mipLevels =
            HasPixelFormatCaps(caps, PixelFormatCaps::Mipmaps) ? TextureFullMipCount(desc) : 1;
        char what[128] = {};
        (void)snprintf(what, sizeof(what), "%s %s, %u mips", GetPixelFormatInfo(format).name,
                       shape.name, desc.mipLevels);
        auto texture = device.CreateTexture(desc, {});
        if (!texture) {
            printf("    %s creation failed (%s)\n", what, ErrorCodeName(texture.Error()));
            Check(false, what);
            continue;
        }

        // render target은 만든 뒤 바로 지운다(RenderTargetTexture 5.1절).
        const bool cleared =
            device.ClearRenderTexture(texture.Value(), ClearColor{0.0f, 0.0f, 0.0f, 0.0f}).IsOk();
        Check(cleared && RunImages(device, texture.Value(), desc, allocator), what);
        device.Retire(texture.Value());
    }
}

// 패스가 쓴 내용 위에 올리기, 올린 내용을 읽는 패스, 거부하는 대상과 범위다.
void RunRules(Device& device, Allocator& allocator) noexcept {
    constexpr uint32 Size = 4;
    constexpr uint32 TexelBytes = 4;
    constexpr uint32 RowBytes = Size * TexelBytes;
    TextureDesc desc;
    desc.dimension = TextureDimension::Texture2DArray;
    desc.arraySize = 2;
    desc.width = Size;
    desc.height = Size;
    desc.format = PixelFormat::RGBA8Unorm;
    desc.usage = TextureUsage::RenderTarget;
    auto target = device.CreateTexture(desc, {});
    Array<uint8> white(allocator);
    Check(target.IsOk() && white.TryResize(RowBytes * Size), "rule textures are created");
    if (!target || white.Size() != RowBytes * Size) {
        return;
    }

    platform::MemorySet(white.Data(), 0xFF, white.Size());
    const auto pass = [&](LoadAction load, const ClearColor& color) noexcept {
        PassDesc passDesc;
        passDesc.colorCount = 1;
        passDesc.colors[0].texture = target.Value();
        passDesc.colors[0].slice = 1;
        passDesc.colors[0].load = load;
        passDesc.colors[0].clear = color;
        return device.BeginPass(passDesc);
    };
    Check(device.ClearRenderTexture(target.Value(), ClearColor{0.0f, 0.0f, 0.0f, 0.0f}).IsOk(),
          "the target is cleared");
    auto clearing = pass(LoadAction::Clear, ClearColor{1.0f, 1.0f, 1.0f, 1.0f});
    Check(clearing.IsOk(), "a pass clears layer 1");
    if (clearing) {
        Check(device.RequestReadback(target.Value(), 0, 1).Error() == ErrorCode::Busy,
              "a readback while recording is refused");
        Check(device.EndFrame().IsOk(), "the clearing pass ends");
    }

    // 사각형 하나만 0x20으로 바꾸고, 그 내용을 불러오는 패스를 지난 뒤 읽는다.
    uint8 small[2 * TexelBytes];
    platform::MemorySet(small, 0x20, sizeof(small));
    const TextureRegion2D row{1, 2, 2, 1, 1};
    Check(device
              .UpdateTextureRegion(target.Value(), 0, row, sizeof(small),
                                   Span<const uint8>(small, sizeof(small)))
              .IsOk(),
          "an upload follows a pass");
    auto loading = pass(LoadAction::Load, {});
    Check(loading.IsOk(), "a pass loads the uploaded layer");
    if (loading) {
        Check(device.EndFrame().IsOk(), "the loading pass ends");
    }

    platform::MemoryCopy(white.Data() + row.y * RowBytes + row.x * TexelBytes, small,
                         sizeof(small));
    Check(ImageIs(device, target.Value(), 0, 1, white.View(), allocator),
          "the upload keeps the rest of the pass output");
    platform::MemorySet(white.Data(), 0, white.Size());
    Check(ImageIs(device, target.Value(), 0, 0, white.View(), allocator),
          "the other layer is untouched");

    const auto uploads = [&](TextureHandle texture, uint32 mip,
                             const TextureRegion2D& region) noexcept {
        return device
            .UpdateTextureRegion(texture, mip, region, sizeof(small),
                                 Span<const uint8>(small, sizeof(small)))
            .Error();
    };
    Check(uploads(target.Value(), 0, {0, 0, 2, 1, 2}) == ErrorCode::InvalidArgument &&
              uploads(target.Value(), 1, {0, 0, 2, 1, 0}) == ErrorCode::InvalidArgument,
          "an upload outside the layers and mips is rejected");
    Check(device.RequestReadback(target.Value(), 0, 2).Error() == ErrorCode::InvalidArgument &&
              device.RequestReadback(target.Value(), 1, 0).Error() == ErrorCode::InvalidArgument,
          "a readback outside the layers and mips is rejected");

    TextureViewDesc viewDesc;
    viewDesc.format = desc.format;
    auto view = device.CreateTextureView(target.Value(), viewDesc);
    if (view) {
        Check(uploads(view.Value(), 0, {0, 0, 2, 1, 0}) == ErrorCode::InvalidArgument &&
                  device.RequestReadback(view.Value(), 0, 0).Error() == ErrorCode::InvalidArgument,
              "a texture view is rejected");
        device.Retire(view.Value());
    }

    TextureDesc sampledDesc = desc;
    sampledDesc.usage = TextureUsage::Sampled;
    Array<uint8> pixels(allocator);
    const bool sized = FillPattern(pixels, TextureMipBytes(desc, 0), 1);
    auto sampled = sized ? device.CreateTexture(sampledDesc, pixels.View())
                         : Result<TextureHandle>::Failure(ErrorCode::OutOfMemory);
    Check(sampled.IsOk(), "the sampled texture is created");
    if (sampled) {
        Check(device.RequestReadback(sampled.Value(), 0, 0).Error() == ErrorCode::InvalidArgument,
              "a readback of a texture without the RenderTarget usage is rejected");
        device.Retire(sampled.Value());
    }

    if ((device.GetPixelFormatSampleCounts(desc.format) & SampleCountBit(4)) != 0) {
        TextureDesc msaaDesc = desc;
        msaaDesc.dimension = TextureDimension::Texture2D;
        msaaDesc.arraySize = 1;
        msaaDesc.sampleCount = 4;
        auto msaa = device.CreateTexture(msaaDesc, {});
        Check(msaa.IsOk(), "the multisample target is created");
        if (msaa) {
            Check(uploads(msaa.Value(), 0, {0, 0, 2, 1, 0}) == ErrorCode::InvalidArgument &&
                      device.UpdateTexture(msaa.Value(), 0, white.View()).Error() ==
                          ErrorCode::InvalidArgument &&
                      device.RequestReadback(msaa.Value(), 0, 0).Error() ==
                          ErrorCode::InvalidArgument,
                  "a multisample target is rejected");
            device.Retire(msaa.Value());
        }
    }

    device.Retire(target.Value());
    Check(uploads(target.Value(), 0, {0, 0, 2, 1, 0}) == ErrorCode::StaleHandle &&
              device.RequestReadback(target.Value(), 0, 0).Error() == ErrorCode::StaleHandle,
          "a retired texture is stale");
}

} // namespace

uint32 RunRenderTextureTransferChecks(const char* name, Device& device,
                                      Allocator& allocator) noexcept {
    failures = 0;
    backendName = name;
    const uint64 errors = device.ValidationErrorCount();
    for (const PixelFormat format : Formats) {
        RunFormat(device, format, allocator);
    }

    RunRules(device, allocator);
    Check(device.WaitIdle().IsOk(), "render texture transfer checks finish idle");
    Check(device.ValidationErrorCount() == errors, "no validation errors");
    return failures;
}

} // namespace sandbox
