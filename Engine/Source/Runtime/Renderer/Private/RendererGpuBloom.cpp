#include <Renderer/RendererGpu.h>

#include "RendererMaterialDraw.h"

#include <Core/Diagnostics/Log.h>
#include <Renderer/PostConvolutionBloom.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>

// 렌더러가 view마다 convolution bloom의 커널과 셰이더를 잇고, 준비한 커널을 프레임 사이에
// 남기는(Docs/Design/Renderer 51.8.11절 PP5c) 자리다.
namespace rocks::render {

Result<void> RendererGpu::PrepareBloom(graphics::Device& device, const RenderHandleTable& handles,
                                       RenderGraph& graph, Array<ImportedTexture>& imported,
                                       SceneBuffers& buffers, const RenderViewResult& view,
                                       PostConvolutionBloomInputs& inputs, BloomKernelKey& key,
                                       PostChainInputs& post) noexcept {
    const PostSettings& settings = view.view.post;
    if (!view.view.postProcessing || !ConvolutionBloomEnabled(settings)) {
        return Result<void>::Success();
    }

    if (!convolutionBloom_.IsOpen()) {
        if (!convolutionBloomMissingReported_) {
            convolutionBloomMissingReported_ = true;
            Log::Error(LogRenderer,
                       "Renderer has no convolution bloom shaders in the engine shader set (recook "
                       "the engine shaders); standard bloom is drawn");
        }

        return Result<void>::Success();
    }

    // bloom은 시간 upsampling 뒤에 돈다. 계획도 그때의 장면 색 크기로 세운다(UE는 TAA 뒤
    // SceneColor 사각형 — 사슬의 조건과 같다).
    const bool temporalOutput = TemporalOutputAtOutputSize(
        view.view.temporalAA, view.view.temporalUpsampling,
        buffers.temporalUpscalerViews.MethodOf(view.view.id) != TemporalUpscalerMethod::Builtin);
    const IntVec2 sourceSize = temporalOutput ? view.view.outputSize : view.view.renderSize;
    if (!PlanConvolutionBloom(sourceSize, settings, view.view.bloomSettings,
                              ConvolutionBloomMaxLength(device.Caps()), inputs.plan)) {
        return Result<void>::Success();
    }

    const RenderTextureRef source = settings.convolutionBloom.kernel;
    if (!source.IsNull()) {
        auto texture = ImportSettingTexture(device, handles, graph, imported, source);
        if (!texture) {
            return Result<void>::Failure(texture.Error());
        }

        SettingTexture found = texture.Value();
        if (found.reason == nullptr && (found.size.x <= 0 || found.size.y <= 0)) {
            found.reason = "has an unknown size on this device";
        }

        if (found.reason == nullptr) {
            inputs.kernel.texture = found.texture;
            inputs.kernel.size = found.size;
            inputs.kernel.mips = found.mips;
            bloomKernelReported_.Forget(source);
        } else if (bloomKernelReported_.Report(source)) {
            Log::Warning(LogRenderer,
                         "The convolution bloom kernel of view {Index} {Reason}; the built-in "
                         "kernel is used",
                         view.view.id.slot.index, found.reason);
        }
    }

    // 내장 커널은 null 텍스처로 구분한다.
    key.texture = inputs.kernel.Present() ? source : RenderTextureRef{};
    key.textureSize = inputs.kernel.size;
    key.textureMips = inputs.kernel.mips;
    key.plan = inputs.plan;
    for (BloomKernelEntry& entry : buffers.bloomKernels) {
        if (!(entry.key == key)) {
            continue;
        }

        if (!entry.textures.Present()) {
            const RenderHandle sources[BloomKernelTextureCount] = {
                entry.spectrum, entry.centerEnergy, entry.scatterEnergy};
            constexpr const char* Names[BloomKernelTextureCount] = {
                "BloomKernelSpectrum", "BloomKernelCenterEnergy", "BloomKernelScatterEnergy"};
            GraphTexture textures[BloomKernelTextureCount];
            for (uint32 index = 0; index < BloomKernelTextureCount; ++index) {
                auto kept = graph.ImportTexture(sources[index], Names[index]);
                if (!kept) {
                    return Result<void>::Failure(kept.Error());
                }

                textures[index] = kept.Value();
            }

            entry.textures.spectrum = textures[0];
            entry.textures.centerEnergy = textures[1];
            entry.textures.scatterEnergy = textures[2];
        }

        entry.used = true;
        inputs.prepared = entry.textures;
        break;
    }

    inputs.shaders = &convolutionBloom_;
    inputs.shaderSet = shaders_;
    post.convolutionBloom = &inputs;
    return Result<void>::Success();
}

Result<void> RendererGpu::KeepBloomKernel(RenderGraph& graph, SceneBuffers& buffers,
                                          Array<RenderHandle>& retired,
                                          const RenderViewResult& view,
                                          const PostConvolutionBloomInputs& inputs,
                                          const BloomKernelKey& key,
                                          const PostChainOutputs& outputs) noexcept {
    if (!outputs.bloomKernel.Present() || inputs.prepared.Present() ||
        !view.view.bloomSettings.cacheKernel) {
        return Result<void>::Success();
    }

    // 도중에 실패해도 export한 handle을 넘길 수 있게 자리를 먼저 확보한다.
    if (auto reserved = retired.TryReserve(retired.Size() + BloomKernelTextureCount); !reserved) {
        return reserved;
    }

    if (auto reserved = buffers.bloomKernels.TryReserve(buffers.bloomKernels.Size() + 1);
        !reserved) {
        return reserved;
    }

    const GraphTexture textures[BloomKernelTextureCount] = {outputs.bloomKernel.spectrum,
                                                            outputs.bloomKernel.centerEnergy,
                                                            outputs.bloomKernel.scatterEnergy};
    RenderHandle exported[BloomKernelTextureCount];
    for (uint32 index = 0; index < BloomKernelTextureCount; ++index) {
        auto handle = graph.ExportTexture(textures[index]);
        if (!handle) {
            for (uint32 done = 0; done < index; ++done) {
                (void)retired.TryPushBack(exported[done]);
            }

            return Result<void>::Failure(handle.Error());
        }

        exported[index] = handle.Value();
    }

    BloomKernelEntry entry;
    entry.key = key;
    entry.spectrum = exported[0];
    entry.centerEnergy = exported[1];
    entry.scatterEnergy = exported[2];
    entry.textures = outputs.bloomKernel;
    entry.used = true;
    // 위에서 자리를 확보했다.
    (void)buffers.bloomKernels.TryPushBack(entry);
    return Result<void>::Success();
}

void RendererGpu::BeginBloomKernelFrame(const RenderHandleTable& handles, SceneBuffers& buffers,
                                        Array<RenderHandle>& retired) noexcept {
    usize kept = 0;
    for (usize index = 0; index < buffers.bloomKernels.Size(); ++index) {
        BloomKernelEntry entry = buffers.bloomKernels[index];
        const RenderHandle sources[BloomKernelTextureCount] = {entry.spectrum, entry.centerEnergy,
                                                               entry.scatterEnergy};
        bool ready = entry.used;
        for (const RenderHandle handle : sources) {
            auto state = handles.State(handle);
            ready = ready && state && state.Value() == RenderResourceState::Ready;
        }

        if (!ready) {
            for (const RenderHandle handle : sources) {
                // 부르는 쪽이 자리를 확보했다.
                (void)retired.TryPushBack(handle);
            }

            continue;
        }

        entry.textures = BloomKernelTextures{};
        entry.used = false;
        buffers.bloomKernels[kept] = entry;
        ++kept;
    }

    // 줄이는 쪽이라 실패하지 않는다.
    (void)buffers.bloomKernels.TryResize(kept);
}

} // namespace rocks::render
