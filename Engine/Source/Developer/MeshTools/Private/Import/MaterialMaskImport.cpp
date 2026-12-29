#include <Collision/MaterialMaskColor.h>
#include <Collision/MaterialMaskData.h>
#include <Core/Move.h>
#include <ImageCodec/ImageDecode.h>
#include <MeshTools/Import/MaterialMaskImport.h>

// 그림을 물리 재질 마스크의 색 번호로 바꾼다(Docs/Design/PhysicsModule 14.5절, UE
// MaskDataGenerator).
namespace rocks {

namespace material_mask_import_file {

namespace {

// 색 하나로 보는 채널 차이의 한도다(이 값보다 작아야 한다 — UE Tolerance).
constexpr int32 ColorTolerance = 10;
constexpr uint32 CellBits = 4;

// 픽셀 하나의 배치다.
struct PixelLayout {
    uint32 channels = 0;
    uint32 channelBytes = 0;
    // 회색이면 첫 채널을 셋으로 쓴다.
    bool gray = false;
};

bool FindLayout(TextureSourceFormat format, PixelLayout& out) noexcept {
    switch (format) {
    case TextureSourceFormat::G8:
        out = {.channels = 1, .channelBytes = 1, .gray = true};
        return true;
    case TextureSourceFormat::GA8:
        out = {.channels = 2, .channelBytes = 1, .gray = true};
        return true;
    case TextureSourceFormat::G16:
        out = {.channels = 1, .channelBytes = 2, .gray = true};
        return true;
    case TextureSourceFormat::GA16:
        out = {.channels = 2, .channelBytes = 2, .gray = true};
        return true;
    case TextureSourceFormat::RGBA8:
        out = {.channels = 4, .channelBytes = 1, .gray = false};
        return true;
    case TextureSourceFormat::RGBA16:
        out = {.channels = 4, .channelBytes = 2, .gray = false};
        return true;
    default:
        return false;
    }
}

// 채널 값을 8 bit로 읽는다. 16 bit는 little-endian이고 가장 가까운 8 bit 값으로 줄인다.
int32 ReadChannel(const uint8* pixel, uint32 channel, uint32 channelBytes) noexcept {
    if (channelBytes == 1) {
        return pixel[channel];
    }

    constexpr uint32 Wide = 65535;
    constexpr uint32 Narrow = 255;
    const uint32 value = static_cast<uint32>(pixel[channel * 2]) |
                         (static_cast<uint32>(pixel[channel * 2 + 1]) << 8);
    return static_cast<int32>((value * Narrow + Wide / 2) / Wide);
}

struct MaskColor {
    MaterialMaskColor color;
    int32 red;
    int32 green;
    int32 blue;
};

constexpr int32 Full = 255;
constexpr MaskColor Colors[] = {
    {MaterialMaskColor::White, Full, Full, Full}, {MaterialMaskColor::Black, 0, 0, 0},
    {MaterialMaskColor::Red, Full, 0, 0},         {MaterialMaskColor::Green, 0, Full, 0},
    {MaterialMaskColor::Blue, 0, 0, Full},        {MaterialMaskColor::Cyan, 0, Full, Full},
    {MaterialMaskColor::Yellow, Full, Full, 0},   {MaterialMaskColor::Magenta, Full, 0, Full},
};
static_assert(sizeof(Colors) / sizeof(Colors[0]) == MaterialMaskColorCount);

bool IsNear(int32 value, int32 wanted) noexcept {
    const int32 difference = value - wanted;
    return difference < ColorTolerance && difference > -ColorTolerance;
}

uint8 ClassifyPixel(const uint8* pixel, const PixelLayout& layout) noexcept {
    const int32 red = ReadChannel(pixel, 0, layout.channelBytes);
    const int32 green = layout.gray ? red : ReadChannel(pixel, 1, layout.channelBytes);
    const int32 blue = layout.gray ? red : ReadChannel(pixel, 2, layout.channelBytes);
    for (const MaskColor& entry : Colors) {
        if (IsNear(red, entry.red) && IsNear(green, entry.green) && IsNear(blue, entry.blue)) {
            return static_cast<uint8>(entry.color);
        }
    }

    return MaterialMaskNoColor;
}

} // namespace

} // namespace material_mask_import_file

using namespace material_mask_import_file;

Result<void> BuildMaterialMask(const image::DecodedImage& image,
                               ImportedMaterialMask& out) noexcept {
    PixelLayout layout;
    if (image.dimension != TextureDimension::Texture2D || image.numSlices != 1 ||
        !FindLayout(image.format, layout)) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (image.width == 0 || image.height == 0 || image.width > MaxMaterialMaskSize ||
        image.height > MaxMaterialMaskSize) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    const usize pixelBytes = usize{layout.channels} * layout.channelBytes;
    if (image.pixels.Size() != pixelBytes * image.width * image.height) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    constexpr uint8 BlankPair = MaterialMaskNoColor | (MaterialMaskNoColor << CellBits);
    const usize row = MaterialMaskRowBytes(image.width);
    Array<uint8> cells(out.cells.GetAllocator());
    if (auto sized = cells.TryResize(row * image.height); !sized) {
        return sized;
    }

    uint64 unknown = 0;
    const uint8* pixel = image.pixels.Data();
    for (uint32 y = 0; y < image.height; ++y) {
        uint8* const line = cells.Data() + row * y;
        for (uint32 x = 0; x < image.width; ++x, pixel += pixelBytes) {
            const uint8 color = ClassifyPixel(pixel, layout);
            unknown += color == MaterialMaskNoColor ? 1 : 0;
            // 왼쪽 텍셀이 낮은 4 bit다. 홀수 폭의 남는 자리는 색 없음으로 남는다.
            if (x % 2 == 0) {
                line[x / 2] = static_cast<uint8>((BlankPair & 0xF0) | color);
            } else {
                line[x / 2] = static_cast<uint8>((line[x / 2] & 0x0F) | (color << CellBits));
            }
        }
    }

    out.width = image.width;
    out.height = image.height;
    out.cells = Move(cells);
    out.unknownTexels = unknown;
    return Result<void>::Success();
}

} // namespace rocks
