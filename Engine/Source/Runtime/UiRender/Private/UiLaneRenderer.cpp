#include <UiRender/UiLaneRenderer.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Graphics/ConstantBuffer.h>
#include <RenderBase/EngineShaderHost.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/FullscreenPass.h>
#include <RenderBase/PipelineCreationFrame.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <TraceCapture/TraceCpuScope.h>
#include <UiRender/BackdropBlurPlan.h>
#include <UiRender/DrawBatchRenderer.h>
#include <UiRender/GlassShading.h>
#include <UiRender/UiScenePassContext.h>
#include <UiRender/UiDistanceFieldConstants.h>
#include <UiRender/UiRoundedBoxConstants.h>
#include <UiRender/UiShaderTypes.h>

#include "UiBlendPipelines.h"
#include "UiMaterialGpu.h"
#include "UiTargetSpace.h"

namespace rocks::ui {

namespace {

constexpr LogCategory LogUiLane{"UiRender"};

// 배경 흐림 캡처 텍스처 cache 크기다(대상 크기마다 하나 — 창·보관 표면 크기 수만큼 생긴다).
constexpr usize MaxBackdropTextures = 8;

// 렌더 lane UI CPU 구간이다(Docs/Design/UiToolkit 50.2절 — 예산 측정이 trace에서 읽는다): 프레임
// 전체, 대상마다 그래프 짓기, 그래프 실행(pass 기록 구간은 RenderGraph가 그 아래에 남기고, 나머지는
// 장치 프레임 시작·제출·present다).
TraceScopeName UiLaneRenderName("UiLaneRender");
TraceScopeName UiLaneBuildName("UiLaneBuild");
TraceScopeName UiLaneExecuteName("UiLaneExecute");
TraceScopeName UiSurfacePassName("UiSurface");
TraceScopeName UiTargetPassName("UiTarget");
TraceScopeName UiSceneClearName("UiSceneClear");
TraceScopeName UiScenePassName("UiSceneBatch");
TraceScopeName UiRenderTargetPassName("UiRenderTarget");
TraceScopeName UiBlurPassName("UiBlur");

bool IsBackdropOperation(PaintOperation operation) noexcept {
    return operation == PaintOperation::BlurBackdrop || operation == PaintOperation::BlurToBuffer;
}

// 구간 경계가 되는 명령이다(흐림·유리 — 18.9절 1·43.5절 3).
bool IsSplitOperation(PaintOperation operation) noexcept {
    return IsBackdropOperation(operation) || operation == PaintOperation::Glass;
}

// 대상 형식에 쓸 지우기 색이다(감마 대상이면 rgb를 부호화한다 — 53.8절 4항).
graphics::ClearColor ToClear(LinearColor color, graphics::PixelFormat format) noexcept {
    const LinearColor encoded = detail::EncodeForTarget(color, format);
    return {encoded.r, encoded.g, encoded.b, encoded.a};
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

// 구간 pass가 합성하는 흐림·유리다(구간 첫 명령 — valid가 아니면 합성 없음). result가 없으면 원본
// 배경을 읽는다.
struct BlurComposite {
    bool valid = false;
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

// 8 bit stencil의 최대 기준 값이다. zone 목록이 이를 넘기면 구간을 나눠 stencil Clear로 다시
// 시작한다(45.7절 SH-F4 — UE와 같다).
constexpr uint32 MaxStencilValue = 255;
// zone 사각형 하나의 정점·index 수다.
constexpr uint32 ZoneVertexCount = 4;
constexpr uint32 ZoneIndexCount = 6;
// 구간 pass가 아직 stencil 기준 값을 주지 않았다는 표지다.
constexpr uint32 NoStencilReference = NumericLimits<uint32>::Max();

TraceScopeName UiWindowRestoreName("UiWindowRestore");
TraceScopeName UiWindowPresentName("UiWindowPresent");

// stencil pass에서 그리는 고정 파이프라인 종류다(45.7절 SH-F4 — 흐림 사슬 둘은 stencil 대상에
// 그리지 않는다).
enum class DrawKind : uint8 {
    Solid,
    Image,
    GammaImage,
    Mask,
    Retained,
    GammaRetained,
    AlphaMask,
    Rounded,
    RoundedImage,
    GammaRoundedImage,
    Line,
    SdfText,
    MsdfText,
    Blur,
    Glass,
    Count
};

constexpr usize DrawKindCount = static_cast<usize>(DrawKind::Count);
// stencil 변형 배열의 모드 칸이다(Ignore, Equal).
constexpr usize StencilVariantCount = 2;

using CreateDrawPipeline = Result<graphics::PipelineHandle> (*)(graphics::Device&,
                                                                render::ShaderSet&,
                                                                const UiPipelineTarget&,
                                                                const UiPipelineStencil&) noexcept;
// DrawKind 순서다.
constexpr CreateDrawPipeline DrawCreators[DrawKindCount] = {
    &DrawBatchRenderer::CreateSolidPipeline,
    &DrawBatchRenderer::CreateImagePipeline,
    &DrawBatchRenderer::CreateGammaImagePipeline,
    &DrawBatchRenderer::CreateMaskPipeline,
    &DrawBatchRenderer::CreateRetainedPipeline,
    &DrawBatchRenderer::CreateGammaRetainedPipeline,
    &DrawBatchRenderer::CreateAlphaMaskPipeline,
    &DrawBatchRenderer::CreateRoundedBoxPipeline,
    &DrawBatchRenderer::CreateRoundedImagePipeline,
    &DrawBatchRenderer::CreateGammaRoundedImagePipeline,
    &DrawBatchRenderer::CreateLinePipeline,
    &DrawBatchRenderer::CreateSdfTextPipeline,
    &DrawBatchRenderer::CreateMsdfTextPipeline,
    &DrawBatchRenderer::CreateBlurPipeline,
    &DrawBatchRenderer::CreateGlassPipeline};

// 텍스처 읽기 방식의 그리기 종류다. 감마 렌더 타깃을 색으로 읽으면 Gamma 종류를 고른다. 회색
// 그림(BlendDrawOf가 먼저 고른다)과 모르는 값(계약 위반)은 Count다.
DrawKind KindForTexture(const UiFrameTexture& texture) noexcept {
    switch (texture.sampling) {
    case UiTextureSampling::Mask:
        return DrawKind::Mask;
    case UiTextureSampling::Premultiplied:
        return texture.gammaSource ? DrawKind::GammaRetained : DrawKind::Retained;
    case UiTextureSampling::AlphaMask:
        return DrawKind::AlphaMask;
    case UiTextureSampling::Image:
        return texture.gammaSource ? DrawKind::GammaImage : DrawKind::Image;
    case UiTextureSampling::Grayscale:
        break;
    }

    return DrawKind::Count;
}

// 명령의 파이프라인을 어디서 얻는지다.
enum class DrawPipeline : uint8 {
    // Open이 만든 DrawKind의 것이다.
    Prepared,
    // 처음 그릴 때 만드는 것이다(UiBlendPipelines).
    OnFirstUse,
    // 그릴 수 없는 조합이다(계약 위반).
    None
};

// index번 명령의 파이프라인을 얻는 곳이다. OnFirstUse면 draw가 그 종류다. 알파를 미리 곱한 표면은
// 기본 방법으로만, 직각 상자로만 그린다.
DrawPipeline BlendDrawOf(const UiFrameBatch& batch, usize index,
                         detail::UiBlendDraw& draw) noexcept {
    const DrawCommand& command = batch.commands[index];
    const bool blended = command.blend != PaintBlend::Translucent;
    const bool textured = !command.resource.IsNull();
    if (blended && command.roundedBox) {
        return DrawPipeline::None;
    }

    if (!blended && (!textured || !command.material.IsNull() || command.line ||
                     command.operation != PaintOperation::Draw ||
                     command.distanceField.mode != PaintDistanceFieldMode::None)) {
        return DrawPipeline::Prepared;
    }

    draw = {.blend = command.blend, .source = UiBlendSource::Color, .rounded = command.roundedBox};
    if (!textured) {
        return DrawPipeline::OnFirstUse;
    }

    const UiFrameTexture& texture = batch.textures[index];
    switch (texture.sampling) {
    case UiTextureSampling::Image:
        draw.source = texture.gammaSource ? UiBlendSource::GammaImage : UiBlendSource::Image;
        return blended ? DrawPipeline::OnFirstUse : DrawPipeline::Prepared;
    case UiTextureSampling::Mask:
        draw.source = UiBlendSource::Coverage;
        return blended || command.roundedBox ? DrawPipeline::OnFirstUse : DrawPipeline::Prepared;
    case UiTextureSampling::Grayscale:
        draw.source = UiBlendSource::Grayscale;
        return DrawPipeline::OnFirstUse;
    case UiTextureSampling::Premultiplied:
    case UiTextureSampling::AlphaMask:
        break;
    }

    return blended ? DrawPipeline::None : DrawPipeline::Prepared;
}

// 그림을 곱하는 둥근 상자의 그리기 종류다. 한 채널 텍스처는 BlendDrawOf가 먼저 고른다.
// premultiplied 표면(계약 위반)은 Count다(흰 상자로 조용히 그리지 않는다).
DrawKind RoundedKindForTexture(const UiFrameTexture& texture) noexcept {
    if (texture.sampling != UiTextureSampling::Image) {
        return DrawKind::Count;
    }

    return texture.gammaSource ? DrawKind::GammaRoundedImage : DrawKind::RoundedImage;
}

// 거리장 모드의 그리기 종류다. 모르는 값(계약 위반)은 Count다.
DrawKind DistanceFieldDrawKind(PaintDistanceFieldMode mode) noexcept {
    switch (mode) {
    case PaintDistanceFieldMode::Sdf:
        return DrawKind::SdfText;
    case PaintDistanceFieldMode::Msdf:
        return DrawKind::MsdfText;
    case PaintDistanceFieldMode::None:
        break;
    }

    return DrawKind::Count;
}

// index번 명령이 쓰는 그리기 종류다(DrawPipeline::Prepared일 때). 모르는 읽기 방식은 Count다.
DrawKind DrawKindOf(const UiFrameBatch& batch, usize index) noexcept {
    const DrawCommand& command = batch.commands[index];
    if (command.operation == PaintOperation::Glass) {
        return DrawKind::Glass;
    }

    if (IsBackdropOperation(command.operation)) {
        return DrawKind::Blur;
    }

    const bool textured = command.material.IsNull() && !command.resource.IsNull();
    if (command.roundedBox) {
        return textured ? RoundedKindForTexture(batch.textures[index]) : DrawKind::Rounded;
    }

    if (command.line) {
        return DrawKind::Line;
    }

    if (!textured) {
        return DrawKind::Solid;
    }

    // 거리장 글자는 텍스처 읽기 방식 대신 명령의 거리장 모드로 고른다(단일 채널 거리장은 비트맵
    // 글리프와 같은 R8 페이지에 있다 — 49.2절 UO1a).
    return command.distanceField.mode != PaintDistanceFieldMode::None
               ? DistanceFieldDrawKind(command.distanceField.mode)
               : KindForTexture(batch.textures[index]);
}

// 명령 하나의 zone 쓰기 계획이다. 구간 pass는 병렬로 기록될 수 있어 기록 전에 정한다.
struct ZoneStep {
    // 이 명령 앞에서 zone 목록을 쓴다(첫 zone Replace, 나머지 IncrementSaturate).
    bool write = false;
    // 목록의 시작 값이다(첫 zone 기준 값 = base + 1).
    uint32 base = 0;
    // Equal 기준 값이다(base + zone 수).
    uint32 reference = 0;
    // zone 버퍼 안 첫 index와 zone 수다.
    uint32 firstIndex = 0;
    uint32 zoneCount = 0;
};

// 회전 clip stencil의 깊이·stencil 형식이다(45.7절 SH-F4b 8항). 없으면 Unknown이다.
graphics::PixelFormat ChooseClipStencilFormat(const graphics::Device& device) noexcept {
    for (const graphics::PixelFormat format :
         {graphics::PixelFormat::D24UnormS8Uint, graphics::PixelFormat::D32FloatS8Uint}) {
        if (graphics::HasPixelFormatCaps(device.GetPixelFormatCaps(format),
                                         graphics::PixelFormatCaps::DepthStencil)) {
            return format;
        }
    }

    return graphics::PixelFormat::Unknown;
}

} // namespace

struct UiLaneRenderer::Pipelines {
    graphics::PipelineHandle solid{};
    graphics::PipelineHandle image{};
    graphics::PipelineHandle gammaImage{};
    graphics::PipelineHandle mask{};
    graphics::PipelineHandle retained{};
    graphics::PipelineHandle gammaRetained{};
    graphics::PipelineHandle alphaMask{};
    graphics::PipelineHandle rounded{};
    graphics::PipelineHandle roundedImage{};
    graphics::PipelineHandle gammaRoundedImage{};
    graphics::PipelineHandle line{};
    graphics::PipelineHandle sdfText{};
    graphics::PipelineHandle msdfText{};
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
    // 이 묶음의 색 대상 형식이다.
    graphics::PixelFormat format = graphics::PixelFormat::Unknown;
    // 게임의 render target 묶음이다: 쓰는 것만 처음 그릴 때 만들고, 만들지 못한 것은 셰이더를 바꿀
    // 때까지 다시 만들지 않는다. 칸은 [stencil 없음, Ignore, Equal][그리기 종류]다.
    bool onDemand = false;
    bool drawFailed[StencilVariantCount + 1][DrawKindCount]{};
    bool zoneFailed = false;
    // stencil 변형이다(45.7절 SH-F4b — 처음 쓸 때 만든다). [Ignore·Equal][그리기 종류]다.
    graphics::PipelineHandle stencilDraws[StencilVariantCount][DrawKindCount]{};
    // zone 쓰기(첫 zone Replace, 나머지 IncrementSaturate — 색 쓰기 끔)다.
    graphics::PipelineHandle zoneFirst{};
    graphics::PipelineHandle zoneNext{};
    // 섞는 방법을 고른 그리기다(처음 쓸 때 만든다).
    detail::UiBlendPipelines blends;
    // 창 zone 프레임의 복사다(창 묶음만): 중간 텍스처를 스왑 체인에(깊이 없음), 백버퍼 사본을 중간
    // 텍스처 첫 구간에(Ignore 변형).
    graphics::PipelineHandle presentCopy{};
    graphics::PipelineHandle presentCopyStencil{};
    uint32 presentSourceSlot = graphics::MaxResourceSlots;
    bool stencilBuilt = false;
    // 만들기에 실패했다(셰이더 교체까지 다시 만들지 않는다).
    bool stencilFailed = false;

    struct Backdrop {
        graphics::TextureHandle texture{};
        uint32 width = 0;
        uint32 height = 0;
        // 마지막으로 쓴 그래프 세대다(같은 그래프가 쓴 칸은 교체하지 않는다).
        uint64 generation = 0;
    };

    Backdrop backdrops[MaxBackdropTextures]{};
    usize nextBackdrop = 0;

    // kind 그리기의 mode 파이프라인을 두는 칸이다. 모르는 종류(Count — 계약 위반)는 null이다.
    template <typename Self>
    static auto SlotOf(Self& self, DrawKind kind, UiStencilMode mode) noexcept
        -> decltype(&self.solid) {
        if (kind == DrawKind::Count) {
            return nullptr;
        }

        if (mode == UiStencilMode::Ignore || mode == UiStencilMode::Equal) {
            return &self.stencilDraws[mode == UiStencilMode::Equal ? 1 : 0]
                                     [static_cast<usize>(kind)];
        }

        switch (kind) {
        case DrawKind::Solid:
            return &self.solid;
        case DrawKind::Image:
            return &self.image;
        case DrawKind::GammaImage:
            return &self.gammaImage;
        case DrawKind::Mask:
            return &self.mask;
        case DrawKind::Retained:
            return &self.retained;
        case DrawKind::GammaRetained:
            return &self.gammaRetained;
        case DrawKind::AlphaMask:
            return &self.alphaMask;
        case DrawKind::Rounded:
            return &self.rounded;
        case DrawKind::RoundedImage:
            return &self.roundedImage;
        case DrawKind::GammaRoundedImage:
            return &self.gammaRoundedImage;
        case DrawKind::Line:
            return &self.line;
        case DrawKind::SdfText:
            return &self.sdfText;
        case DrawKind::MsdfText:
            return &self.msdfText;
        case DrawKind::Blur:
            return &self.blur;
        case DrawKind::Glass:
            return &self.glass;
        case DrawKind::Count:
            break;
        }

        return nullptr;
    }

    // 만들지 않은 변형은 빈 handle이다(기록 함수가 그 명령을 그리지 않는다).
    graphics::PipelineHandle Draw(DrawKind kind, UiStencilMode mode) const noexcept {
        const graphics::PipelineHandle* const slot = SlotOf(*this, kind, mode);
        return slot != nullptr ? *slot : graphics::PipelineHandle{};
    }

    // 셰이더가 정한 slot을 옮긴다. 대상 형식과 무관하다.
    void CopySlots(const Pipelines& from) noexcept {
        textureSlot = from.textureSlot;
        backdropSlot = from.backdropSlot;
        blurResultSlot = from.blurResultSlot;
        blurSourceSlot = from.blurSourceSlot;
        glassShapesSlot = from.glassShapesSlot;
        glassBackdropSlot = from.glassBackdropSlot;
        glassResultSlot = from.glassResultSlot;
        glassFieldSlot = from.glassFieldSlot;
    }

    // onDemand 묶음을 비우고 from의 셰이더로 다시 만들 수 있게 한다.
    void Restart(graphics::Device& device, const Pipelines& from) noexcept {
        Retire(device);
        for (auto& modes : drawFailed) {
            for (bool& failed : modes) {
                failed = false;
            }
        }

        zoneFailed = false;
        CopySlots(from);
    }

    // stencil 변형을 모두 Retire하고 처음 쓸 때 다시 만들게 둔다.
    void RetireStencil(graphics::Device& device) noexcept {
        const auto retire = [&device](graphics::PipelineHandle& pipeline) noexcept {
            if (!pipeline.IsNull()) {
                device.Retire(pipeline);
                pipeline = {};
            }
        };
        for (auto& variants : stencilDraws) {
            for (graphics::PipelineHandle& pipeline : variants) {
                retire(pipeline);
            }
        }

        for (graphics::PipelineHandle* pipeline :
             {&zoneFirst, &zoneNext, &presentCopy, &presentCopyStencil}) {
            retire(*pipeline);
        }

        presentSourceSlot = graphics::MaxResourceSlots;
        stencilBuilt = false;
        stencilFailed = false;
    }

    void Retire(graphics::Device& device) noexcept {
        for (graphics::PipelineHandle* pipeline :
             {&solid, &image, &gammaImage, &mask, &retained, &gammaRetained, &alphaMask, &rounded,
              &roundedImage, &gammaRoundedImage, &line, &sdfText, &msdfText, &blur, &blurResample,
              &blurUpsample, &glass}) {
            if (!pipeline->IsNull()) {
                device.Retire(*pipeline);
                *pipeline = {};
            }
        }

        RetireStencil(device);
        blends.Retire(device);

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
        graphics::PipelineHandle* const olds[] = {
            &solid,         &image,     &gammaImage, &mask,         &retained,
            &gammaRetained, &alphaMask, &rounded,    &roundedImage, &gammaRoundedImage,
            &line,          &sdfText,   &msdfText,   &blur,         &blurResample,
            &blurUpsample,  &glass};
        graphics::PipelineHandle* const fresh[] = {&next.solid,        &next.image,
                                                   &next.gammaImage,   &next.mask,
                                                   &next.retained,     &next.gammaRetained,
                                                   &next.alphaMask,    &next.rounded,
                                                   &next.roundedImage, &next.gammaRoundedImage,
                                                   &next.line,         &next.sdfText,
                                                   &next.msdfText,     &next.blur,
                                                   &next.blurResample, &next.blurUpsample,
                                                   &next.glass};
        static_assert(sizeof(olds) == sizeof(fresh), "Adopt must move every pipeline");
        for (usize index = 0; index < sizeof(olds) / sizeof(olds[0]); ++index) {
            if (!olds[index]->IsNull()) {
                device.Retire(*olds[index]);
            }

            *olds[index] = *fresh[index];
            *fresh[index] = {};
        }

        // stencil 변형은 옛 셰이더로 만들었으므로 놓고, 새 셰이더로 처음 쓸 때 다시 만든다(next는
        // 변형을 만들지 않았다).
        RetireStencil(device);
        next.RetireStencil(device);
        blends.Retire(device);
        next.blends.Retire(device);
        format = next.format;
        CopySlots(next);
        if (!next.glassFieldDummy.IsNull()) {
            device.Retire(next.glassFieldDummy);
            next.glassFieldDummy = {};
        }
    }
};

UiLaneRenderer::UiLaneRenderer(Allocator& allocator) noexcept
    : allocator_(allocator), targetPipelines_(allocator), windows_(allocator), results_(allocator),
      outputs_(allocator), captures_(allocator), materials_(allocator) {
}

UiLaneRenderer::~UiLaneRenderer() noexcept = default;

bool UiLaneRenderer::IsOpen() const noexcept {
    return gammaPipelines_.Get() != nullptr;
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
    return detail::IsGammaTargetFormat(format) ? *gammaPipelines_ : *linearPipelines_;
}

UiLaneRenderer::Pipelines* UiLaneRenderer::FindPipelines(const UiPipelineTarget& output) noexcept {
    if (output.encodes) {
        return output.format == detail::GammaTargetFormat ? gammaPipelines_.Get() : nullptr;
    }

    if (output.format == detail::LinearTargetFormat) {
        return linearPipelines_.Get();
    }

    for (UniquePtr<Pipelines>& pipelines : targetPipelines_) {
        if (pipelines->format == output.format) {
            return pipelines.Get();
        }
    }

    return nullptr;
}

Result<void> UiLaneRenderer::BuildPipelineSets(graphics::Device& device, render::ShaderSet& shaders,
                                               UniquePtr<Pipelines>& gamma,
                                               UniquePtr<Pipelines>& linear) noexcept {
    auto first = UniquePtr<Pipelines>::TryMake(allocator_);
    auto second = UniquePtr<Pipelines>::TryMake(allocator_);
    if (!first || !second) {
        return Result<void>::Failure(!first ? first.Error() : second.Error());
    }

    if (auto built = BuildPipelines(device, shaders, detail::GammaTargetFormat, *first.Value());
        !built) {
        return built;
    }

    if (auto built = BuildPipelines(device, shaders, detail::LinearTargetFormat, *second.Value());
        !built) {
        first.Value()->Retire(device);
        return built;
    }

    gamma = Move(first.Value());
    linear = Move(second.Value());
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

    UniquePtr<Pipelines> gamma;
    UniquePtr<Pipelines> linear;
    if (auto built = BuildPipelineSets(device, shaders, gamma, linear); !built) {
        shaders.ReleaseLease();
        return built;
    }

    // 새 묶음이 모두 만들어진 뒤에만 옛 것을 놓는다(배경 텍스처는 그대로 둔다).
    gammaPipelines_->Adopt(device, *gamma);
    linearPipelines_->Adopt(device, *linear);
    for (UniquePtr<Pipelines>& pipelines : targetPipelines_) {
        pipelines->Restart(device, *linearPipelines_);
    }

    RetireColorVision(device);
    RetireHdrComposite(device);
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

    if (!detail::IsUiTargetFormat(format)) {
        Log::Error(LogUiLane,
                   "The UI renderer cannot draw {Format} windows; open it with RGBA8Unorm (gamma "
                   "space blending) or RGBA8UnormSrgb (linear space blending)",
                   graphics::PixelFormatName(format));
        return Result<void>::Failure(ErrorCode::InvalidArgument);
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

    UniquePtr<Pipelines> gamma;
    UniquePtr<Pipelines> linear;
    if (auto built = BuildPipelineSets(device, shaders, gamma, linear); !built) {
        releaseLeases();
        return built;
    }

    auto pool = UniquePtr<render::GraphResourcePool>::TryMake(allocator_, allocator_, device);
    if (!pool) {
        gamma->Retire(device);
        linear->Retire(device);
        releaseLeases();
        return Result<void>::Failure(pool.Error());
    }

    // 회전 clip stencil 형식을 고른다(45.7절 SH-F4b 8항). 없으면 회전 clip을 처음 그릴 때 Error를
    // 한 번 남기고 그 명령을 건너뛴다.
    depthFormat_ = ChooseClipStencilFormat(device);
    if (depthFormat_ != graphics::PixelFormat::Unknown) {
        Log::Info(LogUiLane, "UI rotated clips use the {Format} stencil format",
                  graphics::PixelFormatName(depthFormat_));
    } else {
        Log::Info(LogUiLane, "This device has no D24UnormS8Uint or D32FloatS8Uint depth-stencil "
                             "format; UI rotated clips cannot be drawn");
    }

    stencilUnavailableReported_ = false;
    sceneZonesReported_ = false;
    backdropCapacityReported_ = false;
    shaders_ = &shaders;
    project_ = project;
    builtins_ = builtins;
    failedShaderEpoch_ = 0;
    failedProjectEpoch_ = 0;
    resources_ = nullptr;
    format_ = format;
    pool_ = Move(pool.Value());
    gammaPipelines_ = Move(gamma);
    linearPipelines_ = Move(linear);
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
        CreateDrawPipeline create;
    };
    pipelines.format = format;
    const Creation creations[] = {
        {&pipelines.solid, &DrawBatchRenderer::CreateSolidPipeline},
        {&pipelines.image, &DrawBatchRenderer::CreateImagePipeline},
        {&pipelines.gammaImage, &DrawBatchRenderer::CreateGammaImagePipeline},
        {&pipelines.mask, &DrawBatchRenderer::CreateMaskPipeline},
        {&pipelines.retained, &DrawBatchRenderer::CreateRetainedPipeline},
        {&pipelines.gammaRetained, &DrawBatchRenderer::CreateGammaRetainedPipeline},
        {&pipelines.alphaMask, &DrawBatchRenderer::CreateAlphaMaskPipeline},
        {&pipelines.rounded, &DrawBatchRenderer::CreateRoundedBoxPipeline},
        {&pipelines.roundedImage, &DrawBatchRenderer::CreateRoundedImagePipeline},
        {&pipelines.gammaRoundedImage, &DrawBatchRenderer::CreateGammaRoundedImagePipeline},
        {&pipelines.line, &DrawBatchRenderer::CreateLinePipeline},
        {&pipelines.sdfText, &DrawBatchRenderer::CreateSdfTextPipeline},
        {&pipelines.msdfText, &DrawBatchRenderer::CreateMsdfTextPipeline},
        {&pipelines.blur, &DrawBatchRenderer::CreateBlurPipeline},
        {&pipelines.blurResample, &DrawBatchRenderer::CreateBlurResamplePipeline},
        {&pipelines.blurUpsample, &DrawBatchRenderer::CreateBlurUpsamplePipeline},
        {&pipelines.glass, &DrawBatchRenderer::CreateGlassPipeline}};
    for (const Creation& creation : creations) {
        auto created = creation.create(device, shaders, format, {});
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
    auto roundedImage = UiPixelTextureSlot(shaders, UiRoundedImagePixelType, UiTextureName);
    auto sdfText = UiPixelTextureSlot(shaders, UiSdfTextPixelType, UiTextureName);
    auto msdfText = UiPixelTextureSlot(shaders, UiMsdfTextPixelType, UiTextureName);
    auto blur = UiPixelTextureSlot(shaders, UiBlurPixelType, UiBackdropName);
    auto blurResult = UiPixelTextureSlot(shaders, UiBlurPixelType, UiBlurResultName);
    auto resampleSource = UiPixelTextureSlot(shaders, UiBlurResamplePixelType, UiBlurSourceName);
    auto upsampleSource = UiPixelTextureSlot(shaders, UiBlurUpsamplePixelType, UiBlurSourceName);
    auto glassBackdrop = UiPixelTextureSlot(shaders, UiGlassPixelType, UiBackdropName);
    auto glassResult = UiPixelTextureSlot(shaders, UiGlassPixelType, UiBlurResultName);
    for (const Result<uint32>* slot :
         {&image, &mask, &retained, &alphaMask, &roundedImage, &sdfText, &msdfText, &blur,
          &blurResult, &resampleSource, &upsampleSource, &glassBackdrop, &glassResult}) {
        if (!*slot) {
            return fail(slot->Error());
        }
    }

    // 사슬 두 셰이더는 입력 하나(UiBlurSource)를 같은 slot에 선언해야 한다(같은 묶기 코드를 쓴다).
    // 유리는 자기 slot을 따로 묶는다 — 상수 버퍼가 있어 Vulkan에서 텍스처 binding이 밀린다(43.8절
    // 15).
    if (mask.Value() != image.Value() || retained.Value() != image.Value() ||
        alphaMask.Value() != image.Value() || roundedImage.Value() != image.Value() ||
        sdfText.Value() != image.Value() || msdfText.Value() != image.Value() ||
        upsampleSource.Value() != resampleSource.Value()) {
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

bool UiLaneRenderer::PrepareStencilPipelines(graphics::Device& device,
                                             Pipelines& pipelines) noexcept {
    if (pipelines.stencilBuilt || pipelines.stencilFailed) {
        return pipelines.stencilBuilt;
    }

    const auto fail = [&](const char* what, ErrorCode error) noexcept {
        pipelines.RetireStencil(device);
        pipelines.stencilFailed = true;
        Log::Error(
            LogUiLane,
            "UI stencil clip pipelines for the {Format} target could not be created ({What}: "
            "{Error}); commands clipped by rotated clips are skipped until the UI shaders "
            "are reloaded",
            graphics::PixelFormatName(pipelines.format), what, ErrorCodeName(error));
        return false;
    };
    const UiStencilMode modes[StencilVariantCount] = {UiStencilMode::Ignore, UiStencilMode::Equal};
    for (usize mode = 0; mode < StencilVariantCount; ++mode) {
        for (usize kind = 0; kind < DrawKindCount; ++kind) {
            auto created = DrawCreators[kind](device, *shaders_, pipelines.format,
                                              {modes[mode], depthFormat_});
            if (!created) {
                return fail("draw variant", created.Error());
            }

            pipelines.stencilDraws[mode][kind] = created.Value();
        }
    }

    auto first = DrawBatchRenderer::CreateSolidPipeline(device, *shaders_, pipelines.format,
                                                        {UiStencilMode::WriteFirst, depthFormat_});
    if (!first) {
        return fail("first zone write", first.Error());
    }

    pipelines.zoneFirst = first.Value();
    auto next = DrawBatchRenderer::CreateSolidPipeline(device, *shaders_, pipelines.format,
                                                       {UiStencilMode::WriteNext, depthFormat_});
    if (!next) {
        return fail("zone write", next.Error());
    }

    pipelines.zoneNext = next.Value();

    // 창 묶음만 zone 프레임 복사 pipeline을 가진다(45.7절 SH-F4b 3항).
    if (pipelines.format == format_) {
        auto copy =
            DrawBatchRenderer::CreatePresentCopyPipeline(device, *shaders_, pipelines.format);
        if (!copy) {
            return fail("present copy", copy.Error());
        }

        pipelines.presentCopy = copy.Value();
        auto restore = DrawBatchRenderer::CreatePresentCopyPipeline(
            device, *shaders_, pipelines.format, {UiStencilMode::Ignore, depthFormat_});
        if (!restore) {
            return fail("backbuffer restore copy", restore.Error());
        }

        pipelines.presentCopyStencil = restore.Value();
        auto slot = UiPixelTextureSlot(*shaders_, render::CopyTexturePixelType,
                                       render::CopyTextureSourceName);
        if (!slot) {
            return fail("present copy source slot", slot.Error());
        }

        pipelines.presentSourceSlot = slot.Value();
    }

    pipelines.stencilBuilt = true;
    return true;
}

void UiLaneRenderer::Close(graphics::Device& device) noexcept {
    for (const WindowSurface& window : windows_) {
        if (!window.swapChain.IsNull()) {
            device.Retire(window.swapChain);
        }
    }

    windows_.Clear();
    {
        platform::LockGuard lock(resultGate_);
        outputs_.Clear();
    }

    if (pool_) {
        pool_->Clear();
        pool_.Reset();
    }

    for (UniquePtr<Pipelines>* pipelines : {&gammaPipelines_, &linearPipelines_}) {
        if (*pipelines) {
            (*pipelines)->Retire(device);
            pipelines->Reset();
        }
    }

    for (UniquePtr<Pipelines>& pipelines : targetPipelines_) {
        pipelines->Retire(device);
    }

    targetPipelines_.Clear();
    RetireColorVision(device);
    RetireHdrComposite(device);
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
    failedShaderEpoch_ = 0;
    failedProjectEpoch_ = 0;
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

    WindowSurface window;
    window.id = id;
    window.swapChain = created.Value();
    window.width = desc.width;
    window.height = desc.height;
    window.colorSpace = desc.colorSpace;
    return windows_.TryPushBack(window);
}

Result<void> UiLaneRenderer::ResizeWindowSurface(UiWindowSurfaceId id, uint32 width, uint32 height,
                                                 graphics::Device& device) noexcept {
    WindowSurface* window = FindWindow(id);
    if (!window) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (window->width == width && window->height == height && !window->needsRebuild) {
        return Result<void>::Success();
    }

    ReleaseUnfinishedPair(*window, device);
    // 실패하면 백버퍼가 없다. 앞 크기로 돌아와도 다시 만들게 한다.
    window->needsRebuild = true;
    if (auto resized = device.ResizeSwapChain(window->swapChain, width, height); !resized) {
        return resized;
    }

    window->needsRebuild = false;
    window->width = width;
    window->height = height;
    // 크기를 바꾸며 다른 화면으로 갔을 수 있다.
    window->displayStale = true;
    return Result<void>::Success();
}

void UiLaneRenderer::DestroyWindowSurface(UiWindowSurfaceId id, graphics::Device& device) noexcept {
    for (usize index = 0; index < windows_.Size(); ++index) {
        if (windows_[index].id == id) {
            ReleaseUnfinishedPair(windows_[index], device);
            device.Retire(windows_[index].swapChain);
            (void)windows_.TryRemoveAtSwap(index);
            platform::LockGuard lock(resultGate_);
            for (usize output = 0; output < outputs_.Size(); ++output) {
                if (outputs_[output].id == id) {
                    (void)outputs_.TryRemoveAtSwap(output);
                    break;
                }
            }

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
        // 흐림 대상과 회전 clip 창 복원이 같은 칸을 쓴다. 그 pass(창 프레임이면 창 전체)가 그려지지
        // 않으므로 원인을 한 번 남긴다.
        if (!backdropCapacityReported_) {
            backdropCapacityReported_ = true;
            Log::Error(LogUiLane,
                       "All {Count} UI backdrop textures are in use by differently sized targets "
                       "in this graph; the {Width}x{Height} pass that needs one is not drawn. "
                       "Later failures are not logged",
                       MaxBackdropTextures, width, height);
        }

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

namespace {

// batch가 읽는 텍스처 가운데 이 그래프에 이미 들어온 것이다(겹치지 않는다). 자기가 그리는 대상은
// 뺀다 — 한 pass가 같은 텍스처를 읽으면서 쓴다고 선언하면 그래프가 프레임 전체를 거절한다.
Result<Span<const render::GraphTexture>>
FindImportedReads(render::RenderGraph& graph, const UiFrameBatch& batch,
                  Span<const detail::UiMaterialBinding*> materials,
                  render::GraphTexture target) noexcept {
    using ResultType = Result<Span<const render::GraphTexture>>;
    usize capacity = 0;
    for (const UiFrameTexture& texture : batch.textures) {
        capacity += texture.external ? 1 : 0;
    }

    for (const detail::UiMaterialBinding* material : materials) {
        capacity += material != nullptr ? material->textureCount : 0;
    }

    if (capacity == 0) {
        return ResultType::Success({});
    }

    auto reads = graph.Arena().TryNewArray<render::GraphTexture>(capacity);
    if (!reads) {
        return ResultType::Failure(reads.Error());
    }

    usize count = 0;
    const auto add = [&](render::RenderHandle handle) noexcept {
        const render::GraphTexture texture = graph.FindImportedTexture(handle);
        bool isKnown = texture.IsNull() || texture == target;
        for (usize index = 0; !isKnown && index < count; ++index) {
            isKnown = reads.Value()[index] == texture;
        }

        if (!isKnown) {
            reads.Value()[count++] = texture;
        }
    };
    for (const UiFrameTexture& texture : batch.textures) {
        if (texture.external) {
            add(texture.handle);
        }
    }

    for (const detail::UiMaterialBinding* material : materials) {
        for (uint32 index = 0; material != nullptr && index < material->textureCount; ++index) {
            add(material->textures[index].handle);
        }
    }

    return ResultType::Success(Span<const render::GraphTexture>(reads.Value().Data(), count));
}

} // namespace

Result<void> UiLaneRenderer::AddBatchPass(
    render::RenderGraph& graph, render::RenderLaneContext& context, const UiFrameBatch& batch,
    uint32 width, uint32 height, UiMaterialTargetKind targetKind, const UiPipelineTarget& output,
    const BatchTarget& target, Span<const render::RenderHandle> producedTargets,
    Span<const render::GraphTexture> producedTextures, TraceScopeName& name) noexcept {
    // 맞는 묶음이 없는 대상에는 아무 묶음으로나 그리지 않고 거부한다(53.8절 4항).
    const graphics::PixelFormat format = output.format;
    Pipelines* const found = FindPipelines(output);
    if (found == nullptr) {
        Log::Error(LogUiLane,
                   "No UI pipelines were made for a pass target of pixel format {Format}",
                   graphics::PixelFormatName(format));
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Pipelines& pipelines = *found;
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

    // 회전 clip(zone) 명령이 있으면 stencil pass로 그린다(45.7절 SH-F4b). 장면 대상은 stencil
    // 경로가 없어 경계 상자 scissor로만 자른다. 깊이·stencil 형식이나 변형 파이프라인이 없으면 zone
    // 명령을 그리지 않는다(셋 다 Error 한 번 — 조용히 clip 없이 그리지 않는다).
    usize zonedCommands = 0;
    for (const DrawCommand& command : batch.commands) {
        zonedCommands += command.clipZoneCount != 0 ? 1 : 0;
    }

    bool stencil = false;
    bool skipZones = false;
    if (draws && zonedCommands != 0) {
        if (!target.stencil) {
            if (!sceneZonesReported_) {
                Log::Error(LogUiLane,
                           "A UI scene batch has {Count} commands clipped by rotated clips; scene "
                           "batches have no stencil path, so they are clipped to the clip bounds "
                           "only",
                           zonedCommands);
                sceneZonesReported_ = true;
            }
        } else if (depthFormat_ == graphics::PixelFormat::Unknown) {
            skipZones = true;
            if (!stencilUnavailableReported_) {
                Log::Error(LogUiLane,
                           "UI commands clipped by rotated clips are skipped: this device has no "
                           "D24UnormS8Uint or D32FloatS8Uint depth-stencil format");
                stencilUnavailableReported_ = true;
            }
        } else {
            // render target 묶음은 쓰는 변형만 AddTargetBatch가 이미 만들었다.
            stencil = pipelines.onDemand || PrepareStencilPipelines(device, pipelines);
            skipZones = !stencil;
        }
    }

    if (skipZones) {
        stats_.clipZoneCommandsSkipped += zonedCommands;
    }

    // 처음 쓰는 파이프라인을 기록 전에 만든다(Docs/Design/ScreenCanvas 5.3절).
    for (usize index = 0; draws && index < batch.commands.Size(); ++index) {
        const DrawCommand& command = batch.commands[index];
        detail::UiBlendDraw draw;
        const bool zoned = command.clipZoneCount != 0;
        if (BlendDrawOf(batch, index, draw) != DrawPipeline::OnFirstUse || (zoned && skipZones)) {
            continue;
        }

        UiPipelineStencil variant;
        if (stencil) {
            variant = {zoned ? UiStencilMode::Equal : UiStencilMode::Ignore, depthFormat_};
        }

        pipelines.blends.Prepare(device, *shaders_, output, draw, variant);
    }

    // 머티리얼 명령의 묶기 값(파이프라인·상수·장치 텍스처)을 기록 전에 푼다(41.11절 8항).
    Span<const detail::UiMaterialBinding*> materials;
    if (target.materials != nullptr) {
        materials = *target.materials;
    } else {
        auto resolvedMaterials =
            ResolveMaterials(graph, device, batch, targetKind, output,
                             stencil ? depthFormat_ : graphics::PixelFormat::Unknown);
        if (!resolvedMaterials) {
            return Result<void>::Failure(resolvedMaterials.Error());
        }

        materials = resolvedMaterials.Value();
    }

    auto importedReads = FindImportedReads(graph, batch, materials, target.texture);
    if (!importedReads) {
        return Result<void>::Failure(importedReads.Error());
    }

    // 같은 그래프의 표면 pass가 그린 타깃을 읽으면 읽기 접근을 선언한다(전이). 이 그래프에 이미
    // 들어온 바깥 텍스처(같은 프레임에 장면이 그린 render target — RenderTargetTexture 6.1절)도
    // 같다. 그 밖의 텍스처(정적 이미지·post buffer)는 그래프 밖 자원이다(18.4절 pass 안 캡처 규칙).
    // 머티리얼 텍스처도 같다. 흐림 지점에서 나눈 구간 pass(18.9절 1)는 모두 같은 버퍼·읽기를
    // 선언한다.
    const auto declareReads = [&](render::GraphPassAccesses& accesses) noexcept {
        if (draws) {
            accesses.Buffer(vertices, graphics::ResourceAccess::VertexOrIndex)
                .Buffer(indices, graphics::ResourceAccess::VertexOrIndex);
        }

        for (const render::GraphTexture texture : importedReads.Value()) {
            accesses.Texture(texture, graphics::ResourceAccess::SrvGraphics);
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

    // zone 쓰기 계획을 정한다(45.7절 SH-F4 — UE와 같다). 명령의 zone 목록이 직전 zone 명령과
    // 다르면 쓴다: 첫 zone Replace(base + 1), 나머지 IncrementSaturate, 그 뒤 명령은 Equal(base +
    // zone 수). base는 목록마다 zone 수만큼 오르고 255를 넘기면 그 명령에서 구간을 나눠 stencil
    // Clear로 0부터 다시 센다(restarts).
    Span<ZoneStep> zoneSteps;
    Span<usize> restarts;
    usize restartCount = 0;
    // 쓴 zone 목록 수다. 기록이 모두 성공한 뒤에만 통계에 더한다.
    uint32 zoneLists = 0;
    render::GraphBuffer zoneVertices{};
    render::GraphBuffer zoneIndices{};
    render::GraphTexture depthTexture{};
    if (stencil) {
        auto steps = graph.Arena().TryNewArray<ZoneStep>(batch.commands.Size());
        auto points = graph.Arena().TryNewArray<usize>(batch.commands.Size());
        if (!steps || !points) {
            return Result<void>::Failure(!steps ? steps.Error() : points.Error());
        }

        zoneSteps = steps.Value();
        restarts = points.Value();
        uint32 nextBase = 0;
        uint32 reference = 0;
        uint32 zoneTotal = 0;
        uint32 lastFirst = 0;
        uint32 lastCount = 0;
        for (usize index = 0; index < batch.commands.Size(); ++index) {
            const DrawCommand& command = batch.commands[index];
            ZoneStep& step = zoneSteps[index];
            step = {};
            if (command.clipZoneCount == 0) {
                continue;
            }

            // zone 범위는 batch 배열 안이다(DrawBatch가 보장 — 어긋난 packet은 계약 위반).
            if (static_cast<usize>(command.clipZoneFirst) + command.clipZoneCount >
                    batch.clipZones.Size() ||
                command.clipZoneCount > MaxStencilValue) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            if (lastCount == 0 || command.clipZoneFirst != lastFirst ||
                command.clipZoneCount != lastCount) {
                if (nextBase + command.clipZoneCount > MaxStencilValue) {
                    restarts[restartCount++] = index;
                    nextBase = 0;
                }

                step.write = true;
                step.base = nextBase;
                step.firstIndex = zoneTotal * ZoneIndexCount;
                step.zoneCount = command.clipZoneCount;
                reference = nextBase + command.clipZoneCount;
                nextBase = reference;
                zoneTotal += command.clipZoneCount;
                lastFirst = command.clipZoneFirst;
                lastCount = command.clipZoneCount;
                ++zoneLists;
            }

            step.reference = reference;
        }

        // zone 사각형 정점(대상 화소 좌표 — UiSolid 화면 변환)과 index다.
        auto quadVertices =
            graph.Arena().TryNewArray<DrawVertex>(static_cast<usize>(zoneTotal) * ZoneVertexCount);
        auto quadIndices =
            graph.Arena().TryNewArray<uint32>(static_cast<usize>(zoneTotal) * ZoneIndexCount);
        if (!quadVertices || !quadIndices) {
            return Result<void>::Failure(!quadVertices ? quadVertices.Error()
                                                       : quadIndices.Error());
        }

        uint32 quad = 0;
        for (usize index = 0; index < batch.commands.Size(); ++index) {
            const ZoneStep& step = zoneSteps[index];
            for (uint32 zone = 0; step.write && zone < step.zoneCount; ++zone, ++quad) {
                const ClipZone& corners =
                    batch.clipZones[batch.commands[index].clipZoneFirst + zone];
                const Vec2 positions[ZoneVertexCount] = {corners.topLeft, corners.topRight,
                                                         corners.bottomLeft, corners.bottomRight};
                const uint32 vertex = quad * ZoneVertexCount;
                for (uint32 corner = 0; corner < ZoneVertexCount; ++corner) {
                    quadVertices.Value()[vertex + corner] = {
                        positions[corner], {0.0f, 0.0f}, LinearColor{1.0f, 1.0f, 1.0f, 1.0f}};
                }

                const uint32 order[ZoneIndexCount] = {0, 1, 2, 2, 1, 3};
                for (uint32 corner = 0; corner < ZoneIndexCount; ++corner) {
                    quadIndices.Value()[quad * ZoneIndexCount + corner] = vertex + order[corner];
                }
            }
        }

        graphics::BufferDesc desc;
        desc.usage = graphics::BufferUsage::Vertex;
        desc.size = quadVertices.Value().ByteCount();
        auto vertexBuffer = graph.CreateBuffer(desc, "UiClipZoneVertices");
        desc.usage = graphics::BufferUsage::Index;
        desc.size = quadIndices.Value().ByteCount();
        auto indexBuffer = graph.CreateBuffer(desc, "UiClipZoneIndices");
        if (!vertexBuffer || !indexBuffer) {
            return Result<void>::Failure(!vertexBuffer ? vertexBuffer.Error()
                                                       : indexBuffer.Error());
        }

        zoneVertices = vertexBuffer.Value();
        zoneIndices = indexBuffer.Value();
        if (auto uploaded = graph.UploadBuffer(zoneVertices, VertexBytes(quadVertices.Value()));
            !uploaded) {
            return uploaded;
        }

        if (auto uploaded = graph.UploadBuffer(
                zoneIndices, AsBytes(Span<const uint32>(quadIndices.Value().Data(),
                                                        quadIndices.Value().Size())));
            !uploaded) {
            return uploaded;
        }

        // 모든 구간 pass가 같은 깊이·stencil 텍스처를 붙인다(6항).
        graphics::TextureDesc depthDesc;
        depthDesc.width = width;
        depthDesc.height = height;
        depthDesc.format = depthFormat_;
        depthDesc.usage = graphics::TextureUsage::DepthStencil;
        auto depth = graph.CreateTexture(depthDesc, "UiClipStencil");
        if (!depth) {
            return Result<void>::Failure(depth.Error());
        }

        depthTexture = depth.Value();
    }

    // 창 zone 프레임은 창 형식 그래프 텍스처에 그린 뒤 스왑 체인으로 옮긴다(스왑 체인 pass에는 깊이
    // attachment를 붙일 수 없다 — 45.7절 SH-F4b 4항). Load면 먼저 백버퍼를 배경 칸(그래프 밖
    // 텍스처)에 복사하고 첫 구간이 맨 앞에서 그것을 그린다.
    const bool transient = stencil && !target.swapChain.IsNull();
    render::GraphTexture colorTarget = target.texture;
    render::GraphLoadAction firstLoad = target.load;
    graphics::TextureHandle restoreSource{};
    if (transient) {
        graphics::TextureDesc desc;
        desc.width = width;
        desc.height = height;
        desc.format = format;
        desc.usage = graphics::TextureUsage::RenderTarget;
        desc.sampler = BlurSampler();
        auto made = graph.CreateTexture(desc, "UiWindowStencilTarget");
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        colorTarget = made.Value();
        if (target.load == render::GraphLoadAction::Load) {
            auto prepared = PrepareBackdrop(device, width, height, format);
            if (!prepared) {
                return Result<void>::Failure(prepared.Error());
            }

            restoreSource = prepared.Value();
            firstLoad = render::GraphLoadAction::DontCare;
            render::GraphPassAccesses accesses(graph);
            accesses.SwapChainTarget(target.swapChain, render::GraphLoadAction::Load, target.clear,
                                     detail::SwapChainEncodingOf(format));
            if (accesses.Error() != ErrorCode::None) {
                return Result<void>::Failure(accesses.Error());
            }

            ++stats_.passesRecorded;
            auto added = graph.AddPass(
                UiWindowRestoreName, render::GraphPassKind::Raster,
                render::GraphPassFlags::HasSideEffects, accesses,
                [restoreSource, width, height,
                 copyFailures = &backdropCopyFailures_](render::GraphPassContext& pass) noexcept {
                    // 실패하면 중간 텍스처 첫 구간이 옛 배경 칸 내용을 그린다. 처음만 Error다.
                    if (auto copied = pass.Commands().CopyPassTarget(restoreSource);
                        !copied && copyFailures->FetchAdd<platform::MemoryOrder::Relaxed>(1) == 0) {
                        Log::Error(LogUiLane,
                                   "The {Width}x{Height} window backbuffer could not be copied "
                                   "for a UI frame with rotated clips ({Error}); the frame shows "
                                   "stale content under the UI. Later failures are only counted",
                                   width, height, ErrorCodeName(copied.Error()));
                    }
                });
            if (!added) {
                return Result<void>::Failure(added.Error());
            }
        }
    }

    const ScreenTransform transform{2.0f / static_cast<float>(width),
                                    -2.0f / static_cast<float>(height), -1.0f, 1.0f};
    const Vec4 screen{transform.scaleX, transform.scaleY, transform.offsetX, transform.offsetY};
    const UiMaterialTime materialTime = materialTime_;
    const render::RenderTargetPassReport report =
        target.report != nullptr ? *target.report : render::RenderTargetPassReport{};

    // 구간 [begin, end) pass 하나를 넣는다. composite가 있으면 첫 명령(흐림)을 사슬 결과로
    // 합성하고, copyAtEnd면 pass 끝에 대상을 배경 텍스처로 복사한다(다음 사슬의 입력). stencil
    // pass면 stencilClear가 stencil을 0으로 지우고(아니면 앞 구간 값을 Load), restore면 맨 앞에서
    // 백버퍼 사본(restoreSource)을 그린다(창 zone 프레임의 첫 구간).
    const auto addSegment = [&](usize begin, usize end, render::GraphLoadAction load,
                                bool copyAtEnd, const BlurSplit* split, bool stencilClear,
                                bool restore) noexcept -> Result<void> {
        render::GraphPassAccesses accesses(graph);
        if (!target.swapChain.IsNull() && !transient) {
            accesses.SwapChainTarget(target.swapChain, load, target.clear,
                                     detail::SwapChainEncodingOf(format));
        } else {
            accesses.RenderTarget(colorTarget, load, target.clear);
        }

        if (stencil) {
            render::GraphDepthTarget depth;
            depth.texture = depthTexture;
            depth.depthLoad = render::GraphLoadAction::DontCare;
            depth.stencilLoad =
                stencilClear ? render::GraphLoadAction::Clear : render::GraphLoadAction::Load;
            depth.clearStencil = 0;
            accesses.DepthTarget(depth)
                .Buffer(zoneVertices, graphics::ResourceAccess::VertexOrIndex)
                .Buffer(zoneIndices, graphics::ResourceAccess::VertexOrIndex);
        }

        declareReads(accesses);
        BlurComposite blur{};
        if (split != nullptr) {
            blur = {true, split->result, split->resultRect, split->resultBounds, split->downsample};
            if (!split->result.IsNull()) {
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
             stencil, skipZones, zoneSteps, zoneVertices, zoneIndices, restore, restoreSource,
             report, isLast = end == batch.commands.Size(),
             copyFailures = &backdropCopyFailures_](render::GraphPassContext& pass) noexcept {
                if (!draws) {
                    if (report.recorded != nullptr && isLast) {
                        report.NoteRecorded();
                    }

                    return;
                }

                graphics::CommandContext& commands = pass.Commands();
                commands.SetViewport({0, 0, size.x, size.y, 0, 1});
                // stencil pass는 깊이 형식이 pass와 같은 변형으로 그린다(Vulkan·Metal 규칙).
                const graphics::PipelineHandle initial = pipelines.Draw(
                    DrawKind::Solid, stencil ? UiStencilMode::Ignore : UiStencilMode::None);
                commands.SetPipeline(initial);
                (void)commands.SetDrawConstants(graphics::DrawConstantBytes(transform));
                const graphics::VertexBufferBinding binding[] = {{pass.Buffer(vertices), 0}};
                commands.SetVertexBuffers(0, binding);
                commands.SetIndexBuffer(pass.Buffer(indices), graphics::IndexFormat::UInt32);
                graphics::PipelineHandle current = initial;
                // 이 pass에서 마지막으로 준 stencil 기준 값이다(pass마다 다시 준다).
                uint32 appliedReference = NoStencilReference;
                const graphics::ScissorRect full{0, 0, width, height};
                if (restore) {
                    // 창 zone 프레임의 첫 구간: 앞 pass가 그린 백버퍼 사본을 중간 텍스처에 옮긴다
                    // (blend 끔). 사본은 뒤 흐림 복사가 다시 쓰므로 바로 내린다.
                    commands.SetScissor(full);
                    commands.SetPipeline(pipelines.presentCopyStencil);
                    commands.SetTexture(graphics::ShaderStage::Pixel, pipelines.presentSourceSlot,
                                        restoreSource);
                    render::DrawFullscreenTriangle(commands);
                    commands.SetTexture(graphics::ShaderStage::Pixel, pipelines.presentSourceSlot,
                                        {});
                    current = pipelines.presentCopyStencil;
                }

                // 명령의 zone 목록을 stencil에 쓴다(계획대로 — 그 명령을 건너뛰어도 쓴다). zone
                // 사각형은 대상 전체 scissor로 그리고 주 버퍼로 되돌린다.
                const auto writeZones = [&](const ZoneStep& step) noexcept {
                    commands.SetScissor(full);
                    const graphics::VertexBufferBinding zoneBinding[] = {
                        {pass.Buffer(zoneVertices), 0}};
                    commands.SetVertexBuffers(0, zoneBinding);
                    commands.SetIndexBuffer(pass.Buffer(zoneIndices),
                                            graphics::IndexFormat::UInt32);
                    commands.SetPipeline(pipelines.zoneFirst);
                    (void)commands.SetDrawConstants(graphics::DrawConstantBytes(transform));
                    commands.SetStencilReference(step.base + 1);
                    commands.DrawIndexed(ZoneIndexCount, 1, step.firstIndex);
                    current = pipelines.zoneFirst;
                    if (step.zoneCount > 1) {
                        // 겹친 zone마다 1씩 오른다(한 사각형의 두 삼각형은 겹치지 않는다).
                        commands.SetPipeline(pipelines.zoneNext);
                        (void)commands.SetDrawConstants(graphics::DrawConstantBytes(transform));
                        commands.DrawIndexed(ZoneIndexCount * (step.zoneCount - 1), 1,
                                             step.firstIndex + ZoneIndexCount);
                        current = pipelines.zoneNext;
                    }

                    appliedReference = step.base + 1;
                    commands.SetVertexBuffers(0, binding);
                    commands.SetIndexBuffer(pass.Buffer(indices), graphics::IndexFormat::UInt32);
                };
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
                    const bool zoned = command.clipZoneCount != 0;
                    if (stencil && zoneSteps[index].write) {
                        writeZones(zoneSteps[index]);
                    }

                    // stencil 형식·파이프라인이 없으면 회전 clip 명령을 그리지 않는다(경계 상자로
                    // 그리지 않는다 — 원인은 기록 전에 Error로 남겼다).
                    if (zoned && skipZones) {
                        continue;
                    }

                    const UiStencilMode stencilMode = !stencil ? UiStencilMode::None
                                                      : zoned  ? UiStencilMode::Equal
                                                               : UiStencilMode::Ignore;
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
                    // zone 명령은 모든 zone이 겹친 화소(base + zone 수)만 그린다.
                    if (stencilMode == UiStencilMode::Equal &&
                        appliedReference != zoneSteps[index].reference) {
                        commands.SetStencilReference(zoneSteps[index].reference);
                        appliedReference = zoneSteps[index].reference;
                    }

                    if (drawsMaterial) {
                        if (current != material->pipeline) {
                            commands.SetPipeline(material->pipeline);
                            current = material->pipeline;
                        }

                        if (!detail::RecordUiMaterialDraw(
                                commands, *material,
                                MakeUiMaterialConstants(screen, width, height,
                                                        material->freezeTime ? UiMaterialTime{}
                                                                             : materialTime,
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
                    const bool distanceField =
                        textured && command.distanceField.mode != PaintDistanceFieldMode::None;
                    const DrawKind kind = DrawKindOf(batch, index);
                    graphics::PipelineHandle next;
                    detail::UiBlendDraw draw;
                    switch (BlendDrawOf(batch, index, draw)) {
                    case DrawPipeline::Prepared:
                        next = pipelines.Draw(kind, stencilMode);
                        break;
                    case DrawPipeline::OnFirstUse:
                        next = pipelines.blends.Find(draw, stencilMode);
                        if (next.IsNull()) {
                            // 만들지 못한 까닭은 기록 전에 Error로 남겼다.
                            continue;
                        }

                        break;
                    case DrawPipeline::None:
                        break;
                    }

                    // 모르는 읽기 방식·거리장 모드(계약 위반)나 섞는 방법을 고를 수 없는 표면은
                    // pipeline이 없어 그리지 않고 끝에 Error로 센다.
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
                    } else if (distanceField) {
                        const UiDistanceFieldConstants field =
                            MakeUiDistanceFieldConstants(screen, command);
                        (void)commands.SetDrawConstants(graphics::DrawConstantBytes(field));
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

                        GlassShaderConstants constants = MakeGlassShaderConstants(
                            screen, blur.resultRect, blur.downsample, draw);
                        // 유리는 대상 값으로 계산하므로 색조만 대상 공간으로 바꾼다(53.8절 4항).
                        constants.tint = detail::EncodeForTarget(constants.tint, pipelines.format);
                        (void)commands.SetDrawConstants(graphics::DrawConstantBytes(constants));
                        commands.SetTexture(graphics::ShaderStage::Pixel,
                                            pipelines.glassBackdropSlot, backdropTexture);
                        commands.SetTexture(graphics::ShaderStage::Pixel, pipelines.glassResultSlot,
                                            !blur.result.IsNull() ? pass.Texture(blur.result)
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
                               "{Count} UI draws were skipped: their texture sampling, blend mode "
                               "or distance field mode has no pipeline",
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

                if (report.failed != nullptr && unknownSamplings + materialBindFailures != 0) {
                    report.Fail(ErrorCode::DependencyFailed);
                }

                if (report.recorded != nullptr && isLast) {
                    report.NoteRecorded();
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

    // 범위 [from, to)를 stencil 재시작 지점(restarts)에서 더 나눠 구간 pass로 넣는다. 재시작 구간은
    // 색 Load·stencil Clear이고 합성·끝 복사는 범위의 첫·끝 구간에만 둔다. 첫 구간(명령 0)도
    // stencil Clear다(45.7절 SH-F4b 6항).
    usize restartIndex = 0;
    bool restorePending = !restoreSource.IsNull();
    const auto addRange = [&](usize from, usize to, render::GraphLoadAction load, bool copyAtEnd,
                              const BlurSplit* split) noexcept -> Result<void> {
        usize begin = from;
        bool clear = from == 0;
        const BlurSplit* composite = split;
        for (;;) {
            while (restartIndex < restartCount && restarts[restartIndex] <= begin) {
                clear = clear || restarts[restartIndex] == begin;
                ++restartIndex;
            }

            const bool cut = restartIndex < restartCount && restarts[restartIndex] < to;
            const usize stop = cut ? restarts[restartIndex] : to;
            if (auto added = addSegment(begin, stop, load, cut ? false : copyAtEnd, composite,
                                        clear, restorePending);
                !added) {
                return added;
            }

            restorePending = false;
            if (!cut) {
                return Result<void>::Success();
            }

            begin = stop;
            load = render::GraphLoadAction::Load;
            composite = nullptr;
            clear = true;
            ++restartIndex;
        }
    };

    // 구간 pass와 사슬 pass를 선언 순서대로 넣는다(그래프는 선언 순서로 실행 — 결정 R5). 첫 구간만
    // 호출자의 load·clear를 쓰고, 나머지 구간은 앞 구간이 그린 대상에 이어 그린다.
    const BlurChainPipelines chain{pipelines.blurResample, pipelines.blurUpsample,
                                   pipelines.blurSourceSlot};
    usize begin = 0;
    const BlurSplit* previous = nullptr;
    for (usize index = 0; index < splitCount; ++index) {
        BlurSplit& split = splits[index];
        if (auto added =
                addRange(begin, split.command,
                         index == 0 ? firstLoad : render::GraphLoadAction::Load, true, previous);
            !added) {
            return added;
        }

        BlurChainSource source{.external = backdropTexture};
        if (!target.scene.IsNull()) {
            // UI 층에는 뒤의 장면이 없다. 두 층을 합친 그림을
            // 흐린다(Docs/Design/Renderer 51.8.17절).
            auto composed =
                AddBackdropComposite(graph, device, target.scene, backdropTexture, width, height);
            if (!composed) {
                return Result<void>::Failure(composed.Error());
            }

            source = {.graph = composed.Value()};
            // 흐리지 않는 유리는 이 그림을 바로 읽는다.
            split.result = composed.Value();
        }

        if (split.chain) {
            auto result =
                AddBlurChain(graph, chain, split.plan, split.region, source, width, height, format);
            if (!result) {
                return Result<void>::Failure(result.Error());
            }

            split.result = result.Value();
            ++stats_.blurChains;
        }

        begin = split.command;
        previous = &split;
    }

    if (auto added =
            addRange(begin, batch.commands.Size(),
                     splitCount == 0 ? firstLoad : render::GraphLoadAction::Load, false, previous);
        !added) {
        return added;
    }

    if (!transient) {
        stats_.clipZoneLists += zoneLists;
        return Result<void>::Success();
    }

    // 중간 텍스처를 스왑 체인에 옮긴다(blend 끔 — 전체를 덮으므로 백버퍼는 DontCare).
    render::GraphPassAccesses accesses(graph);
    accesses
        .SwapChainTarget(target.swapChain, render::GraphLoadAction::DontCare, target.clear,
                         detail::SwapChainEncodingOf(format))
        .Texture(colorTarget, graphics::ResourceAccess::SrvGraphics);
    if (accesses.Error() != ErrorCode::None) {
        return Result<void>::Failure(accesses.Error());
    }

    ++stats_.passesRecorded;
    auto added = graph.AddPass(
        UiWindowPresentName, render::GraphPassKind::Raster, render::GraphPassFlags::HasSideEffects,
        accesses,
        [colorTarget, width, height, size, &pipelines](render::GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            commands.SetViewport({0, 0, size.x, size.y, 0, 1});
            commands.SetScissor({0, 0, width, height});
            commands.SetPipeline(pipelines.presentCopy);
            commands.SetTexture(graphics::ShaderStage::Pixel, pipelines.presentSourceSlot,
                                pass.Texture(colorTarget));
            render::DrawFullscreenTriangle(commands);
            // 중간 텍스처는 transient라 다음 그래프가 같은 메모리를 대상으로 붙일 수 있다. 읽기
            // 묶음을 남기지 않는다(D3D11 SRV·RTV 겹침).
            commands.SetTexture(graphics::ShaderStage::Pixel, pipelines.presentSourceSlot, {});
        });
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    ++stats_.windowStencilFrames;
    stats_.clipZoneLists += zoneLists;
    return Result<void>::Success();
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

    // 표면 흐림은 그 표면 형식 묶음의 사슬 pipeline이다. 감마 표면은 부호화된 값을 흐린다(UE와
    // 같다 — 53.8절 4항).
    const graphics::PixelFormat format = detail::TargetFormatOf(pass.blendSpace);
    const Pipelines& pipelines = PipelinesFor(format);
    const BlurChainPipelines chain{pipelines.blurResample, pipelines.blurUpsample,
                                   pipelines.blurSourceSlot};
    const BlurRegion region{0, 0, pass.width, pass.height};
    // 사슬 임시 텍스처는 그 표면 형식이다(보관 pass와 같은 pipeline 묶음을 쓴다).
    auto result = AddBlurChain(graph, chain, plan.Value(), region, {.graph = source}, pass.width,
                               pass.height, format);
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

uint64 UiLaneRenderer::DroppedTargets() const noexcept {
    return droppedTargets_.Load<platform::MemoryOrder::Relaxed>();
}

void UiLaneRenderer::NoteDroppedTargets(usize count) noexcept {
    (void)droppedTargets_.FetchAdd<platform::MemoryOrder::Relaxed>(count);
}

Result<void> UiLaneRenderer::AddPasses(render::RenderGraph& graph,
                                       render::RenderLaneContext& context, UiFrameTarget& target,
                                       render::GraphLoadAction windowLoad,
                                       UiWindowLayers* layers) noexcept {
    ++graphGeneration_;
    if (!IsOpen()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!target.surfacesOnly && (target.width == 0 || target.height == 0)) {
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
            const graphics::PixelFormat format = detail::TargetFormatOf(pass.blendSpace);
            BatchTarget surface;
            surface.texture = texture;
            surface.clear = ToClear(pass.clear, format);
            if (auto added = AddBatchPass(graph, context, pass.content, pass.width, pass.height,
                                          UiMaterialTargetKind::Offscreen, format, surface, earlier,
                                          earlierTextures, UiSurfacePassName);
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
            accesses.RenderTarget(texture, render::GraphLoadAction::Clear,
                                  ToClear(pass.clear, detail::LinearTargetFormat));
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

    if (target.surfacesOnly) {
        return Result<void>::Success();
    }

    // 창은 렌더러를 연 형식, 오프스크린 대상은 그 렌더 타깃의 형식으로 그린다(53.8절 1항).
    const bool offscreen = target.window.IsNull();
    const graphics::PixelFormat targetFormat =
        offscreen ? detail::TargetFormatOf(target.blendSpace) : format_;
    BatchTarget batchTarget{};
    batchTarget.clear = ToClear(target.clear, targetFormat);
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
            if (windowLoad == render::GraphLoadAction::Load || layers != nullptr) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            if (auto resized = ResizeWindowSurface(target.window, target.width, target.height,
                                                   context.Device());
                !resized) {
                return resized;
            }
        }

        // 앞 pass가 이 그래프에서 백버퍼에 그렸으면(Load·층) 색 공간을 바꿀 수 없다. 그때는
        // 호출자가 장면 pass 전에 정했다.
        graphics::SwapChainColorSpace colorSpace = window->colorSpace;
        if (windowLoad != render::GraphLoadAction::Load && layers == nullptr) {
            auto updated = UpdateWindowOutput(target.window, context.Device());
            if (!updated) {
                return Result<void>::Failure(updated.Error());
            }

            colorSpace = updated.Value();
        }

        if (layers != nullptr || colorSpace != graphics::SwapChainColorSpace::Srgb ||
            window->presentMode == graphics::SwapChainPresentMode::Paced) {
            if (layers == nullptr && windowLoad == render::GraphLoadAction::Load) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            return AddWindowLayerPass(graph, context, target, layers,
                                      producedTargets.Value().Slice(0, producedCount),
                                      producedTextures.Value().Slice(0, producedCount));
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
    const UiMaterialTargetKind targetKind =
        offscreen ? UiMaterialTargetKind::Offscreen : UiMaterialTargetKind::Window;
    if (auto added =
            AddBatchPass(graph, context, target.batch, target.width, target.height, targetKind,
                         targetFormat, batchTarget, producedTargets.Value().Slice(0, producedCount),
                         producedTextures.Value().Slice(0, producedCount), UiTargetPassName);
        !added || offscreen) {
        return added;
    }

    return AddColorVisionPass(graph, context.Device(), batchTarget.swapChain, target.width,
                              target.height);
}

Result<void> UiLaneRenderer::AddBatchToScene(UiScenePassContext& scene,
                                             const UiFrameBatch& batch) noexcept {
    if (!IsOpen()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 장면 대상은 stencil 경로가 없다(회전 clip은 경계 상자로만 — Error 한 번, 45.7절 SH-F4b 7항).
    // 장면 대상은 늘 선형이다(53.8절 1항 — LaneUiRenderer가 감마 타깃을 거부한다).
    BatchTarget target;
    target.texture = scene.Target();
    target.load = scene.TargetLoad();
    target.clear = ToClear(scene.Clear(), detail::LinearTargetFormat);
    target.stencil = false;
    // 장면 대상은 premultiplied 합성 표면이 아니라 창 식이다(41.11절 b3b 5항).
    auto added = AddBatchPass(scene.Graph(), scene.Lane(), batch, scene.Width(), scene.Height(),
                              UiMaterialTargetKind::Window, detail::LinearTargetFormat, target, {},
                              {}, UiScenePassName);
    if (added) {
        scene.MarkTargetWritten();
    }

    return added;
}

// --- 게임의 render target(Docs/Design/ScreenCanvas 7장) ---

Result<UiLaneRenderer::Pipelines*>
UiLaneRenderer::TargetPipelinesFor(graphics::PixelFormat format) noexcept {
    using Found = Result<Pipelines*>;
    if (Pipelines* const pipelines = FindPipelines({format, false}); pipelines != nullptr) {
        return Found::Success(pipelines);
    }

    auto made = UniquePtr<Pipelines>::TryMake(allocator_);
    if (!made) {
        return Found::Failure(made.Error());
    }

    Pipelines* const pipelines = made.Value().Get();
    pipelines->format = format;
    pipelines->onDemand = true;
    pipelines->CopySlots(*linearPipelines_);
    if (auto added = targetPipelines_.TryPushBack(Move(made.Value())); !added) {
        return Found::Failure(added.Error());
    }

    return Found::Success(pipelines);
}

Result<void> UiLaneRenderer::PrepareTargetPipelines(graphics::Device& device, Pipelines& pipelines,
                                                    const UiFrameBatch& batch,
                                                    bool stencil) noexcept {
    using Prepared = Result<void>;
    const UiPipelineTarget output(pipelines.format, false);
    uint32 remaining = TargetPipelinesPerCall;
    bool isWaiting = false;
    // slot의 파이프라인을 만든다. 한도를 다 썼으면 다음 프레임으로 미룬다.
    const auto create = [&](graphics::PipelineHandle& slot, bool& failed,
                            CreateDrawPipeline creator, const UiPipelineStencil& variant) noexcept {
        if (failed || !slot.IsNull()) {
            return !failed;
        }

        if (remaining == 0) {
            isWaiting = true;
            return true;
        }

        --remaining;
        auto created = creator(device, *shaders_, output, variant);
        if (!created) {
            failed = true;
            Log::Error(LogUiLane,
                       "A UI pipeline for {Format} render targets could not be created ({Error}); "
                       "draws that need it fail until the UI shaders are reloaded",
                       graphics::PixelFormatName(output.format), ErrorCodeName(created.Error()));
            return false;
        }

        slot = created.Value();
        return true;
    };

    if (stencil && pipelines.onDemand &&
        (!create(pipelines.zoneFirst, pipelines.zoneFailed, &DrawBatchRenderer::CreateSolidPipeline,
                 {UiStencilMode::WriteFirst, depthFormat_}) ||
         !create(pipelines.zoneNext, pipelines.zoneFailed, &DrawBatchRenderer::CreateSolidPipeline,
                 {UiStencilMode::WriteNext, depthFormat_}))) {
        return Prepared::Failure(ErrorCode::DependencyFailed);
    }

    // RGBA8UnormSrgb는 UI 표면과 같은 묶음을 쓴다. 기본 파이프라인은 이미 있다.
    if (stencil && !pipelines.onDemand && !PrepareStencilPipelines(device, pipelines)) {
        return Prepared::Failure(ErrorCode::DependencyFailed);
    }

    for (usize index = 0; index < batch.commands.Size(); ++index) {
        const DrawCommand& command = batch.commands[index];
        // 머티리얼 파이프라인은 머티리얼을 풀 때 만든다.
        if (!command.material.IsNull()) {
            continue;
        }

        UiPipelineStencil variant;
        if (stencil) {
            variant = {command.clipZoneCount != 0 ? UiStencilMode::Equal : UiStencilMode::Ignore,
                       depthFormat_};
        }

        detail::UiBlendDraw draw;
        switch (BlendDrawOf(batch, index, draw)) {
        case DrawPipeline::Prepared: {
            const DrawKind kind = DrawKindOf(batch, index);
            graphics::PipelineHandle* const slot = Pipelines::SlotOf(pipelines, kind, variant.mode);
            if (slot == nullptr) {
                return Prepared::Failure(ErrorCode::InvalidArgument);
            }

            const usize mode = variant.mode == UiStencilMode::None     ? 0
                               : variant.mode == UiStencilMode::Ignore ? 1
                                                                       : 2;
            if (!create(*slot, pipelines.drawFailed[mode][static_cast<usize>(kind)],
                        DrawCreators[static_cast<usize>(kind)], variant)) {
                return Prepared::Failure(ErrorCode::DependencyFailed);
            }

            break;
        }
        case DrawPipeline::OnFirstUse:
            if (pipelines.blends.Find(draw, variant.mode).IsNull() &&
                !pipelines.blends.HasFailed(draw, variant.mode)) {
                if (remaining == 0) {
                    isWaiting = true;
                    break;
                }

                --remaining;
                pipelines.blends.Prepare(device, *shaders_, output, draw, variant);
            }

            // 만들지 못한 까닭은 Prepare가 Error로 남겼다.
            if (pipelines.blends.HasFailed(draw, variant.mode)) {
                return Prepared::Failure(ErrorCode::DependencyFailed);
            }

            break;
        case DrawPipeline::None:
            return Prepared::Failure(ErrorCode::InvalidArgument);
        }
    }

    return isWaiting ? Prepared::Failure(ErrorCode::NotReady) : Prepared::Success();
}

Result<void>
UiLaneRenderer::CheckTargetReads(const render::RenderTargetPassContext& context,
                                 const UiFrameBatch& batch,
                                 Span<const detail::UiMaterialBinding*> materials) noexcept {
    // 기다릴 것과 그릴 수 없는 것이 함께 있으면 그릴 수 없다는 답이 먼저다.
    ErrorCode outcome = ErrorCode::None;
    const auto note = [&outcome](ErrorCode error) noexcept {
        if (outcome == ErrorCode::None || outcome == ErrorCode::NotReady) {
            outcome = error;
        }
    };
    const auto check = [&](render::RenderHandle handle) noexcept {
        if (context.graph.FindImportedTexture(handle) == context.target) {
            note(ErrorCode::InvalidArgument);
            return;
        }

        auto state = context.lane.Handles().State(handle);
        if (!state) {
            note(ErrorCode::DependencyFailed);
        } else if (state.Value() != render::RenderResourceState::Ready) {
            note(state.Value() == render::RenderResourceState::Pending
                     ? ErrorCode::NotReady
                     : ErrorCode::DependencyFailed);
        }
    };
    for (usize index = 0; index < batch.commands.Size(); ++index) {
        const DrawCommand& command = batch.commands[index];
        if (!command.material.IsNull()) {
            const detail::UiMaterialBinding* const material =
                index < materials.Size() ? materials[index] : nullptr;
            if (material == nullptr || material->unresolved) {
                note(ErrorCode::DependencyFailed);
            } else if (material->choice == UiMaterialChoice::Wait) {
                note(ErrorCode::NotReady);
            } else if (material->choice != UiMaterialChoice::Own) {
                // 대체 머티리얼이나 단색으로 바꿔 그리면 대상에 틀린 그림이 남는다.
                note(ErrorCode::DependencyFailed);
            } else {
                for (uint32 texture = 0; texture < material->textureCount; ++texture) {
                    if (!material->textures[texture].handle.IsNull()) {
                        check(material->textures[texture].handle);
                    }
                }
            }
        } else if (!command.resource.IsNull()) {
            const render::RenderHandle handle = batch.textures[index].handle;
            if (handle.IsNull()) {
                note(ErrorCode::DependencyFailed);
            } else {
                check(handle);
            }
        }
    }

    return outcome == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(outcome);
}

Result<void> UiLaneRenderer::AddTargetBatch(const render::RenderTargetPassContext& context,
                                            const UiFrameBatch& batch) noexcept {
    if (!IsOpen()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const bool draws = !batch.indices.IsEmpty() && !batch.vertices.IsEmpty();
    bool isZoned = false;
    bool hasMaterial = false;
    for (const DrawCommand& command : batch.commands) {
        // 대상의 그림을 복사해 읽는 명령은 받지 않는다.
        if (command.operation != PaintOperation::Draw) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        isZoned |= command.clipZoneCount != 0;
        hasMaterial |= !command.material.IsNull();
    }

    const bool stencil = draws && isZoned;
    if (stencil && depthFormat_ == graphics::PixelFormat::Unknown) {
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    if (hasMaterial) {
        FollowProjectShaders(context.device);
        PrepareMaterialFrame(context.lane);
    }

    auto materials = ResolveMaterials(context.graph, context.device, batch,
                                      UiMaterialTargetKind::Window, {context.format, false},
                                      stencil ? depthFormat_ : graphics::PixelFormat::Unknown);
    if (!materials) {
        return Result<void>::Failure(materials.Error());
    }

    if (auto checked = CheckTargetReads(context, batch, materials.Value()); !checked) {
        return checked;
    }

    auto pipelines = TargetPipelinesFor(context.format);
    if (!pipelines) {
        return Result<void>::Failure(pipelines.Error());
    }

    if (auto prepared = PrepareTargetPipelines(context.device, *pipelines.Value(), batch, stencil);
        !prepared) {
        return prepared;
    }

    BatchTarget target;
    target.texture = context.target;
    target.load = render::GraphLoadAction::Load;
    target.materials = &materials.Value();
    target.report = &context.report;
    // 화면 UI의 시간은 그대로 둔다.
    const UiMaterialTime screenTime = materialTime_;
    materialTime_ = {
        .time = context.time, .realTime = context.realTime, .deltaTime = context.deltaTime};
    auto added = AddBatchPass(context.graph, context.lane, batch, context.width, context.height,
                              UiMaterialTargetKind::Window, {context.format, false}, target, {}, {},
                              UiRenderTargetPassName);
    materialTime_ = screenTime;
    // 이미 pass를 더했을 수 있어 다시 부르게 하지 않는다.
    return !added && added.Error() == ErrorCode::NotReady
               ? Result<void>::Failure(ErrorCode::DependencyFailed)
               : Move(added);
}

void UiLaneRenderer::SetGpuTrace(render::GpuTrace* trace) noexcept {
    gpuTrace_ = trace;
}

void UiLaneRenderer::FollowProjectShaders(graphics::Device& device) noexcept {
    if (resources_ == nullptr) {
        return;
    }

    render::ShaderSet* project = resources_->ProjectShaders();
    if (project == project_ || (project != nullptr && project->Epoch() == failedProjectEpoch_)) {
        return;
    }

    if (auto replaced = ReplaceProjectShaders(device, project); !replaced) {
        failedProjectEpoch_ = project != nullptr ? project->Epoch() : 0;
        Log::Error(LogUiLane,
                   "The UI renderer could not take the new material shaders; the previous ones "
                   "stay in use: {Error}",
                   ErrorCodeName(replaced.Error()));
    }
}

void UiLaneRenderer::Render(render::RenderFrameContext& context, UiFramePacket& packet) noexcept {
    CpuScope frameScope(UiLaneRenderName);
    lastFrame_ = context.FrameNumber();
    render::PipelineCreationFrame pipelineFrame(
        resources_ != nullptr ? &resources_->PipelineLog() : nullptr, context.FrameNumber());
    if (!IsOpen()) {
        NoteDroppedTargets(packet.Targets().Size());
        context.ReportFailure(ErrorCode::NotReady);
        return;
    }

    // 감시 재컴파일의 셰이더 교체를 프레임 경계에서 받는다(ShaderSystem 16.3절 SSD76). UI
    // 파이프라인은 캐시를 거치지 않고 장치에 직접 만들므로 캐시는 넘기지 않는다.
    // 다시 만들기에 실패하면 옛 파이프라인(lease로 붙잡은 옛 집합)으로 계속 그리고, 같은 집합은
    // 다음 교체까지 다시 시도하지 않는다(계획 14.1절 "hot reload 실패 시 이전 검증 버전 유지").
    if (resources_) {
        (void)resources_->ApplyShaderUpdates(nullptr);
        render::ShaderSet* current = resources_->Shaders();
        if (current && current != shaders_ && current->Epoch() != failedShaderEpoch_) {
            if (auto reloaded = ReloadShaders(context.Device(), *current); !reloaded) {
                failedShaderEpoch_ = current->Epoch();
                Log::Error(LogUiLane,
                           "The UI pipelines could not be rebuilt after a shader swap; the "
                           "previous shaders stay in use: {Error}",
                           ErrorCodeName(reloaded.Error()));
            }
        }

        // 머티리얼 묶음도 따라간다(에디터는 편집하는 동안 묶음을 다시 만든다).
        FollowProjectShaders(context.Device());
    }

    for (UiFrameTarget& target : packet.Targets()) {
        // 대상마다 그래프 하나다: 한 대상의 실패가 다른 대상(창)을 멈추지 않는다(18.2절).
        render::RenderGraph graph(render::MakeRenderGraphDesc(context, *pool_, gpuTrace_));
        Result<void> executed = Result<void>::Success();
        {
            CpuScope buildScope(UiLaneBuildName);
            executed = AddPasses(graph, context, target);
        }

        if (executed) {
            CpuScope executeScope(UiLaneExecuteName);
            executed = graph.Execute();
        }

        // Paced인 창이면 합성한 그림을 내보내거나, 실패한 프레임의 표시 텍스처를 돌려준다.
        if (!target.window.IsNull()) {
            auto finished = FinishWindowFrame(target.window, context.Device(), executed.IsOk());
            if (executed && !finished) {
                executed = Move(finished);
            }
        }

        stats_.recordings += graph.Stats().recordings;

        if (!executed) {
            ++stats_.targetsFailed;
            NoteDroppedTargets(1);
            Log::Warning(LogUiLane, "A UI draw target failed: {Error} ({Detail})",
                         ErrorCodeName(executed.Error()), graph.LastError());
            continue;
        }

        ++stats_.graphsExecuted;
    }
}

} // namespace rocks::ui
