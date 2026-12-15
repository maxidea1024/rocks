#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Result.h>
#include <TerrainTools/RenderData/TerrainComponentTexels.h>
#include <TerrainTools/RenderData/TerrainHeightmapPlacement.h>

namespace rocks {

// 한 묶음(region, region이 없으면 지형 전체)의 component를 heightmap 텍스처 여러 장에 나눠 놓는
// 배치다(Docs/Design/Terrain 2.4절 렌더 데이터 규칙 4 — UE LandscapeEdit.cpp:3203–3236·3412).
// 한 변 component 수 K = min(512 / T, 32)이고, 묶음 격자 (cx, cy)는 텍스처 (cx / K, cy / K)의
// texel ((cx mod K) · T, (cy mod K) · T)에 놓인다. 텍스처 한 변은 그 열·행이 담는 component 수 ·
// T를 2의 거듭제곱으로 올린 값이다.
//
// 사용 예(64 texel component 10 × 3 묶음 → 텍스처 2 × 1장, 512 × 256과 128 × 256):
//   auto sharing = TerrainHeightmapSharing::Create(texels.Value(), 10, 3);
//   auto placement = sharing.Value().Place(IntVec2(9, 2));   // 텍스처 1, texel (64, 128)
//   const IntVec2 size = sharing.Value().TextureSize(placement.Value().textureIndex);
//
// 값 형식이다(소유 자원 없음).
class ROCKS_TERRAINTOOLS_API TerrainHeightmapSharing {
public:
    // 공유 텍스처 한 변 상한 texel 수다(UE MAX_HEIGHTMAP_TEXTURE_SIZE).
    static constexpr int32 MaxTextureTexels = 512;
    // 한 변 component 수 상한 1 << (7 − 2)다(UE 최소 상주 mip 수 7 — MinTextureResidentMipCount).
    static constexpr int32 MaxComponentsPerTexture = 32;

    // 묶음 격자 gridWidth × gridHeight(component 수)의 배치를 만든다. texels는
    // TerrainComponentTexels::Create가 만든 값이어야 한다.
    // 실패: 무효 texels·격자 한 변이 1 – 256(TerrainSizing::MaxComponentsPerSide) 밖은
    // InvalidArgument.
    static Result<TerrainHeightmapSharing> Create(const TerrainComponentTexels& texels,
                                                  int32 gridWidth, int32 gridHeight) noexcept;

    // K다.
    int32 ComponentsPerTexture() const noexcept {
        return componentsPerTexture_;
    }

    int32 TexturesX() const noexcept {
        return texturesX_;
    }

    int32 TexturesY() const noexcept {
        return texturesY_;
    }

    int32 TextureCount() const noexcept {
        return texturesX_ * texturesY_;
    }

    // 텍스처 하나의 mip 0 크기(U, V)다.
    // textureIndex는 0 – TextureCount() − 1이어야 한다(어기면 assert로 멈춘다 — 기본값처럼
    // Create가 만들지 않은 값은 텍스처가 0장이라 늘 멈춘다).
    IntVec2 TextureSize(int32 textureIndex) const noexcept;

    // 묶음 격자 좌표 component의 자리다. 실패: 격자 밖 좌표는 InvalidArgument.
    Result<TerrainHeightmapPlacement> Place(IntVec2 componentCoord) const noexcept;

private:
    int32 componentTexels_ = 0;
    int32 gridWidth_ = 0;
    int32 gridHeight_ = 0;
    int32 componentsPerTexture_ = 0;
    int32 texturesX_ = 0;
    int32 texturesY_ = 0;
};

} // namespace rocks
