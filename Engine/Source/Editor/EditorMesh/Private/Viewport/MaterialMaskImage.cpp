#include "MaterialMaskImage.h"

#include <Collision/MaterialMaskColor.h>
#include <Collision/MaterialMaskData.h>

namespace rocks::editor {

namespace material_mask_image_file {

namespace {

constexpr usize TexelBytes = 4;
constexpr uint32 CellBits = 4;
constexpr uint8 CellMask = 0xF;
// 선형 0.05다.
constexpr uint8 UnknownLevel = 13;

struct Texel {
    uint8 blue = UnknownLevel;
    uint8 green = UnknownLevel;
    uint8 red = UnknownLevel;
};

// 색 번호의 색이다(MaterialMaskColor의 차례).
constexpr Texel Colors[] = {{0, 0, 255},   {0, 255, 0},   {255, 0, 0},     {255, 255, 0},
                            {255, 0, 255}, {0, 255, 255}, {255, 255, 255}, {0, 0, 0}};
static_assert(sizeof(Colors) / sizeof(Colors[0]) == MaterialMaskColorCount);

} // namespace

} // namespace material_mask_image_file

using namespace material_mask_image_file;

Result<void> MakeMaterialMaskImage(const MaterialMaskData& mask, Array<uint8>& out) noexcept {
    const usize texels = static_cast<usize>(mask.width) * mask.height;
    out.Clear();
    if (auto sized = out.TryResize(texels * TexelBytes); !sized) {
        return sized;
    }

    const usize row = MaterialMaskRowBytes(mask.width);
    uint8* pixel = out.Data();
    for (uint32 y = 0; y < mask.height; ++y) {
        for (uint32 x = 0; x < mask.width; ++x, pixel += TexelBytes) {
            const uint8 pair = mask.cells[row * y + x / 2];
            const auto cell = static_cast<uint8>((pair >> ((x % 2) * CellBits)) & CellMask);
            const Texel texel = cell < MaterialMaskColorCount ? Colors[cell] : Texel{};
            pixel[0] = texel.blue;
            pixel[1] = texel.green;
            pixel[2] = texel.red;
            pixel[3] = 255;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
