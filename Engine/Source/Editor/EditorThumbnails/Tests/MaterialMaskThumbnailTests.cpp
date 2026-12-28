#include "../Private/MaterialMaskThumbnail.h"

#include <Collision/MaterialMaskColor.h>
#include <Collision/MaterialMaskData.h>
#include <Core/Math/Color.h>
#include <Core/Memory/SystemAllocator.h>
#include <RasterCodec/RasterDecode.h>
#include <TestSupport/Test.h>

// 물리 재질 마스크 썸네일 그림의 시험이다(Docs/Design/RocksStrata 52.4절 17): 크기, 색의 자리, 키울
// 때와 줄일 때, 여덟 색이 아닌 텍셀, 홀수 폭.
namespace material_mask_thumbnail_tests_file {

using namespace rocks;
using editor::MaterialMaskThumbnailSize;
using editor::PaintMaterialMask;

namespace {

constexpr Color UnknownColor{48, 48, 48};

struct MaskPicture {
    MaskPicture(uint32 maskWidth, uint32 maskHeight, uint32 width, uint32 height) noexcept
        : mask(allocator), image(allocator) {
        mask.width = maskWidth;
        mask.height = maskHeight;
        image.format = raster::PixelFormat::RGBA8;
        image.width = width;
        image.height = height;
        CHECK(mask.cells.TryResize(MaterialMaskRowBytes(maskWidth) * maskHeight) &&
              image.pixels.TryResize(static_cast<usize>(width) * height * 4));
        for (uint8& pair : mask.cells) {
            pair = 0xFF;
        }
    }

    void Set(uint32 x, uint32 y, uint8 color) noexcept {
        uint8& pair = mask.cells[MaterialMaskRowBytes(mask.width) * y + x / 2];
        pair = x % 2 == 0 ? static_cast<uint8>((pair & 0xF0) | color)
                          : static_cast<uint8>((pair & 0x0F) | (color << 4));
    }

    void Set(uint32 x, uint32 y, MaterialMaskColor color) noexcept {
        Set(x, y, static_cast<uint8>(color));
    }

    Color At(uint32 x, uint32 y) const noexcept {
        const uint8* pixel = image.pixels.Data() + (static_cast<usize>(y) * image.width + x) * 4;
        return Color(pixel[0], pixel[1], pixel[2], pixel[3]);
    }

    SystemAllocator allocator;
    MaterialMaskData mask;
    raster::RasterImage image;
};

} // namespace

TEST(MaterialMaskThumbnail_Size) {
    CHECK(MaterialMaskThumbnailSize(64, 64, 256) == IntVec2(256, 256));
    CHECK(MaterialMaskThumbnailSize(1024, 512, 256) == IntVec2(256, 128));
    CHECK(MaterialMaskThumbnailSize(3, 6, 256) == IntVec2(128, 256));
    CHECK(MaterialMaskThumbnailSize(8192, 1, 256) == IntVec2(256, 1));
    CHECK(MaterialMaskThumbnailSize(1, 1, 256) == IntVec2(256, 256));
}

// 키울 때는 텍셀의 경계가 그대로다. 색 번호마다 자기 색이고 모르는 텍셀은 회색이다.
TEST(MaterialMaskThumbnail_EnlargesTexels) {
    MaskPicture picture(3, 3, 9, 9);
    const Color wanted[] = {Color(255, 0, 0),     Color(0, 255, 0),   Color(0, 0, 255),
                            Color(0, 255, 255),   Color(255, 0, 255), Color(255, 255, 0),
                            Color(255, 255, 255), Color(0, 0, 0),     UnknownColor};
    for (uint32 index = 0; index < MaterialMaskColorCount; ++index) {
        picture.Set(index % 3, index / 3, static_cast<uint8>(index));
    }

    PaintMaterialMask(picture.mask, picture.image);
    for (uint32 y = 0; y < 9; ++y) {
        for (uint32 x = 0; x < 9; ++x) {
            CHECK(picture.At(x, y) == wanted[(y / 3) * 3 + x / 3]);
        }
    }
}

// 줄일 때는 덮은 텍셀을 평균하고, 다른 픽셀의 텍셀은 섞지 않는다.
TEST(MaterialMaskThumbnail_AveragesTexels) {
    MaskPicture picture(4, 2, 2, 1);
    picture.Set(0, 0, MaterialMaskColor::White);
    picture.Set(1, 0, MaterialMaskColor::Black);
    picture.Set(0, 1, MaterialMaskColor::Black);
    picture.Set(1, 1, MaterialMaskColor::White);
    for (uint32 y = 0; y < 2; ++y) {
        picture.Set(2, y, MaterialMaskColor::Red);
        picture.Set(3, y, MaterialMaskColor::Red);
    }

    PaintMaterialMask(picture.mask, picture.image);
    CHECK(picture.At(0, 0) == Color(128, 128, 128));
    CHECK(picture.At(1, 0) == Color(255, 0, 0));

    // 넓은 마스크는 고르게 고른 텍셀만 읽는다. 한 색이면 그 색이다.
    MaskPicture wide(64, 64, 2, 2);
    for (uint32 y = 0; y < 64; ++y) {
        for (uint32 x = 0; x < 64; ++x) {
            wide.Set(x, y, x < 32 ? MaterialMaskColor::Green : MaterialMaskColor::Blue);
        }
    }

    PaintMaterialMask(wide.mask, wide.image);
    CHECK(wide.At(0, 0) == Color(0, 255, 0) && wide.At(0, 1) == Color(0, 255, 0));
    CHECK(wide.At(1, 0) == Color(0, 0, 255) && wide.At(1, 1) == Color(0, 0, 255));
}

} // namespace material_mask_thumbnail_tests_file
