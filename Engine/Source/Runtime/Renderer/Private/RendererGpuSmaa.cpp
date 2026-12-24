#include <Renderer/PostSmaaGpu.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererGpu.h>

// 렌더러가 SMAA 넓이 테이블을 프레임 사이에 남기는(Docs/Design/Renderer 53.8절 FU8) 자리다.
namespace rocks::render {

Result<void> RendererGpu::PrepareSmaa(RenderGraph& graph, SceneBuffers& buffers,
                                      const RenderViewResult& view,
                                      PostChainInputs& post) noexcept {
    if (!view.view.postProcessing || view.view.post.antiAliasing != AntiAliasingMethod::Smaa) {
        return Result<void>::Success();
    }

    if (buffers.smaaAreaTexture.IsNull()) {
        const bool kept = !buffers.smaaArea.IsNull();
        auto texture =
            kept ? graph.ImportTexture(buffers.smaaArea, "SmaaArea") : AddSmaaAreaTexture(graph);
        if (!texture) {
            return Result<void>::Failure(texture.Error());
        }

        if (!kept) {
            auto exported = graph.ExportTexture(texture.Value());
            if (!exported) {
                return Result<void>::Failure(exported.Error());
            }

            buffers.smaaArea = exported.Value();
        }

        buffers.smaaAreaTexture = texture.Value();
    }

    post.smaaArea = buffers.smaaAreaTexture;
    return Result<void>::Success();
}

void RendererGpu::BeginSmaaFrame(const RenderHandleTable& handles, SceneBuffers& buffers,
                                 Array<RenderHandle>& retired) noexcept {
    buffers.smaaAreaTexture = GraphTexture{};
    if (buffers.smaaArea.IsNull()) {
        return;
    }

    auto state = handles.State(buffers.smaaArea);
    if (state && state.Value() == RenderResourceState::Ready) {
        return;
    }

    // 부르는 쪽이 자리를 확보했다.
    (void)retired.TryPushBack(buffers.smaaArea);
    buffers.smaaArea = RenderHandle{};
}

} // namespace rocks::render
