#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/SharedPtr.h>
#include <Terrain/Render/TerrainRenderTexture.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

// component 하나가 쓰는 heightmap 자리다(Docs/Design/Terrain 3.10.2절). TerrainComponent가 들고
// 렌더 값으로 보낸다. 저장하지 않는 값이다(에디터는 병합 결과에서, 쿠킹 게임은 bulk에서 채운다).
//
// localBox·mipToMipMaxDeltas는 리플렉션 필드(TerrainComponent::cachedLocalBox·mipToMipMaxDeltas)와
// 같은 뜻이지만 이 heightmap에서 나온 값이다: 편집을 끄는 동안에는 필드 쓰기를 미루므로 필드로
// 보내면 올라온 높이가 옛 상자로 잘린다.
//
// 사용 예:
//   TerrainHeightmapSlot slot;
//   slot.heightmap = heightmap.Value();
//   slot.texelOffset = placement.texelOffset;
//   slot.scaleBias = placement.scaleBias;
//   slot.localBox = box;
struct TerrainHeightmapSlot {
    SharedPtr<TerrainRenderTexture> heightmap;
    // mip 0에서 component 영역의 왼쪽 위 texel이다.
    IntVec2 texelOffset{};
    // UE HeightmapScaleBias(1 / 너비, 1 / 높이, 오프셋 X / 너비, 오프셋 Y / 높이)다.
    Vec4 scaleBias{1.0f, 1.0f, 0.0f, 0.0f};
    // component 로컬 상자다(UE CachedLocalBox — Z 넓힘은 넣지 않는다).
    Box<double> localBox{};
    // LOD 오차 테이블이다(UE MipToMipMaxDeltas).
    Array<float> mipToMipMaxDeltas{TerrainAllocator()};
    // 높이 묶음마다 local 높이의 (최소, 최대)다(배치는 RenderData/TerrainHeightBlocks.h — 수는
    // TerrainHeightBlockCount(componentSizeQuads), Docs/Design/Renderer 45.2.12절). 간접광 voxel이
    // 표면이 지나는 자리만 잡는 데 쓴다.
    Array<Vec2> heightBlocks{TerrainAllocator()};
};

} // namespace rocks
