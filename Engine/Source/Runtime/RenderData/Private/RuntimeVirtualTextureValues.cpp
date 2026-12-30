#include <RenderData/RuntimeVirtualTextureValues.h>

#include <Core/Math/MathUtility.h>

// 런타임 가상 텍스처의 크기 계산이다(Docs/Design/VirtualTexture 5.1절, UE
// URuntimeVirtualTexture::GetProducerDescription).
namespace rocks {

namespace {

// UE가 볼륨 크기의 아래로 두는 값이다.
constexpr double SmallestVolumeSize = 0.0001;
// 이보다 타일이 적으면(log2) adaptive여도 칸으로 나누지 않는다(UE GMinAdaptiveSize).
constexpr uint32 MinCellTileCountLog2 = 11;
// 비의 log2를 반올림할 때 첫 단계로 올라가는 비(√2)다.
constexpr double AspectRoundUp = 1.4142135623730951;

uint32 LongAxisLog2(IntVec2 tiles) noexcept {
    const int32 longest = math::Max(tiles.x, tiles.y);
    uint32 log2 = 0;
    while (log2 < VirtualTextureMaxAdaptiveTileCountLog2 && (int32{1} << log2) < longest) {
        ++log2;
    }

    return log2;
}

bool IsKnownTileSize(VirtualTextureTileSize size) noexcept {
    switch (size) {
    case VirtualTextureTileSize::Texels64:
    case VirtualTextureTileSize::Texels128:
    case VirtualTextureTileSize::Texels256:
    case VirtualTextureTileSize::Texels512:
    case VirtualTextureTileSize::Texels1024:
        return true;
    }

    return false;
}

bool IsKnownTileBorder(VirtualTextureTileBorder border) noexcept {
    switch (border) {
    case VirtualTextureTileBorder::None:
    case VirtualTextureTileBorder::Texels2:
    case VirtualTextureTileBorder::Texels4:
    case VirtualTextureTileBorder::Texels6:
    case VirtualTextureTileBorder::Texels8:
        return true;
    }

    return false;
}

} // namespace

const char* RuntimeVirtualTextureIssueName(RuntimeVirtualTextureIssue issue) noexcept {
    switch (issue) {
    case RuntimeVirtualTextureIssue::None:
        return "None";
    case RuntimeVirtualTextureIssue::Range:
        return "Range";
    case RuntimeVirtualTextureIssue::Value:
        return "Value";
    case RuntimeVirtualTextureIssue::CustomData:
        return "CustomData";
    }

    return "Unknown";
}

uint32 RuntimeVirtualTextureMaxTileCountLog2(const RuntimeVirtualTextureValues& values) noexcept {
    return values.isAdaptive ? VirtualTextureMaxAdaptiveTileCountLog2
                             : VirtualTextureMaxTileCountLog2;
}

uint32 AdaptiveVirtualTextureCellLevels(IntVec2 tiles) noexcept {
    // UE GetPageTableSize의 테이블 한 변(2^10, 2^11, 2^12)을 넷으로 나눈 것이다. 그래서 칸 하나는
    // 테이블의 1/16을 넘지 않는다.
    const uint32 countLog2 = LongAxisLog2(tiles);
    return countLog2 < MinCellTileCountLog2 ? 0 : countLog2 <= 14 ? 8 : countLog2 <= 17 ? 9 : 10;
}

RuntimeVirtualTextureIssue
CheckRuntimeVirtualTexture(const RuntimeVirtualTextureValues& values) noexcept {
    if (values.tileCountLog2 > RuntimeVirtualTextureMaxTileCountLog2(values) ||
        values.removeLowMips > VirtualTextureMaxRemovedLowMips) {
        return RuntimeVirtualTextureIssue::Range;
    }

    if (RuntimeVirtualTextureLayerCount(values.content) == 0 || !IsKnownTileSize(values.tileSize) ||
        !IsKnownTileBorder(values.tileBorder) ||
        values.customPriority > VirtualTexturePriority::Highest) {
        return RuntimeVirtualTextureIssue::Value;
    }

    const Vec4& data = values.customMaterialData;
    const bool finite = math::IsFinite(data.x) && math::IsFinite(data.y) &&
                        math::IsFinite(data.z) && math::IsFinite(data.w);
    return finite ? RuntimeVirtualTextureIssue::None : RuntimeVirtualTextureIssue::CustomData;
}

IntVec2 RuntimeVirtualTextureTiles(const RuntimeVirtualTextureValues& values, double volumeSizeX,
                                   double volumeSizeY, int32 countBias) noexcept {
    const int64 wanted = static_cast<int64>(values.tileCountLog2) + countBias;
    const int64 countLog2 =
        math::Clamp<int64>(wanted, 0, RuntimeVirtualTextureMaxTileCountLog2(values));
    const double x = math::Max(math::Abs(volumeSizeX), SmallestVolumeSize);
    const double y = math::Max(math::Abs(volumeSizeY), SmallestVolumeSize);
    const bool wide = x >= y;
    const double aspect = wide ? x / y : y / x;
    const int32 longTiles = int32{1} << countLog2;
    int32 shortTiles = longTiles;
    // round(log2(aspect))만큼 줄인다. 로그 대신 √2 × 2^n과 견주어 모든 플랫폼이 같은 수를 낸다.
    for (double limit = AspectRoundUp; shortTiles > 1 && aspect >= limit; limit *= 2.0) {
        shortTiles /= 2;
    }

    return wide ? IntVec2(longTiles, shortTiles) : IntVec2(shortTiles, longTiles);
}

uint32 RuntimeVirtualTextureMaxLevel(const RuntimeVirtualTextureValues& values,
                                     IntVec2 tiles) noexcept {
    const uint32 whole = LongAxisLog2(tiles);
    const uint32 level = whole > values.removeLowMips ? whole - values.removeLowMips : 0;
    return values.isAdaptive ? math::Max(level, AdaptiveVirtualTextureCellLevels(tiles)) : level;
}

VirtualTexturePriority
RuntimeVirtualTexturePriority(const RuntimeVirtualTextureValues& values) noexcept {
    if (values.useCustomPriority) {
        return values.customPriority;
    }

    switch (values.content) {
    case VirtualTextureContent::BaseColor:
    case VirtualTextureContent::BaseColorNormalRoughness:
    case VirtualTextureContent::BaseColorNormalSpecular:
    case VirtualTextureContent::BaseColorNormalSpecularYCoCg:
    case VirtualTextureContent::BaseColorNormalSpecularMaskYCoCg:
        return VirtualTexturePriority::High;
    case VirtualTextureContent::Mask4:
        return VirtualTexturePriority::BelowNormal;
    case VirtualTextureContent::WorldHeight:
        return VirtualTexturePriority::Low;
    case VirtualTextureContent::Displacement:
        return VirtualTexturePriority::Lower;
    }

    return VirtualTexturePriority::Normal;
}

const char* VirtualTextureContentName(VirtualTextureContent content) noexcept {
    switch (content) {
    case VirtualTextureContent::BaseColor:
        return "BaseColor";
    case VirtualTextureContent::Mask4:
        return "Mask4";
    case VirtualTextureContent::BaseColorNormalRoughness:
        return "BaseColorNormalRoughness";
    case VirtualTextureContent::BaseColorNormalSpecular:
        return "BaseColorNormalSpecular";
    case VirtualTextureContent::BaseColorNormalSpecularYCoCg:
        return "BaseColorNormalSpecularYCoCg";
    case VirtualTextureContent::BaseColorNormalSpecularMaskYCoCg:
        return "BaseColorNormalSpecularMaskYCoCg";
    case VirtualTextureContent::WorldHeight:
        return "WorldHeight";
    case VirtualTextureContent::Displacement:
        return "Displacement";
    }

    return "Unknown";
}

uint32 RuntimeVirtualTextureLayerCount(VirtualTextureContent content) noexcept {
    switch (content) {
    case VirtualTextureContent::BaseColor:
    case VirtualTextureContent::Mask4:
    case VirtualTextureContent::WorldHeight:
    case VirtualTextureContent::Displacement:
        return 1;
    case VirtualTextureContent::BaseColorNormalRoughness:
    case VirtualTextureContent::BaseColorNormalSpecular:
        return 2;
    case VirtualTextureContent::BaseColorNormalSpecularYCoCg:
    case VirtualTextureContent::BaseColorNormalSpecularMaskYCoCg:
        return 3;
    }

    return 0;
}

} // namespace rocks
