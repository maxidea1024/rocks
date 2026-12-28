#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Renderer/InstanceBatches.h>
#include <Renderer/PolyteShadingBinTable.h>
#include <Renderer/SceneInstance.h>

namespace rocks::render {

class GpuScene;
class PolyteRowSource;
class RadiaScene;
class RenderMaterialTable;
class RenderScene;

// Polyte로 찍는 페이지의 상한이다. 페이지 하나가 culling view 하나이고, culling 한 번이 받는 수와
// 같다.
inline constexpr uint32 RadiaMaxPolytePages = 4096;

// 지형 카드의 LOD 블록이 없다는 값이다.
inline constexpr uint32 NoRadiaTerrainLodBlock = NumericLimits<uint32>::Max();

// 지형 카드를 그리는 데 필요한 값이다. 하나라도 없으면 지형 카드를 다음 프레임에 다시 찍는다.
struct RadiaCaptureTerrain {
    const RenderMaterialTable* materials = nullptr;
    // 모든 칸이 0인 LOD 블록이다(Renderer::TerrainCardLodBlock).
    uint32 lodBlock = NoRadiaTerrainLodBlock;
};

// 한 인스턴스나 지형 component의 카드들을 찍는 그리기 묶음이다.
struct RadiaCaptureRow {
    // 카드를 놓은 인스턴스다. terrain이면 row는 RenderTerrainTable의 행이고 slot은 0이다.
    SceneInstance instance;
    bool terrain = false;
    // RadiaCaptureDraws::captures와 batches의 구간이다.
    uint32 firstCapture = 0;
    uint32 captureCount = 0;
    uint32 firstBatch = 0;
    uint32 batchCount = 0;
    // 참이면 Polyte로 그린다. 묶음 대신 GPU Scene 행과 RadiaCaptureDraws::bins의 구간을 쓴다.
    bool polyte = false;
    uint32 gpuRow = 0;
    uint32 firstBin = 0;
    uint32 binCount = 0;
    // GPU Scene에 행이 아직 없거나, 지형의 머티리얼이나 LOD 블록이 없어 그리지 못한다.
    bool pending = false;
};

// 이번 프레임에 찍을 페이지를 인스턴스마다 모은 것이다(Docs/Design/Renderer 37.5g절 4.3). 묶음은
// 인스턴스의 BasePass 항목이고, 그 인스턴스의 페이지들이 함께 쓴다. Polyte 물체는 cluster로
// 그린다(Docs/Design/Polyte 5.8.4절).
//
// 사용 예(카드 캡처 pass):
//   RadiaCaptureDraws draws(allocator);
//   (void)BuildRadiaCaptureDraws(radiaScene, scene, gpuScene, &polyte, allocator, draws);
//   for (const RadiaCaptureRow& row : draws.rows) { ... }
struct RadiaCaptureDraws {
    explicit RadiaCaptureDraws(Allocator& allocator) noexcept
        : captures(allocator), rows(allocator), indices(allocator), batches(allocator),
          bins(allocator) {
    }

    // RadiaSurfaceCache::Captures의 번호를 인스턴스 순서로 늘어놓은 것이다. 지형은 메시 뒤다.
    Array<uint32> captures;
    Array<RadiaCaptureRow> rows;
    // 셰이더가 읽는 GPU 행 번호 목록이다(InstanceBatches.h).
    Array<uint32> indices;
    Array<InstanceBatch> batches;
    // Polyte 행마다의 셰이딩 bin이다(행 안에서 번호 오름차순, 중복 없음).
    Array<PolyteShadingBin> bins;
    // 목록 상한을 넘어 빠진 묶음 수다.
    uint32 skipped = 0;
};

// polyte가 null이면 모두 보통 메시로 그린다. 페이지가 maxPolytePages를 넘게 되는 물체도 보통
// 메시로 그린다. 오류: 할당 실패.
ROCKS_RENDERER_API Result<void>
BuildRadiaCaptureDraws(const RadiaScene& radiaScene, const RenderScene& scene,
                       const GpuScene& gpuScene, const PolyteRowSource* polyte, Allocator& scratch,
                       RadiaCaptureDraws& out, uint32 maxPolytePages = RadiaMaxPolytePages,
                       const RadiaCaptureTerrain& terrain = {}) noexcept;

} // namespace rocks::render
