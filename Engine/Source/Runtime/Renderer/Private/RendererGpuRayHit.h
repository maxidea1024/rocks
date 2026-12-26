#pragma once

#include <Renderer/RadiaHitLightingGpu.h>
#include <Renderer/RayHitBins.h>
#include <Renderer/RaySceneGpu.h>
#include <Renderer/RendererGpu.h>

#include "RayMeshSources.h"
#include "RendererGpuRayMaterial.h"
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

    // hits는 광선마다 히트 기록 하나인 raw 읽기 view이고, groups는 광선을 쏜 CS의 간접
    // 인자다(RayHitGatherInputs). 돌려주는 raw 읽기 view는 광선마다 표면 하나다. 셰이더나 버퍼가
    // 준비되지 않은 구획의 표면은 "없음"이다. 오류: 할당·파이프라인·그래프 실패.
    Result<GraphBufferView>
    AddSurfaces(const SceneGpuFrame& frame, ViewId view, const RaySceneBinding& binding,
                GraphBufferView hits, uint32 rayCount, const RayHitGroups& groups = {},
                RaySurfaceContent content = RaySurfaceContent::Surface) noexcept;

    // 이 view의 히트에서 표면을 구할 수 있는 묶음과 셰이더의 지문이다. 늦게 준비된 셰이더나 버퍼가
    // 들어오면 바뀐다. AddSurfaces와 같은 객체에 부르지 않는다. 오류: 할당·그래프 실패.
    Result<uint64> Contents(const SceneGpuFrame& frame, ViewId view) noexcept;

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
    Result<void> PlanBins(const SceneGpuFrame& frame, ViewId view) noexcept;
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

// Radia의 pass가 광선을 쏠 때마다 RayHitPasses 하나로 표면을 구한다. 한 view의 pass를 넣는 동안만
// 쓴다. binding이 null이면 부르지 않는다.
class RendererGpu::RadiaHitSurfaces final : public RayHitSurfaceSource {
public:
    RadiaHitSurfaces(RendererGpu& gpu, RenderSceneId scene, ViewId view,
                     const RaySceneBinding* binding, const RayHitContext& context) noexcept
        : gpu_(gpu), sceneId_(scene), view_(view), binding_(binding), context_(context) {
    }

    Result<GraphBufferView> AddSurfaces(const SceneGpuFrame& frame, GraphBufferView hits,
                                        uint32 rayCount, const RayHitGroups& groups,
                                        RaySurfaceContent content) noexcept override;
    void ReportTooManyRays(uint64 rayCount) noexcept override;

private:
    RendererGpu& gpu_;
    RenderSceneId sceneId_;
    ViewId view_;
    const RaySceneBinding* binding_;
    const RayHitContext& context_;
};

} // namespace rocks::render
