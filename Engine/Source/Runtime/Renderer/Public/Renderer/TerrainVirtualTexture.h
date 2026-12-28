#pragma once

#include <Base/Types.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Vector3.h>
#include <RenderData/RenderTerrainDesc.h>

// 지형 component를 런타임 가상 텍스처의 페이지에 그리는 규칙이다(Docs/Design/VirtualTexture 6.4절과
// 8.3절). 페이지에 그릴 것을 고르는 쪽과 다시 그릴 범위를 정하는 쪽이 같은 값을 써야 한다.
namespace rocks::render {

// 페이지에 쓸 LOD의 범위다. 양 끝을 포함한다.
struct TerrainVirtualTextureLods {
    uint32 first = 0;
    uint32 last = 0;
};

// readsHeightPerPixel은 높이를 픽셀에서 읽는가다(CanReadTerrainHeightPerPixel). 그때는 가장 거친
// LOD 하나다. 강제 LOD가 있으면 그것 하나다.
ROCKS_RENDERER_API TerrainVirtualTextureLods
TerrainVirtualTextureLodsOf(const TerrainRenderDesc& desc, bool readsHeightPerPixel) noexcept;

// 페이지에 쓸 머티리얼을 고르는 LOD다. LOD마다 다른 머티리얼을 쓰면 페이지의 level에 따라 색이
// 달라지므로 하나만 쓴다.
constexpr uint32 TerrainVirtualTextureMaterialLod(const TerrainRenderDesc& desc) noexcept {
    return desc.forcedLod == NoTerrainForcedLod ? 0u : static_cast<uint32>(desc.forcedLod);
}

// 높이를 뺀 component의 정사각형을 감싸는 원의 지름(cm)이다. 페이지마다 LOD를 고를 때 쓴다. 높이를
// 고쳐도 바뀌지 않아 이웃 component와 LOD가 어긋나지 않는다.
ROCKS_RENDERER_API double TerrainVirtualTextureDiameter(const TerrainRenderDesc& desc) noexcept;

// 볼륨에 그릴 때 높이를 픽셀에서 읽는가다. 설정을 켰고, 지형의 위쪽이 볼륨의 위쪽 volumeUp(단위
// 길이)과 나란할 때다. 나란하지 않으면 높이에 따라 화면의 자리가 달라져 픽셀에서 고칠 수 없다.
ROCKS_RENDERER_API bool CanReadTerrainHeightPerPixel(const TerrainRenderDesc& desc,
                                                     const Vec3d& volumeUp) noexcept;

// 페이지에 그리는 지형의 LOD와 높이 방식을 그리기 상수 하나에 담는다. 이 pass는 LOD 블록을 읽지
// 않으므로 LOD 블록의 시작이 실리는 칸(DrawBatch::instanceOffset)에 대신 싣는다. lod는 16보다
// 작아야 한다.
ROCKS_RENDERER_API uint32 PackTerrainFixedLod(uint32 lod,
                                              RenderTerrainVirtualTextureHeight height) noexcept;

// 고친 정점들 때문에 그림이 달라지는 범위다.
struct TerrainVirtualTextureEditArea {
    // 세계 상자다. 높이는 lowest와 highest(component 공간)를 모두 감싼다.
    Box<double> box;
    // 거친 페이지에서 더 넓힐 비율이다(VirtualTextureDamage::Area).
    float pageMargin = 0.0f;
};

// edit는 비어 있지 않아야 한다.
ROCKS_RENDERER_API TerrainVirtualTextureEditArea TerrainVirtualTextureEditAreaOf(
    const TerrainRenderDesc& desc, const RenderTerrainVirtualTextureEdit& edit,
    bool readsHeightPerPixel, double lowest, double highest) noexcept;

} // namespace rocks::render
