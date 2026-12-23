#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Renderer/InstanceBatches.h>

namespace rocks::render {

class GpuScene;
class RadiaScene;
class RenderScene;

// 한 인스턴스의 카드들을 찍는 그리기 묶음이다.
struct RadiaCaptureRow {
    uint32 sceneRow = 0;
    // RadiaCaptureDraws::captures와 batches의 구간이다.
    uint32 firstCapture = 0;
    uint32 captureCount = 0;
    uint32 firstBatch = 0;
    uint32 batchCount = 0;
    // GPU Scene에 행이 아직 없어 그리지 못한다.
    bool pending = false;
};

// 이번 프레임에 찍을 페이지를 인스턴스마다 모은 것이다(Docs/Design/Renderer 37.5g절 4.3). 묶음은
// 인스턴스의 BasePass 항목이고, 그 인스턴스의 페이지들이 함께 쓴다.
//
// 사용 예(카드 캡처 pass):
//   RadiaCaptureDraws draws(allocator);
//   (void)BuildRadiaCaptureDraws(radiaScene, scene, gpuScene, allocator, draws);
//   for (const RadiaCaptureRow& row : draws.rows) { ... }
struct RadiaCaptureDraws {
    explicit RadiaCaptureDraws(Allocator& allocator) noexcept
        : captures(allocator), rows(allocator), indices(allocator), batches(allocator) {
    }

    // RadiaSurfaceCache::Captures의 번호를 인스턴스 순서로 늘어놓은 것이다.
    Array<uint32> captures;
    Array<RadiaCaptureRow> rows;
    // 셰이더가 읽는 GPU 행 번호 목록이다(InstanceBatches.h).
    Array<uint32> indices;
    Array<InstanceBatch> batches;
    // 목록 상한을 넘어 빠진 묶음 수다.
    uint32 skipped = 0;
};

// 오류: 할당 실패.
ROCKS_RENDERER_API Result<void> BuildRadiaCaptureDraws(const RadiaScene& radiaScene,
                                                       const RenderScene& scene,
                                                       const GpuScene& gpuScene, Allocator& scratch,
                                                       RadiaCaptureDraws& out) noexcept;

} // namespace rocks::render
