#include "TextureCopyRegionSelfTest.h"
#include "SandboxShaders.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Graphics/DeviceCaps.h>
#include <Platform/Memory.h>
#include <stdio.h>

namespace sandbox {

namespace {

using namespace rocks;
using namespace rocks::graphics;

// 그려서 견줄 때 대상 한 변이다. 시험하는 압축 텍스처의 가장 큰 변(ASTC 12 × 12 블록 네 개)을
// 담는다.
constexpr uint32 CanvasExtent = 48;
constexpr uint32 CanvasBytes = CanvasExtent * CanvasExtent * 4;

// 정수 texel → 블록 시험의 크기다: 대상은 블록 4 × 4(mip 둘), 원본은 texel 5 × 4다.
constexpr uint32 BlockColumns = 4;
constexpr uint32 BlockRows = 4;
constexpr uint32 SourceColumns = 5;
constexpr uint32 SourceRows = 4;

uint32 failures = 0;
// Unsupported로 답한 형식 짝의 수다(OpenGL만 — RunRegions).
uint32 unsupportedCopies = 0;
const char* backendName = "";

void Check(bool condition, const char* what) noexcept {
    if (!condition) {
        ++failures;
        printf("  [FAIL] %s texture copy region: %s\n", backendName, what);
    }
}

void PrintLastError(Device& device) noexcept {
    printf("    %.*s\n", static_cast<int>(device.LastError().ByteCount()),
           device.LastError().Data());
}

// TextureCopyRegion.rsf의 그리기별 상수다.
struct CopyRegionConstants {
    float level[4] = {};
};

// seed마다 다른 결정적 byte 열이다. ASTC는 아무 byte나 넣으면 거의 모든 블록이 무효 블록(같은 오류
// 색)이라 견주는 뜻이 없으므로, 색 하나짜리 블록(void extent)의 고정 앞부분을 넣고 색만 바꾼다.
void FillPattern(PixelFormat format, uint32 seed, Span<uint8> bytes) noexcept {
    uint32 state = seed * 2654435761u + 12345u;
    for (usize index = 0; index < bytes.Size(); ++index) {
        state = state * 1664525u + 1013904223u;
        bytes[index] = static_cast<uint8>(state >> 24);
    }

    constexpr uint8 VoidExtent[8] = {0xFC, 0xFD, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    constexpr usize AstcBlockBytes = 16;
    if (GetPixelFormatInfo(format).compression != PixelCompression::ASTC) {
        return;
    }

    for (usize block = 0; block + AstcBlockBytes <= bytes.Size(); block += AstcBlockBytes) {
        platform::MemoryCopy(bytes.Data() + block, VoidExtent, sizeof(VoidExtent));
    }
}

// 텍스처 하나와 그 내용의 CPU 사본이다(초기 픽셀 배치). 복사를 사본에도 똑같이 해 기대값으로 쓴다.
struct Image {
    TextureDesc desc;
    Array<uint8> bytes;
    TextureHandle texture;

    explicit Image(Allocator& allocator) noexcept : bytes(allocator) {
    }
};

TextureDesc ImageDesc(PixelFormat format, uint32 width, uint32 height, uint32 mipLevels) noexcept {
    TextureDesc desc;
    desc.width = width;
    desc.height = height;
    desc.format = format;
    desc.mipLevels = mipLevels;
    desc.sampler.filter = Filter::Point;
    return desc;
}

// desc의 텍스처를 seed의 byte로 만든다.
bool Create(Device& device, const TextureDesc& desc, uint32 seed, Image& image) noexcept {
    image.desc = desc;
    if (!image.bytes.TryResize(static_cast<usize>(TextureDataBytes(desc)))) {
        return false;
    }

    FillPattern(desc.format, seed, image.bytes.View());
    auto texture = device.CreateTexture(desc, image.bytes.View());
    if (!texture) {
        PrintLastError(device);
        return false;
    }

    image.texture = texture.Value();
    return true;
}

void Release(Device& device, Image& image) noexcept {
    if (!image.texture.IsNull()) {
        device.Retire(image.texture);
        image.texture = {};
    }
}

// mip의 첫 byte 자리다(TextureDesc의 초기 픽셀 배치 — mip 우선).
usize MipOffset(const TextureDesc& desc, uint32 mip) noexcept {
    usize offset = 0;
    for (uint32 level = 0; level < mip; ++level) {
        offset += static_cast<usize>(TextureMipBytes(desc, level));
    }

    return offset;
}

// region의 복사를 CPU 사본에 한다. 규칙 함수(CheckTextureCopyRegion)의 결과를 쓰지 않고 블록 크기로
// 따로 계산한다.
void CopyOnCpu(Image& destination, const Image& source, const TextureCopyRegion& region) noexcept {
    const PixelFormatInfo& to = GetPixelFormatInfo(destination.desc.format);
    const PixelFormatInfo& from = GetPixelFormatInfo(source.desc.format);
    const auto pitch = [](const Image& image, const PixelFormatInfo& info, uint32 mip) noexcept {
        const uint32 width = MipExtent(image.desc.width, mip);
        return static_cast<usize>((width + info.blockWidth - 1) / info.blockWidth) *
               info.blockBytes;
    };
    const auto start = [&](const Image& image, const PixelFormatInfo& info, uint32 mip,
                           uint32 slice, IntVec2 offset) noexcept {
        const usize sliceBytes =
            static_cast<usize>(TextureMipBytes(image.desc, mip)) / TextureSliceCount(image.desc);
        return MipOffset(image.desc, mip) + slice * sliceBytes +
               static_cast<usize>(offset.y / info.blockHeight) * pitch(image, info, mip) +
               static_cast<usize>(offset.x / info.blockWidth) * info.blockBytes;
    };
    const usize columns =
        static_cast<usize>((region.size.x + from.blockWidth - 1) / from.blockWidth);
    const usize rows =
        static_cast<usize>((region.size.y + from.blockHeight - 1) / from.blockHeight);
    const usize toPitch = pitch(destination, to, region.destinationMip);
    const usize fromPitch = pitch(source, from, region.sourceMip);
    uint8* write =
        destination.bytes.Data() + start(destination, to, region.destinationMip,
                                         region.destinationSlice, region.destinationOffset);
    const uint8* read = source.bytes.Data() + start(source, from, region.sourceMip,
                                                    region.sourceSlice, region.sourceOffset);
    for (usize row = 0; row < rows; ++row) {
        platform::MemoryCopy(write + row * toPitch, read + row * fromPitch,
                             columns * from.blockBytes);
    }
}

// 압축 텍스처의 mip을 그려 견주는 대상과 파이프라인이다.
struct Canvas {
    Device& device;
    Array<uint8> actual;
    Array<uint8> expected;
    TextureHandle target;
    PipelineHandle pipeline;
    uint32 slot = MaxResourceSlots;

    Canvas(Device& owner, Allocator& allocator) noexcept
        : device(owner), actual(allocator), expected(allocator) {
    }

    bool Initialize() noexcept {
        TextureDesc desc = ImageDesc(PixelFormat::RGBA8Unorm, CanvasExtent, CanvasExtent, 1);
        desc.usage = TextureUsage::RenderTarget;
        auto created = device.CreateTexture(desc, {});
        PipelineDesc pipelineDesc;
        pipelineDesc.colorFormats[0] = PixelFormat::RGBA8Unorm;
        pipelineDesc.drawConstantBytes = sizeof(CopyRegionConstants);
        slot = shaders::TextureSlot(shaders::TextureCopyRegionLevelPS, "Source");
        auto made = shaders::CreateGraphicsPipeline(
            device, shaders::FullScreenVS, shaders::TextureCopyRegionLevelPS, pipelineDesc);
        if (created) {
            target = created.Value();
        }

        if (made) {
            pipeline = made.Value();
        }

        if (!created || !made) {
            PrintLastError(device);
        }

        return created && made && actual.TryResize(CanvasBytes) && expected.TryResize(CanvasBytes);
    }

    bool Draw(TextureHandle texture, const TextureDesc& desc, uint32 mip,
              Span<uint8> pixels) noexcept {
        CopyRegionConstants constants;
        constants.level[0] = static_cast<float>(mip);
        constants.level[1] = static_cast<float>(MipExtent(desc.width, mip) - 1);
        constants.level[2] = static_cast<float>(MipExtent(desc.height, mip) - 1);
        auto frame = device.BeginOffscreen(target, {});
        if (!frame) {
            return false;
        }

        CommandContext& commands = *frame.Value();
        commands.SetPipeline(pipeline);
        commands.SetTexture(ShaderStage::Pixel, slot, texture);
        const bool set = commands.SetDrawConstants(DrawConstantBytes(constants)).IsOk();
        commands.Draw(3);
        return device.EndFrame().IsOk() && set && device.ReadPixels(target, pixels).IsOk();
    }

    void Release() noexcept {
        if (!pipeline.IsNull()) {
            device.Retire(pipeline);
        }

        if (!target.IsNull()) {
            device.Retire(target);
        }
    }
};

// image의 모든 mip을 그려 CPU 사본으로 새로 만든 텍스처와 견준다. before는 복사 전 byte다: 사본이
// before와 다른 mip은 그림도 달라야 한다(견주는 방법이 차이를 볼 수 있다는 확인).
bool DrawsExpected(Canvas& canvas, const Image& image, Span<const uint8> before) noexcept {
    Device& device = canvas.device;
    auto expected = device.CreateTexture(image.desc, image.bytes.View());
    auto original = device.CreateTexture(image.desc, before);
    bool same = expected && original;
    for (uint32 mip = 0; same && mip < image.desc.mipLevels; ++mip) {
        same =
            canvas.Draw(expected.Value(), image.desc, mip, canvas.expected.View()) &&
            canvas.Draw(image.texture, image.desc, mip, canvas.actual.View()) &&
            platform::MemoryCompare(canvas.actual.Data(), canvas.expected.Data(), CanvasBytes) == 0;
        const usize offset = MipOffset(image.desc, mip);
        const auto bytes = static_cast<usize>(TextureMipBytes(image.desc, mip));
        const bool changed = platform::MemoryCompare(image.bytes.Data() + offset,
                                                     before.Data() + offset, bytes) != 0;
        if (same && changed) {
            same = canvas.Draw(original.Value(), image.desc, mip, canvas.actual.View()) &&
                   platform::MemoryCompare(canvas.actual.Data(), canvas.expected.Data(),
                                           CanvasBytes) != 0;
        }
    }

    if (expected) {
        device.Retire(expected.Value());
    }

    if (original) {
        device.Retire(original.Value());
    }

    return same;
}

// image의 모든 mip·slice가 CPU 사본과 같은지다. byte로 읽지 못하는 형식은 그려서 견준다.
bool Matches(Canvas& canvas, const Image& image, Span<const uint8> before,
             Allocator& allocator) noexcept {
    for (uint32 mip = 0; mip < image.desc.mipLevels; ++mip) {
        const auto bytes = static_cast<usize>(TextureMipBytes(image.desc, mip));
        Array<uint8> read(allocator);
        if (!read.TryResize(bytes)) {
            return false;
        }

        auto readback = canvas.device.ReadTexture(image.texture, mip, 0, read.View());
        if (!readback) {
            const bool compressed =
                GetPixelFormatInfo(image.desc.format).kind == PixelFormatKind::Compressed;
            return readback.Error() == ErrorCode::Unsupported && compressed &&
                   DrawsExpected(canvas, image, before);
        }

        const uint8* expected = image.bytes.Data() + MipOffset(image.desc, mip);
        for (usize index = 0; index < bytes; ++index) {
            if (read[index] != expected[index]) {
                printf("    mip %u byte %zu = 0x%02X, expected 0x%02X\n", mip, index, read[index],
                       expected[index]);
                return false;
            }
        }
    }

    return true;
}

// 복사 하나를 기록하고 CPU 사본에도 한다.
Result<void> Copy(CommandContext& commands, Image& destination, const Image& source,
                  const TextureCopyRegion& region) noexcept {
    auto copied = commands.CopyTextureRegion(destination.texture, source.texture, region);
    if (copied) {
        CopyOnCpu(destination, source, region);
    }

    return copied;
}

// source에서 destination으로 regions를 한 기록에서 복사하고 대상 전체를 견준다.
void RunRegions(Canvas& canvas, Image& destination, const Image& source,
                Span<const TextureCopyRegion> regions, const char* what,
                Allocator& allocator) noexcept {
    Device& device = canvas.device;
    Array<uint8> before(allocator);
    const bool kept = before.TryAppend(destination.bytes.View()).IsOk();
    auto frame = device.BeginPass(PassDesc{});
    bool recorded = kept && frame;
    // OpenGL은 context에 따라 옮기지 못하는 형식 짝이 있다. 그때는 아무것도 바뀌지 않아야 한다.
    bool unsupported = false;
    for (usize index = 0; recorded && !unsupported && index < regions.Size(); ++index) {
        const Result<void> copied = Copy(*frame.Value(), destination, source, regions[index]);
        unsupported = index == 0 && !copied && copied.Error() == ErrorCode::Unsupported &&
                      device.Info().backend == Backend::OpenGL;
        recorded = copied || unsupported;
    }

    unsupportedCopies += unsupported ? 1u : 0u;
    const bool submitted = frame && device.EndFrame();
    const bool passed =
        recorded && submitted && Matches(canvas, destination, before.View(), allocator);
    Check(passed, what);
    if (!passed) {
        PrintLastError(device);
    }
}

// 배열의 mip·slice·위치와 한 기록 안에서 이어지는 복사다.
void RunArrayCopies(Canvas& canvas, Allocator& allocator) noexcept {
    Device& device = canvas.device;
    TextureDesc desc = ImageDesc(PixelFormat::RGBA8Unorm, 16, 12, 3);
    desc.dimension = TextureDimension::Texture2DArray;
    desc.arraySize = 3;
    Image first(allocator);
    Image second(allocator);
    Image third(allocator);
    const bool created = Create(device, desc, 1, first) && Create(device, desc, 2, second) &&
                         Create(device, desc, 3, third);
    Check(created, "RGBA8 arrays are created");
    if (created) {
        TextureCopyRegion crossMip;
        crossMip.sourceMip = 1;
        crossMip.sourceSlice = 2;
        crossMip.sourceOffset = IntVec2(1, 2);
        crossMip.destinationSlice = 1;
        crossMip.destinationOffset = IntVec2(7, 8);
        crossMip.size = IntVec2(5, 3);
        TextureCopyRegion wholeMip;
        wholeMip.sourceMip = 2;
        wholeMip.destinationMip = 2;
        wholeMip.destinationSlice = 2;
        wholeMip.size = IntVec2(4, 3);
        const TextureCopyRegion regions[] = {crossMip, wholeMip};
        RunRegions(canvas, second, first, regions,
                   "array copies land in the named mip, slice and offset only", allocator);

        // 방금 쓴 텍스처를 같은 기록에서 원본으로 읽는다(장치가 메우는 전이).
        TextureCopyRegion back;
        back.sourceSlice = 1;
        back.sourceOffset = IntVec2(6, 7);
        back.destinationMip = 1;
        back.destinationOffset = IntVec2(0, 1);
        back.size = IntVec2(8, 5);
        auto frame = device.BeginPass(PassDesc{});
        const bool recorded = frame && Copy(*frame.Value(), second, first, crossMip) &&
                              Copy(*frame.Value(), third, second, back);
        Check(frame && device.EndFrame() && recorded && Matches(canvas, second, {}, allocator) &&
                  Matches(canvas, third, {}, allocator),
              "a texture written by a copy is the source of the next copy in the same frame");
    }

    Release(device, first);
    Release(device, second);
    Release(device, third);
}

void RunCubeCopies(Canvas& canvas, Allocator& allocator) noexcept {
    Device& device = canvas.device;
    TextureDesc cubeDesc = ImageDesc(PixelFormat::RGBA8Unorm, 8, 8, 2);
    cubeDesc.dimension = TextureDimension::TextureCube;
    Image cube(allocator);
    Image plane(allocator);
    const bool created = Create(device, cubeDesc, 4, cube) &&
                         Create(device, ImageDesc(PixelFormat::RGBA8Unorm, 8, 8, 1), 5, plane);
    Check(created, "a cube and a 2D texture are created");
    if (created) {
        TextureCopyRegion face;
        face.destinationSlice = 4;
        face.destinationOffset = IntVec2(2, 1);
        face.size = IntVec2(6, 5);
        TextureCopyRegion mip;
        mip.sourceOffset = IntVec2(4, 4);
        mip.destinationMip = 1;
        mip.destinationSlice = 5;
        mip.size = IntVec2(4, 4);
        const TextureCopyRegion regions[] = {face, mip};
        RunRegions(canvas, cube, plane, regions, "2D to cube copies change only the named faces",
                   allocator);
        TextureCopyRegion out;
        out.sourceSlice = 4;
        out.sourceOffset = IntVec2(1, 0);
        out.destinationOffset = IntVec2(0, 3);
        out.size = IntVec2(7, 5);
        RunRegions(canvas, plane, cube, Span<const TextureCopyRegion>(&out, 1),
                   "a cube face copies into a 2D texture", allocator);
    }

    Release(device, cube);
    Release(device, plane);
}

void RunSrgbPairCopy(Canvas& canvas, Allocator& allocator) noexcept {
    Device& device = canvas.device;
    Image linear(allocator);
    Image encoded(allocator);
    const bool created =
        Create(device, ImageDesc(PixelFormat::RGBA8Unorm, 8, 8, 1), 6, linear) &&
        Create(device, ImageDesc(PixelFormat::RGBA8UnormSrgb, 8, 8, 1), 7, encoded);
    Check(created, "an sRGB pair is created");
    if (created) {
        TextureCopyRegion region;
        region.sourceOffset = IntVec2(3, 0);
        region.destinationOffset = IntVec2(1, 4);
        region.size = IntVec2(5, 4);
        RunRegions(canvas, encoded, linear, Span<const TextureCopyRegion>(&region, 1),
                   "a copy between an sRGB pair keeps the bytes", allocator);
    }

    Release(device, linear);
    Release(device, encoded);
}

// 압축 형식끼리다. mip 1은 6 × 6 texel이라 마지막 블록이 mip 밖으로 나간다.
void RunCompressedCopy(Canvas& canvas, PixelFormat format, Allocator& allocator) noexcept {
    Device& device = canvas.device;
    if (!HasPixelFormatCaps(device.GetPixelFormatCaps(format), PixelFormatCaps::Sampled)) {
        return;
    }

    Image source(allocator);
    Image destination(allocator);
    const TextureDesc desc = ImageDesc(format, 12, 12, 2);
    const bool created = Create(device, desc, 8, source) && Create(device, desc, 9, destination);
    Check(created, "a compressed pair is created");
    if (created) {
        TextureCopyRegion blocks;
        blocks.sourceOffset = IntVec2(4, 0);
        blocks.destinationOffset = IntVec2(0, 4);
        blocks.size = IntVec2(8, 8);
        TextureCopyRegion edge;
        edge.sourceMip = 1;
        edge.sourceOffset = IntVec2(4, 4);
        edge.destinationMip = 1;
        edge.destinationOffset = IntVec2(4, 4);
        edge.size = IntVec2(2, 2);
        const TextureCopyRegion regions[] = {blocks, edge};
        char what[128];
        snprintf(what, sizeof(what), "%s copies blocks, including a partial edge block",
                 GetPixelFormatInfo(format).name);
        RunRegions(canvas, destination, source, regions, what, allocator);
    }

    Release(device, source);
    Release(device, destination);
}

// 초기 픽셀 없이 만든 텍스처(TextureUsage::CopyDestination)를 복사로만 채운다.
void RunCopyFilled(Canvas& canvas, PixelFormat format, Allocator& allocator) noexcept {
    Device& device = canvas.device;
    if (!HasPixelFormatCaps(device.GetPixelFormatCaps(format), PixelFormatCaps::Sampled)) {
        return;
    }

    char what[160];
    Image source(allocator);
    Image destination(allocator);
    destination.desc = ImageDesc(format, 8, 8, 2);
    TextureDesc filled = destination.desc;
    filled.usage = TextureUsage::CopyDestination;
    const auto bytes = static_cast<usize>(TextureDataBytes(destination.desc));
    const bool created =
        Create(device, destination.desc, 19, source) && destination.bytes.TryResize(bytes);
    auto rejected = device.CreateTexture(filled, source.bytes.View());
    snprintf(what, sizeof(what), "a copy filled %s texture takes no initial pixels",
             GetPixelFormatInfo(format).name);
    Check(!rejected && rejected.Error() == ErrorCode::InvalidArgument, what);
    auto texture = device.CreateTexture(filled, {});
    snprintf(what, sizeof(what), "a copy filled %s texture is created",
             GetPixelFormatInfo(format).name);
    Check(created && texture, what);
    if (created && texture) {
        destination.texture = texture.Value();
        platform::MemoryZero(destination.bytes.Data(), bytes);
        TextureCopyRegion left;
        left.size = IntVec2(4, 8);
        TextureCopyRegion right = left;
        right.sourceOffset = IntVec2(4, 0);
        right.destinationOffset = IntVec2(4, 0);
        TextureCopyRegion mip;
        mip.sourceMip = 1;
        mip.destinationMip = 1;
        mip.size = IntVec2(4, 4);
        const TextureCopyRegion regions[] = {left, right, mip};
        snprintf(what, sizeof(what), "copies fill a %s texture made without pixels",
                 GetPixelFormatInfo(format).name);
        RunRegions(canvas, destination, source, regions, what, allocator);
    }

    Release(device, source);
    Release(device, destination);
}

// 정수 texel 하나가 압축 블록 하나가 되는 복사다.
void RunReinterpretCopy(Canvas& canvas, PixelFormat format, PixelFormat texel,
                        Allocator& allocator) noexcept {
    Device& device = canvas.device;
    const PixelFormatInfo& info = GetPixelFormatInfo(format);
    char what[160];
    Image source(allocator);
    Image destination(allocator);
    const TextureDesc desc =
        ImageDesc(format, info.blockWidth * BlockColumns, info.blockHeight * BlockRows, 2);
    bool created = Create(device, ImageDesc(texel, SourceColumns, SourceRows, 1), 10, source) &&
                   Create(device, desc, 11, destination);
    snprintf(what, sizeof(what), "%s and %s textures are created", info.name,
             GetPixelFormatInfo(texel).name);
    Check(created, what);
    if (created && info.compression == PixelCompression::ASTC) {
        // 원본의 texel도 뜻이 있는 ASTC 블록이어야 그려서 견줄 수 있다.
        FillPattern(format, 12, source.bytes.View());
        created = device.UpdateTexture(source.texture, 0, source.bytes.View()).IsOk();
        Check(created, "the source texels are replaced by ASTC blocks");
    }

    if (created) {
        TextureCopyRegion inner;
        inner.sourceOffset = IntVec2(1, 1);
        inner.destinationOffset = IntVec2(info.blockWidth, 0);
        inner.size = IntVec2(2, 3);
        TextureCopyRegion mip;
        mip.sourceOffset = IntVec2(3, 0);
        mip.destinationMip = 1;
        mip.size = IntVec2(2, 2);
        const TextureCopyRegion regions[] = {inner, mip};
        snprintf(what, sizeof(what), "%s texels become %s blocks and the other blocks stay",
                 GetPixelFormatInfo(texel).name, info.name);
        RunRegions(canvas, destination, source, regions, what, allocator);
    }

    Release(device, source);
    Release(device, destination);
}

// 시험한 (압축 형식, 정수 형식) 쌍의 수를 돌려준다.
uint32 RunReinterpretCopies(Canvas& canvas, Allocator& allocator) noexcept {
    Device& device = canvas.device;
    constexpr PixelFormat Texels[] = {PixelFormat::RG32Uint, PixelFormat::RGBA16Uint,
                                      PixelFormat::RGBA32Uint};
    uint32 pairs = 0;
    for (uint32 number = 1; number <= MaxPixelFormatNumber; ++number) {
        const auto format = static_cast<PixelFormat>(number);
        if (!IsValidPixelFormat(format) ||
            !HasPixelFormatCaps(device.GetPixelFormatCaps(format), PixelFormatCaps::Sampled)) {
            continue;
        }

        for (const PixelFormat texel : Texels) {
            if (IsBlockReinterpretCopy(format, texel) &&
                HasPixelFormatCaps(device.GetPixelFormatCaps(texel), PixelFormatCaps::Sampled)) {
                RunReinterpretCopy(canvas, format, texel, allocator);
                ++pairs;
            }
        }
    }

    return pairs;
}

// 장치가 못 하는 복사와 규칙을 어긴 복사는 이유 있는 실패이고 아무것도 바꾸지 않는다.
void RunRejections(Canvas& canvas, Allocator& allocator) noexcept {
    Device& device = canvas.device;
    const TextureDesc desc = ImageDesc(PixelFormat::RGBA8Unorm, 8, 8, 2);
    Image source(allocator);
    Image destination(allocator);
    Image other(allocator);
    Image retired(allocator);
    TextureDesc targetDesc = desc;
    targetDesc.usage = TextureUsage::RenderTarget;
    TextureDesc depthDesc = ImageDesc(PixelFormat::D32Float, 8, 8, 1);
    depthDesc.usage = TextureUsage::DepthStencil;
    const bool created = Create(device, desc, 13, source) &&
                         Create(device, desc, 14, destination) &&
                         Create(device, ImageDesc(PixelFormat::RG16Float, 8, 8, 1), 15, other) &&
                         Create(device, desc, 16, retired);
    auto target = device.CreateTexture(targetDesc, {});
    auto depth = device.CreateTexture(depthDesc, {});
    Check(created && target && depth, "textures of the rejection checks are created");
    if (created && target && depth) {
        const TextureHandle stale = retired.texture;
        Release(device, retired);
        auto view = device.CreateTextureView(source.texture, {});
        Check(view.IsOk() || view.Error() == ErrorCode::Unsupported, "a view of the source");
        TextureCopyRegion region;
        region.size = IntVec2(4, 4);
        TextureCopyRegion secondMip = region;
        secondMip.sourceMip = 1;
        secondMip.destinationMip = 1;
        TextureCopyRegion outside = region;
        outside.destinationOffset = IntVec2(5, 0);
        PassDesc pass;
        pass.colorCount = 1;
        pass.colors[0].texture = target.Value();
        auto frame = device.BeginPass(pass);
        Check(frame.IsOk(), "the pass of the rejection checks begins");
        if (frame) {
            CommandContext& commands = *frame.Value();
            const auto fails = [&](TextureHandle to, TextureHandle from,
                                   const TextureCopyRegion& copy, ErrorCode code,
                                   const char* what) noexcept {
                auto result = commands.CopyTextureRegion(to, from, copy);
                Check(!result && result.Error() == code, what);
            };
            constexpr ErrorCode Invalid = ErrorCode::InvalidArgument;
            fails(source.texture, source.texture, secondMip, Invalid,
                  "a copy within one texture is rejected");
            fails(target.Value(), source.texture, region, Invalid,
                  "a copy into the attachment of the pass is rejected");
            fails(target.Value(), source.texture, secondMip, Invalid,
                  "a copy into another mip of the attachment is rejected");
            fails(destination.texture, target.Value(), secondMip, Invalid,
                  "a copy from the attachment of the pass is rejected");
            fails(destination.texture, stale, region, ErrorCode::StaleHandle,
                  "a retired source is StaleHandle");
            fails(stale, source.texture, region, ErrorCode::StaleHandle,
                  "a retired destination is StaleHandle");
            fails(destination.texture, source.texture, outside, Invalid,
                  "a region outside the mip is rejected");
            fails(destination.texture, other.texture, region, Invalid,
                  "a copy between unrelated formats is rejected");
            fails(depth.Value(), source.texture, region, Invalid, "a depth texture is rejected");
            if (view) {
                fails(destination.texture, view.Value(), region, Invalid,
                      "a view is not a copy source");
                fails(view.Value(), destination.texture, region, Invalid,
                      "a view is not a copy destination");
            }
        }

        Check(frame && device.EndFrame() && Matches(canvas, destination, {}, allocator) &&
                  Matches(canvas, source, {}, allocator),
              "rejected copies leave the textures unchanged");
        if (view) {
            device.Retire(view.Value());
        }
    }

    if (target) {
        device.Retire(target.Value());
    }

    if (depth) {
        device.Retire(depth.Value());
    }

    Release(device, source);
    Release(device, destination);
    Release(device, other);
    Release(device, retired);
}

// 능력이 없는 장치는 정수 texel → 블록 복사를 Unsupported로 답한다.
void RunUnsupportedReinterpret(Canvas& canvas, Allocator& allocator) noexcept {
    Device& device = canvas.device;
    for (const PixelFormat format : {PixelFormat::BC1Unorm, PixelFormat::ETC2RGB8Unorm}) {
        if (!HasPixelFormatCaps(device.GetPixelFormatCaps(format), PixelFormatCaps::Sampled)) {
            continue;
        }

        Image source(allocator);
        Image destination(allocator);
        const bool created =
            Create(device, ImageDesc(PixelFormat::RG32Uint, 4, 4, 1), 17, source) &&
            Create(device, ImageDesc(format, 16, 16, 1), 18, destination);
        Check(created, "textures of the missing capability check are created");
        auto frame = device.BeginPass(PassDesc{});
        if (created && frame) {
            TextureCopyRegion region;
            region.size = IntVec2(4, 4);
            auto copied =
                frame.Value()->CopyTextureRegion(destination.texture, source.texture, region);
            Check(!copied && copied.Error() == ErrorCode::Unsupported,
                  "texel to block copies without the capability are Unsupported");
        }

        Check(frame && device.EndFrame(), "the missing capability pass submits");
        Release(device, source);
        Release(device, destination);
    }
}

} // namespace

uint32 RunTextureCopyRegionChecks(const char* name, Device& device, Allocator& allocator) noexcept {
    failures = 0;
    unsupportedCopies = 0;
    backendName = name;
    const uint64 validationBefore = device.ValidationErrorCount();
    Canvas canvas(device, allocator);
    const bool ready = canvas.Initialize();
    Check(ready, "the comparison target and pipeline are created");
    uint32 pairs = 0;
    const bool reinterprets = device.Caps().features.textureRegionCopyReinterpret;
    if (ready) {
        RunArrayCopies(canvas, allocator);
        RunCubeCopies(canvas, allocator);
        RunSrgbPairCopy(canvas, allocator);
        RunCompressedCopy(canvas, PixelFormat::BC1Unorm, allocator);
        RunCompressedCopy(canvas, PixelFormat::ETC2RGBA8Unorm, allocator);
        for (const PixelFormat format :
             {PixelFormat::RGBA8Unorm, PixelFormat::BC1Unorm, PixelFormat::ETC2RGB8Unorm}) {
            RunCopyFilled(canvas, format, allocator);
        }

        RunRejections(canvas, allocator);
        if (reinterprets) {
            pairs = RunReinterpretCopies(canvas, allocator);
            Check(pairs > unsupportedCopies,
                  "at least one compressed format takes texels as blocks");
        } else {
            RunUnsupportedReinterpret(canvas, allocator);
        }
    }

    canvas.Release();
    Check(device.WaitIdle().IsOk(), "wait idle");
    Check(device.ValidationErrorCount() == validationBefore, "no validation errors");
    printf("  %s texture copy regions: %u failures, %u texel to block pairs, %u of them "
           "unsupported\n",
           name, failures, pairs, unsupportedCopies);
    return failures;
}

} // namespace sandbox
