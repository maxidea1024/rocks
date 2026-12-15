// heightmap 텍스처 공유 배치(Docs/Design/Terrain 2.4절 렌더 데이터 규칙 4 — UE
// LandscapeEdit.cpp:3203–3236·3412).
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Terrain/TerrainSizing.h>
#include <TerrainTools/RenderData/TerrainHeightmapSharing.h>

namespace rocks {

namespace {

// value 이상인 가장 작은 2의 거듭제곱이다(UE 1 << CeilLogTwo(value)). value는 1 이상이다.
int32 SharingRoundUpToPowerOfTwo(int32 value) noexcept {
    int32 result = 1;
    while (result < value) {
        result <<= 1;
    }

    return result;
}

// 한 축에서 텍스처 index가 담는 component 수다(마지막 텍스처는 남은 수 — UE FinalComponentsX).
int32 SharingComponentsInTexture(int32 index, int32 textureCount, int32 gridSize,
                                 int32 perTexture) noexcept {
    if (index < textureCount - 1) {
        return perTexture;
    }

    return gridSize - perTexture * (textureCount - 1);
}

} // namespace

Result<TerrainHeightmapSharing>
TerrainHeightmapSharing::Create(const TerrainComponentTexels& texels, int32 gridWidth,
                                int32 gridHeight) noexcept {
    if (texels.MipCount() < 1 || gridWidth < 1 || gridHeight < 1 ||
        gridWidth > TerrainSizing::MaxComponentsPerSide ||
        gridHeight > TerrainSizing::MaxComponentsPerSide) {
        return Result<TerrainHeightmapSharing>::Failure(ErrorCode::InvalidArgument);
    }

    TerrainHeightmapSharing sharing;
    sharing.componentTexels_ = texels.ComponentTexels();
    sharing.gridWidth_ = gridWidth;
    sharing.gridHeight_ = gridHeight;
    // UE: Min(MAX_HEIGHTMAP_TEXTURE_SIZE / ComponentSizeVerts, 1 << (MinResidentMips − 2)).
    sharing.componentsPerTexture_ =
        math::Min(MaxTextureTexels / sharing.componentTexels_, MaxComponentsPerTexture);
    const int32 perTexture = sharing.componentsPerTexture_;
    sharing.texturesX_ = (gridWidth + perTexture - 1) / perTexture;
    sharing.texturesY_ = (gridHeight + perTexture - 1) / perTexture;
    return Result<TerrainHeightmapSharing>::Success(sharing);
}

IntVec2 TerrainHeightmapSharing::TextureSize(int32 textureIndex) const noexcept {
    ROCKS_ASSERT(textureIndex >= 0 && textureIndex < TextureCount());
    const int32 textureX = textureIndex % texturesX_;
    const int32 textureY = textureIndex / texturesX_;
    const int32 countX =
        SharingComponentsInTexture(textureX, texturesX_, gridWidth_, componentsPerTexture_);
    const int32 countY =
        SharingComponentsInTexture(textureY, texturesY_, gridHeight_, componentsPerTexture_);
    return IntVec2(SharingRoundUpToPowerOfTwo(countX * componentTexels_),
                   SharingRoundUpToPowerOfTwo(countY * componentTexels_));
}

Result<TerrainHeightmapPlacement>
TerrainHeightmapSharing::Place(IntVec2 componentCoord) const noexcept {
    if (componentCoord.x < 0 || componentCoord.y < 0 || componentCoord.x >= gridWidth_ ||
        componentCoord.y >= gridHeight_) {
        return Result<TerrainHeightmapPlacement>::Failure(ErrorCode::InvalidArgument);
    }

    const int32 textureX = componentCoord.x / componentsPerTexture_;
    const int32 textureY = componentCoord.y / componentsPerTexture_;
    TerrainHeightmapPlacement placement;
    placement.textureIndex = textureX + textureY * texturesX_;
    placement.texelOffset =
        IntVec2((componentCoord.x - componentsPerTexture_ * textureX) * componentTexels_,
                (componentCoord.y - componentsPerTexture_ * textureY) * componentTexels_);
    const IntVec2 size = TextureSize(placement.textureIndex);
    const float sizeX = static_cast<float>(size.x);
    const float sizeY = static_cast<float>(size.y);
    // UE: FVector4(1 / SizeU, 1 / SizeV, OffsetX / SizeU, OffsetY / SizeV) — float 나눗셈.
    placement.scaleBias =
        Vec4(1.0f / sizeX, 1.0f / sizeY, static_cast<float>(placement.texelOffset.x) / sizeX,
             static_cast<float>(placement.texelOffset.y) / sizeY);
    return Result<TerrainHeightmapPlacement>::Success(placement);
}

} // namespace rocks
