#include <UiRender/UiShaderTypes.h>
#include <Core/Diagnostics/Log.h>
#include <Graphics/ShaderBindings.h>
#include <MaterialRuntime/MaterialFormatTier.h>
#include <MaterialSchema/MaterialShaderTraits.h>
#include <RenderBase/PipelineCreationTimer.h>
#include <ShaderCore/ShaderFormatFacts.h>

// UiRender 셰이더 타입 desc다(Docs/Design/UiToolkit 9.1절 UW1a). 원문 경로는 Engine/Shaders 아래다.
namespace rocks::ui {

namespace {

constexpr char ElementsPath[] = "/Engine/Private/Ui/UiElements.rsf";
constexpr char BlurPath[] = "/Engine/Private/Ui/UiBackdropBlur.rsf";
constexpr char BlurChainPath[] = "/Engine/Private/Ui/UiBackdropBlurChain.rsf";
constexpr char ColorVisionPath[] = "/Engine/Private/Ui/UiColorVision.rsf";
constexpr char HdrCompositePath[] = "/Engine/Private/Ui/UiHdrComposite.rsf";
constexpr char GlassPath[] = "/Engine/Private/Ui/UiGlass.rsf";
constexpr char RoundedBoxPath[] = "/Engine/Private/Ui/UiRoundedBox.rsf";
constexpr char LinesPath[] = "/Engine/Private/Ui/UiLines.rsf";
constexpr char DistanceFieldTextPath[] = "/Engine/Private/Ui/UiDistanceFieldText.rsf";
constexpr char MaterialPath[] = "/Engine/Private/Ui/UiMaterial.rsf";

constexpr LogCategory LogUiShaderTypes{"UiRender"};

// UiMaterialPixel 순열 차원 이름이다(UiMaterialShape 순서).
constexpr StringView UiMaterialShapeNames[] = {"Default", "RoundedBox"};
static_assert(sizeof(UiMaterialShapeNames) / sizeof(UiMaterialShapeNames[0]) ==
                  UiMaterialShapeCount,
              "UiMaterialShapeNames must list every UiMaterialShape");
constexpr shader::ShaderPermutationDimension UiMaterialPixelDimensions[] = {
    shader::ShaderPermutationDimension::Enum("UI_MATERIAL_SHAPE", UiMaterialShapeNames),
    shader::ShaderPermutationDimension::Bool("UI_OUTPUT_GAMMA")};

// 그림을 만드는 픽셀 셰이더의 순열이다(53.8절 4항). 순서는 UiPixelPermutation과 같다.
constexpr shader::ShaderPermutationDimension UiOutputDimensions[] = {
    shader::ShaderPermutationDimension::Bool("UI_OUTPUT_GAMMA")};
constexpr StringView UiPictureSourceNames[] = {"Linear", "Gamma", "Coverage", "Grayscale"};
static_assert(sizeof(UiPictureSourceNames) / sizeof(UiPictureSourceNames[0]) ==
                  UiPictureSourceCount,
              "UiPictureSourceNames must list every UiPictureSource");
constexpr shader::ShaderPermutationDimension UiSourceDimensions[] = {
    shader::ShaderPermutationDimension::Bool("UI_OUTPUT_GAMMA"),
    shader::ShaderPermutationDimension::Enum("UI_SOURCE", UiPictureSourceNames)};
// 보관 표면은 렌더 타깃이라 앞의 두 값만 있다.
constexpr StringView UiRetainedSourceNames[] = {"Linear", "Gamma"};
constexpr shader::ShaderPermutationDimension UiRetainedDimensions[] = {
    shader::ShaderPermutationDimension::Bool("UI_OUTPUT_GAMMA"),
    shader::ShaderPermutationDimension::Enum("UI_SOURCE", UiRetainedSourceNames)};
// UiImageBlendPixel의 순열이다. 순서는 UiImageBlendPermutation과 같다.
constexpr StringView UiBlendOutputNames[] = {"Premultiplied", "Coverage", "PremultipliedTexture"};
static_assert(sizeof(UiBlendOutputNames) / sizeof(UiBlendOutputNames[0]) == UiBlendOutputCount,
              "UiBlendOutputNames must list every UiBlendOutput");
constexpr shader::ShaderPermutationDimension UiBlendDimensions[] = {
    shader::ShaderPermutationDimension::Bool("UI_OUTPUT_GAMMA"),
    shader::ShaderPermutationDimension::Enum("UI_SOURCE", UiPictureSourceNames),
    shader::ShaderPermutationDimension::Enum("UI_BLEND_OUTPUT", UiBlendOutputNames)};

constexpr shader::ShaderTypeDesc Vertex(shader::ShaderTypeName name, StringView path) noexcept {
    return shader::MakeShaderTypeDesc(name, path, name.name, shader::ShaderStageVertex,
                                      shader::ShaderTypeOwner::Engine);
}

constexpr shader::ShaderTypeDesc Pixel(shader::ShaderTypeName name, StringView path) noexcept {
    return shader::MakeShaderTypeDesc(name, path, name.name, shader::ShaderStagePixel,
                                      shader::ShaderTypeOwner::Engine);
}

// 대상 공간에 맞춰 부호화하는 픽셀 셰이더다.
constexpr shader::ShaderTypeDesc OutputPixel(shader::ShaderTypeName name,
                                             StringView path) noexcept {
    shader::ShaderTypeDesc desc = Pixel(name, path);
    desc.permutation.dimensions = UiOutputDimensions;
    return desc;
}

// 읽는 텍스처도 고르는 픽셀 셰이더다.
constexpr shader::ShaderTypeDesc SourcePixel(shader::ShaderTypeName name,
                                             StringView path) noexcept {
    shader::ShaderTypeDesc desc = Pixel(name, path);
    desc.permutation.dimensions = UiSourceDimensions;
    return desc;
}

// 보관 표면의 픽셀 셰이더다.
constexpr shader::ShaderTypeDesc RetainedPixel(shader::ShaderTypeName name,
                                               StringView path) noexcept {
    shader::ShaderTypeDesc desc = Pixel(name, path);
    desc.permutation.dimensions = UiRetainedDimensions;
    return desc;
}

// 섞는 방법에 맞춘 값을 내는 픽셀 셰이더다.
constexpr shader::ShaderTypeDesc BlendPixel(shader::ShaderTypeName name, StringView path) noexcept {
    shader::ShaderTypeDesc desc = Pixel(name, path);
    desc.permutation.dimensions = UiBlendDimensions;
    return desc;
}

// UI 머티리얼 pass 타입이다(정점 입력 축 없음 — UE FMaterialShader).
constexpr shader::ShaderTypeDesc MaterialPass(shader::ShaderTypeName name, uint32 stage) noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(name, MaterialPath, name.name, stage,
                                                             shader::ShaderTypeOwner::Engine);
    desc.flags = shader::ShaderTypeMaterialShader;
    desc.materialShouldCompile = &UiMaterialPassShouldCompile;
    return desc;
}

constexpr shader::ShaderTypeDesc MaterialPixelPass() noexcept {
    shader::ShaderTypeDesc desc = MaterialPass(UiMaterialPixelType, shader::ShaderStagePixel);
    desc.permutation.dimensions = UiMaterialPixelDimensions;
    return desc;
}

constexpr shader::ShaderTypeDesc SolidVertexDesc = Vertex(UiSolidVertexType, ElementsPath);
constexpr shader::ShaderTypeDesc SolidPixelDesc = OutputPixel(UiSolidPixelType, ElementsPath);
constexpr shader::ShaderTypeDesc ImageVertexDesc = Vertex(UiImageVertexType, ElementsPath);
constexpr shader::ShaderTypeDesc ImagePixelDesc = SourcePixel(UiImagePixelType, ElementsPath);
constexpr shader::ShaderTypeDesc MaskPixelDesc = OutputPixel(UiMaskPixelType, ElementsPath);
constexpr shader::ShaderTypeDesc RetainedPixelDesc =
    RetainedPixel(UiRetainedPixelType, ElementsPath);
constexpr shader::ShaderTypeDesc AlphaMaskPixelDesc =
    OutputPixel(UiAlphaMaskPixelType, ElementsPath);
constexpr shader::ShaderTypeDesc SolidPremultipliedPixelDesc =
    OutputPixel(UiSolidPremultipliedPixelType, ElementsPath);
constexpr shader::ShaderTypeDesc ImageBlendPixelDesc =
    BlendPixel(UiImageBlendPixelType, ElementsPath);
constexpr shader::ShaderTypeDesc BlurVertexDesc = Vertex(UiBlurVertexType, BlurPath);
constexpr shader::ShaderTypeDesc BlurPixelDesc = Pixel(UiBlurPixelType, BlurPath);
constexpr shader::ShaderTypeDesc BlurResamplePixelDesc =
    Pixel(UiBlurResamplePixelType, BlurChainPath);
constexpr shader::ShaderTypeDesc BlurUpsamplePixelDesc =
    Pixel(UiBlurUpsamplePixelType, BlurChainPath);
constexpr shader::ShaderTypeDesc ColorVisionPixelDesc =
    Pixel(UiColorVisionPixelType, ColorVisionPath);
constexpr shader::ShaderTypeDesc HdrCompositePixelDesc =
    Pixel(UiHdrCompositePixelType, HdrCompositePath);
constexpr shader::ShaderTypeDesc GlassVertexDesc = Vertex(UiGlassVertexType, GlassPath);
constexpr shader::ShaderTypeDesc GlassPixelDesc = Pixel(UiGlassPixelType, GlassPath);
constexpr shader::ShaderTypeDesc RoundedBoxVertexDesc =
    Vertex(UiRoundedBoxVertexType, RoundedBoxPath);
constexpr shader::ShaderTypeDesc RoundedBoxPixelDesc =
    OutputPixel(UiRoundedBoxPixelType, RoundedBoxPath);
constexpr shader::ShaderTypeDesc RoundedImageVertexDesc =
    Vertex(UiRoundedImageVertexType, RoundedBoxPath);
constexpr shader::ShaderTypeDesc RoundedImagePixelDesc =
    SourcePixel(UiRoundedImagePixelType, RoundedBoxPath);
constexpr shader::ShaderTypeDesc LineVertexDesc = Vertex(UiLineVertexType, LinesPath);
constexpr shader::ShaderTypeDesc LinePixelDesc = OutputPixel(UiLinePixelType, LinesPath);
constexpr shader::ShaderTypeDesc DistanceFieldTextVertexDesc =
    Vertex(UiDistanceFieldTextVertexType, DistanceFieldTextPath);
constexpr shader::ShaderTypeDesc SdfTextPixelDesc =
    OutputPixel(UiSdfTextPixelType, DistanceFieldTextPath);
constexpr shader::ShaderTypeDesc MsdfTextPixelDesc =
    OutputPixel(UiMsdfTextPixelType, DistanceFieldTextPath);
constexpr shader::ShaderTypeDesc MaterialVertexDesc =
    MaterialPass(UiMaterialVertexType, shader::ShaderStageVertex);
constexpr shader::ShaderTypeDesc MaterialPixelDesc = MaterialPixelPass();

constexpr const shader::ShaderTypeDesc* Types[] = {&SolidVertexDesc,
                                                   &SolidPixelDesc,
                                                   &ImageVertexDesc,
                                                   &ImagePixelDesc,
                                                   &MaskPixelDesc,
                                                   &RetainedPixelDesc,
                                                   &BlurVertexDesc,
                                                   &BlurPixelDesc,
                                                   &RoundedBoxVertexDesc,
                                                   &RoundedBoxPixelDesc,
                                                   &LineVertexDesc,
                                                   &LinePixelDesc,
                                                   &MaterialVertexDesc,
                                                   &MaterialPixelDesc,
                                                   &BlurResamplePixelDesc,
                                                   &BlurUpsamplePixelDesc,
                                                   &GlassVertexDesc,
                                                   &GlassPixelDesc,
                                                   &AlphaMaskPixelDesc,
                                                   &DistanceFieldTextVertexDesc,
                                                   &SdfTextPixelDesc,
                                                   &MsdfTextPixelDesc,
                                                   &ColorVisionPixelDesc,
                                                   &HdrCompositePixelDesc,
                                                   &RoundedImageVertexDesc,
                                                   &RoundedImagePixelDesc,
                                                   &SolidPremultipliedPixelDesc,
                                                   &ImageBlendPixelDesc};

} // namespace

bool UiMaterialPassShouldCompile(Span<const uint8> traitsBytes, shader::VertexInputTypeId, uint32,
                                 const shader::ShaderFormatFacts& format) noexcept {
    material::MaterialShaderTraitsFixed traits;
    usize consumed = 0;
    const Result<void> read =
        material::ReadMaterialShaderTraitsFixed(traitsBytes, traits, consumed);
    if (!read || consumed != traitsBytes.Size()) {
        Log::Error(LogUiShaderTypes,
                   "Material shader traits could not be read ({Error}, {Consumed} of {Size} "
                   "bytes); the UI material pass type is not compiled",
                   read ? StringView("trailing bytes") : StringView(ErrorCodeName(read.Error())),
                   static_cast<uint64>(consumed), static_cast<uint64>(traitsBytes.Size()));
        return false;
    }

    // 엔진 기본 머티리얼은 모든 머티리얼 pass 타입을 컴파일한다(MaterialSystem 11.3절 EC3 — UI 기본
    // 머티리얼로 그려진다, 41.4절 결정 2).
    if (traits.domain != MaterialDomain::UserInterface && !traits.engineDefaultMaterial) {
        return false;
    }

    return static_cast<uint8>(material::MaterialCapabilityTierOf(format)) >=
           static_cast<uint8>(traits.minimumTier);
}

Span<const shader::ShaderTypeDesc* const> UiShaderTypes() noexcept {
    return Span<const shader::ShaderTypeDesc* const>(Types);
}

Result<uint32> UiPixelTextureSlot(render::ShaderSet& shaders, const shader::ShaderTypeName& pixel,
                                  StringView name) noexcept {
    auto entry = shaders.FindEntry(pixel.hash);
    if (!entry) {
        return Result<uint32>::Failure(entry.Error());
    }

    const shader::ShaderBindingLayout* layout = shaders.BindingLayout(entry.Value());
    if (layout == nullptr) {
        return Result<uint32>::Failure(ErrorCode::NotFound);
    }

    return graphics::FindTextureSlot(*layout, name);
}

Result<uint32> UiPixelConstantBufferSlot(render::ShaderSet& shaders,
                                         const shader::ShaderTypeName& pixel,
                                         StringView name) noexcept {
    auto entry = shaders.FindEntry(pixel.hash);
    if (!entry) {
        return Result<uint32>::Failure(entry.Error());
    }

    const shader::ShaderBindingLayout* layout = shaders.BindingLayout(entry.Value());
    if (layout == nullptr) {
        return Result<uint32>::Failure(ErrorCode::NotFound);
    }

    return graphics::FindConstantBufferSlot(*layout, name);
}

Result<graphics::PipelineHandle>
CreateUiPipeline(graphics::Device& device, render::ShaderSet& shaders,
                 const shader::ShaderTypeName& vertex, const shader::ShaderTypeName& pixel,
                 graphics::PipelineDesc desc, uint32 pixelPermutation) noexcept {
    auto vertexEntry = shaders.FindEntry(vertex.hash);
    if (!vertexEntry) {
        return Result<graphics::PipelineHandle>::Failure(vertexEntry.Error());
    }

    auto pixelEntry = shaders.FindEntry(pixel.hash, shader::NoVertexInputType, pixelPermutation);
    if (!pixelEntry) {
        return Result<graphics::PipelineHandle>::Failure(pixelEntry.Error());
    }

    render::PipelineCreationTimer timer;
    timer.Start(shaders, vertexEntry.Value(), &shaders, pixelEntry.Value());
    auto vs = shaders.DeviceShader(vertexEntry.Value());
    if (!vs) {
        return Result<graphics::PipelineHandle>::Failure(vs.Error());
    }

    auto ps = shaders.DeviceShader(pixelEntry.Value());
    if (!ps) {
        return Result<graphics::PipelineHandle>::Failure(ps.Error());
    }

    desc.vertexShader = vs.Value();
    desc.pixelShader = ps.Value();
    auto made = device.CreatePipeline(desc);
    timer.Finish(made.IsOk());
    return made;
}

} // namespace rocks::ui
