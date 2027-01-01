#pragma once

#include <Base/Types.h>

// 가상 그림자에 그려 둔 지형이 LOD 때문에 낡았는지 정하는 식이다(Docs/Design/VirtualShadows 9.7절).
namespace rocks::render {

struct TerrainRenderDesc;

// 높이의 오차가 이보다 커지면 그림자를 다시 그린다(cm — UE
// NonNaniteVirtualShadowMapInvalidationHeightErrorThreshold의 기본값).
inline constexpr double VirtualShadowTerrainHeightError = 250.0;

// component가 화면에서 이보다 작으면 LOD가 바뀌어도 다시 그리지 않는다(화면 반경 — UE
// NonNaniteVirtualShadowMapInvalidationScreenSizeLimit의 기본값).
inline constexpr float VirtualShadowTerrainScreenSize = 0.2f;

// component 하나를 마지막으로 모두 버린 뒤에 그린 LOD의 범위다. 처음에는 비어 있다.
struct VirtualShadowTerrainLods {
    float low = 1.0f;
    float high = 0.0f;

    bool IsEmpty() const noexcept {
        return low > high;
    }
};

// component를 두 연속 LOD로 그린 그림자가 눈에 띄게 다른가다. 두 LOD의 차례는 상관없다. 화면에서
// 작을수록 덜 엄격하다. 높이 차의 표(mipToMipMaxDeltas)가 없으면 늘 거짓이다. desc는
// RenderTerrainTable::ValidateDesc를 통과한 값이다.
ROCKS_RENDERER_API bool VirtualShadowTerrainLodsDiffer(const TerrainRenderDesc& desc, float first,
                                                       float second) noexcept;

// 이번에 lod로 그린다고 적는다. 반환이 참이면 먼저 그린 것 가운데 눈에 띄게 다른 것이 있다. 그러면
// 그려 둔 것을 모두 버려야 하고, drawn은 lod 하나가 된다. 처음 그리는 것이면 거짓이다.
//
// 사용 예(화면마다, 프레임마다):
//   if (AddVirtualShadowTerrainLod(table.Desc(row), lods[table.LodCell(row)], drawn)) {
//       ... component의 상자가 덮는 페이지를 버린다 ...
//   }
ROCKS_RENDERER_API bool AddVirtualShadowTerrainLod(const TerrainRenderDesc& desc, float lod,
                                                   VirtualShadowTerrainLods& drawn) noexcept;

} // namespace rocks::render
