#include <Renderer/RuntimeVirtualTextureGpu.h>

#include <Graphics/Device.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/RenderScene.h>
#include <Renderer/SceneGpuFrame.h>

// 렌더러가 쓰는 런타임 가상 텍스처의 한 프레임이다(Docs/Design/VirtualTexture 6.7절).
namespace rocks::render {

RuntimeVirtualTextureGpu::RuntimeVirtualTextureGpu(Allocator& allocator) noexcept
    : textures_(allocator), pages_(allocator), runtimeTextures_(allocator, *this),
      paints_(allocator) {
}

Result<void> RuntimeVirtualTextureGpu::Open(ShaderSet& shaders) noexcept {
    isOpen_ = false;
    pages_.Close();
    if (auto opened = textures_.Open(shaders); !opened) {
        return opened;
    }

    pages_.SetShaders(shaders);
    isOpen_ = true;
    return Result<void>::Success();
}

bool RuntimeVirtualTextureGpu::IsSupported(const graphics::Device& device) const noexcept {
    const graphics::DeviceFeatures& features = device.Caps().features;
    return isOpen_ && features.pixelStores && features.independentBlend && features.computeShaders;
}

void RuntimeVirtualTextureGpu::BeginFrame(const SceneGpuFrame& frame) noexcept {
    if (isPending_ && frame_ == frame.number) {
        return;
    }

    // 앞 프레임의 결과를 받지 못했으면 textures_가 실패로 본다.
    frame_ = frame.number;
    isPending_ = true;
    hasFailed_ = false;
    textures_.SetSettings(settings_.textures);
    textures_.BeginFrame(frame);
}

Result<void> RuntimeVirtualTextureGpu::Update(const SceneGpuFrame& frame, RenderScene& scene,
                                              bool canDraw) noexcept {
    paints_.Clear();
    BeginFrame(frame);
    RuntimeVirtualTextureSettings settings = settings_;
    settings.enabled = settings.enabled && IsSupported(frame.device);
    const RenderSceneId id = scene.Id();
    RenderVirtualTextureVolumeTable& volumes = scene.VirtualTextureVolumes();
    runtimeTextures_.TakePreloads(id, scene.PendingVirtualTexturePreloads());
    runtimeTextures_.Update(frame, id, volumes, settings, textures_);
    for (const VirtualTextureVolumeChoice& choice : volumes.Choices()) {
        volumes.SetUnavailable(choice.texture,
                               settings.enabled && !runtimeTextures_.Exists(id, choice.texture));
    }

    VirtualTextureDamage& damage = scene.PendingVirtualTextureDamage();
    runtimeTextures_.Invalidate(id, damage, textures_, frame.number);
    damage.Clear();
    if (!settings.enabled || !canDraw) {
        return Result<void>::Success();
    }

    textures_.Update(id, frame.number);
    return textures_.AddPasses(frame, id);
}

Result<void>
RuntimeVirtualTextureGpu::AddStorePasses(const SceneGpuFrame& frame,
                                         const RuntimeVirtualTexturePaint& paint,
                                         const RuntimeVirtualTexturePageTextures& textures,
                                         Span<const VirtualTexturePageTarget> pages) noexcept {
    const RuntimeVirtualTextureShape& shape = paint.surface->shape;
    const VirtualTextureProduceContext context{
        frame.graph,       frame.device,
        shape.layout.pool, Span<const GraphTexture>(paint.layers, shape.layout.pool.layerCount),
        paint.poolColumns, frame.number};
    return pages_.AddStorePasses(frame.cache, shape, context, textures, pages);
}

void RuntimeVirtualTextureGpu::Complete(bool executed) noexcept {
    if (!isPending_) {
        return;
    }

    isPending_ = false;
    paints_.Clear();
    textures_.Complete(executed && !hasFailed_);
}

void RuntimeVirtualTextureGpu::RemoveScene(graphics::Device& device, const RenderSceneId& scene,
                                           Array<RenderHandle>& retired) noexcept {
    // 앞 프레임을 끝내지 않은 호스트에서도 없앨 수 있게 그 프레임을 실패로 닫는다.
    Complete(false);
    runtimeTextures_.RemoveScene(scene);
    textures_.RemoveScene(device, scene, retired);
}

void RuntimeVirtualTextureGpu::Release(graphics::Device& device,
                                       Array<RenderHandle>& retired) noexcept {
    Complete(false);
    runtimeTextures_.Clear();
    textures_.Release(device, retired);
    pages_.Close();
    isOpen_ = false;
}

Result<void> RuntimeVirtualTextureGpu::Open(const RuntimeVirtualTextureShape& shape) noexcept {
    return pages_.Open(shape);
}

bool RuntimeVirtualTextureGpu::Prepare(const RuntimeVirtualTextureSurface& surface,
                                       const VirtualTexturePage&) noexcept {
    // 엔진 셰이더를 바꾼 뒤에는 만들어 둔 가상 텍스처의 셰이더도 다시 연다.
    return pages_.Open(surface.shape).IsOk();
}

Result<void> RuntimeVirtualTextureGpu::Paint(const RuntimeVirtualTextureSurface& surface,
                                             const VirtualTextureProduceContext& context,
                                             Span<const VirtualTexturePageTarget> pages) noexcept {
    auto copied = context.graph.Arena().TryNewArray<VirtualTexturePageTarget>(pages.Size());
    if (!copied) {
        return Result<void>::Failure(copied.Error());
    }

    for (usize index = 0; index < pages.Size(); ++index) {
        copied.Value()[index] = pages[index];
    }

    RuntimeVirtualTexturePaint paint;
    paint.surface = &surface;
    paint.pages = Span<const VirtualTexturePageTarget>(copied.Value().Data(), pages.Size());
    for (usize layer = 0; layer < context.layers.Size(); ++layer) {
        paint.layers[layer] = context.layers[layer];
    }

    paint.poolColumns = context.poolColumns;
    return paints_.TryPushBack(paint);
}

} // namespace rocks::render
