#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Renderer/ElementRangeAllocator.h>
#include <Renderer/RayGeometryCache.h>
#include <Renderer/RayHitBins.h>
#include <Renderer/RayOpacityCache.h>
#include <Renderer/RaySceneTypes.h>
#include <Renderer/TerrainMaterialPick.h>
#include <ShaderCore/ShaderParameterTypes.h>

namespace rocks::render {

struct RayCullingView;
struct RaySceneSettings;
class RaySceneRecords;
class RenderMaterialTable;
class RenderTerrainTable;
class VirtualTexturePrimitives;

// 살아 있는 행의 모양을 정하는 값의 해시다(Docs/Design/RayScene 4.8절). 같으면 정점이 같다. 0이면
// 프레임마다 다르다고 본다(WPO가 움직이는 지형). lods는 그 view의 LOD 블록이고 pick은 그 LOD의
// 머티리얼이다.
ROCKS_RENDERER_API uint64 RayTerrainShapeStamp(const RenderTerrainTable& table, uint32 row,
                                               Span<const float> lods,
                                               const TerrainMaterialPick& pick,
                                               const RaySceneSettings& settings) noexcept;

// 장면 하나의 지형을 광선 추적 장면에 넣는다(Docs/Design/RayScene 4.8절, UE
// FLandscapeComponentSceneProxy::GetDynamicRayTracingInstances). view마다 component마다 BLAS와
// 구획 기록이 하나씩이다. RaySceneInstances가 하나를 갖는다.
//
// 사용 예(RaySceneInstances::Update):
//   terrain.BeginUpdate(table, views, records, frame);
//   for (const RaySceneViewDesc& view : views) {
//       terrain.AddView(input, view, culling, candidates, culled, sectionFlags);
//   }
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API RaySceneTerrain {
public:
    // AddView가 읽고 채우는 장면의 테이블들이다.
    struct Input {
        RenderSceneId scene;
        const RenderTerrainTable& table;
        // table의 행 가운데 가상 텍스처에 그리는 것이다.
        const VirtualTexturePrimitives& virtualTextureRows;
        const RenderMaterialTable& materials;
        RayGeometryCache& geometries;
        RayOpacityCache& opacity;
        RaySceneRecords& records;
        // 마스크 component의 기록을 더한다.
        Array<RayMaskedRecord>& maskedRecords;
        const RaySceneSettings& settings;
        // 있으면 component마다 히트에서 평가할 묶음을 받는다.
        RayHitBins* hitBins = nullptr;
        uint64 frame = 0;
    };

    explicit RaySceneTerrain(Allocator& allocator) noexcept;

    // 사라진 행의 기록과, RayGeometryKeepFrames 동안 광선을 쏘지 않은 view의 상태를 놓는다. 캐시도
    // 그때 BLAS를 놓는다. 그 전에 다시 쏘는 view는 있던 BLAS를 이어 쓴다.
    void BeginUpdate(const RenderTerrainTable& table, Span<const RaySceneViewDesc> views,
                     RaySceneRecords& records, uint64 frame) noexcept;

    // view에 넣을 component를 고르고 BLAS를 요청하고 후보를 더한다. culled는 거리와 크기로 뺀
    // 수를 더하고, sectionFlags는 넣은 것의 구획 flag(RayGeometry*)를 합친다. 오류: 할당 실패(다음
    // 적용이 다시 맞춘다).
    Result<void> AddView(const Input& input, const RaySceneViewDesc& view,
                         const RayCullingView& culling, Array<RayInstanceCandidate>& candidates,
                         uint32& culled, uint32& sectionFlags) noexcept;

private:
    struct Row {
        RayDeformedGeometryRef geometry;
        ElementRange record;
        RayHitBinRef hitBin;
        RayOpacityRef opacity;
        // 마지막으로 쓴 기록이다. 넷째 값은 RaySceneInstances::ApplyOpacity가 쓴다.
        shader::ShaderUint4 value{};
    };

    struct View {
        explicit View(Allocator& allocator) noexcept : rows(allocator) {
        }

        ViewId view;
        // 마지막으로 광선을 쏜 프레임이다.
        uint64 tracedFrame = 0;
        Array<Row> rows;
    };

    Result<View*> FindOrCreate(ViewId view, uint32 rowCount, uint64 frame) noexcept;
    Result<void> RequestOpacity(const Input& input, const RayOpacityKey& key,
                                const TerrainMaterialPick& pick, Row& entry) noexcept;

    Allocator* allocator_;
    Array<View> views_;
};

} // namespace rocks::render
