#include "VolumeLightmapTestVolume.h"

#include <Core/Math/Float3Packed.h>
#include <Core/Math/MathUtility.h>

namespace sandbox {

namespace volume_lightmap_test_volume_cpp {

using namespace rocks;

// atlas의 가로와 세로에 놓는 벽돌 수다. GPU 배치(32)와 달라야 자리 바꾸기가 드러난다.
constexpr uint32 AtlasColumns = 16;
constexpr uint32 AtlasRows = 8;
constexpr usize ColorBytes = 4;
constexpr uint32 AmbientLayer = VolumeLightmapTestVolume::ColorLayerCount;
constexpr uint32 SkyLayer = VolumeLightmapTestVolume::ColorLayerCount - 1;
// 없는 bent normal과 그림자 층은 가림 없는 위쪽과 1이다.
constexpr uint32 OpenSkyUnshadowed = 0xFFFF8080u;

uint32 Mix(uint32 seed, uint32 brick, uint32 texel, uint32 layer) noexcept {
    uint32 value =
        seed * 0x9E3779B9u ^ brick * 0x85EBCA6Bu ^ texel * 0xC2B2AE35u ^ layer * 0x27D4EB2Fu;
    value ^= value >> 15u;
    value *= 0x2C1B3C6Du;
    value ^= value >> 12u;
    return value;
}

usize TexelCount(const IntVec3& size) noexcept {
    return static_cast<usize>(size.x) * static_cast<usize>(size.y) * static_cast<usize>(size.z);
}

// 층마다 저장 형식을 번갈아 쓴다.
bool IsBgra(uint32 layer) noexcept {
    return layer % 2 == 0;
}

} // namespace volume_lightmap_test_volume_cpp

using namespace rocks;

VolumeLightmapTestVolume::VolumeLightmapTestVolume(Allocator& allocator) noexcept
    : indirection_(allocator), positions_(allocator), ambient_(allocator), colors_(allocator),
      shadowing_(allocator) {
}

usize VolumeLightmapTestVolume::AtlasTexel(uint32 brick, uint32 texel) const noexcept {
    using namespace volume_lightmap_test_volume_cpp;
    const uint32 padded = static_cast<uint32>(brickSize_ + 1);
    const usize x = brick % AtlasColumns * padded + texel % padded;
    const usize y = brick / AtlasColumns % AtlasRows * padded + texel / padded % padded;
    const usize z = brick / (AtlasColumns * AtlasRows) * padded + texel / (padded * padded);
    return (z * static_cast<usize>(atlas_.y) + y) * static_cast<usize>(atlas_.x) + x;
}

Vec3 VolumeLightmapTestVolume::AmbientOf(uint32 brick, uint32 texel) const noexcept {
    using namespace volume_lightmap_test_volume_cpp;
    // 0과 정규값만 쓴다. 비정규값은 backend가 0으로 바꿀 수 있다.
    const uint32 mixed = Mix(seed_, brick, texel, AmbientLayer);
    const auto channel = [](uint32 bits) noexcept { return static_cast<float>(bits) / 16.0f; };
    return Float3Packed::FromVector(Vec3(channel(mixed & 63u), channel((mixed >> 6u) & 63u),
                                         channel((mixed >> 12u) & 31u)))
        .ToVector();
}

uint32 VolumeLightmapTestVolume::ColorOf(uint32 brick, uint32 texel, uint32 layer) const noexcept {
    using namespace volume_lightmap_test_volume_cpp;
    return !isBase_ && layer == SkyLayer ? OpenSkyUnshadowed : Mix(seed_, brick, texel, layer);
}

int32 VolumeLightmapTestVolume::BrickAt(const IntVec3& cell) const noexcept {
    if (isBase_) {
        const IntVec3 bricks = cells_ / BaseBrickCells;
        const IntVec3 brick = cell / BaseBrickCells;
        return (brick.z * bricks.y + brick.y) * bricks.x + brick.x;
    }

    const int32 index =
        (cell.z * cells_.y + cell.y) * cells_.x + cell.x - static_cast<int32>(firstCell_);
    return index >= 0 && index < static_cast<int32>(brickCount_) ? index : -1;
}

bool VolumeLightmapTestVolume::Fill(uint32 seed, const IntVec3& cells, int32 brickSize,
                                    uint32 bricks) noexcept {
    using namespace volume_lightmap_test_volume_cpp;
    seed_ = seed;
    cells_ = cells;
    brickSize_ = brickSize;
    brickCount_ = bricks;
    const uint32 planes = (bricks + AtlasColumns * AtlasRows - 1) / (AtlasColumns * AtlasRows);
    atlas_ = IntVec3(static_cast<int32>(AtlasColumns), static_cast<int32>(AtlasRows),
                     static_cast<int32>(planes)) *
             (brickSize + 1);
    const usize texels = TexelCount(atlas_);
    if (!ambient_.TryResize(texels * ColorBytes) ||
        !colors_.TryResize(texels * ColorBytes * ColorLayerCount) ||
        !shadowing_.TryResize(texels)) {
        return false;
    }

    const uint32 padded = static_cast<uint32>(brickSize + 1);
    for (uint32 brick = 0; brick < bricks; ++brick) {
        for (uint32 texel = 0; texel < padded * padded * padded; ++texel) {
            const usize at = AtlasTexel(brick, texel);
            const uint32 ambient = Float3Packed::FromVector(AmbientOf(brick, texel)).bits;
            for (uint32 index = 0; index < ColorBytes; ++index) {
                ambient_[at * ColorBytes + index] = static_cast<uint8>(ambient >> (index * 8u));
            }

            for (uint32 layer = 0; layer < ColorLayerCount; ++layer) {
                const uint32 color = ColorOf(brick, texel, layer);
                uint8* bytes = colors_.Data() + (texels * layer + at) * ColorBytes;
                bytes[IsBgra(layer) ? 2 : 0] = static_cast<uint8>(color);
                bytes[1] = static_cast<uint8>(color >> 8u);
                bytes[IsBgra(layer) ? 0 : 2] = static_cast<uint8>(color >> 16u);
                // bent normal 층의 알파는 쓰지 않는다. 그림자는 자기 층에서 온다.
                bytes[3] = layer == SkyLayer ? uint8{0} : static_cast<uint8>(color >> 24u);
            }

            shadowing_[at] = static_cast<uint8>(ColorOf(brick, texel, SkyLayer) >> 24u);
        }
    }

    return true;
}

bool VolumeLightmapTestVolume::BuildBase(uint32 seed, const IntVec3& cells,
                                         int32 brickSize) noexcept {
    using namespace volume_lightmap_test_volume_cpp;
    isBase_ = true;
    const uint32 cellCount = static_cast<uint32>(TexelCount(cells));
    constexpr uint32 CellsPerBrick =
        static_cast<uint32>(BaseBrickCells * BaseBrickCells * BaseBrickCells);
    if (!Fill(seed, cells, brickSize, cellCount / CellsPerBrick) ||
        !indirection_.TryResize(cellCount * ColorBytes)) {
        return false;
    }

    for (uint32 index = 0; index < cellCount; ++index) {
        const int32 local = static_cast<int32>(index);
        const IntVec3 cell(local % cells.x, local / cells.x % cells.y, local / (cells.x * cells.y));
        const uint32 brick = static_cast<uint32>(BrickAt(cell));
        uint8* entry = indirection_.Data() + index * ColorBytes;
        entry[0] = static_cast<uint8>(brick % AtlasColumns);
        entry[1] = static_cast<uint8>(brick / AtlasColumns % AtlasRows);
        entry[2] = static_cast<uint8>(brick / (AtlasColumns * AtlasRows));
        entry[3] = static_cast<uint8>(BaseBrickCells);
    }

    return true;
}

bool VolumeLightmapTestVolume::BuildPart(uint32 seed, const IntVec3& cells, int32 brickSize,
                                         uint32 firstCell, uint32 bricks) noexcept {
    isBase_ = false;
    firstCell_ = firstCell;
    if (!Fill(seed, cells, brickSize, bricks) || !positions_.TryReserve(bricks)) {
        return false;
    }

    for (uint32 brick = 0; brick < bricks; ++brick) {
        const int32 local = static_cast<int32>(firstCell + brick);
        const IntVec3 cell(local % cells.x, local / cells.x % cells.y, local / (cells.x * cells.y));
        if (!positions_.TryPushBack(cell)) {
            return false;
        }
    }

    return true;
}

render::RenderVolumeLightmapDesc VolumeLightmapTestVolume::Desc() noexcept {
    using namespace volume_lightmap_test_volume_cpp;
    constexpr double CellSize = 200.0;
    render::RenderVolumeLightmapDesc desc;
    desc.bounds = Box<double>{Vec3d(0.0, 0.0, 0.0),
                              Vec3d(cells_.x * CellSize, cells_.y * CellSize, cells_.z * CellSize)};
    desc.indirectionDimensions = cells_;
    desc.indirection = indirection_.View();
    desc.subLevelBrickPositions = positions_.View();
    desc.brickSize = brickSize_;
    desc.brickDataDimensions = atlas_;
    desc.ambientVector = {graphics::PixelFormat::RG11B10Ufloat, ambient_.View()};
    const usize layerBytes = TexelCount(atlas_) * ColorBytes;
    const auto layerOf = [&](uint32 layer) noexcept {
        return render::RenderVolumeLightmapLayer{
            IsBgra(layer) ? graphics::PixelFormat::BGRA8Unorm : graphics::PixelFormat::RGBA8Unorm,
            colors_.View().Slice(layer * layerBytes, layerBytes)};
    };
    for (uint32 layer = 0; layer < render::RenderVolumeLightmapShLayerCount; ++layer) {
        desc.shCoefficients[layer] = layerOf(layer);
    }

    if (isBase_) {
        desc.skyBentNormal = layerOf(SkyLayer);
        desc.directionalLightShadowing = {graphics::PixelFormat::R8Unorm, shadowing_.View()};
    }

    desc.status = &status_;
    return desc;
}

} // namespace sandbox
