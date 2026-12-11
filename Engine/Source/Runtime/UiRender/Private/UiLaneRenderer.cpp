#include <UiRender/UiLaneRenderer.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Graphics/ConstantBuffer.h>
#include <RenderBase/EngineShaderHost.h>
#include <RenderBase/FullscreenPass.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <TraceCapture/TraceCpuScope.h>
#include <UiRender/BackdropBlurPlan.h>
#include <UiRender/DrawBatchRenderer.h>
#include <UiRender/GlassShading.h>
#include <UiRender/UiScenePassContext.h>
#include <UiRender/UiRoundedBoxConstants.h>
#include <UiRender/UiShaderTypes.h>

#include "UiMaterialGpu.h"

namespace rocks::ui {

namespace {

constexpr LogCategory LogUiLane{"UiRender"};

// 배경 흐림 캡처 텍스처 cache 크기다(대상 크기마다 하나 — 창·보관 표면 크기 수만큼 생긴다).
constexpr usize MaxBackdropTextures = 8;

TraceScopeName UiSurfacePassName("UiSurface");
TraceScopeName UiTargetPassName("UiTarget");
TraceScopeName UiSceneClearName("UiSceneClear");
TraceScopeName UiScenePassName("UiSceneBatch");
TraceScopeName UiBlurPassName("UiBlur");

bool IsBackdropOperation(PaintOperation operation) noexcept {
    return operation == PaintOperation::BlurBackdrop || operation == PaintOperation::BlurToBuffer;
}

// 구간 경계가 되는 명령이다(흐림·유리 — 18.9절 1·43.5절 3).
bool IsSplitOperation(PaintOperation operation) noexcept {
    return IsBackdropOperation(operation) || operation == PaintOperation::Glass;
}

graphics::ClearColor ToClear(LinearColor color) noexcept {
    return {color.r, color.g, color.b, color.a};
}

// 정점 레이아웃에는 float가 들어가므로 GPU에는 원래 비트 표현을 그대로 전달한다.
Span<const uint8> VertexBytes(Span<const DrawVertex> vertices) noexcept {
    static_assert(IsTriviallyCopyableV<DrawVertex>);
    return {reinterpret_cast<const uint8*>(vertices.Data()), vertices.ByteCount()};
}

struct ScreenTransform {
    float scaleX;
    float scaleY;
    float offsetX;
    float offsetY;
};

// UiBackdropBlur.rsf UiBlurConstants다(18.9절 4).
struct BlurConstants {
    ScreenTransform screen;
    Vec4 radii;
    // xy = 결과가 덮는 화면 사각형 최소, zw = 1 / 그 크기다.
    Vec4 resultRect;
    // 결과 UV의 bilinear 경계다.
    Vec4 resultBounds;
};

// 표면 렌더 타깃의 장치 형식이다(UiRenderer::CreateRenderTarget의 Rgba8Srgb — LaneUiRenderer
// ToPixelFormat).
constexpr graphics::PixelFormat SurfaceTargetFormat = graphics::PixelFormat::RGBA8UnormSrgb;

// UiBackdropBlurChain.rsf UiBlurPassConstants다(18.9절 3).
struct BlurPassConstants {
    Vec4 map;
    Vec4 params;
    Vec4 params2;
    Vec4 uvBounds;
};

// 흐림 영역이다(대상 픽셀, [left, right) x [top, bottom)).
struct BlurRegion {
    uint32 left = 0;
    uint32 top = 0;
    uint32 right = 0;
    uint32 bottom = 0;
};

// 흐림·유리 명령 하나의 나누기 지점이다(18.9절 1·43.5절 3). result는 사슬 마지막 pass의 출력이고,
// chain이 아니면(흐림 0인 유리) 사슬 없이 원본 배경을 결과 자리에 묶는다.
struct BlurSplit {
    usize command = 0;
    bool chain = true;
    BlurRegion region{};
    BackdropBlurPlan plan{};
    render::GraphTexture result{};
    Vec4 resultRect{};
    Vec4 resultBounds{};
    float downsample = 1.0f;
};

// 구간 pass가 합성하는 흐림·유리다(구간 첫 명령 — valid가 아니면 합성 없음). chain이 아니면 결과는
// 원본 배경이다.
struct BlurComposite {
    bool valid = false;
    bool chain = true;
    render::GraphTexture result{};
    Vec4 resultRect{};
    Vec4 resultBounds{};
    float downsample = 1.0f;
};

// 사슬 pass 파이프라인과 입력 slot이다.
struct BlurChainPipelines {
    graphics::PipelineHandle resample{};
    graphics::PipelineHandle upsample{};
    uint32 sourceSlot = graphics::MaxResourceSlots;
};

// 1x1 R16Float 유리 거리장 더미의 byte 수다(half 하나).
constexpr usize GlassFieldDummyBytes = 2;

// 흐림 배경·사슬 텍스처의 샘플러다(UE SF_Bilinear clamp — 18.9절 3).
graphics::SamplerDesc BlurSampler() noexcept {
    graphics::SamplerDesc sampler;
    sampler.filter = graphics::Filter::Bilinear;
    sampler.addressU = graphics::AddressMode::Clamp;
    sampler.addressV = graphics::AddressMode::Clamp;
    return sampler;
}

// 명령 clip을 대상과 교차한 scissor 사각형이다(비면 false — 기록 함수와 같은 반올림).
bool ClipRect(const DrawCommand& command, Vec2 size, float& left, float& top, float& right,
              float& bottom) noexcept {
    left = 0;
    top = 0;
    right = size.x;
    bottom = size.y;
    if (command.hasClip) {
        left = math::Clamp(math::Floor(command.clip.min.x), 0.0f, size.x);
        top = math::Clamp(math::Floor(command.clip.min.y), 0.0f, size.y);
        right = math::Clamp(math::Ceil(command.clip.max.x), 0.0f, size.x);
        bottom = math::Clamp(math::Ceil(command.clip.max.y), 0.0f, size.y);
    }

    return right > left && bottom > top;
}

// 흐림 명령 사각형(정점, 변환 포함)의 축 정렬 경계를 대상과 교차한 바깥 정수 영역이다(18.9절 2 —
// UE GetRenderBoundingRect). clip은 넣지 않는다. 비거나 index가 범위 밖이면 false다.
bool FindBlurRegion(const UiFrameBatch& batch, const DrawCommand& command, Vec2 size,
                    BlurRegion& region) noexcept {
    if (command.indexCount == 0 ||
        static_cast<usize>(command.firstIndex) + command.indexCount > batch.indices.Size()) {
        return false;
    }

    Vec2 lower{size.x, size.y};
    Vec2 upper{0.0f, 0.0f};
    for (uint32 index = command.firstIndex; index < command.firstIndex + command.indexCount;
         ++index) {
        const uint32 vertex = batch.indices[index];
        if (vertex >= batch.vertices.Size()) {
            return false;
        }

        const Vec2 position = batch.vertices[vertex].position;
        lower = {math::Min(lower.x, position.x), math::Min(lower.y, position.y)};
        upper = {math::Max(upper.x, position.x), math::Max(upper.y, position.y)};
    }

    const float left = math::Clamp(math::Floor(lower.x), 0.0f, size.x);
    const float top = math::Clamp(math::Floor(lower.y), 0.0f, size.y);
    const float right = math::Clamp(math::Ceil(upper.x), 0.0f, size.x);
    const float bottom = math::Clamp(math::Ceil(upper.y), 0.0f, size.y);
    if (right <= left || bottom <= top) {
        return false;
    }

    region = {static_cast<uint32>(left), static_cast<uint32>(top), static_cast<uint32>(right),
              static_cast<uint32>(bottom)};
    return true;
}

// 사슬 첫 pass가 읽는 원본이다. 그래프 텍스처(같은 그래프의 앞 pass가 그린 보관 표면 — 45.6절
// 5항)면 읽기를 선언해 그래프가 전이를 넣고, 아니면 그래프 밖 handle(앞 구간 pass가 복사한 lane
// 배경 — 18.9절 3)을 그대로 묶는다.
struct BlurChainSource {
    render::GraphTexture graph{};
    graphics::TextureHandle external{};
};

// 흐림 영역 하나의 Dual Kawase 사슬 pass를 넣고 마지막 출력 텍스처를 돌려준다(18.9절 3). 첫 pass는
// source의 영역을 읽고, 나머지는 앞 pass의 그래프 임시 텍스처를 읽는다. 출력 픽셀 p는 입력
// origin + (p + 0.5) × inputScale에 대응한다. width·height는 원본 크기, format은 임시 텍스처
// 형식이다.
Result<render::GraphTexture> AddBlurChain(render::RenderGraph& graph,
                                          const BlurChainPipelines& pipelines,
                                          const BackdropBlurPlan& plan, const BlurRegion& region,
                                          BlurChainSource source, uint32 width, uint32 height,
                                          graphics::PixelFormat format) noexcept {
    render::GraphTexture previous{};
    uint32 inputWidth = width;
    uint32 inputHeight = height;
    for (uint32 index = 0; index < plan.passCount; ++index) {
        const BackdropBlurPass& step = plan.passes[index];
        graphics::TextureDesc desc;
        desc.width = step.width;
        desc.height = step.height;
        desc.format = format;
        desc.usage = graphics::TextureUsage::RenderTarget;
        desc.sampler = BlurSampler();
        auto output = graph.CreateTexture(desc, "UiBlur");
        if (!output) {
            return Result<render::GraphTexture>::Failure(output.Error());
        }

        const bool first = index == 0;
        const Vec2 inverse{1.0f / static_cast<float>(inputWidth),
                           1.0f / static_cast<float>(inputHeight)};
        const Vec2 origin =
            first ? Vec2{static_cast<float>(region.left), static_cast<float>(region.top)} : Vec2{};
        const Vec2 end =
            first ? Vec2{static_cast<float>(region.right), static_cast<float>(region.bottom)}
                  : Vec2{static_cast<float>(inputWidth), static_cast<float>(inputHeight)};
        BlurPassConstants constants{};
        constants.map = {step.inputScale * inverse.x, step.inputScale * inverse.y,
                         origin.x * inverse.x, origin.y * inverse.y};
        // 가장자리 texel 가운데까지만 읽는다(UE UVViewportBilinearMin·Max).
        constants.uvBounds = {(origin.x + 0.5f) * inverse.x, (origin.y + 0.5f) * inverse.y,
                              (end.x - 0.5f) * inverse.x, (end.y - 0.5f) * inverse.y};
        if (step.kind == BackdropBlurPassKind::Resample) {
            constants.params = {step.sampleOffset * inverse.x, step.sampleOffset * inverse.y, 0, 0};
        } else {
            const KawaseUpsampleParameters& up = plan.configuration.upsample;
            constants.params = {inverse.x, inverse.y, up.nearWeight, up.farWeight};
            constants.params2 = {up.sideOffsets.x, up.sideOffsets.y, up.nearOffset, up.farOffset};
        }

        render::GraphPassAccesses accesses(graph);
        accesses.RenderTarget(output.Value(), render::GraphLoadAction::DontCare);
        if (!first) {
            accesses.Texture(previous, graphics::ResourceAccess::SrvGraphics);
        } else if (!source.graph.IsNull()) {
            accesses.Texture(source.graph, graphics::ResourceAccess::SrvGraphics);
        }

        const graphics::PipelineHandle pipeline =
            step.kind == BackdropBlurPassKind::Resample ? pipelines.resample : pipelines.upsample;
        const render::GraphTexture input = first ? source.graph : previous;
        auto added = graph.AddPass(
            UiBlurPassName, render::GraphPassKind::Raster, render::GraphPassFlags::None, accesses,
            [constants, pipeline, slot = pipelines.sourceSlot, input, external = source.external,
             outputWidth = step.width,
             outputHeight = step.height](render::GraphPassContext& pass) noexcept {
                graphics::CommandContext& commands = pass.Commands();
                commands.SetViewport({0, 0, static_cast<float>(outputWidth),
                                      static_cast<float>(outputHeight), 0, 1});
                commands.SetScissor({0, 0, outputWidth, outputHeight});
                commands.SetPipeline(pipeline);
                (void)commands.SetDrawConstants(graphics::DrawConstantBytes(constants));
                commands.SetTexture(graphics::ShaderStage::Pixel, slot,
                                    input.IsNull() ? external : pass.Texture(input));
                render::DrawFullscreenTriangle(commands);
            });
        if (!added) {
            return Result<render::GraphTexture>::Failure(added.Error());
        }

        previous = output.Value();
        inputWidth = step.width;
        inputHeight = step.height;
    }

    return Result<render::GraphTexture>::Success(previous);
}

// 사슬 결과(명시 다운샘플 × 결과 크기가 원본을 덮는다)를 원본 크기 target에 한 표본으로 옮긴다
// (45.6절 5항 — 흐린 마스크 표면). 출력 픽셀 p는 결과 uv (p + 0.5) / (downsample × 결과 크기)다.
Result<void> AddBlurWriteback(render::RenderGraph& graph, const BlurChainPipelines& pipelines,
                              const BackdropBlurPlan& plan, render::GraphTexture result,
                              render::GraphTexture target, uint32 width, uint32 height) noexcept {
    const float scale = static_cast<float>(plan.strength.downsample);
    const float resultWidth = static_cast<float>(plan.resultWidth);
    const float resultHeight = static_cast<float>(plan.resultHeight);
    BlurPassConstants constants{};
    constants.map = {1.0f / (scale * resultWidth), 1.0f / (scale * resultHeight), 0, 0};
    constants.uvBounds = {0.5f / resultWidth, 0.5f / resultHeight, 1.0f - 0.5f / resultWidth,
                          1.0f - 0.5f / resultHeight};
    render::GraphPassAccesses accesses(graph);
    accesses.RenderTarget(target, render::GraphLoadAction::DontCare);
    accesses.Texture(result, graphics::ResourceAccess::SrvGraphics);
    auto added = graph.AddPass(
        UiBlurPassName, render::GraphPassKind::Raster, render::GraphPassFlags::None, accesses,
        [constants, pipeline = pipelines.resample, slot = pipelines.sourceSlot, result, width,
         height](render::GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            commands.SetViewport(
                {0, 0, static_cast<float>(width), static_cast<float>(height), 0, 1});
            commands.SetScissor({0, 0, width, height});
            commands.SetPipeline(pipeline);
            (void)commands.SetDrawConstants(graphics::DrawConstantBytes(constants));
            commands.SetTexture(graphics::ShaderStage::Pixel, slot, pass.Texture(result));
            render::DrawFullscreenTriangle(commands);
        });
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    return Result<void>::Success();
}

// UiLines.rsf UiLineConstants다(params.x = InsideFilterU).
struct LineConstants {
    ScreenTransform screen;
    Vec4 params;
};

} // namespace

struct UiLaneRenderer::Pipelines {
    graphics::PipelineHandle solid{};
    graphics::PipelineHandle image{};
    graphics::PipelineHandle mask{};
    graphics::PipelineHandle retained{};
    graphics::PipelineHandle alphaMask{};
    graphics::PipelineHandle rounded{};
    graphics::PipelineHandle line{};
    graphics::PipelineHandle blur{};
    graphics::PipelineHandle blurResample{};
    graphics::PipelineHandle blurUpsample{};
    graphics::PipelineHandle glass{};
    uint32 textureSlot = graphics::MaxResourceSlots;
    uint32 backdropSlot = graphics::MaxResourceSlots;
    // 흐림 합성이 읽는 사슬 결과, 사슬 pass가 읽는 입력 slot이다(18.9절).
    uint32 blurResultSlot = graphics::MaxResourceSlots;
    uint32 blurSourceSlot = graphics::MaxResourceSlots;
    // 유리 모양 배열 상수 버퍼 slot이다(43.7절 4).
    uint32 glassShapesSlot = graphics::MaxConstantBufferSlots;
    // 유리가 읽는 원본 배경·사슬 결과 slot이다. slot은 backend 위치라 Vulkan에서는 상수 버퍼
    // UiGlassShapes 뒤로 밀려 흐림 합성 slot과 다르다(43.8절 15).
    uint32 glassBackdropSlot = graphics::MaxResourceSlots;
    uint32 glassResultSlot = graphics::MaxResourceSlots;
    // 유리 거리장 페이지 slot과 거리장 모양이 없는 유리가 묶는 1x1 R16Float 더미다(43.8절 6).
    uint32 glassFieldSlot = graphics::MaxResourceSlots;
    graphics::TextureHandle glassFieldDummy{};

    struct Backdrop {
        graphics::TextureHandle texture{};
        uint32 width = 0;
        uint32 height = 0;
        // 마지막으로 쓴 그래프 세대다(같은 그래프가 쓴 칸은 교체하지 않는다).
        uint64 generation = 0;
    };

    Backdrop backdrops[MaxBackdropTextures]{};
    usize nextBackdrop = 0;

    graphics::PipelineHandle ForSampling(UiTextureSampling sampling) const noexcept {
        switch (sampling) {
        case UiTextureSampling::Mask:
            return mask;
        case UiTextureSampling::Premultiplied:
            return retained;
        case UiTextureSampling::AlphaMask:
            return alphaMask;
        case UiTextureSampling::Image:
            return image;
        }

        // 모르는 값은 계약 위반이다(빈 pipeline — 기록 함수가 그 명령을 그리지 않는다).
        return {};
    }

    void Retire(graphics::Device& device) noexcept {
        for (graphics::PipelineHandle* pipeline :
             {&solid, &image, &mask, &retained, &alphaMask, &rounded, &line, &blur, &blurResample,
              &blurUpsample, &glass}) {
            if (!pipeline->IsNull()) {
                device.Retire(*pipeline);
                *pipeline = {};
            }
        }

        if (!glassFieldDummy.IsNull()) {
            device.Retire(glassFieldDummy);
            glassFieldDummy = {};
        }

        for (Backdrop& backdrop : backdrops) {
            if (!backdrop.texture.IsNull()) {
                device.Retire(backdrop.texture);
                backdrop = {};
            }
        }
    }

    // 셰이더를 바꿔 새로 만든 next의 파이프라인·slot을 넘겨받고 옛 파이프라인을 Retire한다. 배경
    // 텍스처와 거리장 더미는 셰이더와 무관해 옛 것을 그대로 쓰고 next의 더미는 놓는다.
    void Adopt(graphics::Device& device, Pipelines& next) noexcept {
        graphics::PipelineHandle* const olds[] = {&solid,        &image,        &mask, &retained,
                                                  &alphaMask,    &rounded,      &line, &blur,
                                                  &blurResample, &blurUpsample, &glass};
        graphics::PipelineHandle* const fresh[] = {
            &next.solid,        &next.image,        &next.mask, &next.retained,
            &next.alphaMask,    &next.rounded,      &next.line, &next.blur,
            &next.blurResample, &next.blurUpsample, &next.glass};
        for (usize index = 0; index < sizeof(olds) / sizeof(olds[0]); ++index) {
            if (!olds[index]->IsNull()) {
                device.Retire(*olds[index]);
            }

            *olds[index] = *fresh[index];
            *fresh[index] = {};
        }

        textureSlot = next.textureSlot;
        backdropSlot = next.backdropSlot;
        blurResultSlot = next.blurResultSlot;
        blurSourceSlot = next.blurSourceSlot;
        glassShapesSlot = next.glassShapesSlot;
        glassBackdropSlot = next.glassBackdropSlot;
        glassResultSlot = next.glassResultSlot;
        glassFieldSlot = next.glassFieldSlot;
        if (!next.glassFieldDummy.IsNull()) {
            device.Retire(next.glassFieldDummy);
            next.glassFieldDummy = {};
        }
    }
};

UiLaneRenderer::UiLaneRenderer(Allocator& allocator) noexcept
    : allocator_(allocator), windows_(allocator), results_(allocator), captures_(allocator),
      materials_(allocator) {
}

UiLaneRenderer::~UiLaneRenderer() noexcept = default;

bool UiLaneRenderer::IsOpen() const noexcept {
    return pipelines_.Get() != nullptr;
}

Result<void> UiLaneRenderer::Open(graphics::Device& device,
                                  render::EngineRenderResources& resources,
                                  graphics::PixelFormat format) noexcept {
    render::ShaderSet* shaders = resources.Shaders();
    if (!shaders) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto opened = Open(device, *shaders, format, resources.ProjectShaders(), &resources.Builtins());
    if (opened) {
        resources_ = &resources;
    }

    return opened;
}

UiLaneRenderer::Pipelines& UiLaneRenderer::PipelinesFor(graphics::PixelFormat format) noexcept {
    return format == SurfaceTargetFormat && surfacePipelines_ ? *surfacePipelines_ : *pipelines_;
}

Result<void> UiLaneRenderer::BuildPipelineSets(graphics::Device& device, render::ShaderSet& shaders,
                                               graphics::PixelFormat format,
                                               UniquePtr<Pipelines>& window,
                                               UniquePtr<Pipelines>& surface) noexcept {
    auto made = UniquePtr<Pipelines>::TryMake(allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (auto built = BuildPipelines(device, shaders, format, *made.Value()); !built) {
        return built;
    }

    // 창 형식이 보관 표면 형식과 다르면 보관·흐림 pass용 묶음을 하나 더 만든다(45.7절 SH-F3 —
    // RGBA 표면을 BGRA 창 pipeline으로 그리지 않게).
    UniquePtr<Pipelines> retained;
    if (format != SurfaceTargetFormat) {
        auto second = UniquePtr<Pipelines>::TryMake(allocator_);
        if (!second) {
            made.Value()->Retire(device);
            return Result<void>::Failure(second.Error());
        }

        if (auto built = BuildPipelines(device, shaders, SurfaceTargetFormat, *second.Value());
            !built) {
            made.Value()->Retire(device);
            return built;
        }

        retained = Move(second.Value());
    }

    window = Move(made.Value());
    surface = Move(retained);
    return Result<void>::Success();
}

Result<void> UiLaneRenderer::ReloadShaders(graphics::Device& device,
                                           render::ShaderSet& shaders) noexcept {
    if (!IsOpen()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (&shaders == shaders_) {
        return Result<void>::Success();
    }

    // 새 파이프라인이 새 집합의 셰이더를 붙잡으므로 lease를 먼저 잡는다(Retire된 집합·Ready 아님은
    // NotReady — ShaderSetSlot 계약).
    if (!shaders.TryAcquireLease()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    UniquePtr<Pipelines> window;
    UniquePtr<Pipelines> surface;
    if (auto built = BuildPipelineSets(device, shaders, format_, window, surface); !built) {
        shaders.ReleaseLease();
        return built;
    }

    // 새 묶음이 모두 만들어진 뒤에만 옛 것을 놓는다(배경 텍스처는 그대로 둔다). 보관 형식 묶음은
    // 창 형식이 같으면 둘 다 없다.
    pipelines_->Adopt(device, *window);
    if (surfacePipelines_ && surface) {
        surfacePipelines_->Adopt(device, *surface);
    }

    // 머티리얼 파이프라인도 다시 만든다(41.11절 10항 — 실패로 기억한 키도 지운다).
    RetireMaterialPipelines(device);
    // 옛 파이프라인을 Retire한 뒤에 옛 집합의 lease를 놓는다(그 뒤 CollectRetired가 파괴한다).
    shaders_->ReleaseLease();
    shaders_ = &shaders;
    return Result<void>::Success();
}

Result<void> UiLaneRenderer::Open(graphics::Device& device, render::ShaderSet& shaders,
                                  graphics::PixelFormat format, render::ShaderSet* project,
                                  const render::BuiltinResources* builtins) noexcept {
    if (IsOpen()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    // 파이프라인이 집합의 셰이더를 붙잡는 동안 집합이 파괴되지 않게 lease를 잡는다(ShaderSetSlot
    // 계약 — 교체 뒤에도 다시 만들 때까지 옛 파이프라인을 쓴다). 머티리얼 파이프라인은 Project
    // 집합의 셰이더를 붙잡는다.
    if (!shaders.TryAcquireLease()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // Project 집합을 잡지 못해도 UI는 연다(머티리얼만 tint — 41.11절 6항). 머티리얼 의존이
    // 창·글자를 막지 않는다.
    if (project != nullptr && !project->TryAcquireLease()) {
        Log::Warning(
            LogUiLane,
            "The project shader set is not ready or was retired; UI materials draw as tint "
            "colors until the UI renderer is reopened");
        project = nullptr;
    }

    const auto releaseLeases = [&shaders, project]() noexcept {
        shaders.ReleaseLease();
        if (project != nullptr) {
            project->ReleaseLease();
        }
    };

    auto cache = UniquePtr<detail::UiMaterialGpuCache>::TryMake(allocator_, allocator_);
    if (!cache) {
        releaseLeases();
        return Result<void>::Failure(cache.Error());
    }

    UniquePtr<Pipelines> window;
    UniquePtr<Pipelines> surface;
    if (auto built = BuildPipelineSets(device, shaders, format, window, surface); !built) {
        releaseLeases();
        return built;
    }

    auto pool = UniquePtr<render::GraphResourcePool>::TryMake(allocator_, allocator_, device);
    if (!pool) {
        window->Retire(device);
        if (surface) {
            surface->Retire(device);
        }

        releaseLeases();
        return Result<void>::Failure(pool.Error());
    }

    shaders_ = &shaders;
    project_ = project;
    builtins_ = builtins;
    failedShaders_ = nullptr;
    resources_ = nullptr;
    format_ = format;
    pool_ = Move(pool.Value());
    pipelines_ = Move(window);
    surfacePipelines_ = Move(surface);
    materialGpu_ = Move(cache.Value());
    return Result<void>::Success();
}

Result<void> UiLaneRenderer::BuildPipelines(graphics::Device& device, render::ShaderSet& shaders,
                                            graphics::PixelFormat format,
                                            Pipelines& pipelines) noexcept {
    const auto fail = [&](ErrorCode error) noexcept {
        pipelines.Retire(device);
        return Result<void>::Failure(error);
    };
    struct Creation {
        graphics::PipelineHandle* handle;
        Result<graphics::PipelineHandle> (*create)(graphics::Device&, render::ShaderSet&,
                                                   graphics::PixelFormat) noexcept;
    };
    const Creation creations[] = {
        {&pipelines.solid, &DrawBatchRenderer::CreateSolidPipeline},
        {&pipelines.image, &DrawBatchRenderer::CreateImagePipeline},
        {&pipelines.mask, &DrawBatchRenderer::CreateMaskPipeline},
        {&pipelines.retained, &DrawBatchRenderer::CreateRetainedPipeline},
        {&pipelines.alphaMask, &DrawBatchRenderer::CreateAlphaMaskPipeline},
        {&pipelines.rounded, &DrawBatchRenderer::CreateRoundedBoxPipeline},
        {&pipelines.line, &DrawBatchRenderer::CreateLinePipeline},
        {&pipelines.blur, &DrawBatchRenderer::CreateBlurPipeline},
        {&pipelines.blurResample, &DrawBatchRenderer::CreateBlurResamplePipeline},
        {&pipelines.blurUpsample, &DrawBatchRenderer::CreateBlurUpsamplePipeline},
        {&pipelines.glass, &DrawBatchRenderer::CreateGlassPipeline}};
    for (const Creation& creation : creations) {
        auto created = creation.create(device, shaders, format);
        if (!created) {
            return fail(created.Error());
        }

        *creation.handle = created.Value();
    }

    // 이미지·마스크·보관 셰이더는 텍스처 하나(UiTexture)를 같은 slot에 선언해야 한다(그리기마다
    // 파이프라인이 바뀌어도 slot 하나로 묶는다 — RenderBase 9.13절).
    auto image = UiPixelTextureSlot(shaders, UiImagePixelType, UiTextureName);
    auto mask = UiPixelTextureSlot(shaders, UiMaskPixelType, UiTextureName);
    auto retained = UiPixelTextureSlot(shaders, UiRetainedPixelType, UiTextureName);
    auto alphaMask = UiPixelTextureSlot(shaders, UiAlphaMaskPixelType, UiTextureName);
    auto blur = UiPixelTextureSlot(shaders, UiBlurPixelType, UiBackdropName);
    auto blurResult = UiPixelTextureSlot(shaders, UiBlurPixelType, UiBlurResultName);
    auto resampleSource = UiPixelTextureSlot(shaders, UiBlurResamplePixelType, UiBlurSourceName);
    auto upsampleSource = UiPixelTextureSlot(shaders, UiBlurUpsamplePixelType, UiBlurSourceName);
    auto glassBackdrop = UiPixelTextureSlot(shaders, UiGlassPixelType, UiBackdropName);
    auto glassResult = UiPixelTextureSlot(shaders, UiGlassPixelType, UiBlurResultName);
    for (const Result<uint32>* slot :
         {&image, &mask, &retained, &alphaMask, &blur, &blurResult, &resampleSource,
          &upsampleSource, &glassBackdrop, &glassResult}) {
        if (!*slot) {
            return fail(slot->Error());
        }
    }

    // 사슬 두 셰이더는 입력 하나(UiBlurSource)를 같은 slot에 선언해야 한다(같은 묶기 코드를 쓴다).
    // 유리는 자기 slot을 따로 묶는다 — 상수 버퍼가 있어 Vulkan에서 텍스처 binding이 밀린다(43.8절
    // 15).
    if (mask.Value() != image.Value() || retained.Value() != image.Value() ||
        alphaMask.Value() != image.Value() || upsampleSource.Value() != resampleSource.Value()) {
        return fail(ErrorCode::InvalidArgument);
    }

    pipelines.textureSlot = image.Value();
    pipelines.backdropSlot = blur.Value();
    pipelines.blurResultSlot = blurResult.Value();
    pipelines.blurSourceSlot = resampleSource.Value();
    pipelines.glassBackdropSlot = glassBackdrop.Value();
    pipelines.glassResultSlot = glassResult.Value();
    auto glassShapes = UiPixelConstantBufferSlot(shaders, UiGlassPixelType, UiGlassShapesName);
    if (!glassShapes) {
        return fail(glassShapes.Error());
    }

    pipelines.glassShapesSlot = glassShapes.Value();
    auto glassField = UiPixelTextureSlot(shaders, UiGlassPixelType, UiGlassFieldName);
    if (!glassField) {
        return fail(glassField.Error());
    }

    pipelines.glassFieldSlot = glassField.Value();
    // 거리장 모양이 없는 유리도 slot에 실제 텍스처를 묶는다(null handle은 흰 텍스처로 대신 묶이며
    // 장치가 센다). 값 0은 거리 0이지만 어느 모양도 읽지 않는다.
    graphics::TextureDesc dummy;
    dummy.width = 1;
    dummy.height = 1;
    dummy.format = graphics::PixelFormat::R16Float;
    const uint8 zero[GlassFieldDummyBytes]{};
    auto created = device.CreateTexture(dummy, Span<const uint8>(zero, GlassFieldDummyBytes));
    if (!created) {
        return fail(created.Error());
    }

    pipelines.glassFieldDummy = created.Value();
    return Result<void>::Success();
}

void UiLaneRenderer::Close(graphics::Device& device) noexcept {
    for (const WindowSurface& window : windows_) {
        if (!window.swapChain.IsNull()) {
            device.Retire(window.swapChain);
        }
    }

    windows_.Clear();
    if (pool_) {
        pool_->Clear();
        pool_.Reset();
    }

    if (pipelines_) {
        pipelines_->Retire(device);
        pipelines_.Reset();
    }

    if (surfacePipelines_) {
        surfacePipelines_->Retire(device);
        surfacePipelines_.Reset();
    }

    // 머티리얼 파이프라인이 Project 집합의 셰이더를 붙잡으므로 lease보다 먼저 놓는다.
    CloseMaterials(device);
    if (shaders_) {
        shaders_->ReleaseLease();
    }

    if (project_) {
        project_->ReleaseLease();
    }

    project_ = nullptr;
    builtins_ = nullptr;
    shaders_ = nullptr;
    failedShaders_ = nullptr;
    resources_ = nullptr;
}

const UiLaneRenderer::Stats& UiLaneRenderer::Statistics() const noexcept {
    return stats_;
}

UiMaterialDiagnostics UiLaneRenderer::MaterialDiagnostics() const noexcept {
    UiMaterialDiagnostics diagnostics;
    diagnostics.projectSet = project_ != nullptr;
    if (!materialGpu_) {
        return diagnostics;
    }

    const detail::UiMaterialGpuCache& cache = *materialGpu_;
    diagnostics.gpuStates = cache.states.Size();
    diagnostics.pipelines = cache.pipelines.Size();
    for (const detail::UiMaterialPipeline& pipeline : cache.pipelines) {
        diagnostics.failedPipelines += pipeline.failed ? 1u : 0u;
        diagnostics.noisePipelines += !pipeline.failed && pipeline.usesNoise ? 1u : 0u;
    }

    for (const detail::UiMaterialReport& report : cache.reports) {
        diagnostics.unknownReports += report.unknown ? 1u : 0u;
        diagnostics.tintReports += report.tint ? 1u : 0u;
        diagnostics.unresolvedReports += report.unresolved ? 1u : 0u;
    }

    diagnostics.noProjectReported = cache.noProjectReported;
    return diagnostics;
}

UiLaneRenderer::WindowSurface* UiLaneRenderer::FindWindow(UiWindowSurfaceId id) noexcept {
    for (WindowSurface& window : windows_) {
        if (window.id == id) {
            return &window;
        }
    }

    return nullptr;
}

Result<void> UiLaneRenderer::CreateWindowSurface(UiWindowSurfaceId id,
                                                 const graphics::SwapChainDesc& desc,
                                                 graphics::Device& device) noexcept {
    if (id.IsNull() || FindWindow(id)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto reserved = windows_.TryReserve(windows_.Size() + 1); !reserved) {
        return reserved;
    }

    auto created = device.CreateSwapChain(desc);
    if (!created) {
        return Result<void>::Failure(created.Error());
    }

    return windows_.TryPushBack({id, created.Value(), desc.width, desc.height});
}

Result<void> UiLaneRenderer::ResizeWindowSurface(UiWindowSurfaceId id, uint32 width, uint32 height,
                                                 graphics::Device& device) noexcept {
    WindowSurface* window = FindWindow(id);
    if (!window) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (window->width == width && window->height == height) {
        return Result<void>::Success();
    }

    if (auto resized = device.ResizeSwapChain(window->swapChain, width, height); !resized) {
        return resized;
    }

    window->width = width;
    window->height = height;
    return Result<void>::Success();
}

void UiLaneRenderer::DestroyWindowSurface(UiWindowSurfaceId id, graphics::Device& device) noexcept {
    for (usize index = 0; index < windows_.Size(); ++index) {
        if (windows_[index].id == id) {
            device.Retire(windows_[index].swapChain);
            (void)windows_.TryRemoveAtSwap(index);
            return;
        }
    }
}

graphics::SwapChainHandle UiLaneRenderer::WindowSwapChain(UiWindowSurfaceId id) const noexcept {
    for (const WindowSurface& window : windows_) {
        if (window.id == id) {
            return window.swapChain;
        }
    }

    return {};
}

Result<void> UiLaneRenderer::ReserveSurfaceResult(UiWindowSurfaceId id) noexcept {
    platform::LockGuard lock(resultGate_);
    // 작업이 아직 돌지 않았다는 표지(NotReady)로 칸을 먼저 둔다. 작업은 이 칸을 덮어쓰기만 하므로
    // 결과가 할당 실패로 사라져 실패가 성공으로 보이는 일이 없다.
    return results_.TryPushBack({id, ErrorCode::NotReady});
}

ErrorCode UiLaneRenderer::TakeSurfaceResult(UiWindowSurfaceId id) noexcept {
    platform::LockGuard lock(resultGate_);
    for (usize index = 0; index < results_.Size(); ++index) {
        if (results_[index].id == id) {
            const ErrorCode error = results_[index].error;
            (void)results_.TryRemoveAtSwap(index);
            return error;
        }
    }

    return ErrorCode::None;
}

void UiLaneRenderer::StoreSurfaceResult(UiWindowSurfaceId id, ErrorCode error) noexcept {
    platform::LockGuard lock(resultGate_);
    for (SurfaceResult& result : results_) {
        if (result.id == id) {
            result.error = error;
            return;
        }
    }

    (void)results_.TryPushBack({id, error});
}

void UiLaneRenderer::Capture(uint64 capture, render::RenderHandle texture, uint32 width,
                             uint32 height, render::RenderLaneContext& context) noexcept {
    CaptureResult result{capture, ErrorCode::None, Array<uint8>(allocator_)};
    auto device = context.Handles().Texture(texture);
    if (!device) {
        result.error = device.Error();
    } else if (auto sized = result.rgba.TryResize(static_cast<usize>(width) * height *
                                                  UiTextureBytesPerPixel(UiTextureFormat::Rgba8));
               !sized) {
        result.error = sized.Error();
    } else if (auto read = context.Device().ReadPixels(device.Value(), result.rgba.View()); !read) {
        result.error = read.Error();
    }

    StoreCapture(capture, Move(result.rgba), result.error);
}

void UiLaneRenderer::StoreCapture(uint64 capture, Array<uint8>&& rgba, ErrorCode error) noexcept {
    CaptureResult result{capture, error, Move(rgba)};
    platform::LockGuard lock(resultGate_);
    (void)captures_.TryPushBack(Move(result));
}

render::ShaderSet* UiLaneRenderer::Shaders() const noexcept {
    return shaders_;
}

UiMaterialTable& UiLaneRenderer::Materials() noexcept {
    return materials_;
}

const UiMaterialTable& UiLaneRenderer::Materials() const noexcept {
    return materials_;
}

void UiLaneRenderer::SetMaterialQuality(material::MaterialQualityLevel quality) noexcept {
    if (materialContext_.quality == quality) {
        return;
    }

    materialContext_.quality = quality;
    // 문맥을 준 뒤면 모든 머티리얼을 다시 판정한다(41.11절 3항).
    if (materialContextSet_) {
        materials_.SetContext(&materialContext_);
    }
}

material::MaterialQualityLevel UiLaneRenderer::MaterialQuality() const noexcept {
    return materialContext_.quality;
}

Allocator& UiLaneRenderer::GetAllocator() const noexcept {
    return allocator_;
}

Result<void> UiLaneRenderer::TakeCapture(uint64 capture, Array<uint8>& rgba) noexcept {
    platform::LockGuard lock(resultGate_);
    for (usize index = 0; index < captures_.Size(); ++index) {
        if (captures_[index].id != capture) {
            continue;
        }

        const ErrorCode error = captures_[index].error;
        if (error == ErrorCode::None) {
            rgba = Move(captures_[index].rgba);
        }

        (void)captures_.TryRemoveAtSwap(index);
        return error == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error);
    }

    return Result<void>::Failure(ErrorCode::NotReady);
}

Result<graphics::TextureHandle>
UiLaneRenderer::PrepareBackdrop(graphics::Device& device, uint32 width, uint32 height,
                                graphics::PixelFormat format) noexcept {
    // 배경 복사 텍스처는 그리는 대상 형식이다(대상 묶음의 칸 — 45.7절 SH-F3).
    Pipelines& pipelines = PipelinesFor(format);
    for (auto& backdrop : pipelines.backdrops) {
        if (!backdrop.texture.IsNull() && backdrop.width == width && backdrop.height == height) {
            backdrop.generation = graphGeneration_;
            return Result<graphics::TextureHandle>::Success(backdrop.texture);
        }
    }

    // 지금 그래프가 쓰지 않는 칸 중 다음 칸을 바꾼다. 모두 지금 그래프가 쓰면(크기가 다른 흐림
    // 대상이 MaxBackdropTextures를 넘음) 그 pass를 실패로 둔다 — 기록 중인 pass의 텍스처를 Retire할
    // 수 없다.
    usize victim = MaxBackdropTextures;
    for (usize step = 0; step < MaxBackdropTextures; ++step) {
        const usize index = (pipelines.nextBackdrop + step) % MaxBackdropTextures;
        if (pipelines.backdrops[index].texture.IsNull() ||
            pipelines.backdrops[index].generation != graphGeneration_) {
            victim = index;
            break;
        }
    }

    if (victim == MaxBackdropTextures) {
        return Result<graphics::TextureHandle>::Failure(ErrorCode::CapacityExceeded);
    }

    graphics::TextureDesc desc;
    desc.width = width;
    desc.height = height;
    desc.format = format;
    desc.usage = graphics::TextureUsage::RenderTarget;
    desc.sampler = BlurSampler();
    auto created = device.CreateTexture(desc, {});
    if (!created) {
        return Result<graphics::TextureHandle>::Failure(created.Error());
    }

    // 바꾸는 칸의 옛 텍스처는 장치 Retire가 마지막 사용(앞 그래프) 뒤에 회수한다.
    auto& slot = pipelines.backdrops[victim];
    pipelines.nextBackdrop = (victim + 1) % MaxBackdropTextures;
    if (!slot.texture.IsNull()) {
        device.Retire(slot.texture);
    }

    slot = {created.Value(), width, height, graphGeneration_};
    return Result<graphics::TextureHandle>::Success(created.Value());
}

Result<void> UiLaneRenderer::AddBatchPass(
    render::RenderGraph& graph, render::RenderLaneContext& context, const UiFrameBatch& batch,
    uint32 width, uint32 height, UiMaterialTargetKind targetKind, graphics::PixelFormat format,
    const BatchTarget& target, Span<const render::RenderHandle> producedTargets,
    Span<const render::GraphTexture> producedTextures, TraceScopeName& name) noexcept {
    // 묶음은 창 형식과 보관 형식 둘뿐이다(45.7절 SH-F3). 다른 형식 대상은 맞는 묶음이 없으므로
    // 아무 묶음으로나 그리지 않고 거부한다.
    if (format != format_ && format != SurfaceTargetFormat) {
        Log::Error(LogUiLane,
                   "A UI pass target has pixel format {Format}, but pipelines exist only for the "
                   "window format {Window} and the surface format {Surface}",
                   static_cast<uint32>(format), static_cast<uint32>(format_),
                   static_cast<uint32>(SurfaceTargetFormat));
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    graphics::Device& device = context.Device();
    const bool draws = !batch.indices.IsEmpty() && !batch.vertices.IsEmpty();
    render::GraphBuffer vertices{};
    render::GraphBuffer indices{};
    if (draws) {
        graphics::BufferDesc desc;
        desc.usage = graphics::BufferUsage::Vertex;
        desc.size = batch.vertices.ByteCount();
        auto vertexBuffer = graph.CreateBuffer(desc, "UiVertices");
        desc.usage = graphics::BufferUsage::Index;
        desc.size = batch.indices.ByteCount();
        auto indexBuffer = graph.CreateBuffer(desc, "UiIndices");
        if (!vertexBuffer || !indexBuffer) {
            return Result<void>::Failure(!vertexBuffer ? vertexBuffer.Error()
                                                       : indexBuffer.Error());
        }

        vertices = vertexBuffer.Value();
        indices = indexBuffer.Value();
        if (auto uploaded = graph.UploadBuffer(vertices, VertexBytes(batch.vertices)); !uploaded) {
            return uploaded;
        }

        if (auto uploaded = graph.UploadBuffer(indices, AsBytes(batch.indices)); !uploaded) {
            return uploaded;
        }
    }

    // 머티리얼 명령의 묶기 값(파이프라인·상수·장치 텍스처)을 기록 전에 푼다(41.11절 8항).
    auto resolvedMaterials = ResolveMaterials(graph, device, batch, targetKind, format);
    if (!resolvedMaterials) {
        return Result<void>::Failure(resolvedMaterials.Error());
    }

    const Span<const detail::UiMaterialBinding*> materials = resolvedMaterials.Value();

    // 같은 그래프의 표면 pass가 그린 타깃을 읽으면 읽기 접근을 선언한다(전이). 그 밖의 텍스처
    // (정적 이미지·post buffer)는 그래프 밖 자원이다(18.4절 pass 안 캡처 규칙). 머티리얼 텍스처도
    // 같다. 흐림 지점에서 나눈 구간 pass(18.9절 1)는 모두 같은 버퍼·읽기를 선언한다.
    const auto declareReads = [&](render::GraphPassAccesses& accesses) noexcept {
        if (draws) {
            accesses.Buffer(vertices, graphics::ResourceAccess::VertexOrIndex)
                .Buffer(indices, graphics::ResourceAccess::VertexOrIndex);
        }

        const auto declareRead = [&](render::RenderHandle handle) noexcept {
            for (usize produced = 0; produced < producedTargets.Size(); ++produced) {
                if (!handle.IsNull() && producedTargets[produced] == handle) {
                    accesses.Texture(producedTextures[produced],
                                     graphics::ResourceAccess::SrvGraphics);
                }
            }
        };
        for (usize command = 0; command < batch.commands.Size(); ++command) {
            declareRead(command < batch.textures.Size() ? batch.textures[command].handle
                                                        : render::RenderHandle{});
            const detail::UiMaterialBinding* material =
                command < materials.Size() ? materials[command] : nullptr;
            if (material != nullptr) {
                for (uint32 texture = 0; texture < material->textureCount; ++texture) {
                    declareRead(material->textures[texture].handle);
                }
            }
        }
    };

    // 명령이 읽는 텍스처의 장치 handle은 기록 전에 푼다(병렬 기록 함수는 handle 표를 보지 않는다).
    // Ready가 아닌 텍스처(생성 중·실패)를 읽는 명령은 건너뛴다.
    render::RenderHandleTable& handles = context.Handles();
    Span<graphics::TextureHandle> resolved;
    if (!batch.commands.IsEmpty()) {
        auto allocated = graph.Arena().TryNewArray<graphics::TextureHandle>(batch.commands.Size());
        if (!allocated) {
            return Result<void>::Failure(allocated.Error());
        }

        resolved = allocated.Value();
        for (usize command = 0; command < batch.commands.Size(); ++command) {
            const render::RenderHandle handle = command < batch.textures.Size()
                                                    ? batch.textures[command].handle
                                                    : render::RenderHandle{};
            if (!handle.IsNull()) {
                auto texture = handles.Texture(handle);
                if (texture) {
                    resolved[command] = texture.Value();
                } else {
                    ++stats_.commandsSkipped;
                }
            }
        }
    }

    // 흐림·유리 명령 지점을 찾는다(18.9절 1·2, 43.5절 3). 영역·clip이 비거나 post buffer가 준비되지
    // 않은 흐림은 나누지 않고 그리지 않는다.
    const Vec2 size{static_cast<float>(width), static_cast<float>(height)};
    usize blurCount = 0;
    for (const DrawCommand& command : batch.commands) {
        blurCount += IsSplitOperation(command.operation) ? 1 : 0;
    }

    Span<BlurSplit> splits;
    usize splitCount = 0;
    if (blurCount != 0) {
        auto allocated = graph.Arena().TryNewArray<BlurSplit>(blurCount);
        if (!allocated) {
            return Result<void>::Failure(allocated.Error());
        }

        splits = allocated.Value();
    }

    for (usize index = 0; index < batch.commands.Size() && draws; ++index) {
        const DrawCommand& command = batch.commands[index];
        if (!IsSplitOperation(command.operation) ||
            (command.operation == PaintOperation::BlurToBuffer && resolved[index].IsNull())) {
            continue;
        }

        // 거리장 페이지가 준비되지 않은 유리는 그리지 않으므로 구간도 나누지 않는다(43.10절 5).
        const bool glass = command.operation == PaintOperation::Glass;
        if (glass && !command.resource.IsNull() && resolved[index].IsNull()) {
            continue;
        }

        // 유리 값은 batch 배열에 있다(DrawBatch가 보장 — 어긋난 packet은 계약 위반).
        if (glass && command.glassIndex >= batch.glass.Size()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        float left = 0;
        float top = 0;
        float right = 0;
        float bottom = 0;
        BlurRegion region;
        if (!ClipRect(command, size, left, top, right, bottom) ||
            !FindBlurRegion(batch, command, size, region)) {
            continue;
        }

        // 흐림 0인 유리는 사슬 없이 원본 배경을 읽는다(결과 사각형 = 대상 전체, D = 1).
        const float strength =
            glass ? batch.glass[command.glassIndex].style.blurStrength : command.blurStrength;
        if (glass && strength == 0.0f) {
            BlurSplit& split = splits[splitCount++];
            split.command = index;
            split.chain = false;
            split.region = region;
            split.resultRect = {0.0f, 0.0f, 1.0f / size.x, 1.0f / size.y};
            split.downsample = 1.0f;
            continue;
        }

        auto plan = PlanBackdropBlur(region.right - region.left, region.bottom - region.top,
                                     strength, glass ? AutoBackdropBlurKernel : command.blurKernel);
        if (!plan) {
            return Result<void>::Failure(plan.Error());
        }

        BlurSplit& split = splits[splitCount++];
        split.command = index;
        split.region = region;
        split.plan = plan.Value();
        // 결과가 덮는 화면 사각형은 영역 최소 + downsample × 결과 크기다(UE UnscaledRect).
        const float scale = static_cast<float>(split.plan.strength.downsample);
        const float resultWidth = static_cast<float>(split.plan.resultWidth);
        const float resultHeight = static_cast<float>(split.plan.resultHeight);
        split.resultRect = {static_cast<float>(region.left), static_cast<float>(region.top),
                            1.0f / (scale * resultWidth), 1.0f / (scale * resultHeight)};
        split.resultBounds = {0.5f / resultWidth, 0.5f / resultHeight, 1.0f - 0.5f / resultWidth,
                              1.0f - 0.5f / resultHeight};
        split.downsample = scale;
    }

    graphics::TextureHandle backdropTexture{};
    if (splitCount != 0) {
        auto prepared = PrepareBackdrop(device, width, height, format);
        if (!prepared) {
            return Result<void>::Failure(prepared.Error());
        }

        backdropTexture = prepared.Value();
    }

    const Pipelines& pipelines = PipelinesFor(format);
    const ScreenTransform transform{2.0f / static_cast<float>(width),
                                    -2.0f / static_cast<float>(height), -1.0f, 1.0f};
    const Vec4 screen{transform.scaleX, transform.scaleY, transform.offsetX, transform.offsetY};
    const UiMaterialTime materialTime = materialTime_;

    // 구간 [begin, end) pass 하나를 넣는다. composite가 있으면 첫 명령(흐림)을 사슬 결과로
    // 합성하고, copyAtEnd면 pass 끝에 대상을 배경 텍스처로 복사한다(다음 사슬의 입력).
    const auto addSegment = [&](usize begin, usize end, render::GraphLoadAction load,
                                bool copyAtEnd, const BlurSplit* split) noexcept -> Result<void> {
        render::GraphPassAccesses accesses(graph);
        if (!target.swapChain.IsNull()) {
            accesses.SwapChainTarget(target.swapChain, load, target.clear);
        } else {
            accesses.RenderTarget(target.texture, load, target.clear);
        }

        declareReads(accesses);
        BlurComposite blur{};
        if (split != nullptr) {
            blur = {true,
                    split->chain,
                    split->result,
                    split->resultRect,
                    split->resultBounds,
                    split->downsample};
            if (split->chain) {
                accesses.Texture(split->result, graphics::ResourceAccess::SrvGraphics);
            }
        }

        if (accesses.Error() != ErrorCode::None) {
            return Result<void>::Failure(accesses.Error());
        }

        ++stats_.passesRecorded;
        auto added = graph.AddPass(
            name, render::GraphPassKind::Raster, render::GraphPassFlags::HasSideEffects, accesses,
            [batch, vertices, indices, resolved, materials, backdropTexture, transform, screen,
             materialTime, width, height, size, draws, begin, end, copyAtEnd, blur, &pipelines,
             copyFailures = &backdropCopyFailures_](render::GraphPassContext& pass) noexcept {
                if (!draws) {
                    return;
                }

                graphics::CommandContext& commands = pass.Commands();
                commands.SetViewport({0, 0, size.x, size.y, 0, 1});
                commands.SetPipeline(pipelines.solid);
                (void)commands.SetDrawConstants(graphics::DrawConstantBytes(transform));
                const graphics::VertexBufferBinding binding[] = {{pass.Buffer(vertices), 0}};
                commands.SetVertexBuffers(0, binding);
                commands.SetIndexBuffer(pass.Buffer(indices), graphics::IndexFormat::UInt32);
                graphics::PipelineHandle current = pipelines.solid;
                // 공유 샘플러 묶기에 실패해 그리지 못한 머티리얼 명령 수다(pass 끝에 한 번 로그).
                uint32 materialBindFailures = 0;
                // 모르는 읽기 방식(계약 위반 — pipeline 없음)이라 그리지 않은 명령 수다.
                uint32 unknownSamplings = 0;
                // pass 대상 복사(CopyPassTarget)에 실패한 수와 첫 오류다(pass 끝에 한 번 로그 —
                // 18.4절 pass 안 캡처 규칙 4항).
                uint32 backdropCopyFailures = 0;
                ErrorCode backdropCopyError = ErrorCode::None;
                // 모양 상수 버퍼를 묶지 못해 그리지 않은 유리 수와 첫 오류다(pass 끝에 한 번 로그).
                uint32 glassShapeFailures = 0;
                ErrorCode glassShapeError = ErrorCode::None;
                const auto copyFailed = [&](ErrorCode error) noexcept {
                    if (backdropCopyFailures++ == 0) {
                        backdropCopyError = error;
                    }
                };
                // 배경 텍스처를 복사 대상으로 쓰기 전에 그것을 묶었을 수 있는 읽기 slot에서 모두
                // 내린다(흰 텍스처를 묶는다). 세기 0 유리는 결과 slot에도 배경을 묶는다(43.8절 15).
                const auto unbindBackdrop = [&]() noexcept {
                    commands.SetTexture(graphics::ShaderStage::Pixel, pipelines.backdropSlot, {});
                    commands.SetTexture(graphics::ShaderStage::Pixel, pipelines.glassBackdropSlot,
                                        {});
                    commands.SetTexture(graphics::ShaderStage::Pixel, pipelines.glassResultSlot,
                                        {});
                };
                for (usize index = begin; index < end; ++index) {
                    const DrawCommand& command = batch.commands[index];
                    // 흐림·유리는 구간 첫 명령의 합성만 그린다(18.9절 1). 그 밖의 흐림·유리(빈
                    // 영역·준비 안 된 post buffer)는 나누지 않은 명령이라 그리지 않는다.
                    if (IsSplitOperation(command.operation) && (index != begin || !blur.valid)) {
                        continue;
                    }

                    // 머티리얼 명령은 미리 푼 값으로 그린다(41.11절 b3b). 기다림·풀지 못한 명령은
                    // 그리지 않고, tint는 텍스처 없는 일반 명령으로 그린다(8항 — 정점 색이 brush
                    // tint).
                    const detail::UiMaterialBinding* material = nullptr;
                    if (!command.material.IsNull()) {
                        material = index < materials.Size() ? materials[index] : nullptr;
                        if (material == nullptr || material->choice == UiMaterialChoice::Wait ||
                            command.operation != PaintOperation::Draw) {
                            continue;
                        }
                    }

                    const bool drawsMaterial =
                        material != nullptr && material->choice != UiMaterialChoice::Tint;
                    // 텍스처 id가 있는 명령은 텍스처로 그린다. 모르는·해제된 id(빈 handle)나 아직
                    // 준비되지 않은 텍스처는 그 명령을 건너뛴다(단색으로 그리지 않는다 — 18.4절).
                    const bool textured = command.material.IsNull() && !command.resource.IsNull();
                    const graphics::TextureHandle texture = resolved[index];
                    // 텍스처가 준비되지 않은 명령은 그리지 않는다(빈 텍스처를 묶지 않는다).
                    if (textured && texture.IsNull()) {
                        continue;
                    }

                    float left = 0;
                    float top = 0;
                    float right = 0;
                    float bottom = 0;
                    if (!ClipRect(command, size, left, top, right, bottom)) {
                        continue;
                    }

                    commands.SetScissor({static_cast<uint32>(left), static_cast<uint32>(top),
                                         static_cast<uint32>(right - left),
                                         static_cast<uint32>(bottom - top)});
                    if (drawsMaterial) {
                        if (current != material->pipeline) {
                            commands.SetPipeline(material->pipeline);
                            current = material->pipeline;
                        }

                        if (!detail::RecordUiMaterialDraw(
                                commands, *material,
                                MakeUiMaterialConstants(screen, width, height, materialTime,
                                                        command),
                                command.indexCount, command.firstIndex)) {
                            ++materialBindFailures;
                        }

                        continue;
                    }

                    if (command.operation == PaintOperation::CopyBackdrop) {
                        unbindBackdrop();
                        if (auto copied = commands.CopyPassTarget(texture); !copied) {
                            copyFailed(copied.Error());
                        }

                        continue;
                    }

                    const bool backdrop = IsBackdropOperation(command.operation);
                    const bool glass = command.operation == PaintOperation::Glass;
                    const graphics::PipelineHandle next =
                        glass                ? pipelines.glass
                        : backdrop           ? pipelines.blur
                        : command.roundedBox ? pipelines.rounded
                        : command.line       ? pipelines.line
                        : textured           ? pipelines.ForSampling(batch.textures[index].sampling)
                                             : pipelines.solid;
                    // 모르는 읽기 방식(계약 위반)은 pipeline이 없어 그리지 않고 끝에 Error로 센다.
                    if (next.IsNull()) {
                        ++unknownSamplings;
                        continue;
                    }

                    if (current != next) {
                        commands.SetPipeline(next);
                        current = next;
                    }

                    if (command.roundedBox) {
                        const UiRoundedBoxConstants rounded =
                            MakeUiRoundedBoxConstants(screen, command);
                        (void)commands.SetDrawConstants(graphics::DrawConstantBytes(rounded));
                    } else if (command.line) {
                        const LineConstants line{transform, {command.insideFilterU, 0, 0, 0}};
                        (void)commands.SetDrawConstants(graphics::DrawConstantBytes(line));
                    } else if (command.operation == PaintOperation::Draw) {
                        // 다른 크기의 상수(흐림·둥근 상자) 뒤에는 화면 변환만 다시 넣는다.
                        (void)commands.SetDrawConstants(graphics::DrawConstantBytes(transform));
                    }

                    if (glass) {
                        // 사슬 결과(흐림 0이면 원본)와 원본 배경을 함께 읽는다(43.5절 3·4).
                        const GlassDraw& draw = batch.glass[command.glassIndex];
                        const GlassShapeConstants shapes = MakeGlassShapeConstants(draw);
                        auto bound = commands.SetConstantData(
                            graphics::ShaderStage::Pixel, pipelines.glassShapesSlot,
                            graphics::ConstantBufferBytes(shapes));
                        if (!bound) {
                            // 실패한 묶음은 앞 유리의 모양을 남길 수 있어 그리지 않는다.
                            if (glassShapeFailures++ == 0) {
                                glassShapeError = bound.Error();
                            }

                            continue;
                        }

                        const GlassShaderConstants constants = MakeGlassShaderConstants(
                            screen, blur.resultRect, blur.downsample, draw);
                        (void)commands.SetDrawConstants(graphics::DrawConstantBytes(constants));
                        commands.SetTexture(graphics::ShaderStage::Pixel,
                                            pipelines.glassBackdropSlot, backdropTexture);
                        commands.SetTexture(graphics::ShaderStage::Pixel, pipelines.glassResultSlot,
                                            blur.chain ? pass.Texture(blur.result)
                                                       : backdropTexture);
                        // 거리장 페이지는 명령 resource로 풀었다(준비 안 된 페이지는 위에서
                        // 건너뛰었다 — 43.8절 5).
                        commands.SetTexture(graphics::ShaderStage::Pixel, pipelines.glassFieldSlot,
                                            textured ? texture : pipelines.glassFieldDummy);
                    } else if (backdrop) {
                        // 사슬 결과와 원본 배경(이 pass 대상의 복사본)을 함께 읽는다(18.9절 4).
                        const BlurConstants composite{transform, command.cornerRadius,
                                                      blur.resultRect, blur.resultBounds};
                        (void)commands.SetDrawConstants(graphics::DrawConstantBytes(composite));
                        commands.SetTexture(graphics::ShaderStage::Pixel, pipelines.backdropSlot,
                                            backdropTexture);
                        commands.SetTexture(graphics::ShaderStage::Pixel, pipelines.blurResultSlot,
                                            pass.Texture(blur.result));
                    } else if (textured) {
                        commands.SetTexture(graphics::ShaderStage::Pixel, pipelines.textureSlot,
                                            texture);
                    }

                    commands.DrawIndexed(command.indexCount, 1, command.firstIndex);
                    if (command.operation == PaintOperation::BlurToBuffer) {
                        // 같은 pass에서 흐림 결과를 복사한 뒤 바꾼 픽셀만 원본으로 되돌린다. 뒤에
                        // 그리는 위젯과 다음 후처리 항목은 처음 화면에서 출발한다.
                        if (auto restored = commands.CopyPassTarget(texture); !restored) {
                            copyFailed(restored.Error());
                        }

                        const BlurConstants restore{
                            transform, {-1, -1, -1, -1}, blur.resultRect, blur.resultBounds};
                        (void)commands.SetDrawConstants(graphics::DrawConstantBytes(restore));
                        commands.DrawIndexed(command.indexCount, 1, command.firstIndex);
                    }
                }

                if (copyAtEnd) {
                    // 다음 흐림 사슬의 입력이다(18.9절 1). 배경 텍스처를 읽기 slot에서 내린다.
                    unbindBackdrop();
                    if (auto copied = commands.CopyPassTarget(backdropTexture); !copied) {
                        copyFailed(copied.Error());
                    }
                }

                if (unknownSamplings != 0) {
                    Log::Error(LogUiLane,
                               "{Count} UI draws were skipped: their texture sampling has no "
                               "pipeline",
                               unknownSamplings);
                }

                if (materialBindFailures != 0) {
                    Log::Error(LogUiLane,
                               "{Count} UI material draws were skipped: their shared samplers "
                               "could not be bound",
                               materialBindFailures);
                }

                if (glassShapeFailures != 0) {
                    Log::Error(LogUiLane,
                               "{Count} UI glass draws were skipped: their shape constants could "
                               "not be bound ({Error})",
                               glassShapeFailures, ErrorCodeName(glassShapeError));
                }

                // 처음 실패만 Error로 남긴다(크기·형식이 계속 어긋나면 프레임마다 흐림 수만큼
                // 쌓인다 — 뒤 실패는 BackdropCopyFailures 수로 센다).
                if (backdropCopyFailures != 0 &&
                    copyFailures->FetchAdd<platform::MemoryOrder::Relaxed>(backdropCopyFailures) ==
                        0) {
                    Log::Error(
                        LogUiLane,
                        "{Count} UI backdrop copies failed in a {Width}x{Height} pass ({Error}); "
                        "their blur draws show stale content (the blur target must match the "
                        "pass target size and format). Later failures are only counted",
                        backdropCopyFailures, width, height, ErrorCodeName(backdropCopyError));
                }
            });
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        return Result<void>::Success();
    };

    // 구간 pass와 사슬 pass를 선언 순서대로 넣는다(그래프는 선언 순서로 실행 — 결정 R5). 첫 구간만
    // 호출자의 load·clear를 쓰고, 나머지 구간은 앞 구간이 그린 대상에 이어 그린다.
    const BlurChainPipelines chain{pipelines.blurResample, pipelines.blurUpsample,
                                   pipelines.blurSourceSlot};
    usize begin = 0;
    const BlurSplit* previous = nullptr;
    for (usize index = 0; index < splitCount; ++index) {
        BlurSplit& split = splits[index];
        if (auto added = addSegment(begin, split.command,
                                    index == 0 ? target.load : render::GraphLoadAction::Load, true,
                                    previous);
            !added) {
            return added;
        }

        if (split.chain) {
            auto result = AddBlurChain(graph, chain, split.plan, split.region,
                                       {.external = backdropTexture}, width, height, format);
            if (!result) {
                return Result<void>::Failure(result.Error());
            }

            split.result = result.Value();
            ++stats_.blurChains;
        }

        begin = split.command;
        previous = &split;
    }

    return addSegment(begin, batch.commands.Size(),
                      splitCount == 0 ? target.load : render::GraphLoadAction::Load, false,
                      previous);
}

Result<void>
UiLaneRenderer::AddSurfaceBlurPass(render::RenderGraph& graph, const UiFramePass& pass,
                                   render::GraphTexture target,
                                   Span<const render::RenderHandle> producedTargets,
                                   Span<const render::GraphTexture> producedTextures) noexcept {
    render::GraphTexture source{};
    for (usize index = 0; index < producedTargets.Size(); ++index) {
        if (producedTargets[index] == pass.source) {
            source = producedTextures[index];
        }
    }

    // 원본 표면을 이 그래프에 들이지 못했다(타깃 생성 중 — 원본 Retained pass도 같은 이유로
    // 건너뛰었다). 이 pass도 건너뛰고 surfaceBlursSkipped로 센다(타깃 준비는 몇 프레임 안에 끝나는
    // 정상 과정이라 로그를 남기지 않는다).
    if (source.IsNull()) {
        ++stats_.surfaceBlursSkipped;
        return Result<void>::Success();
    }

    auto plan = PlanBackdropBlur(pass.width, pass.height, pass.sigma, AutoBackdropBlurKernel);
    if (!plan) {
        return Result<void>::Failure(plan.Error());
    }

    // 표면 흐림은 보관 형식 묶음의 사슬 pipeline이다(45.7절 SH-F3).
    const Pipelines& pipelines = PipelinesFor(SurfaceTargetFormat);
    const BlurChainPipelines chain{pipelines.blurResample, pipelines.blurUpsample,
                                   pipelines.blurSourceSlot};
    const BlurRegion region{0, 0, pass.width, pass.height};
    // 사슬 임시 텍스처는 보관 표면 형식이다(보관 pass와 같은 pipeline 묶음을 쓴다).
    auto result = AddBlurChain(graph, chain, plan.Value(), region, {.graph = source}, pass.width,
                               pass.height, SurfaceTargetFormat);
    if (!result) {
        return Result<void>::Failure(result.Error());
    }

    if (auto written = AddBlurWriteback(graph, chain, plan.Value(), result.Value(), target,
                                        pass.width, pass.height);
        !written) {
        return written;
    }

    ++stats_.surfaceBlurs;
    return Result<void>::Success();
}

uint64 UiLaneRenderer::BackdropCopyFailures() const noexcept {
    return backdropCopyFailures_.Load<platform::MemoryOrder::Relaxed>();
}

Result<void> UiLaneRenderer::AddPasses(render::RenderGraph& graph,
                                       render::RenderLaneContext& context, UiFrameTarget& target,
                                       render::GraphLoadAction windowLoad) noexcept {
    ++graphGeneration_;
    if (!IsOpen()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (target.width == 0 || target.height == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    materialTime_ = target.materialTime;
    PrepareMaterialFrame(context);
    // 이 대상의 표면 pass가 그린 타깃(같은 그래프에 한 번만 import)이다.
    auto producedTargets = graph.Arena().TryNewArray<render::RenderHandle>(target.passes.Size());
    auto producedTextures = graph.Arena().TryNewArray<render::GraphTexture>(target.passes.Size());
    if (!producedTargets || !producedTextures) {
        return Result<void>::Failure(!producedTargets ? producedTargets.Error()
                                                      : producedTextures.Error());
    }

    usize producedCount = 0;
    for (UiFramePass& pass : target.passes) {
        render::GraphTexture texture{};
        bool imported = false;
        for (usize index = 0; index < producedCount; ++index) {
            if (producedTargets.Value()[index] == pass.target) {
                texture = producedTextures.Value()[index];
                imported = true;
            }
        }

        if (!imported) {
            auto made = graph.ImportTexture(pass.target, "UiSurface");
            if (!made) {
                // 타깃이 아직 준비되지 않았다(생성 중·실패). 그 표면만 건너뛰고 읽는 명령도
                // 건너뛴다.
                continue;
            }

            texture = made.Value();
            producedTargets.Value()[producedCount] = pass.target;
            producedTextures.Value()[producedCount] = texture;
            ++producedCount;
        }

        const auto earlier = producedTargets.Value().Slice(0, producedCount - (imported ? 0 : 1));
        const auto earlierTextures =
            producedTextures.Value().Slice(0, producedCount - (imported ? 0 : 1));
        switch (pass.kind) {
        case UiSurfacePassKind::Retained: {
            const BatchTarget surface{
                texture, {}, render::GraphLoadAction::Clear, ToClear(pass.clear)};
            if (auto added = AddBatchPass(graph, context, pass.content, pass.width, pass.height,
                                          UiMaterialTargetKind::Offscreen, SurfaceTargetFormat,
                                          surface, earlier, earlierTextures, UiSurfacePassName);
                !added) {
                return added;
            }

            continue;
        }

        case UiSurfacePassKind::Blur: {
            if (auto added = AddSurfaceBlurPass(graph, pass, texture, earlier, earlierTextures);
                !added) {
                return added;
            }

            continue;
        }

        case UiSurfacePassKind::Scene:
            break;
        }

        // 장면 기록은 이번 프레임의 현재 집합으로 자기 파이프라인을 만든다(UI 재빌드에 실패해 옛
        // 집합을 붙잡고 있어도 Retire된 집합으로 새 파이프라인을 만들지 않게).
        render::ShaderSet* current = resources_ ? resources_->Shaders() : nullptr;
        UiScenePassContext scene(graph, texture, pass.width, pass.height, pass.clear, context,
                                 *this, current ? *current : *shaders_);
        for (const UiSceneRecord& record : pass.scenes) {
            record.Record(scene);
        }

        if (!scene.TargetWritten()) {
            render::GraphPassAccesses accesses(graph);
            accesses.RenderTarget(texture, render::GraphLoadAction::Clear, ToClear(pass.clear));
            auto added = graph.AddPass(UiSceneClearName, render::GraphPassKind::Raster,
                                       render::GraphPassFlags::HasSideEffects, accesses,
                                       [](render::GraphPassContext&) noexcept {});
            if (!added) {
                return Result<void>::Failure(added.Error());
            }
        }
    }

    // 표면은 이 그래프 밖에서도 읽힌다(같은 프레임의 다른 대상 그래프, 다음 프레임 — 그쪽은 그래프
    // 밖 자원으로 보고 전이를 선언하지 않는다). 그래서 그래프가 끝날 때 셰이더 읽기 상태로 돌려
    // 둔다(import 자원의 export는 마지막 상태만 정한다, RenderGraph 7.4절).
    for (usize index = 0; index < producedCount; ++index) {
        if (auto exported = graph.ExportTexture(producedTextures.Value()[index]); !exported) {
            return Result<void>::Failure(exported.Error());
        }
    }

    BatchTarget batchTarget{};
    batchTarget.clear = ToClear(target.clear);
    if (!target.window.IsNull()) {
        WindowSurface* window = FindWindow(target.window);
        if (!window) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        // 게임 lane의 크기 변경 작업이 실패했거나 아직 반영되지 않았으면 여기서 맞춘다(viewport·
        // CopyPassTarget이 스왑 체인 크기와 같아야 한다). 그래도 실패하면 이 대상만 실패한다.
        // Load(앞 pass가 그린 백버퍼에 이어 그림)면 앞 pass가 이미 옛 크기로 그렸으므로 여기서
        // 바꾸지 않고 거부한다 — 호출자가 장면 pass를 선언하기 전에 크기를 맞춘다.
        if (window->width != target.width || window->height != target.height) {
            if (windowLoad == render::GraphLoadAction::Load) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            if (auto resized = ResizeWindowSurface(target.window, target.width, target.height,
                                                   context.Device());
                !resized) {
                return resized;
            }
        }

        batchTarget.swapChain = window->swapChain;
        batchTarget.load = windowLoad;
    } else {
        auto made = graph.ImportTexture(target.renderTarget, "UiOffscreen");
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        batchTarget.texture = made.Value();
    }

    // 창은 UE 블렌드 식, 오프스크린 대상(캡처·끌기 미리보기)은 premultiplied 합성 식이다(10항).
    // 오프스크린 대상은 RenderTarget 계약상 언제나 보관 형식이므로 보관 묶음으로 그린다.
    const bool offscreen = target.window.IsNull();
    const UiMaterialTargetKind targetKind =
        offscreen ? UiMaterialTargetKind::Offscreen : UiMaterialTargetKind::Window;
    const graphics::PixelFormat targetFormat = offscreen ? SurfaceTargetFormat : format_;
    return AddBatchPass(graph, context, target.batch, target.width, target.height, targetKind,
                        targetFormat, batchTarget, producedTargets.Value().Slice(0, producedCount),
                        producedTextures.Value().Slice(0, producedCount), UiTargetPassName);
}

Result<void> UiLaneRenderer::AddBatchToScene(UiScenePassContext& scene,
                                             const UiFrameBatch& batch) noexcept {
    if (!IsOpen()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const BatchTarget target{scene.Target(), {}, scene.TargetLoad(), ToClear(scene.Clear())};
    // 장면 대상은 premultiplied 합성 표면이 아니라 창 식이다(41.11절 b3b 5항).
    auto added = AddBatchPass(scene.Graph(), scene.Lane(), batch, scene.Width(), scene.Height(),
                              UiMaterialTargetKind::Window, SurfaceTargetFormat, target, {}, {},
                              UiScenePassName);
    if (added) {
        scene.MarkTargetWritten();
    }

    return added;
}

void UiLaneRenderer::Render(render::RenderFrameContext& context, UiFramePacket& packet) noexcept {
    if (!IsOpen()) {
        context.ReportFailure(ErrorCode::NotReady);
        return;
    }

    // 감시 재컴파일의 셰이더 교체를 프레임 경계에서 받는다(ShaderSystem 16.3절 SSD76). UI
    // 파이프라인은 캐시를 거치지 않고 장치에 직접 만들므로 캐시는 넘기지 않는다.
    // 다시 만들기에 실패하면 옛 파이프라인(lease로 붙잡은 옛 집합)으로 계속 그리고, 같은 집합은
    // 다음 교체까지 다시 시도하지 않는다(계획 14.1절 "hot reload 실패 시 이전 검증 버전 유지").
    if (resources_) {
        if (resources_->ApplyShaderUpdates(nullptr)) {
            failedShaders_ = nullptr;
        }

        render::ShaderSet* current = resources_->Shaders();
        if (current && current != shaders_ && current != failedShaders_) {
            if (auto reloaded = ReloadShaders(context.Device(), *current); !reloaded) {
                failedShaders_ = current;
                Log::Error(LogUiLane,
                           "The UI pipelines could not be rebuilt after a shader swap; the "
                           "previous shaders stay in use: {Error}",
                           ErrorCodeName(reloaded.Error()));
            }
        }
    }

    for (UiFrameTarget& target : packet.Targets()) {
        // 대상마다 그래프 하나다: 한 대상의 실패가 다른 대상(창)을 멈추지 않는다(18.2절).
        render::RenderGraph graph(render::MakeRenderGraphDesc(context, *pool_));
        auto executed = AddPasses(graph, context, target);
        if (executed) {
            executed = graph.Execute();
        }

        if (!executed) {
            ++stats_.targetsFailed;
            Log::Warning(LogUiLane, "A UI draw target failed: {Error} ({Detail})",
                         ErrorCodeName(executed.Error()), graph.LastError());
            continue;
        }

        ++stats_.graphsExecuted;
    }
}

} // namespace rocks::ui
