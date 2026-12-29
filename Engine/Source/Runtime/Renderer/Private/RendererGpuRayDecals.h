#pragma once

#include <Renderer/DecalRendering.h>
#include <Renderer/RayHitGatherGpu.h>
#include <Renderer/RaySceneGpu.h>
#include <Renderer/RendererGpu.h>
#include <RendererShaders/RendererShaderParameters.h>

namespace rocks::render {

// 경로 추적의 광선이 맞은 자리에 장면의 데칼을 쌓는다(Docs/Design/RayScene 10.15절). 한 view마다
// 객체 하나를 쓰고, Plan을 한 번 부른 뒤 추적마다 AddPasses를 부른다.
//
// 사용 예:
//   RayDecalPasses decals(*this, scene, view);
//   auto planned = decals.Plan(frame, context);
//   ...  // 추적과 모으기(RayHitGatherInputs::decals = !decals.IsEmpty())
//   auto added = decals.AddPasses(frame, context, binding, request, gathered);
class RendererGpu::RayDecalPasses {
public:
    RayDecalPasses(RendererGpu& gpu, RenderSceneId scene, const RenderView& view) noexcept
        : gpu_(gpu), sceneId_(scene), view_(view), decals_(*gpu.allocator_),
          worldToDecal_(*gpu.allocator_) {
    }

    // 쌓을 데칼과 그 차례를 정한다. 머티리얼이나 셰이더가 준비되지 않은 데칼은 뺀다. 오류: 할당
    // 실패.
    Result<void> Plan(const SceneGpuFrame& frame, const RayHitContext& context) noexcept;

    bool IsEmpty() const noexcept {
        return decals_.IsEmpty();
    }

    // 쌓을 데칼과 그 셰이더, 텍스처의 지문이다. 늦게 준비된 것이 들어오거나 텍스처의 mip
    // 수가 달라지면 바뀐다.
    uint64 Contents(const SceneGpuFrame& frame) const noexcept;

    // gathered의 데칼 기록을 채운다. request는 places와 paths를 채운 것이고 Plan한 데칼이 하나라도
    // 있어야 한다. 오류: 할당·파이프라인·그래프 실패.
    Result<void> AddPasses(const SceneGpuFrame& frame, const RayHitContext& context,
                           const RaySceneBinding& binding, const RayHitSurfaceRequest& request,
                           const RayHitGatherResult& gathered) noexcept;

private:
    struct Decal {
        RenderDecalId id;
        const MaterialGpu* material = nullptr;
        graphics::PipelineHandle pipeline;
        DecalConstants constants;
    };

    Result<void> PlanDecal(const SceneGpuFrame& frame, const ViewDecal& decal) noexcept;

    RendererGpu& gpu_;
    RenderSceneId sceneId_;
    const RenderView& view_;
    Array<Decal> decals_;
    Array<Mat4d> worldToDecal_;
};

} // namespace rocks::render
