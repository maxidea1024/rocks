#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Merge/TerrainHeightMergeLayer.h>
#include <TerrainTools/Merge/TerrainWeightMergeLayer.h>
#include <TerrainTools/Merge/TerrainWeightMergePlane.h>

namespace rocks {

class TerrainPatchSet;
struct TerrainEditLayerState;
struct TerrainWorldEditLayer;

// 패치 layer를 병합 입력으로 편다(Docs/Design/Terrain 15.6절): 닿는 패치 하나가 병합 layer 하나다.
// World 병합, Collapse All, 합성 읽기가 함께 써서 같은 결과를 낸다. 평면은 여기가 들고 component가
// 바뀌면 다시 쓴다.
//
// 보이지 않거나 alpha가 0인 layer는 아무것도 더하지 않는다. 더할 것이 있는데 patches가 null이면
// InvalidArgument다(패치를 조용히 빼지 않는다). 나머지 실패는 TerrainPatchSet의 오류와 할당 오류다.
//
// 사용 예:
//   TerrainPatchInputs inputs(patches);
//   inputs.Begin(key, vertexCount);
//   (void)inputs.AddHeights(layer.state, heightLayers);
//   (void)TerrainMerge::MergeHeights(heightLayers.View(), merged.View());
class TerrainPatchInputs {
public:
    explicit TerrainPatchInputs(const TerrainPatchSet* patches) noexcept : patches_(patches) {
    }

    // 앞의 실패가 패치의 텍스처를 읽지 못해서인지다. Begin이 지운다.
    bool IsTextureMissing() const noexcept {
        return isTextureMissing_;
    }

    // component 하나를 시작한다. 앞에서 더한 입력은 더 쓰면 안 된다.
    void Begin(IntVec2 component, usize vertexCount) noexcept;

    // 패치마다 높이 입력을 섞는 순서로 out에 더한다.
    Result<void> AddHeights(const TerrainEditLayerState& layer,
                            Array<TerrainHeightMergeLayer>& out) noexcept;

    // 패치가 바꾸는 칠 layer를 out에 더한다(이미 있으면 그대로다).
    Result<void> AddPaintLayers(const TerrainWorldEditLayer& layer, Array<AssetId>& out) noexcept;

    // 패치마다 weight 입력을 섞는 순서로 out에 더한다. 평면은 ids 순서이고 그 패치가 바꾸지 않는
    // 칠 layer는 Excluded다. weight를 바꾸지 않는 패치는 더하지 않는다.
    Result<void> AddWeights(const TerrainWorldEditLayer& layer, Span<const AssetId> ids,
                            Array<TerrainWeightMergeLayer>& out) noexcept;

private:
    // layer에 닿는 패치를 touching_에 둔다.
    Result<void> FindTouching(const TerrainEditLayerState& layer) noexcept;

    // 패치 하나의 평면 줄을 만든다. 바꾸는 칠 layer가 ids에 없으면 빈 Span이다.
    Result<Span<const TerrainWeightMergePlane>> MakeRow(uint32 patch, float layerAlpha,
                                                        Span<const AssetId> ids) noexcept;

    const TerrainPatchSet* patches_ = nullptr;
    IntVec2 component_;
    usize vertexCount_ = 0;
    Array<uint32> touching_{TerrainAllocator()};
    // 평면마다 배열 하나다. 바깥 배열이 자라도 평면의 자리는 그대로다.
    Array<Array<uint16>> wordPlanes_{TerrainAllocator()};
    Array<Array<uint8>> bytePlanes_{TerrainAllocator()};
    Array<Array<TerrainWeightMergePlane>> rows_{TerrainAllocator()};
    usize wordPlaneCount_ = 0;
    usize bytePlaneCount_ = 0;
    usize rowCount_ = 0;
    bool isTextureMissing_ = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
