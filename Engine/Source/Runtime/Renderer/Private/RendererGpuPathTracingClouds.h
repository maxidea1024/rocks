#pragma once

#include <Renderer/PathTracingGpu.h>
#include <Renderer/RendererGpu.h>

namespace rocks::render {

// 경로가 지나는 볼륨 구름의 머티리얼을 부른다(Docs/Design/RayScene 13.9절). 한 view의 경로 추적
// pass를 넣는 동안만 쓴다.
//
// 사용 예:
//   PathTracingClouds clouds(*this, view, context);
//   auto ready = clouds.Prepare(frame);
//   if (ready && ready.Value()) {
//       inputs.clouds = &clouds;       // PathTracingCloudSource
//   }
class RendererGpu::PathTracingClouds final : public PathTracingCloudSource {
public:
    PathTracingClouds(RendererGpu& gpu, const RenderViewResult& view,
                      const RayHitContext& context) noexcept
        : gpu_(gpu), view_(view), context_(context) {
    }

    // 구름 머티리얼과 셰이더, 파이프라인, 상수를 준비한다. 구름이 없거나 아직 쓸 수 없으면
    // 거짓이다. 머티리얼에 셰이더가 없으면 한 번 알린다. 오류: 상수 블록을 만들거나 올리지 못했다.
    Result<bool> Prepare(const SceneGpuFrame& frame) noexcept;

    // 준비한 머티리얼과 셰이더, 텍스처의 지문이다. 늦게 준비된 것이 들어오면 바뀐다.
    uint64 Contents(const SceneGpuFrame& frame) const noexcept;

    Result<void> AddPass(const SceneGpuFrame& frame,
                         const PathTracingCloudRequest& request) noexcept override;

private:
    RendererGpu& gpu_;
    const RenderViewResult& view_;
    const RayHitContext& context_;
    const MaterialGpu* material_ = nullptr;
    graphics::PipelineHandle pipelines_[PathTracingCloudPassCount];
};

} // namespace rocks::render
