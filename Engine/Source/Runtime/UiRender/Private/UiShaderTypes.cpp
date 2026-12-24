#include <UiRender/UiShaderTypes.h>
#include <Core/Diagnostics/Log.h>
#include <Graphics/ShaderBindings.h>
#include <MaterialRuntime/MaterialFormatTier.h>
#include <MaterialSchema/MaterialShaderTraits.h>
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
constexpr char PlanePath[] = "/Engine/Private/Ui/UiWorldPlane.rsf";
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
constexpr shader::ShaderPermutationDimension UiSourceDimensions[] = {
    shader::ShaderPermutationDimension::Bool("UI_OUTPUT_GAMMA"),
    shader::ShaderPermutationDimension::Bool("UI_SOURCE_GAMMA")};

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

// 읽는 텍스처의 공간도 고르는 픽셀 셰이더다.
constexpr shader::ShaderTypeDesc SourcePixel(shader::ShaderTypeName name,
                                             StringView path) noexcept {
    shader::ShaderTypeDesc desc = Pixel(name, path);
    desc.permutation.dimensions = UiSourceDimensions;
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
constexpr shader::ShaderTypeDesc RetainedPixelDesc = SourcePixel(UiRetainedPixelType, ElementsPath);
constexpr shader::ShaderTypeDesc AlphaMaskPixelDesc =
    OutputPixel(UiAlphaMaskPixelType, ElementsPath);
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
constexpr shader::ShaderTypeDesc LineVertexDesc = Vertex(UiLineVertexType, LinesPath);
constexpr shader::ShaderTypeDesc LinePixelDesc = OutputPixel(UiLinePixelType, LinesPath);
constexpr shader::ShaderTypeDesc DistanceFieldTextVertexDesc =
    Vertex(UiDistanceFieldTextVertexType, DistanceFieldTextPath);
constexpr shader::ShaderTypeDesc SdfTextPixelDesc =
    OutputPixel(UiSdfTextPixelType, DistanceFieldTextPath);
constexpr shader::ShaderTypeDesc MsdfTextPixelDesc =
    OutputPixel(UiMsdfTextPixelType, DistanceFieldTextPath);
constexpr shader::ShaderTypeDesc PlaneVertexDesc = Vertex(UiWorldPlaneVertexType, PlanePath);
constexpr shader::ShaderTypeDesc PlanePixelDesc = Pixel(UiWorldPlanePixelType, PlanePath);
constexpr shader::ShaderTypeDesc PlaneVelocityPixelDesc =
    Pixel(UiWorldPlaneVelocityPixelType, PlanePath);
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
                                                   &PlaneVertexDesc,
                                                   &PlanePixelDesc,
                                                   &PlaneVelocityPixelDesc,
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
                                                   &HdrCompositePixelDesc};

Result<graphics::ShaderHandle> DeviceShader(render::ShaderSet& shaders,
                                            const shader::ShaderTypeName& type,
                                            uint32 permutation) noexcept {
    auto entry = shaders.FindEntry(type.hash, shader::NoVertexInputType, permutation);
    if (!entry) {
        return Result<graphics::ShaderHandle>::Failure(entry.Error());
    }

    return shaders.DeviceShader(entry.Value());
}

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
    auto vs = DeviceShader(shaders, vertex, 0);
    if (!vs) {
        return Result<graphics::PipelineHandle>::Failure(vs.Error());
    }

    auto ps = DeviceShader(shaders, pixel, pixelPermutation);
    if (!ps) {
        return Result<graphics::PipelineHandle>::Failure(ps.Error());
    }

    desc.vertexShader = vs.Value();
    desc.pixelShader = ps.Value();
    return device.CreatePipeline(desc);
}

} // namespace rocks::ui
