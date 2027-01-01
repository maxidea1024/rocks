#include "../Private/AgentPicture.h"

#include <Core/Memory/SystemAllocator.h>
#include <RasterCodec/RasterDecode.h>
#include <RasterCodec/RasterEncode.h>
#include <TestSupport/Test.h>

using namespace rocks;
using namespace rocks::editor;

namespace {

bool MakeImage(raster::RasterImage& image, raster::PixelFormat format, uint32 width,
               uint32 height) noexcept {
    image.format = format;
    image.width = width;
    image.height = height;
    return static_cast<bool>(
        image.pixels.TryResize(usize{width} * height * raster::PixelBytes(format)));
}

// 압축되지 않는 화소다.
void FillNoise(raster::RasterImage& image) noexcept {
    uint32 seed = 1;
    for (uint8& byte : image.pixels) {
        seed = seed * 1664525u + 1013904223u;
        byte = static_cast<uint8>(seed >> 24);
    }
}

} // namespace

TEST(AgentPicture_KnowsPictureFiles) {
    CHECK(IsAgentPicturePath("C:/Shots/View.PNG") && IsAgentPicturePath("a.jpeg"));
    CHECK(!IsAgentPicturePath("sky.hdr") && !IsAgentPicturePath("png") &&
          !IsAgentPicturePath(".png") && !IsAgentPicturePath("notes.png.txt"));
}

// 회색조와 16비트 그림도 RGBA8이 된다.
TEST(AgentPicture_ReadsOtherFormats) {
    SystemAllocator allocator;
    raster::RasterImage source(allocator);
    REQUIRE(MakeImage(source, raster::PixelFormat::GA16, 2, 1));
    const uint8 bytes[] = {0, 10, 0, 255, 0, 200, 0, 128};
    for (usize index = 0; index < source.pixels.Size(); ++index) {
        source.pixels[index] = bytes[index];
    }

    Array<uint8> file(allocator);
    REQUIRE(raster::EncodePng(source, allocator, file));
    raster::RasterImage read(allocator);
    REQUIRE(ReadAgentPicture(allocator, file.View(), {}, read));
    CHECK(read.format == raster::PixelFormat::RGBA8 && read.width == 2 && read.height == 1);
    REQUIRE(read.pixels.Size() == 8);
    CHECK(read.pixels[0] == 10 && read.pixels[2] == 10 && read.pixels[3] == 255);
    CHECK(read.pixels[4] == 200 && read.pixels[6] == 200 && read.pixels[7] == 128);

    const uint8 junk[] = {1, 2, 3, 4};
    CHECK(!ReadAgentPicture(allocator, junk, "a.png", read));
}

TEST(AgentPicture_FitsTheLimits) {
    SystemAllocator allocator;
    raster::RasterImage wide(allocator);
    REQUIRE(MakeImage(wide, raster::PixelFormat::RGBA8, 3136, 4));
    Array<uint8> png(allocator);
    REQUIRE(WriteAgentPicture(allocator, wide, AgentPictureMaxSide, png));
    raster::RasterImage read(allocator);
    REQUIRE(ReadAgentPicture(allocator, png.View(), {}, read));
    CHECK(read.width == AgentPictureMaxSide && read.height == 2);

    // 작은 그림은 키우지 않는다.
    raster::RasterImage tiny(allocator);
    REQUIRE(MakeImage(tiny, raster::PixelFormat::RGBA8, 3, 5));
    REQUIRE(WriteAgentPicture(allocator, tiny, AgentPictureMaxSide, png));
    REQUIRE(ReadAgentPicture(allocator, png.View(), {}, read));
    CHECK(read.width == 3 && read.height == 5);

    // 압축되지 않는 그림은 상한에 들 때까지 줄인다.
    raster::RasterImage noise(allocator);
    REQUIRE(MakeImage(noise, raster::PixelFormat::RGBA8, 1400, 1000));
    FillNoise(noise);
    REQUIRE(WriteAgentPicture(allocator, noise, AgentPictureMaxSide, png));
    CHECK(png.Size() <= AgentPictureMaxBytes);
    REQUIRE(ReadAgentPicture(allocator, png.View(), {}, read));
    CHECK(read.width < 1400 && read.width > 500);

    raster::RasterImage empty(allocator);
    CHECK(!WriteAgentPicture(allocator, empty, AgentPictureMaxSide, png));
}
