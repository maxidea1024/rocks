#include <Collision/MaterialMaskData.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>

// 물리 재질 마스크 값의 시험이다(Docs/Design/PhysicsModule 14.3·14.10절): 색 번호의 배치, 주소
// 방식, 유한하지 않은 좌표, 빈 마스크, 텍셀 자료 검사.
using namespace rocks;
namespace material_mask_data_tests_file {

namespace {

constexpr uint8 None = MaterialMaskNoColor;

// 텍셀마다의 색 번호로 마스크를 만든다. 위 행부터다.
bool FillMask(MaterialMaskData& mask, uint32 width, uint32 height, Span<const uint8> colors) {
    mask.width = width;
    mask.height = height;
    const usize row = MaterialMaskRowBytes(width);
    if (colors.Size() != usize{width} * height || !mask.cells.TryResize(row * height)) {
        return false;
    }

    for (uint8& pair : mask.cells) {
        pair = static_cast<uint8>(None | (None << 4));
    }

    for (uint32 y = 0; y < height; ++y) {
        for (uint32 x = 0; x < width; ++x) {
            uint8& pair = mask.cells[row * y + x / 2];
            const uint32 shift = (x % 2) * 4;
            pair = static_cast<uint8>((pair & ~(0xF << shift)) |
                                      (colors[usize{y} * width + x] << shift));
        }
    }

    return true;
}

struct AddressCase {
    double at;
    // 폭 4의 텍셀 번호다.
    uint8 wrap;
    uint8 clamp;
    uint8 mirror;
};

} // namespace

} // namespace material_mask_data_tests_file

using namespace material_mask_data_tests_file;

// 텍셀마다 자기 색이 나온다. 짝수·홀수 폭 모두이고 행은 byte 경계에서 시작한다.
TEST(MaterialMask_ReadsEachTexel) {
    SystemAllocator allocator;
    const uint8 colors[] = {0, 1, 2, 3, 4, 5, 6, 7, None, 0, 7, 3};
    const uint32 widths[] = {4, 3, 1, 12};
    for (const uint32 width : widths) {
        const uint32 height = 12 / width;
        MaterialMaskData mask(allocator);
        REQUIRE(FillMask(mask, width, height, colors));
        CHECK(ValidateMaterialMaskCells(width, height, mask.cells.View()));
        for (uint32 y = 0; y < height; ++y) {
            for (uint32 x = 0; x < width; ++x) {
                const double u = (x + 0.5) / width;
                const double v = (y + 0.5) / height;
                CHECK(mask.ColorAt(u, v) == colors[usize{y} * width + x]);
            }
        }
    }
}

// 주소 방식마다 [0, 1] 안·밖·음수·경계의 텍셀이다. 두 축은 서로 다른 방식을 쓸 수 있다.
TEST(MaterialMask_AddressModes) {
    SystemAllocator allocator;
    const uint8 colors[] = {0, 1, 2, 3};
    const AddressCase cases[] = {
        {0.0, 0, 0, 0},  {0.25, 1, 1, 1}, {0.999, 3, 3, 3},   {1.0, 0, 3, 3},
        {1.1, 0, 3, 3},  {1.3, 1, 3, 2},  {1.9, 3, 3, 0},     {2.0, 0, 3, 0},
        {2.3, 1, 3, 1},  {-0.1, 3, 0, 0}, {-0.3, 2, 0, 1},    {-1.0, 0, 0, 3},
        {-1.1, 3, 0, 3}, {-2.3, 2, 0, 1}, {-1e-300, 3, 0, 0}, {1000000.3, 1, 3, 1},
    };
    MaterialMaskData across(allocator);
    REQUIRE(FillMask(across, 4, 1, colors));
    MaterialMaskData down(allocator);
    REQUIRE(FillMask(down, 1, 4, colors));
    for (const AddressCase& item : cases) {
        const MaterialMaskAddress modes[] = {MaterialMaskAddress::Wrap, MaterialMaskAddress::Clamp,
                                             MaterialMaskAddress::Mirror};
        const uint8 wanted[] = {item.wrap, item.clamp, item.mirror};
        for (usize mode = 0; mode < 3; ++mode) {
            across.addressX = modes[mode];
            across.addressY = modes[(mode + 1) % 3];
            down.addressY = modes[mode];
            down.addressX = modes[(mode + 1) % 3];
            CHECK(across.ColorAt(item.at, 0.5) == wanted[mode]);
            CHECK(down.ColorAt(0.5, item.at) == wanted[mode]);
        }
    }
}

// 유한하지 않은 좌표와 빈 마스크는 색 없음이다. 아주 큰 좌표도 마스크 안의 텍셀을 읽는다.
TEST(MaterialMask_BadCoordinatesHaveNoColor) {
    SystemAllocator allocator;
    const double infinity = platform::BitCast<double>(0x7ff0000000000000ull);
    const double nan = platform::BitCast<double>(0x7ff8000000000000ull);
    const uint8 colors[] = {6, 6, 6, 6, 6, 6};
    MaterialMaskData mask(allocator);
    CHECK(mask.ColorAt(0.5, 0.5) == None);
    REQUIRE(FillMask(mask, 3, 2, colors));
    const MaterialMaskAddress modes[] = {MaterialMaskAddress::Wrap, MaterialMaskAddress::Clamp,
                                         MaterialMaskAddress::Mirror};
    for (const MaterialMaskAddress mode : modes) {
        mask.addressX = mode;
        mask.addressY = mode;
        const double bad[] = {infinity, -infinity, nan};
        for (const double value : bad) {
            CHECK(mask.ColorAt(value, 0.5) == None && mask.ColorAt(0.5, value) == None);
        }

        CHECK(mask.ColorAt(1e300, -1e300) == 6 && mask.ColorAt(-1e300, 1e300) == 6);
    }
}

// 텍셀 자료 검사: 크기·길이·색 번호·홀수 폭의 남는 자리를 하나씩 어긴다.
TEST(MaterialMask_ValidatesCells) {
    const auto fails = [](uint32 width, uint32 height, Span<const uint8> cells) {
        auto result = ValidateMaterialMaskCells(width, height, cells);
        return !result && result.Error() == ErrorCode::CorruptData;
    };
    const uint8 good[] = {0x10, 0xF7, 0xFF, 0xF2};
    CHECK(ValidateMaterialMaskCells(3, 2, good));
    CHECK(ValidateMaterialMaskCells(4, 2, good));
    CHECK(fails(0, 2, good) && fails(3, 0, good) && fails(0, 0, {}));
    CHECK(fails(3, 1, good) && fails(5, 2, good) && fails(3, 2, {}));
    CHECK(fails(MaxMaterialMaskSize + 1, 1, good) && fails(1, MaxMaterialMaskSize + 1, good));
    for (uint8 color = 8; color < None; ++color) {
        const uint8 low[] = {0x10, 0xF7, static_cast<uint8>(0xF0 | color), 0xF2};
        const uint8 high[] = {0x10, 0xF7, static_cast<uint8>((color << 4) | 0x0F), 0xF2};
        CHECK(fails(3, 2, low) && fails(3, 2, high));
    }

    const uint8 padded[] = {0x10, 0x07, 0xFF, 0xF2};
    CHECK(ValidateMaterialMaskCells(4, 2, padded) && fails(3, 2, padded));
}
