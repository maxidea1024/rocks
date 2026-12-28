#include <Collision/MaterialMaskData.h>
#include <Core/Memory/SystemAllocator.h>
#include <ImageCodec/ImageDecode.h>
#include <MeshTools/Import/MaterialMaskImport.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 그림을 물리 재질 마스크로 바꾸는 시험이다(Docs/Design/PhysicsModule 14.5·14.10절): 여덟 색,
// 허용 오차, 16 bit·회색 그림, 색 없음의 수, 8의 배수가 아닌 폭, 거부하는 입력, 할당 실패.
using namespace rocks;
namespace material_mask_import_tests_file {

namespace {

constexpr uint8 None = MaterialMaskNoColor;

uint8 Id(MaterialMaskColor color) noexcept {
    return static_cast<uint8>(color);
}

bool SetImage(image::DecodedImage& image, TextureSourceFormat format, uint32 width, uint32 height,
              Span<const uint8> pixels) noexcept {
    image.format = format;
    image.width = width;
    image.height = height;
    image.pixels.Clear();
    return image.pixels.TryAppend(pixels).IsOk();
}

// 텍셀 (x, y)의 색 번호다.
uint8 CellAt(const ImportedMaterialMask& mask, uint32 x, uint32 y) noexcept {
    const uint8 pair = mask.cells[MaterialMaskRowBytes(mask.width) * y + x / 2];
    return static_cast<uint8>((pair >> ((x % 2) * 4)) & 0xF);
}

} // namespace

} // namespace material_mask_import_tests_file

using namespace material_mask_import_tests_file;

// 여덟 색이 자기 번호가 되고 알파는 결과를 바꾸지 않는다.
TEST(MaterialMaskImport_EightColors) {
    SystemAllocator allocator;
    const uint8 pixels[] = {255, 0, 0,   255, 0,   255, 0, 0,   0,   0,   255, 7, 0, 255, 255, 255,
                            255, 0, 255, 128, 255, 255, 0, 255, 255, 255, 255, 0, 0, 0,   0,   255};
    image::DecodedImage image(allocator);
    REQUIRE(SetImage(image, TextureSourceFormat::RGBA8, 8, 1, pixels));
    ImportedMaterialMask mask(allocator);
    REQUIRE(BuildMaterialMask(image, mask));
    CHECK(mask.width == 8 && mask.height == 1 && mask.unknownTexels == 0);
    CHECK(ValidateMaterialMaskCells(mask.width, mask.height, mask.cells.View()));
    const MaterialMaskColor wanted[] = {MaterialMaskColor::Red,     MaterialMaskColor::Green,
                                        MaterialMaskColor::Blue,    MaterialMaskColor::Cyan,
                                        MaterialMaskColor::Magenta, MaterialMaskColor::Yellow,
                                        MaterialMaskColor::White,   MaterialMaskColor::Black};
    for (uint32 x = 0; x < 8; ++x) {
        CHECK(CellAt(mask, x, 0) == Id(wanted[x]));
    }
}

// 채널 차이가 9면 그 색이고 10이면 색 없음이다. 채널 셋을 하나씩 본다.
TEST(MaterialMaskImport_ToleranceBelowTen) {
    SystemAllocator allocator;
    const uint8 pixels[] = {246, 9, 9, 255, 245, 0, 0, 255, 255, 10,  0,   255, 255, 0,   10,  255,
                            9,   9, 9, 255, 10,  0, 0, 255, 246, 246, 246, 255, 128, 128, 128, 255};
    image::DecodedImage image(allocator);
    REQUIRE(SetImage(image, TextureSourceFormat::RGBA8, 4, 2, pixels));
    ImportedMaterialMask mask(allocator);
    REQUIRE(BuildMaterialMask(image, mask));
    const uint8 wanted[] = {
        Id(MaterialMaskColor::Red),   None, None, None, Id(MaterialMaskColor::Black), None,
        Id(MaterialMaskColor::White), None};
    for (uint32 at = 0; at < 8; ++at) {
        CHECK(CellAt(mask, at % 4, at / 4) == wanted[at]);
    }

    CHECK(mask.unknownTexels == 5);
}

// 홀수 폭: 행마다 byte 경계에서 시작하고 남는 자리는 색 없음이며 색 없음의 수에 들지 않는다.
TEST(MaterialMaskImport_OddWidthRows) {
    SystemAllocator allocator;
    uint8 pixels[3 * 5 * 4] = {};
    for (uint32 at = 0; at < 15; ++at) {
        // 검정과 흰색을 번갈아 놓는다.
        const uint8 value = at % 2 == 0 ? 0 : 255;
        pixels[at * 4] = value;
        pixels[at * 4 + 1] = value;
        pixels[at * 4 + 2] = value;
    }

    image::DecodedImage image(allocator);
    REQUIRE(SetImage(image, TextureSourceFormat::RGBA8, 5, 3, pixels));
    ImportedMaterialMask mask(allocator);
    REQUIRE(BuildMaterialMask(image, mask));
    REQUIRE(mask.cells.Size() == 9 && mask.unknownTexels == 0);
    CHECK(ValidateMaterialMaskCells(5, 3, mask.cells.View()));
    for (uint32 at = 0; at < 15; ++at) {
        const MaterialMaskColor wanted =
            at % 2 == 0 ? MaterialMaskColor::Black : MaterialMaskColor::White;
        CHECK(CellAt(mask, at % 5, at / 5) == Id(wanted));
    }

    CHECK(CellAt(mask, 5, 0) == None && CellAt(mask, 5, 2) == None);
}

// 16 bit 채널은 가장 가까운 8 bit 값으로 줄여 견준다. 회색 그림은 흰색·검정·색 없음만 낸다.
TEST(MaterialMaskImport_WideAndGrayFormats) {
    SystemAllocator allocator;
    image::DecodedImage image(allocator);
    ImportedMaterialMask mask(allocator);
    // 246 × 257 = 63222(0xF6F6), 245 × 257 = 62965(0xF5F5), 9 × 257 = 0x0909.
    const uint8 wide[] = {0xF6, 0xF6, 0x09, 0x09, 0x00, 0x00, 0x00, 0x00,
                          0xF5, 0xF5, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF};
    REQUIRE(SetImage(image, TextureSourceFormat::RGBA16, 2, 1, wide));
    REQUIRE(BuildMaterialMask(image, mask));
    CHECK(CellAt(mask, 0, 0) == Id(MaterialMaskColor::Red) && CellAt(mask, 1, 0) == None);
    CHECK(mask.unknownTexels == 1);

    struct Case {
        TextureSourceFormat format;
        uint8 pixels[12];
        uint32 bytes;
    };

    const Case cases[] = {
        {TextureSourceFormat::G8, {255, 0, 100}, 3},
        {TextureSourceFormat::GA8, {255, 0, 0, 255, 100, 255}, 6},
        {TextureSourceFormat::G16, {0xFF, 0xFF, 0x00, 0x00, 0x00, 0x64}, 6},
        {TextureSourceFormat::GA16, {0xFF, 0xFF, 0, 0, 0, 0, 0xFF, 0xFF, 0, 0x64, 0, 0}, 12},
    };
    for (const Case& item : cases) {
        REQUIRE(SetImage(image, item.format, 3, 1, Span<const uint8>(item.pixels, item.bytes)));
        REQUIRE(BuildMaterialMask(image, mask));
        CHECK(CellAt(mask, 0, 0) == Id(MaterialMaskColor::White));
        CHECK(CellAt(mask, 1, 0) == Id(MaterialMaskColor::Black));
        CHECK(CellAt(mask, 2, 0) == None && mask.unknownTexels == 1);
    }
}

// 받지 않는 그림은 오류이고 out은 그대로다.
TEST(MaterialMaskImport_RejectsBadImages) {
    SystemAllocator allocator;
    const uint8 pixel[] = {255, 0, 0, 255};
    struct Case {
        void (*change)(image::DecodedImage&) noexcept;
        ErrorCode error;
    };

    const Case cases[] = {
        {[](image::DecodedImage& image) noexcept { image.format = TextureSourceFormat::Invalid; },
         ErrorCode::Unsupported},
        {[](image::DecodedImage& image) noexcept { image.format = TextureSourceFormat::RGBA32F; },
         ErrorCode::Unsupported},
        {[](image::DecodedImage& image) noexcept {
             image.dimension = TextureDimension::TextureCube;
         },
         ErrorCode::Unsupported},
        {[](image::DecodedImage& image) noexcept { image.numSlices = 2; }, ErrorCode::Unsupported},
        {[](image::DecodedImage& image) noexcept { image.width = 0; }, ErrorCode::CapacityExceeded},
        {[](image::DecodedImage& image) noexcept { image.height = MaxMaterialMaskSize + 1; },
         ErrorCode::CapacityExceeded},
        {[](image::DecodedImage& image) noexcept { image.width = 2; }, ErrorCode::InvalidArgument},
        {[](image::DecodedImage& image) noexcept { image.pixels.Clear(); },
         ErrorCode::InvalidArgument},
    };
    ImportedMaterialMask mask(allocator);
    {
        image::DecodedImage image(allocator);
        REQUIRE(SetImage(image, TextureSourceFormat::RGBA8, 1, 1, pixel));
        REQUIRE(BuildMaterialMask(image, mask));
    }

    for (const Case& item : cases) {
        image::DecodedImage image(allocator);
        REQUIRE(SetImage(image, TextureSourceFormat::RGBA8, 1, 1, pixel));
        item.change(image);
        auto built = BuildMaterialMask(image, mask);
        CHECK(!built && built.Error() == item.error);
        CHECK(mask.width == 1 && mask.height == 1 && mask.cells.Size() == 1 &&
              CellAt(mask, 0, 0) == Id(MaterialMaskColor::Red));
    }
}

// 할당이 실패하면 OutOfMemory이고 out은 그대로다.
TEST(MaterialMaskImport_AllocationFailure) {
    SystemAllocator allocator;
    const uint8 pixel[] = {0, 0, 255, 255};
    image::DecodedImage image(allocator);
    REQUIRE(SetImage(image, TextureSourceFormat::RGBA8, 1, 1, pixel));
    test::NFailAllocator failing(allocator);
    ImportedMaterialMask mask(failing);
    failing.FailOnAttempt(1);
    auto built = BuildMaterialMask(image, mask);
    CHECK(!built && built.Error() == ErrorCode::OutOfMemory);
    CHECK(mask.width == 0 && mask.height == 0 && mask.cells.IsEmpty());
}
