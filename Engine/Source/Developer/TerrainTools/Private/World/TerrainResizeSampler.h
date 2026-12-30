#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainResizeTap.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Guid.h>
#include <Core/Math/IntVector.h>
#include <Core/Result.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

struct AssetId;
struct TerrainComponentEditData;
struct TerrainEditLayerData;
struct TerrainResizeMap;
class TerrainVertexSource;
class TerrainWorldEdit;

// 크기를 바꾼 지형의 component 하나를 옛 component들에서 채운다(Docs/Design/Terrain 8.9.8절).
// component마다 Build를 한 번 부르고 edit layer마다 CopyLayer를 부른다. 정점 하나의 자리는 layer가
// 몇 개든 한 번만 찾는다.
//
// 값은 옛 샘플의 bilinear 값을 반올림한 것이다. 섞기 alpha는 alpha만 섞고 마커는 가장 크게 기여한
// 샘플의 것이다. 정점 자리가 옛 정점과 같으면 값이 그대로다.
//
// 사용 예:
//   TerrainResizeSampler sampler;
//   auto built = sampler.Build(map, source, key, edit.ComponentCount());
//   auto copied = sampler.CopyLayer(edit, oldLayer, newLayer, data);
class TerrainResizeSampler {
public:
    // 새 칸 key의 정점이 읽을 자리를 정한다. componentCount는 옛 component의 수다. 오류는 할당
    // 실패다.
    Result<void> Build(const TerrainResizeMap& map, const TerrainVertexSource& source, IntVec2 key,
                       usize componentCount) noexcept;

    // 옛 edit layer oldLayer의 높이, 높이 alpha, weight를 out에 새 layer newLayer로 더한다. 어디도
    // 칠하지 않은 칠 layer는 두지 않는다. out의 크기는 새 component의 크기여야 한다. 오류: 옛
    // component에 그 layer가 없으면 InvalidArgument, 그 밖에는 TryAddLayer와 TryAddWeights의
    // 오류다.
    Result<void> CopyLayer(const TerrainWorldEdit& edit, const Guid& oldLayer, const Guid& newLayer,
                           TerrainComponentEditData& out) noexcept;

    // 지금 칸이 읽는 옛 component(TerrainWorldEdit의 번호)다.
    Span<const int32> Components() const noexcept {
        return components_.View();
    }

private:
    Result<int32> SlotOf(int32 component) noexcept;
    Result<void> CopyWeights(const AssetId& layerInfo, TerrainEditLayerData& out,
                             usize vertexCount) noexcept;

    // 정점마다 tapCount_개다.
    Array<TerrainResizeTap> taps_{TerrainAllocator()};
    usize tapCount_ = 1;
    Array<int32> components_{TerrainAllocator()};
    // 옛 component마다의 components_ 번호다. 지금 칸이 읽지 않으면 음수다.
    Array<int32> slots_{TerrainAllocator()};
    // 지금 layer의 옛 자료다(components_ 순서).
    Array<const TerrainEditLayerData*> layers_{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
