#include "TexturePreviewLaneRenderer.h"

#include "TexturePreviewShading.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Graphics/ShaderBindings.h>
#include <RenderBase/EngineShaderHost.h>
#include <RenderBase/FullscreenPass.h>
#include <RenderBase/PipelineCreationFrame.h>
#include <RenderBase/PipelineStatePresets.h>
#include <RenderGraph/RenderGraph.h>

// 렌더 lane 텍스처 미리보기다(Docs/Design/TextureEditor.ko.md 7.2절).
namespace rocks::editor {

namespace {

TraceScopeName TexturePreviewBackgroundName("Editor.TexturePreviewBackground");
TraceScopeName TexturePreviewName("Editor.TexturePreview");

// 렌더 타깃 그리기 view 형식이다(ShellSceneRendering::CreateRenderTarget — 표시 색은 sRGB view가
// 부호화한다).
constexpr graphics::PixelFormat TexturePreviewTargetFormat = graphics::PixelFormat::RGBA8UnormSrgb;

template <class T>
Span<const uint8> ConstantBytes(const T& constants) noexcept {
    return Span<const uint8>(reinterpret_cast<const uint8*>(&constants), sizeof(T));
}

// 셰이더에 묶을 handle이다. cube의 면을 층으로 읽는 엔트리면 view를 만들어 views에 넣는다(그린 뒤
// 놓는다).
Result<graphics::TextureHandle> SourceViewOf(graphics::Device& device,
                                             const TexturePreviewKind& kind,
                                             graphics::TextureHandle texture,
                                             Array<graphics::TextureHandle>& views) noexcept {
    if (!ReadsCubeAsArray(kind)) {
        return Result<graphics::TextureHandle>::Success(texture);
    }

    if (auto reserved = views.TryEnsureCapacity(views.Size() + 1); !reserved) {
        return Result<graphics::TextureHandle>::Failure(reserved.Error());
    }

    graphics::TextureViewDesc faces;
    faces.dimension = graphics::TextureViewDimension::Texture2DArray;
    auto view = device.CreateTextureView(texture, faces);
    if (view) {
        (void)views.TryPushBack(view.Value());
    }

    return view;
}

} // namespace

Result<void> TexturePreviewLaneRenderer::Open(render::RenderLaneContext& context,
                                              render::EngineRenderResources& resources) noexcept {
    render::ShaderSet* shaders = resources.Shaders();
    if (shaders == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto opened = Open(context, *shaders);
    if (opened) {
        resources_ = &resources;
    }

    return opened;
}

Result<void> TexturePreviewLaneRenderer::Open(render::RenderLaneContext& context,
                                              render::ShaderSet& shaders) noexcept {
    if (IsOpen()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    graphics::Device& device = context.Device();
    auto cache = UniquePtr<render::PipelineCache>::TryMake(allocator_, allocator_, device);
    auto pool = UniquePtr<render::GraphResourcePool>::TryMake(allocator_, allocator_, device);
    if (!cache || !pool) {
        return Result<void>::Failure(!cache ? cache.Error() : pool.Error());
    }

    cache_ = Move(cache.Value());
    pool_ = Move(pool.Value());
    auto adopted = AdoptShaders(shaders);
    if (!adopted) {
        Close();
    }

    return adopted;
}

void TexturePreviewLaneRenderer::Close() noexcept {
    if (cache_) {
        cache_->Clear();
        cache_.Reset();
    }

    if (pool_) {
        pool_->Clear();
        pool_.Reset();
    }

    if (shaders_ != nullptr) {
        shaders_->ReleaseLease();
        shaders_ = nullptr;
    }

    requests_ = {};
    resources_ = nullptr;
    rejectedEpoch_ = 0;
}

Result<void> TexturePreviewLaneRenderer::AdoptShaders(render::ShaderSet& shaders) noexcept {
    if (!IsOpen() || !shaders.TryAcquireLease()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    Requests requests;
    if (auto prepared = PrepareRequests(shaders, requests); !prepared) {
        shaders.ReleaseLease();
        return prepared;
    }

    // 이 캐시에는 앞 집합의 파이프라인뿐이다.
    cache_->Clear();
    if (shaders_ != nullptr) {
        shaders_->ReleaseLease();
    }

    requests_ = requests;
    shaders_ = &shaders;
    return Result<void>::Success();
}

void TexturePreviewLaneRenderer::FollowShaders() noexcept {
    render::ShaderSet* current = resources_ != nullptr ? resources_->Shaders() : nullptr;
    // 쥔 집합은 lease로 살아 있으므로 같은 주소에 다른 집합이 올 수 없다.
    if (current == nullptr || current == shaders_ || current->Epoch() == rejectedEpoch_) {
        return;
    }

    if (auto adopted = AdoptShaders(*current); !adopted) {
        rejectedEpoch_ = current->Epoch();
        Log::Error(LogEditorFramework,
                   "The texture preview could not use the reloaded shaders ({Error}); the "
                   "previous shaders stay in use",
                   ErrorCodeName(adopted.Error()));
    }
}

Result<void> TexturePreviewLaneRenderer::PrepareRequests(render::ShaderSet& shaders,
                                                         Requests& out) noexcept {
    auto backgroundEntry = shaders.FindEntry(render::TexturePreviewBackgroundPixelType.hash);
    if (!backgroundEntry) {
        return Result<void>::Failure(backgroundEntry.Error());
    }

    auto background = render::FullscreenPipelineRequest(shaders, backgroundEntry.Value(),
                                                        TexturePreviewTargetFormat);
    if (!background) {
        return Result<void>::Failure(background.Error());
    }

    out.background = background.Value();
    out.background.state.drawConstantBytes = sizeof(render::TexturePreviewBackgroundConstants);
    for (uint32 index = 0; index < TexturePreviewKindCount; ++index) {
        const TexturePreviewKind& kind = TexturePreviewKindAt(index);
        auto entry = shaders.FindEntry(kind.type.hash);
        if (!entry) {
            return Result<void>::Failure(entry.Error());
        }

        auto request =
            render::FullscreenPipelineRequest(shaders, entry.Value(), TexturePreviewTargetFormat);
        if (!request) {
            return Result<void>::Failure(request.Error());
        }

        const shader::ShaderBindingLayout* layout = shaders.BindingLayout(entry.Value());
        if (layout == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        auto slot = graphics::FindTextureSlot(*layout, kind.texture);
        if (!slot) {
            return Result<void>::Failure(slot.Error());
        }

        out.kinds[index] = request.Value();
        out.kinds[index].state.drawConstantBytes = sizeof(render::TextureInspectorConstants);
        // 셰이더 출력은 직선 알파다.
        out.kinds[index].state.blend[0] = render::AlphaBlend();
        out.textureSlots[index] = slot.Value();
    }

    return Result<void>::Success();
}

void TexturePreviewLaneRenderer::Render(render::RenderFrameContext& context,
                                        const TexturePreviewPacket& packet) noexcept {
    render::PipelineCreationFrame pipelineFrame(
        resources_ != nullptr ? &resources_->PipelineLog() : nullptr, context.FrameNumber());
    if (!IsOpen()) {
        Log::Error(LogEditorFramework, "A texture preview frame arrived before its renderer was "
                                       "opened; it is not drawn");
        return;
    }

    FollowShaders();
    Array<graphics::TextureHandle> views(allocator_);
    render::RenderGraph graph(render::MakeRenderGraphDesc(context, *pool_));
    for (const TexturePreviewDraw& draw : packet.draws) {
        if (draw.kind >= TexturePreviewKindCount) {
            Log::Error(
                LogEditorFramework,
                "A texture preview draw has no display shader (kind {Kind}); its view is not "
                "redrawn",
                draw.kind);
            continue;
        }

        auto texture = context.Handles().Texture(draw.texture);
        if (!texture) {
            Log::Warning(LogEditorFramework,
                         "A previewed texture is not on the device ({Error}); its view is not "
                         "redrawn",
                         ErrorCodeName(texture.Error()));
            continue;
        }

        auto source =
            SourceViewOf(context.Device(), TexturePreviewKindAt(draw.kind), texture.Value(), views);
        if (!source) {
            Log::Error(LogEditorFramework,
                       "A previewed cube texture could not be read as an array ({Error}); its view "
                       "is not redrawn",
                       ErrorCodeName(source.Error()));
            continue;
        }

        // UI가 이어 읽으므로 그래프 끝에 셰이더 읽기로 둔다.
        render::GraphImportOptions options;
        options.finalAccess = graphics::ResourceAccess::SrvGraphics;
        auto target = graph.ImportTexture(draw.target, "TexturePreviewTarget", options);
        if (!target) {
            Log::Error(LogEditorFramework,
                       "A texture preview render target could not be imported ({Error})",
                       ErrorCodeName(target.Error()));
            continue;
        }

        const TexturePreviewDraw* current = &draw;
        render::GraphPassAccesses background(graph);
        background.RenderTarget(target.Value(), render::GraphLoadAction::Clear, {});
        (void)graph.AddFullscreenPass(
            TexturePreviewBackgroundName, render::GraphPassFlags::None, background, *cache_,
            requests_.background, [current](render::GraphPassContext& pass) noexcept {
                (void)pass.Commands().SetDrawConstants(ConstantBytes(current->background));
            });

        render::GraphPassAccesses accesses(graph);
        accesses.RenderTarget(target.Value(), render::GraphLoadAction::Load, {});
        const uint32 slot = requests_.textureSlots[draw.kind];
        // 기록 함수 실패는 그래프가 오류로 모아 Execute가 돌려준다.
        (void)graph.AddFullscreenPass(
            TexturePreviewName, render::GraphPassFlags::None, accesses, *cache_,
            requests_.kinds[draw.kind],
            [current, slot, handle = source.Value()](render::GraphPassContext& pass) noexcept {
                pass.Commands().SetTexture(graphics::ShaderStage::Pixel, slot, handle);
                (void)pass.Commands().SetDrawConstants(ConstantBytes(current->constants));
            });
    }

    if (auto executed = graph.Execute(); !executed) {
        Log::Error(LogEditorFramework, "The texture preview graph failed: {Error} ({Detail})",
                   ErrorCodeName(executed.Error()), graph.LastError());
        context.ReportFailure(executed.Error());
    }

    // 장치는 방금 낸 명령이 끝난 뒤에 view를 없앤다.
    for (const graphics::TextureHandle view : views) {
        context.Device().Retire(view);
    }
}

} // namespace rocks::editor
