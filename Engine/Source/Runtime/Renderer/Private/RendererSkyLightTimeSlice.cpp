#include <Renderer/RendererGpu.h>

#include <RenderGraph/RenderGraph.h>
#include <Renderer/SkyLightGpu.h>
#include <Renderer/SkyLightTimeSlice.h>

// 실시간 sky light capture 시간 분할의 프레임별 pass다(Docs/Design/Renderer 43.5e절 BW4 — UE 5.8
// ReflectionEnvironmentRealTimeCapture.cpp:1352–1430). capture cube와 work cube를 장면 버퍼에 두고
// 이어 쓰며, 셰이딩은 ready cube(SceneBuffers::skyCube)와 irradiance를 읽는다.
namespace rocks::render {

Result<void> RendererGpu::AddSkyLightTimeSlicePasses(
    graphics::Device& device, RenderHandleTable& handles, RenderGraph& graph,
    PipelineCache& cache, SceneBuffers& buffers, const SkyLightTimeSliceWork& work,
    const SkyLightCaptureInputs& inputs, const SkyCaptureCloudShadowSource& cloudSource,
    const SharedConstantBindings& bindings, uint32 size, Array<RenderHandle>& retired,
    GraphTexture& cube, GraphTexture& irradiance) noexcept {
    // 한 바퀴가 끝났으면 work cube가 ready가 되고 옛 ready가 다음 바퀴의 work다(UE
    // ConvolvedSkyRenderTargetReadyIndex 교대).
    if (work.swapped) {
        const RenderHandle previousReady = buffers.skyCube;
        buffers.skyCube = buffers.skyWorkCube;
        buffers.skyWorkCube = previousReady;
    }

    const GraphImportOptions options = SkyLightCubeImportOptions(size);
    auto capture = graph.ImportTexture(buffers.skyCaptureCube, "SkyLightCaptureCube", options);
    if (!capture) {
        return Result<void>::Failure(capture.Error());
    }

    GraphTexture produced{};
    switch (work.task) {
    case SkyLightTimeSliceTask::Sky: {
        SkyLightCaptureInputs faces = inputs;
        faces.captureTarget = capture.Value();
        faces.firstFace = work.firstFace;
        faces.faceCount = work.faceCount;
        if (auto captured = AddSkyCapturePass(graph, cache, *shaders_, skyLight_, faces);
            !captured) {
            return Result<void>::Failure(captured.Error());
        }

        break;
    }
    case SkyLightTimeSliceTask::Cloud:
        // 하늘 상태가 찍은 면에 구름·아래 반구를 합성한다(44.5f절 VC6d1 — UE 상태 1).
        if (auto clouds = AddSkyCloudCapturePasses(device, handles, graph, cache, buffers,
                                                   cloudSource, inputs, capture.Value(),
                                                   work.firstFace, work.faceCount);
            !clouds) {
            return clouds;
        }

        break;
    case SkyLightTimeSliceTask::CaptureMips:
        if (auto downsampled = AddSkyCubeDownsamplePasses(graph, cache, *shaders_, skyLight_,
                                                          bindings, capture.Value(), size);
            !downsampled) {
            return downsampled;
        }

        break;
    case SkyLightTimeSliceTask::Filter: {
        // work cube는 첫 필터 상태가 만들어 export한다(바퀴마다 같은 cube를 이어 쓴다).
        const bool created = buffers.skyWorkCube.IsNull();
        auto target = created
                          ? graph.CreateTexture(SkyLightConvolvedCubeDesc(size), "SkyLightWorkCube")
                          : graph.ImportTexture(buffers.skyWorkCube, "SkyLightWorkCube", options);
        if (!target) {
            return Result<void>::Failure(target.Error());
        }

        if (auto filtered = AddSkyCubeFilterRange(
                graph, cache, *shaders_, skyLight_, bindings, capture.Value(), target.Value(), size,
                work.firstMip, work.mipCount, work.firstFace, work.faceCount);
            !filtered) {
            return filtered;
        }

        if (created) {
            auto exported = graph.ExportTexture(target.Value());
            if (!exported) {
                return Result<void>::Failure(exported.Error());
            }

            buffers.skyWorkCube = exported.Value();
        }

        break;
    }
    case SkyLightTimeSliceTask::Irradiance: {
        // work cube의 irradiance는 셰이딩이 바로 쓴다(UE와 같다 — specular는 다음 프레임에 바뀐다).
        auto source = graph.ImportTexture(buffers.skyWorkCube, "SkyLightWorkCube", options);
        if (!source) {
            return Result<void>::Failure(source.Error());
        }

        auto made = AddSkyIrradiancePass(graph, cache, *shaders_, skyLight_, bindings,
                                         source.Value(), size);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        auto exported = graph.ExportTexture(made.Value());
        if (!exported) {
            return Result<void>::Failure(exported.Error());
        }

        if (!buffers.skyIrradiance.IsNull()) {
            if (auto pushed = retired.TryPushBack(buffers.skyIrradiance); !pushed) {
                return pushed;
            }
        }

        buffers.skyIrradiance = exported.Value();
        produced = made.Value();
        break;
    }
    case SkyLightTimeSliceTask::Full:
    case SkyLightTimeSliceTask::Idle:
        break;
    }

    auto ready = graph.ImportTexture(buffers.skyCube, "SkyLightCube", options);
    if (!ready) {
        return Result<void>::Failure(ready.Error());
    }

    cube = ready.Value();
    if (!produced.IsNull()) {
        irradiance = produced;
        return Result<void>::Success();
    }

    auto imported = graph.ImportTexture(buffers.skyIrradiance, "SkyLightIrradiance");
    if (!imported) {
        return Result<void>::Failure(imported.Error());
    }

    irradiance = imported.Value();
    return Result<void>::Success();
}

} // namespace rocks::render
