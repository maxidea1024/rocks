#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>

// 지형 component를 런타임 가상 텍스처에 그리는 값이다(Docs/Design/VirtualTexture 6.4절과 8.3절).
namespace rocks::render {

// TerrainRenderDesc::virtualTextureNumLods의 상한이다.
inline constexpr uint8 TerrainMaxVirtualTextureLods = 7;

// 페이지에 그릴 때 표면의 높이를 정하는 곳이다. 픽셀에서 읽으면 가장 거친 격자를 그린다. 볼륨과
// 지형의 위쪽이 나란하지 않으면 픽셀에서 읽을 수 없으므로 Mesh로 그린다.
enum class RenderTerrainVirtualTextureHeight : uint8 {
    // 정점의 높이다. LOD는 페이지마다 고른다.
    Mesh,
    // 픽셀마다 heightmap을 bilinear 필터로 읽는다.
    PixelBilinear,
    // 가까운 페이지에서는 픽셀마다 화면의 LOD 0 메시와 같은 두 삼각형으로 보간한다.
    PixelTriangle
};

// 값 교체와 함께 오는 고친 texel의 범위다. component의 정점 번호(0부터 칸 수까지)이고 양 끝을
// 포함한다. 렌더러는 이 자리의 페이지만 다시 그린다.
//
// 사용 예(높이를 고친 component의 값 교체):
//   desc.virtualTextureEdit.min = IntVec2(3, 5);
//   desc.virtualTextureEdit.max = IntVec2(9, 5);
//   desc.virtualTextureEdit.movesSurface = true;
struct RenderTerrainVirtualTextureEdit {
    // min이 max보다 크면 고친 것이 없다.
    IntVec2 min{0, 0};
    IntVec2 max{-1, -1};
    // 높이를 고쳤다. 거짓이면 weight만 고쳤다.
    bool movesSurface = false;

    bool IsEmpty() const noexcept {
        return min.x > max.x || min.y > max.y;
    }
};

} // namespace rocks::render
