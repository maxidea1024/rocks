#pragma once

#include <Renderer/RayHitBins.h>
#include <Renderer/RaySceneGpu.h>
#include <Renderer/RendererGpu.h>

#include "RayMeshSources.h"
#include "RendererMaterialDraw.h"
#include "RendererMeshDraw.h"

namespace rocks::render {

// 추적한 히트에서 머티리얼의 표면을 구한다(Docs/Design/RayScene 8.3절): 히트를 묶음마다 모으고
// 묶음마다 머티리얼 셰이더를 간접 dispatch로 부른다. 한 view의 한 추적마다 객체 하나를 쓴다.
//
// 사용 예:
//   RayHitPasses passes(*this, scene, context);
//   auto surfaces = passes.AddSurfaces(frame, view, binding, hits, rayCount);
//   // surfaces는 광선 번호의 자리에 있는 표면이다(RayTracing/RaySurface.rsh)
class RendererGpu::RayHitPasses {
public:
    RayHitPasses(RendererGpu& gpu, RenderSceneId scene, const RayHitContext& context) noexcept
        : gpu_(gpu), sceneId_(scene), context_(context), evaluators_(*gpu.allocator_),
          sources_(*gpu.allocator_), dispatches_(*gpu.allocator_) {
    }

    // hits는 광선마다 히트 기록 하나인 raw 읽기 view다. 돌려주는 raw 읽기 view는 광선마다 표면
    // 하나다. 셰이더나 버퍼가 준비되지 않은 구획의 표면은 "없음"이다. 오류: 할당·파이프라인·그래프
    // 실패.
    Result<GraphBufferView> AddSurfaces(const SceneGpuFrame& frame, ViewId view,
                                        const RaySceneBinding& binding, GraphBufferView hits,
                                        uint32 rayCount) noexcept;

private:
    static constexpr uint32 NotReady = 0xFFFF'FFFFu;

    // 표면을 구하는 머티리얼 셰이더 하나다. 상수와 텍스처는 owner의 것이다.
    struct Evaluator {
        const MaterialGpu* owner = nullptr;
        const MaterialGpu* passes = nullptr;
        graphics::PipelineHandle pipeline;
        const MaterialDraw* draw = nullptr;
    };

    struct Dispatch {
        uint32 bin = 0;
        uint32 evaluator = 0;
        uint32 source = 0;
        uint32 section = 0;
        // MeshDraw의 정점 입력 레코드와 (지형이면) LOD 블록의 시작이다.
        uint32 inputRecord = 0;
        uint32 lodBlock = 0;
        GraphTexture heightmap;
    };

    Result<uint32> EvaluatorOf(const SceneGpuFrame& frame, RenderMaterialId id,
                               RayMeshInput input) noexcept;
    Result<void> PlanBin(const SceneGpuFrame& frame, uint32 number, const RayHitBin& bin) noexcept;
    Result<bool> PlanMesh(const SceneGpuFrame& frame, const RayHitBin& bin, Dispatch& out) noexcept;
    Result<bool> PlanTerrain(const SceneGpuFrame& frame, const RayHitBin& bin,
                             Dispatch& out) noexcept;
    Result<GraphBufferView> UploadRecords(const SceneGpuFrame& frame, uint32 binCount) noexcept;
    Result<void> AddSurfacePass(const SceneGpuFrame& frame, GraphBufferView hits,
                                const RayHitGatherResult& gathered, uint32 binCount) noexcept;

    RendererGpu& gpu_;
    RenderSceneId sceneId_;
    const RayHitContext& context_;
    Array<Evaluator> evaluators_;
    RayMeshSources sources_;
    Array<Dispatch> dispatches_;
    TerrainDrawFrame terrainFrame_;
};

} // namespace rocks::render
