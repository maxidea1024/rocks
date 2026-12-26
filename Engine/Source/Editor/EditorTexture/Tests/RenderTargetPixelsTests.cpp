#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/RenderTargetPixels.h"

#include <Core/Math/Float16.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <ImageCodec/ImageDecode.h>
#include <Platform/Memory.h>
#include <RasterCodec/RasterDecode.h>
#include <TestSupport/Test.h>

// render target의 픽셀을 텍스처 원본과 파일로 바꾸는 시험이다(Docs/Design/RenderTargetTexture.ko.md
// 8.1·8.2절).
namespace render_target_pixels_tests_file {

using namespace rocks;
using graphics::PixelFormat;

constexpr uint16 HalfOne = 0x3c00;

// values를 width×height 이미지로 만든다.
template <class T, usize Count>
RenderTargetRead MakeRead(Allocator& allocator, PixelFormat format, uint32 width, uint32 height,
                          const T (&values)[Count]) noexcept {
    RenderTargetRead read;
    read.width = width;
    read.height = height;
    read.format = format;
    read.rowBytes = static_cast<uint32>(sizeof(values) / height);
    auto pixels = render::RenderBlob::TryCopy(
        allocator, Span<const uint8>(reinterpret_cast<const uint8*>(values), sizeof(values)));
    CHECK(pixels);
    if (pixels) {
        read.pixels = Move(pixels.Value());
    }

    return read;
}

// texels가 values와 byte까지 같은지다.
template <class T, usize Count>
bool Holds(const Array<uint8>& texels, const T (&values)[Count]) noexcept {
    return texels.Size() == sizeof(values) &&
           platform::MemoryEquals(texels.Data(), values, sizeof(values));
}

template <class To, class From, usize FromCount, usize ToCount>
void CheckTexels(PixelFormat format, uint32 width, const From (&from)[FromCount],
                 const To (&to)[ToCount]) noexcept {
    SystemAllocator allocator;
    const RenderTargetRead read = MakeRead(allocator, format, width, 1, from);
    Array<uint8> texels(allocator);
    REQUIRE(editor::AppendRenderTargetTexels(read, texels));
    CHECK(Holds(texels, to));
}

TEST(RenderTargetPixels_SourceFormats) {
    struct Row {
        PixelFormat format;
        TextureSourceFormat source;
        TextureCompressionSettings compression;
        bool isSrgb;
        StringView extension;
    };

    using Source = TextureSourceFormat;
    using Compression = TextureCompressionSettings;
    const Row rows[] = {
        {PixelFormat::R8Unorm, Source::G8, Compression::Default, false, "png"},
        {PixelFormat::RG8Unorm, Source::RGBA8, Compression::Default, false, "png"},
        {PixelFormat::RGBA8Unorm, Source::RGBA8, Compression::Default, false, "png"},
        {PixelFormat::RGBA8UnormSrgb, Source::RGBA8, Compression::Default, true, "png"},
        {PixelFormat::R16Float, Source::R16F, Compression::HalfFloat, false, "exr"},
        {PixelFormat::RG16Float, Source::RGBA16F, Compression::HDR, false, "exr"},
        {PixelFormat::RGBA16Float, Source::RGBA16F, Compression::HDR, false, "exr"},
        {PixelFormat::R32Float, Source::R32F, Compression::HalfFloat, false, "exr"},
        {PixelFormat::RG32Float, Source::RGBA32F, Compression::HDR, false, "exr"},
        {PixelFormat::RGBA32Float, Source::RGBA32F, Compression::HDR, false, "exr"},
        {PixelFormat::RGB10A2Unorm, Source::RGBA16, Compression::Default, false, "png"},
    };
    for (const Row& row : rows) {
        auto format = editor::RenderTargetSourceFormatOf(row.format);
        REQUIRE(format);
        CHECK(format.Value().source == row.source);
        CHECK(format.Value().compression == row.compression);
        CHECK(format.Value().isSrgb == row.isSrgb);
        CHECK(editor::RenderTargetFileExtension(row.format) == row.extension);
    }

    const PixelFormat refused[] = {PixelFormat::R32Sint, PixelFormat::R32Uint,
                                   PixelFormat::Unknown};
    for (const PixelFormat format : refused) {
        CHECK(editor::RenderTargetSourceFormatOf(format).Error() == ErrorCode::Unsupported);
        CHECK(editor::RenderTargetFileExtension(format).IsEmpty());
    }
}

TEST(RenderTargetPixels_WidensTexels) {
    const uint8 bytes[] = {1, 2, 3, 4};
    const uint8 widened[] = {1, 2, 0, 255, 3, 4, 0, 255};
    CheckTexels(PixelFormat::RG8Unorm, 2, bytes, widened);
    CheckTexels(PixelFormat::R8Unorm, 4, bytes, bytes);
    CheckTexels(PixelFormat::RGBA8UnormSrgb, 1, bytes, bytes);

    const uint16 halves[] = {0x4000, 0xc000};
    const uint16 widenedHalves[] = {0x4000, 0xc000, 0, HalfOne};
    CheckTexels(PixelFormat::RG16Float, 1, halves, widenedHalves);
    CheckTexels(PixelFormat::R16Float, 2, halves, halves);

    const float floats[] = {1.5f, -70000.0f};
    const float widenedFloats[] = {1.5f, -70000.0f, 0.0f, 1.0f};
    CheckTexels(PixelFormat::RG32Float, 1, floats, widenedFloats);
    CheckTexels(PixelFormat::R32Float, 2, floats, floats);
    CheckTexels(PixelFormat::RGBA32Float, 1, widenedFloats, widenedFloats);

    // R 1023, G 0, B 512, A 2와 모두 0이다.
    const uint32 packed[] = {1023u | (512u << 20) | (2u << 30), 0u};
    const uint16 unpacked[] = {65535, 0, 32800, 43690, 0, 0, 0, 0};
    CheckTexels(PixelFormat::RGB10A2Unorm, 2, packed, unpacked);
}

// 여러 장을 이어 붙인다. 맞지 않는 이미지는 앞의 것을 건드리지 않는다.
TEST(RenderTargetPixels_RejectsWrongImages) {
    SystemAllocator allocator;
    const uint8 bytes[] = {1, 2, 3, 4};
    RenderTargetRead read = MakeRead(allocator, PixelFormat::R8Unorm, 2, 2, bytes);
    Array<uint8> texels(allocator);
    REQUIRE(editor::AppendRenderTargetTexels(read, texels));
    REQUIRE(editor::AppendRenderTargetTexels(read, texels));
    CHECK(texels.Size() == 8 && texels[4] == 1);

    read.height = 3;
    CHECK(editor::AppendRenderTargetTexels(read, texels).Error() == ErrorCode::InvalidArgument);
    read.height = 2;
    read.rowBytes = 4;
    CHECK(editor::AppendRenderTargetTexels(read, texels).Error() == ErrorCode::InvalidArgument);
    read.rowBytes = 2;
    read.format = PixelFormat::R32Uint;
    CHECK(editor::AppendRenderTargetTexels(read, texels).Error() == ErrorCode::Unsupported);
    Array<uint8> file(allocator);
    CHECK(editor::EncodeRenderTargetFile(allocator, read, file).Error() == ErrorCode::Unsupported);
    CHECK(texels.Size() == 8 && file.IsEmpty());
}

// PNG는 다시 읽으면 값이 그대로다. 10 bit 형식은 16 bit PNG다.
TEST(RenderTargetPixels_PngRoundTrip) {
    SystemAllocator allocator;
    const auto decode = [&](const RenderTargetRead& read, raster::DecodeResult& out) noexcept {
        Array<uint8> file(allocator);
        REQUIRE(editor::EncodeRenderTargetFile(allocator, read, file));
        REQUIRE(raster::DecodePng(allocator, file.View(), {}, out));
    };
    const uint8 bytes[] = {0, 10, 200, 255, 7, 8, 9, 10};
    raster::DecodeResult decoded(allocator);
    decode(MakeRead(allocator, PixelFormat::RGBA8UnormSrgb, 1, 2, bytes), decoded);
    const raster::RasterImage& image = decoded.image;
    CHECK(image.format == raster::PixelFormat::RGBA8 && image.width == 1 && image.height == 2);
    CHECK(Holds(image.pixels, bytes));

    const uint32 packed[] = {1023u | (512u << 20) | (3u << 30)};
    const uint16 unpacked[] = {65535, 0, 32800, 65535};
    raster::DecodeResult wide(allocator);
    decode(MakeRead(allocator, PixelFormat::RGB10A2Unorm, 1, 1, packed), wide);
    CHECK(wide.image.format == raster::PixelFormat::RGBA16);
    CHECK(Holds(wide.image.pixels, unpacked));

    // 채널이 하나인 형식은 회색이고, 둘인 형식은 B 0, A 255를 채운다.
    const uint8 pair[] = {7, 200};
    raster::DecodeResult gray(allocator);
    decode(MakeRead(allocator, PixelFormat::R8Unorm, 2, 1, pair), gray);
    CHECK(gray.image.format == raster::PixelFormat::G8);
    CHECK(Holds(gray.image.pixels, pair));

    const uint8 filled[] = {7, 200, 0, 255};
    raster::DecodeResult two(allocator);
    decode(MakeRead(allocator, PixelFormat::RG8Unorm, 1, 1, pair), two);
    CHECK(two.image.format == raster::PixelFormat::RGBA8);
    CHECK(Holds(two.image.pixels, filled));
}

// EXR도 다시 읽으면 값이 그대로다. 채널이 넷인 두 형식이다.
TEST(RenderTargetPixels_ExrRoundTrip) {
    SystemAllocator allocator;
    const auto decode = [&](const RenderTargetRead& read, image::ImageDecodeResult& out) noexcept {
        Array<uint8> file(allocator);
        REQUIRE(editor::EncodeRenderTargetFile(allocator, read, file));
        REQUIRE(
            image::DecodeImage(allocator, file.View(), image::ImageFileFormat::Unknown, {}, out));
        CHECK(out.image.width == read.width && out.image.height == read.height);
    };
    const uint16 halves[] = {0x4000, 0xc000, 1, HalfOne, 0x7bff, 0, 0x3800, 0};
    image::ImageDecodeResult half(allocator);
    decode(MakeRead(allocator, PixelFormat::RGBA16Float, 1, 2, halves), half);
    CHECK(half.image.format == TextureSourceFormat::RGBA16F);
    CHECK(Holds(half.image.pixels, halves));

    const float floats[] = {1.5f, -70000.0f, 1.0e-20f, 1.0f, 3.0f, 0.0f, 0.1f, 0.5f};
    image::ImageDecodeResult full(allocator);
    decode(MakeRead(allocator, PixelFormat::RGBA32Float, 2, 1, floats), full);
    CHECK(full.image.format == TextureSourceFormat::RGBA32F);
    CHECK(Holds(full.image.pixels, floats));
}

// 채널이 적은 형식은 있는 채널만 쓴다. 디코더가 빠진 B에 0을, A에 1을 채운다.
TEST(RenderTargetPixels_ExrKeepsChannels) {
    SystemAllocator allocator;
    const auto check = [&](const RenderTargetRead& read, TextureSourceFormat format,
                           const auto& expected) noexcept {
        Array<uint8> file(allocator);
        image::ImageDecodeResult decoded(allocator);
        REQUIRE(editor::EncodeRenderTargetFile(allocator, read, file));
        CHECK(image::DetectImageFileFormat(file.View()) == image::ImageFileFormat::Exr);
        REQUIRE(
            image::DecodeImage(allocator, file.View(), image::ImageFileFormat::Exr, {}, decoded));
        CHECK(decoded.image.format == format);
        CHECK(Holds(decoded.image.pixels, expected));
    };
    const float floats[] = {1.5f, -70000.0f};
    const float filledFloats[] = {1.5f, -70000.0f, 0.0f, 1.0f};
    check(MakeRead(allocator, PixelFormat::R32Float, 2, 1, floats), TextureSourceFormat::R32F,
          floats);
    check(MakeRead(allocator, PixelFormat::RG32Float, 1, 1, floats), TextureSourceFormat::RGBA32F,
          filledFloats);

    const uint16 halves[] = {0x4000, 0xc000};
    const uint16 filledHalves[] = {0x4000, 0xc000, 0, HalfOne};
    check(MakeRead(allocator, PixelFormat::R16Float, 2, 1, halves), TextureSourceFormat::R16F,
          halves);
    check(MakeRead(allocator, PixelFormat::RG16Float, 1, 1, halves), TextureSourceFormat::RGBA16F,
          filledHalves);
}

} // namespace render_target_pixels_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
