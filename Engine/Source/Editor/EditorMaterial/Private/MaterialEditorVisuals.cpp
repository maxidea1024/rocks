#include "MaterialEditorVisuals.h"

#include "EditorMaterialLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Text/NamePool.h>
#include <GraphView/GraphDomainVisuals.h>
#include <GraphView/GraphPinTypeColor.h>
#include <GraphView/GraphVisualRegistry.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <MaterialSchema/MaterialPinType.h>
#include <MaterialSchema/MaterialUnrealClassEntry.h>
#include <NodeGraph/NodeTypeRegistry.h>

namespace rocks::editor {

namespace {

// 노드 종류의 제목색 규칙 테이블이다(5.8절 ME1c2b 세부 1). UE 5.8 클래스 계층으로 GetNodeTitleColor
// 규칙을 판정하고, 대응표(MaterialNodeCatalog.json)로 Rocks 종류로 옮긴 생성 결과다(기본
// PureFunctionCall 색이 아닌 것만). 순서는 대응표 순이다.
constexpr MaterialTitleRuleEntry MaterialEditorTitleRules[] = {
    {"Material.Constant", MaterialTitleRule::Float},
    {"Material.Constant2", MaterialTitleRule::Vector},
    {"Material.Constant3", MaterialTitleRule::Vector},
    {"Material.Constant4", MaterialTitleRule::Vector},
    {"Material.StaticBool", MaterialTitleRule::Bool},
    {"Material.TextureCoordinate", MaterialTitleRule::Event},
    {"Material.VertexInterpolator", MaterialTitleRule::Result},
    {"Material.ScalarParameter", MaterialTitleRule::Float},
    {"Material.VectorParameter", MaterialTitleRule::Vector},
    {"Material.DoubleVectorParameter", MaterialTitleRule::Parameter},
    {"Material.ChannelMaskParameter", MaterialTitleRule::Vector},
    {"Material.StaticBoolParameter", MaterialTitleRule::Bool},
    {"Material.StaticSwitchParameter", MaterialTitleRule::Parameter},
    {"Material.StaticComponentMaskParameter", MaterialTitleRule::Parameter},
    {"Material.ParameterCollectionValue", MaterialTitleRule::Parameter},
    {"Material.ParameterCollectionTransform", MaterialTitleRule::Parameter},
    {"Material.CurveAtlasRowParameter", MaterialTitleRule::Float},
    {"Material.TextureObject", MaterialTitleRule::Object},
    {"Material.TextureObjectParameter", MaterialTitleRule::Object},
    {"Material.TextureSample", MaterialTitleRule::Object},
    {"Material.TextureSampleParameter2D", MaterialTitleRule::Object},
    {"Material.TextureSampleParameter2DArray", MaterialTitleRule::Object},
    {"Material.TextureSampleParameterCube", MaterialTitleRule::Object},
    {"Material.TextureSampleParameterCubeArray", MaterialTitleRule::Object},
    {"Material.TextureSampleParameterVolume", MaterialTitleRule::Object},
    {"Material.TextureSampleParameterSubUv", MaterialTitleRule::Object},
    {"Material.AntialiasedTextureMask", MaterialTitleRule::Object},
    {"Material.TextureCollectionParameter", MaterialTitleRule::Parameter},
    {"Material.ParticleSubUv", MaterialTitleRule::Object},
    {"Material.SparseVolumeTextureObject", MaterialTitleRule::Object},
    {"Material.SparseVolumeTextureObjectParameter", MaterialTitleRule::Object},
    {"Material.SparseVolumeTextureSample", MaterialTitleRule::Object},
    {"Material.SparseVolumeTextureSampleParameter", MaterialTitleRule::Object},
    {"Material.DynamicParameter", MaterialTitleRule::Parameter},
    {"Material.FunctionCall", MaterialTitleRule::FunctionCall},
    {"Material.FunctionInput", MaterialTitleRule::Event},
    {"Material.FunctionOutput", MaterialTitleRule::Result},
    {"Material.LayerOutput", MaterialTitleRule::Result},
    {"Material.AttributeLayers", MaterialTitleRule::FunctionCall},
    {"Material.LayerStack", MaterialTitleRule::FunctionCall},
    {"Material.SurfaceSlab", MaterialTitleRule::Substrate},
    {"Material.SurfaceSimpleClearCoat", MaterialTitleRule::Substrate},
    {"Material.SurfaceUnlit", MaterialTitleRule::Substrate},
    {"Material.SurfaceHair", MaterialTitleRule::Substrate},
    {"Material.SurfaceEye", MaterialTitleRule::Substrate},
    {"Material.SurfaceSingleLayerWater", MaterialTitleRule::Substrate},
    {"Material.SurfaceVolumetricFogCloud", MaterialTitleRule::Substrate},
    {"Material.SurfaceHorizontalMix", MaterialTitleRule::Substrate},
    {"Material.SurfaceVerticalLayer", MaterialTitleRule::Substrate},
    {"Material.SurfaceAdd", MaterialTitleRule::Substrate},
    {"Material.SurfaceWeight", MaterialTitleRule::Substrate},
    {"Material.SurfaceSelect", MaterialTitleRule::Substrate},
    {"Material.SurfaceFromShadingModel", MaterialTitleRule::Substrate},
    {"Material.SurfaceFromAttributes", MaterialTitleRule::Substrate},
    {"Material.SurfaceLightFunction", MaterialTitleRule::Substrate},
    {"Material.SurfacePostProcess", MaterialTitleRule::Substrate},
    {"Material.SurfaceUserInterface", MaterialTitleRule::Substrate},
    {"Material.SurfaceToDecal", MaterialTitleRule::Substrate},
    {"Material.TransmittanceToMeanFreePath", MaterialTitleRule::Substrate},
    {"Material.MetalnessToDiffuseAlbedoF0", MaterialTitleRule::Substrate},
    {"Material.HazinessToSecondaryRoughness", MaterialTitleRule::Substrate},
    {"Material.ThinFilm", MaterialTitleRule::Substrate},
    {"Material.SurfaceToon", MaterialTitleRule::Substrate},
    {"Material.BentNormalOutput", MaterialTitleRule::Result},
    {"Material.ClearCoatNormalOutput", MaterialTitleRule::Result},
    {"Material.TangentOutput", MaterialTitleRule::Result},
    {"Material.ThinTranslucentOutput", MaterialTitleRule::Result},
    {"Material.AbsorptionMediumOutput", MaterialTitleRule::Result},
    {"Material.SubsurfaceMediumOutput", MaterialTitleRule::Result},
    {"Material.SingleLayerWaterOutput", MaterialTitleRule::Result},
    {"Material.VolumetricAdvancedOutput", MaterialTitleRule::Result},
    {"Material.VolumetricCloudEmptySpaceSkippingOutput", MaterialTitleRule::Result},
    {"Material.FirstPersonOutput", MaterialTitleRule::Result},
    {"Material.MotionVectorWorldOffsetOutput", MaterialTitleRule::Result},
    {"Material.TemporalResponsivenessOutput", MaterialTitleRule::Result},
    {"Material.RuntimeVirtualTextureOutput", MaterialTitleRule::Result},
    {"Material.NeuralNetworkInput", MaterialTitleRule::Result},
    {"Material.MaterialCacheOutput", MaterialTitleRule::Result},
    {"Material.RuntimeVirtualTextureSampleParameter", MaterialTitleRule::Parameter},
    {"Material.FontSample", MaterialTitleRule::Object},
    {"Material.FontSampleParameter", MaterialTitleRule::Object},
    {"Landscape.GrassOutput", MaterialTitleRule::Result},
    {"Landscape.PhysicalMaterialOutput", MaterialTitleRule::Result},
    {"MaterialX.TextureSampleParameterBlur", MaterialTitleRule::Object},
    {"Sprite2D.SpriteTextureSampler", MaterialTitleRule::Object},
    {"RenderTrace.PhysicalMaterialOutput", MaterialTitleRule::Result},
};

// 마스크 핀 색을 달지 않는 노드 종류다. UE에서 bShowMaskColorsOnPin을 끄는 생성자 일곱
// (MaterialExpressions.cpp 여섯과 MaterialX Fractal)과 그 값을 물려받는 파생 식을 UE 5.8 클래스
// 계층으로 찾아 대응표로 옮긴 생성 결과다.
constexpr StringView MaterialEditorMaskColorlessNodeTypes[] = {
    "Material.BreakAttributes",
    "Material.ChannelMaskParameter",
    "Material.FontSignedDistance",
    "Material.MaterialCacheOutput",
    "MaterialX.Fractal",
    "Material.RuntimeVirtualTextureSample",
    "Material.RuntimeVirtualTextureSampleParameter",
    "Material.SparseVolumeTextureObjectParameter",
    "Material.SparseVolumeTextureSample",
    "Material.SparseVolumeTextureSampleParameter",
};

// 단일 채널 출력 마스크 테이블이다(ME1c2b1b 세부 2). UE 5.8 생성자의
// Outputs.Add(FExpressionOutput(이름, Mask, R, G, B, A))를 부모 생성자부터 따라가(Reset이면 비움)
// R·G·B·A 중 하나만 켜진 출력을 모으고 대응표로 Rocks 종류로 옮긴 생성 결과다. 열쇠는 UE 출력
// 이름이 같은 핀, 이름이 비었으면 같은 자리의 출력이다(DynamicParameter 출력 0–3은 동적 핀
// Param1–4). 아직 Rocks 정의가 없는 플러그인 노드(MaterialX·Sprite2D)는 UE 출력 이름을 열쇠로
// 둔다. 마스크 색 제외 종류는 없다.
constexpr MaterialOutputMaskEntry MaterialEditorOutputMasks[] = {
    {"Material.AntialiasedTextureMask", "Result", MaterialMaskChannel::Red},
    {"Material.Constant2", "R", MaterialMaskChannel::Red},
    {"Material.Constant2", "G", MaterialMaskChannel::Green},
    {"Material.Constant3", "R", MaterialMaskChannel::Red},
    {"Material.Constant3", "G", MaterialMaskChannel::Green},
    {"Material.Constant3", "B", MaterialMaskChannel::Blue},
    {"Material.Constant4", "R", MaterialMaskChannel::Red},
    {"Material.Constant4", "G", MaterialMaskChannel::Green},
    {"Material.Constant4", "B", MaterialMaskChannel::Blue},
    {"Material.Constant4", "A", MaterialMaskChannel::Alpha},
    {"Material.CurveAtlasRowParameter", "R", MaterialMaskChannel::Red},
    {"Material.CurveAtlasRowParameter", "G", MaterialMaskChannel::Green},
    {"Material.CurveAtlasRowParameter", "B", MaterialMaskChannel::Blue},
    {"Material.CurveAtlasRowParameter", "A", MaterialMaskChannel::Alpha},
    {"Material.DecalBufferTexture", "A", MaterialMaskChannel::Alpha},
    {"Material.DecalColor", "R", MaterialMaskChannel::Red},
    {"Material.DecalColor", "G", MaterialMaskChannel::Green},
    {"Material.DecalColor", "B", MaterialMaskChannel::Blue},
    {"Material.DecalColor", "A", MaterialMaskChannel::Alpha},
    {"Material.DoubleVectorParameter", "X", MaterialMaskChannel::Red},
    {"Material.DoubleVectorParameter", "Y", MaterialMaskChannel::Green},
    {"Material.DoubleVectorParameter", "Z", MaterialMaskChannel::Blue},
    {"Material.DoubleVectorParameter", "W", MaterialMaskChannel::Alpha},
    {"Material.DynamicParameter", "Param1", MaterialMaskChannel::Red, true},
    {"Material.DynamicParameter", "Param2", MaterialMaskChannel::Green, true},
    {"Material.DynamicParameter", "Param3", MaterialMaskChannel::Blue, true},
    {"Material.DynamicParameter", "Param4", MaterialMaskChannel::Alpha, true},
    {"Material.FontSample", "R", MaterialMaskChannel::Red},
    {"Material.FontSample", "G", MaterialMaskChannel::Green},
    {"Material.FontSample", "B", MaterialMaskChannel::Blue},
    {"Material.FontSample", "A", MaterialMaskChannel::Alpha},
    {"Material.FontSampleParameter", "R", MaterialMaskChannel::Red},
    {"Material.FontSampleParameter", "G", MaterialMaskChannel::Green},
    {"Material.FontSampleParameter", "B", MaterialMaskChannel::Blue},
    {"Material.FontSampleParameter", "A", MaterialMaskChannel::Alpha},
    {"Material.HairAttributes", "U", MaterialMaskChannel::Red},
    {"Material.HairAttributes", "V", MaterialMaskChannel::Green},
    {"Material.HairAttributes", "Length", MaterialMaskChannel::Red},
    {"Material.HairAttributes", "Radius", MaterialMaskChannel::Green},
    {"Material.HairAttributes", "Seed", MaterialMaskChannel::Red},
    {"Material.HairAttributes", "Roughness", MaterialMaskChannel::Red},
    {"Material.HairAttributes", "Depth", MaterialMaskChannel::Red},
    {"Material.HairAttributes", "Coverage", MaterialMaskChannel::Red},
    {"Material.HairAttributes", "Group Index", MaterialMaskChannel::Red},
    {"Material.HairAttributes", "AO", MaterialMaskChannel::Red},
    {"Material.HairAttributes", "Clump ID", MaterialMaskChannel::Red},
    {"Material.LocalPosition", "Z", MaterialMaskChannel::Blue},
    {"MaterialX.TextureSampleParameterBlur", "R", MaterialMaskChannel::Red},
    {"MaterialX.TextureSampleParameterBlur", "G", MaterialMaskChannel::Green},
    {"MaterialX.TextureSampleParameterBlur", "B", MaterialMaskChannel::Blue},
    {"MaterialX.TextureSampleParameterBlur", "A", MaterialMaskChannel::Alpha},
    {"Material.ParticleColor", "R", MaterialMaskChannel::Red},
    {"Material.ParticleColor", "G", MaterialMaskChannel::Green},
    {"Material.ParticleColor", "B", MaterialMaskChannel::Blue},
    {"Material.ParticleColor", "A", MaterialMaskChannel::Alpha},
    {"Material.ParticleSpriteRotation", "Rad", MaterialMaskChannel::Red},
    {"Material.ParticleSpriteRotation", "Deg", MaterialMaskChannel::Green},
    {"Material.ParticleSubUv", "R", MaterialMaskChannel::Red},
    {"Material.ParticleSubUv", "G", MaterialMaskChannel::Green},
    {"Material.ParticleSubUv", "B", MaterialMaskChannel::Blue},
    {"Material.ParticleSubUv", "A", MaterialMaskChannel::Alpha},
    {"Material.PathTracingBufferTexture", "A", MaterialMaskChannel::Alpha},
    {"Material.PixelDepth", "Result", MaterialMaskChannel::Red},
    {"Material.SceneColor", "A", MaterialMaskChannel::Alpha},
    {"Material.SceneDepth", "Result", MaterialMaskChannel::Red},
    {"Material.SceneDepthWithoutWater", "Result", MaterialMaskChannel::Red},
    {"Sprite2D.SpriteTextureSampler", "R", MaterialMaskChannel::Red},
    {"Sprite2D.SpriteTextureSampler", "G", MaterialMaskChannel::Green},
    {"Sprite2D.SpriteTextureSampler", "B", MaterialMaskChannel::Blue},
    {"Sprite2D.SpriteTextureSampler", "A", MaterialMaskChannel::Alpha},
    {"Material.TextureSample", "R", MaterialMaskChannel::Red},
    {"Material.TextureSample", "G", MaterialMaskChannel::Green},
    {"Material.TextureSample", "B", MaterialMaskChannel::Blue},
    {"Material.TextureSample", "A", MaterialMaskChannel::Alpha},
    {"Material.TextureSampleParameter2D", "R", MaterialMaskChannel::Red},
    {"Material.TextureSampleParameter2D", "G", MaterialMaskChannel::Green},
    {"Material.TextureSampleParameter2D", "B", MaterialMaskChannel::Blue},
    {"Material.TextureSampleParameter2D", "A", MaterialMaskChannel::Alpha},
    {"Material.TextureSampleParameter2DArray", "R", MaterialMaskChannel::Red},
    {"Material.TextureSampleParameter2DArray", "G", MaterialMaskChannel::Green},
    {"Material.TextureSampleParameter2DArray", "B", MaterialMaskChannel::Blue},
    {"Material.TextureSampleParameter2DArray", "A", MaterialMaskChannel::Alpha},
    {"Material.TextureSampleParameterCube", "R", MaterialMaskChannel::Red},
    {"Material.TextureSampleParameterCube", "G", MaterialMaskChannel::Green},
    {"Material.TextureSampleParameterCube", "B", MaterialMaskChannel::Blue},
    {"Material.TextureSampleParameterCube", "A", MaterialMaskChannel::Alpha},
    {"Material.TextureSampleParameterCubeArray", "R", MaterialMaskChannel::Red},
    {"Material.TextureSampleParameterCubeArray", "G", MaterialMaskChannel::Green},
    {"Material.TextureSampleParameterCubeArray", "B", MaterialMaskChannel::Blue},
    {"Material.TextureSampleParameterCubeArray", "A", MaterialMaskChannel::Alpha},
    {"Material.TextureSampleParameterSubUv", "R", MaterialMaskChannel::Red},
    {"Material.TextureSampleParameterSubUv", "G", MaterialMaskChannel::Green},
    {"Material.TextureSampleParameterSubUv", "B", MaterialMaskChannel::Blue},
    {"Material.TextureSampleParameterSubUv", "A", MaterialMaskChannel::Alpha},
    {"Material.TextureSampleParameterVolume", "R", MaterialMaskChannel::Red},
    {"Material.TextureSampleParameterVolume", "G", MaterialMaskChannel::Green},
    {"Material.TextureSampleParameterVolume", "B", MaterialMaskChannel::Blue},
    {"Material.TextureSampleParameterVolume", "A", MaterialMaskChannel::Alpha},
    {"Material.VectorParameter", "R", MaterialMaskChannel::Red},
    {"Material.VectorParameter", "G", MaterialMaskChannel::Green},
    {"Material.VectorParameter", "B", MaterialMaskChannel::Blue},
    {"Material.VectorParameter", "A", MaterialMaskChannel::Alpha},
    {"Material.VertexColor", "R", MaterialMaskChannel::Red},
    {"Material.VertexColor", "G", MaterialMaskChannel::Green},
    {"Material.VertexColor", "B", MaterialMaskChannel::Blue},
    {"Material.VertexColor", "A", MaterialMaskChannel::Alpha},
    {"Material.WorldPosition", "Z", MaterialMaskChannel::Blue},
};

// Surface 출력이 언제나 Substrate 색인 BSDF 노드 종류다(UE 5.8 클래스 계층의 SubstrateBSDF 파생
// 식을 대응표로 옮긴 생성 결과).
constexpr StringView MaterialEditorSubstrateBsdfNodeTypes[] = {
    "Material.SurfaceAdd",
    "Material.SurfaceFromAttributes",
    "Material.SurfaceToDecal",
    "Material.SurfaceEye",
    "Material.SurfaceHair",
    "Material.SurfaceHorizontalMix",
    "Material.SurfaceLightFunction",
    "Material.SurfacePostProcess",
    "Material.SurfaceSelect",
    "Material.SurfaceFromShadingModel",
    "Material.SurfaceSimpleClearCoat",
    "Material.SurfaceSingleLayerWater",
    "Material.SurfaceSlab",
    "Material.SurfaceToon",
    "Material.SurfaceUserInterface",
    "Material.SurfaceUnlit",
    "Material.SurfaceVerticalLayer",
    "Material.SurfaceVolumetricFogCloud",
    "Material.SurfaceWeight",
};

// Substrate 연산 입력이다(UE FSubstrateWidget::GetPinColor의 연산 네 종류 — 입력 0은 Color0, 1은
// Color1).
constexpr MaterialSubstrateOperatorInput MaterialEditorOperatorInputs[] = {
    {"Material.SurfaceVerticalLayer", "Top", false},
    {"Material.SurfaceVerticalLayer", "Base", true},
    {"Material.SurfaceHorizontalMix", "Background", false},
    {"Material.SurfaceHorizontalMix", "Foreground", true},
    {"Material.SurfaceSelect", "A", false},
    {"Material.SurfaceSelect", "B", true},
    {"Material.SurfaceAdd", "A", false},
    {"Material.SurfaceAdd", "B", true}};

// Substrate 타입 핀이 연결 상태와 상관없이 Substrate 색인 함수 노드다(UE FunctionCall·
// FunctionInput·FunctionOutput의 Substrate 핀 — 입력·출력, 동적 핀 포함). UE는
// IsA(FunctionOutput)이라 파생 MaterialLayerOutput도 들지만 Rocks Material.LayerOutput은
// MaterialAttributes 핀뿐이라 넣지 않는다(Surface 핀이 생기면 넣는다 — 5.8절 개정 16).
constexpr StringView MaterialEditorSubstrateFunctionNodeTypes[] = {
    "Material.FunctionCall", "Material.FunctionInput", "Material.FunctionOutput"};

// UE FSubstrateWidget 연산 입력 accent 바이트 색이다(AccentBlue #26BBFF·AccentGreen #8BC24A).
constexpr Color MaterialEditorAccentBlueBytes(0x26, 0xBB, 0xFF);
constexpr Color MaterialEditorAccentGreenBytes(0x8B, 0xC2, 0x4A);

// UE GraphEditorSettings 기본 제목색이다(5.8절 ME1c2b 세부 1).
constexpr LinearColor MaterialEditorBoolTitleColor{0.3f, 0.0f, 0.0f, 1.0f};
constexpr LinearColor MaterialEditorFloatTitleColor{0.357667f, 1.0f, 0.06f, 1.0f};
constexpr LinearColor MaterialEditorVectorTitleColor{1.0f, 0.591255f, 0.016512f, 1.0f};
constexpr LinearColor MaterialEditorObjectTitleColor{0.0f, 0.4f, 0.91f, 1.0f};
constexpr LinearColor MaterialEditorEventTitleColor{1.0f, 0.0f, 0.0f, 1.0f};
constexpr LinearColor MaterialEditorFunctionCallTitleColor{0.190525f, 0.583898f, 1.0f, 1.0f};
constexpr LinearColor MaterialEditorResultTitleColor{1.0f, 0.65f, 0.4f, 1.0f};
// UE 바이트 색(FColor)이다 — 매개변수 0·128·128, Substrate 181·29·230.
constexpr Color MaterialEditorParameterTitleBytes(0, 128, 128);
constexpr Color MaterialEditorSubstrateTitleBytes(181, 29, 230);

// UE 바이트 색(FColor)을 선형 색으로 옮긴다. UE는 FColor를 FLinearColor로 돌려줄 때 암시적
// 생성자가 sRGB decode를 한다(그래서 0·128·128은 0·0.2158·0.2158이다).
LinearColor MaterialEditorByteColor(Color bytes) noexcept {
    return LinearColor::FromSRGB(bytes);
}

// 도메인 둘이다(같은 테이블).
constexpr StringView MaterialEditorVisualDomains[] = {material::MaterialDomainName,
                                                      material::MaterialFunctionDomainName};

// 노드 종류 이름을 찾는다. 등록된 적 없는 이름(pool에 없음)이면 빈 Name이다 — 그 종류가 등록부에
// 없다는 뜻이다(플러그인·선행 조건이 없는 노드 — MaterialUnrealClassEntry 계약).
Name MaterialEditorFindName(const nodegraph::NodeTypeRegistry& registry, StringView text) noexcept {
    auto found = registry.Names().TryFind(text);
    return found ? found.Value() : Name();
}

// 종류가 domain 등록부에 있으면 그 종류다(없으면 nullptr — 플러그인·선행 조건이 없는 노드, 또는
// 테이블 오류).
const nodegraph::RegisteredNodeType*
MaterialEditorFindNodeType(const nodegraph::NodeTypeRegistry& registry, Name domain,
                           StringView nodeType) noexcept {
    const Name type = MaterialEditorFindName(registry, nodeType);
    return type.IsNone() ? nullptr : registry.FindNodeType(domain, type);
}

// 종류의 정적 출력 핀 중 열쇠가 key인 것이다(없으면 nullptr).
const nodegraph::PinDescriptor*
MaterialEditorFindStaticOutput(const nodegraph::NodeTypeDescriptor& descriptor, Name key) noexcept {
    for (const nodegraph::PinDescriptor& pin : descriptor.staticPins) {
        if (pin.direction == nodegraph::PinDirection::Output && pin.key == key) {
            return &pin;
        }
    }

    return nullptr;
}

// 마스크 줄이 등록된 노드와 맞지 않으면 참이다(5.8절 개정 16). 정적 줄은 그 열쇠의 정적 출력 핀이
// 있어야 한다(노드에 동적 핀 함수가 있어도 — TextureSample·SceneDepth의 마스크 출력은 정적 핀).
// 동적 줄은 노드에 동적 핀 함수가 있고 그 열쇠가 정적 출력이 아니어야 한다(열쇠 자체는
// MaterialSchema 동적 핀 시험이 본다).
bool MaterialEditorMaskRowInvalid(const nodegraph::NodeTypeRegistry& registry,
                                  const nodegraph::RegisteredNodeType& node,
                                  const MaterialOutputMaskEntry& mask) noexcept {
    const Name key = MaterialEditorFindName(registry, mask.outputKey);
    const bool staticOutput =
        !key.IsNone() && MaterialEditorFindStaticOutput(node.descriptor, key) != nullptr;
    if (!mask.dynamicPin) {
        return !staticOutput;
    }

    return node.descriptor.dynamicPins == nullptr || staticOutput;
}

// 연산 입력 줄의 열쇠가 노드의 Surface 타입 정적 입력 핀이면 그 열쇠다(아니면 None — 테이블 오류).
Name MaterialEditorFindOperatorInput(const nodegraph::NodeTypeRegistry& registry,
                                     const nodegraph::RegisteredNodeType& node,
                                     StringView inputKey) noexcept {
    const nodegraph::PinTypeId surface =
        static_cast<nodegraph::PinTypeId>(material::MaterialPinType::Surface);
    const Name key = MaterialEditorFindName(registry, inputKey);
    if (key.IsNone()) {
        return Name();
    }

    for (const nodegraph::PinDescriptor& pin : node.descriptor.staticPins) {
        if (pin.direction == nodegraph::PinDirection::Input && pin.key == key &&
            pin.type == surface) {
            return key;
        }
    }

    return Name();
}

// 테이블의 종류 이름이 대응표의 노드 종류가 아니면 Error 로그를 남긴다. table은 로그에 적는 테이블
// 이름이다.
void MaterialEditorLogUnknownNodeType(StringView table, StringView nodeType) noexcept {
    if (!MaterialIsCatalogNodeType(nodeType)) {
        Log::Error(LogEditorMaterial,
                   "The material {Table} table names {NodeType}, which is not a material catalog "
                   "node type",
                   table, nodeType);
    }
}

// 정적 테이블의 잘못된 줄(대응표에 없는 종류 이름·마스크 줄의 없는 출력 핀)을 한 번 Error 로그로
// 남긴다(도메인마다 되풀이하지 않는다 — 그 줄은 건너뛴다. 시험이 잡는다). 출력 핀은 materialDomain
// 등록부로 본다(없으면 None — 그 검사를 건너뛴다).
void MaterialEditorLogTableErrors(const nodegraph::NodeTypeRegistry& registry,
                                  Name materialDomain) noexcept {
    for (const MaterialTitleRuleEntry& rule : MaterialEditorTitleRules) {
        MaterialEditorLogUnknownNodeType("title color", rule.nodeType);
    }

    for (const StringView nodeType : MaterialEditorMaskColorlessNodeTypes) {
        MaterialEditorLogUnknownNodeType("mask color exclusion", nodeType);
    }

    for (const MaterialOutputMaskEntry& mask : MaterialEditorOutputMasks) {
        if (!MaterialIsCatalogNodeType(mask.nodeType)) {
            MaterialEditorLogUnknownNodeType("output mask", mask.nodeType);
            continue;
        }

        const nodegraph::RegisteredNodeType* node =
            materialDomain.IsNone()
                ? nullptr
                : MaterialEditorFindNodeType(registry, materialDomain, mask.nodeType);
        if (node != nullptr && MaterialEditorMaskRowInvalid(registry, *node, mask)) {
            Log::Error(LogEditorMaterial,
                       "The material output mask table names output {Key} of {NodeType}, which the "
                       "node type does not have as a {Source} output",
                       mask.outputKey, mask.nodeType,
                       mask.dynamicPin ? StringView("dynamic") : StringView("static"));
        }
    }

    const Span<const StringView> substrateTables[] = {
        Span<const StringView>(MaterialEditorSubstrateBsdfNodeTypes),
        Span<const StringView>(MaterialEditorSubstrateFunctionNodeTypes)};
    for (const Span<const StringView> nodeTypes : substrateTables) {
        for (const StringView nodeType : nodeTypes) {
            MaterialEditorLogUnknownNodeType("Substrate pin", nodeType);
        }
    }

    for (const MaterialSubstrateOperatorInput& operatorInput : MaterialEditorOperatorInputs) {
        if (!MaterialIsCatalogNodeType(operatorInput.nodeType)) {
            MaterialEditorLogUnknownNodeType("Substrate pin", operatorInput.nodeType);
            continue;
        }

        const nodegraph::RegisteredNodeType* node =
            materialDomain.IsNone()
                ? nullptr
                : MaterialEditorFindNodeType(registry, materialDomain, operatorInput.nodeType);
        if (node != nullptr &&
            MaterialEditorFindOperatorInput(registry, *node, operatorInput.inputKey).IsNone()) {
            Log::Error(LogEditorMaterial,
                       "The material Substrate operator table names input {Key} of {NodeType}, "
                       "which is not a Surface input of the node type",
                       operatorInput.inputKey, operatorInput.nodeType);
        }
    }
}

// Substrate 핀 규칙이다(ME1c2b1b 세부 3 — UE FSubstrateWidget::GetPinColor). 연결 안 된 Surface 핀
// Substrate 색은 도메인 테이블(unconnectedPinTypeColors)이 맡는다.
Result<void> MaterialEditorRegisterSubstratePins(GraphVisualRegistry& visuals,
                                                 const nodegraph::NodeTypeRegistry& registry,
                                                 Name domain) noexcept {
    const nodegraph::PinTypeId surface =
        static_cast<nodegraph::PinTypeId>(material::MaterialPinType::Surface);

    // 연산 입력: 연결됐을 때 accent 색이다(연결 안 되면 Substrate 색 — 도메인 테이블).
    for (const MaterialSubstrateOperatorInput& operatorInput : MaterialEditorOperatorInputs) {
        const nodegraph::RegisteredNodeType* node =
            MaterialEditorFindNodeType(registry, domain, operatorInput.nodeType);
        if (node == nullptr) {
            continue;
        }

        // Surface 정적 입력이 아닌 줄은 MaterialEditorLogTableErrors가 이미 Error 로그를 남겼다.
        const Name key = MaterialEditorFindOperatorInput(registry, *node, operatorInput.inputKey);
        if (key.IsNone()) {
            continue;
        }

        const LinearColor accent = operatorInput.second ? MaterialSubstrateOperatorColor1()
                                                        : MaterialSubstrateOperatorColor0();
        if (auto set = visuals.SetPinColor(domain, node->descriptor.type, key, accent,
                                           GraphPinColorState::Connected);
            !set) {
            return set;
        }
    }

    // 함수 호출·입력·출력: Substrate 타입 핀(동적 핀 포함)은 언제나 Substrate 색이다.
    for (const StringView nodeType : MaterialEditorSubstrateFunctionNodeTypes) {
        const nodegraph::RegisteredNodeType* node =
            MaterialEditorFindNodeType(registry, domain, nodeType);
        if (node == nullptr) {
            continue;
        }

        if (auto set = visuals.SetNodePinTypeColor(domain, node->descriptor.type, surface,
                                                   MaterialSubstrateColor);
            !set) {
            return set;
        }
    }

    // BSDF 파생 노드: Surface 타입 정적 출력은 언제나 Substrate 색이다.
    for (const StringView nodeType : MaterialEditorSubstrateBsdfNodeTypes) {
        const nodegraph::RegisteredNodeType* node =
            MaterialEditorFindNodeType(registry, domain, nodeType);
        if (node == nullptr) {
            continue;
        }

        for (const nodegraph::PinDescriptor& pin : node->descriptor.staticPins) {
            if (pin.direction != nodegraph::PinDirection::Output || pin.type != surface) {
                continue;
            }

            if (auto set = visuals.SetPinColor(domain, node->descriptor.type, pin.key,
                                               MaterialSubstrateColor);
                !set) {
                return set;
            }
        }
    }

    // 결과 노드: 핀이 PC_MaterialInput이라 Surface 입력도 언제나 흰색이다(UE
    // SGraphNodeMaterialResult는 Substrate 핀 색을 부르지 않는다).
    const Name output = MaterialEditorFindName(registry, material::MaterialOutputNodeTypeName);
    const nodegraph::RegisteredNodeType* result =
        output.IsNone() ? nullptr : registry.FindNodeType(domain, output);
    if (result != nullptr) {
        for (const nodegraph::PinDescriptor& pin : result->descriptor.staticPins) {
            if (pin.direction != nodegraph::PinDirection::Input || pin.type != surface) {
                continue;
            }

            if (auto set = visuals.SetPinColor(domain, output, pin.key, MaterialActivePinColor);
                !set) {
                return set;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> MaterialEditorRegisterDomain(GraphVisualRegistry& visuals,
                                          const nodegraph::NodeTypeRegistry& registry,
                                          Name domain) noexcept {
    // 핀은 UE 기본 모양(예전 HLSL 생성기)이라 흰색이다. Surface(Substrate) 핀은 연결되지 않았을
    // 때만 Substrate 색이다(UE FSubstrateWidget::GetPinColor 마지막 규칙 — ME1c2b1b 세부 3).
    LinearColor pinColors[material::MaterialPinTypeCount];
    for (LinearColor& color : pinColors) {
        color = MaterialActivePinColor;
    }

    const nodegraph::PinTypeId surface =
        static_cast<nodegraph::PinTypeId>(material::MaterialPinType::Surface);
    const GraphPinTypeColor substrateColors[] = {{surface, MaterialSubstrateColor}};
    GraphDomainVisuals domainVisuals;
    domainVisuals.domain = domain;
    domainVisuals.pinTypeColors = pinColors;
    domainVisuals.defaultPinColor = MaterialActivePinColor;
    domainVisuals.wildcardPinColor = MaterialActivePinColor;
    domainVisuals.nodeTitleColor = MaterialPureFunctionTitleColor;
    domainVisuals.wireColorMode = GraphWireColorMode::Fixed;
    domainVisuals.wireColor = MaterialActivePinColor;
    domainVisuals.wireTypeColors = substrateColors;
    domainVisuals.unconnectedPinTypeColors = substrateColors;
    domainVisuals.hoverDeemphasisDarkFraction = MaterialHoverDeemphasisDarkFraction;
    if (auto registered = visuals.RegisterDomain(domainVisuals); !registered) {
        return registered;
    }

    // 제목색: 등록부에 있는 종류만 단다. 노드가 없는 줄은 MaterialEditorLogTableErrors가 이미 Error
    // 로그를 남겼다(도메인마다 다시 남기지 않는다).
    for (const MaterialTitleRuleEntry& rule : MaterialEditorTitleRules) {
        const nodegraph::RegisteredNodeType* node =
            MaterialEditorFindNodeType(registry, domain, rule.nodeType);
        if (node == nullptr) {
            continue;
        }

        if (auto set = visuals.SetNodeTitleColor(domain, node->descriptor.type,
                                                 MaterialTitleRuleColor(rule.rule));
            !set) {
            return set;
        }
    }

    const Name output = MaterialEditorFindName(registry, material::MaterialOutputNodeTypeName);
    if (!output.IsNone() && registry.FindNodeType(domain, output) != nullptr) {
        if (auto set = visuals.SetNodeTitleColor(domain, output,
                                                 MaterialTitleRuleColor(MaterialTitleRule::Result));
            !set) {
            return set;
        }
    }

    // 마스크 출력 핀 색: 출력 마스크 테이블의 줄마다 노드가 등록부에 있으면 그 열쇠에 Always 색을
    // 단다. 잘못된 줄은 MaterialEditorLogTableErrors가 이미 Error 로그를 남겼다.
    for (const MaterialOutputMaskEntry& mask : MaterialEditorOutputMasks) {
        const nodegraph::RegisteredNodeType* node =
            MaterialEditorFindNodeType(registry, domain, mask.nodeType);
        if (node == nullptr || MaterialEditorMaskRowInvalid(registry, *node, mask)) {
            continue;
        }

        // 동적 핀 열쇠는 노드 핀을 모으기 전이라 pool에 없을 수 있다 — intern한다(같은 pool이라
        // 뒤에 동적 핀 함수가 만든 열쇠와 같다).
        auto key = registry.Names().TryIntern(mask.outputKey);
        if (!key) {
            return Result<void>::Failure(key.Error());
        }

        if (auto set = visuals.SetPinColor(domain, node->descriptor.type, key.Value(),
                                           MaterialMaskChannelColor(mask.channel));
            !set) {
            return set;
        }
    }

    return MaterialEditorRegisterSubstratePins(visuals, registry, domain);
}

} // namespace

LinearColor MaterialTitleRuleColor(MaterialTitleRule rule) noexcept {
    switch (rule) {
    case MaterialTitleRule::Bool:
        return MaterialEditorBoolTitleColor;
    case MaterialTitleRule::Float:
        return MaterialEditorFloatTitleColor;
    case MaterialTitleRule::Vector:
        return MaterialEditorVectorTitleColor;
    case MaterialTitleRule::Object:
        return MaterialEditorObjectTitleColor;
    case MaterialTitleRule::Event:
        return MaterialEditorEventTitleColor;
    case MaterialTitleRule::FunctionCall:
        return MaterialEditorFunctionCallTitleColor;
    case MaterialTitleRule::Result:
        return MaterialEditorResultTitleColor;
    case MaterialTitleRule::Parameter:
        return MaterialEditorByteColor(MaterialEditorParameterTitleBytes);
    case MaterialTitleRule::Substrate:
        return MaterialEditorByteColor(MaterialEditorSubstrateTitleBytes);
    }

    return MaterialPureFunctionTitleColor;
}

Span<const MaterialTitleRuleEntry> MaterialTitleRuleEntries() noexcept {
    return MaterialEditorTitleRules;
}

Span<const StringView> MaterialMaskColorlessNodeTypes() noexcept {
    return MaterialEditorMaskColorlessNodeTypes;
}

LinearColor MaterialMaskChannelColor(MaterialMaskChannel channel) noexcept {
    switch (channel) {
    case MaterialMaskChannel::Red:
        return MaterialRedPinColor;
    case MaterialMaskChannel::Green:
        return MaterialGreenPinColor;
    case MaterialMaskChannel::Blue:
        return MaterialBluePinColor;
    case MaterialMaskChannel::Alpha:
        return MaterialAlphaPinColor;
    }

    return MaterialActivePinColor;
}

Span<const MaterialOutputMaskEntry> MaterialOutputMaskEntries() noexcept {
    return MaterialEditorOutputMasks;
}

Span<const StringView> MaterialSubstrateBsdfNodeTypes() noexcept {
    return MaterialEditorSubstrateBsdfNodeTypes;
}

Span<const StringView> MaterialSubstrateFunctionNodeTypes() noexcept {
    return MaterialEditorSubstrateFunctionNodeTypes;
}

Span<const MaterialSubstrateOperatorInput> MaterialSubstrateOperatorInputs() noexcept {
    return MaterialEditorOperatorInputs;
}

bool MaterialIsCatalogNodeType(StringView nodeType) noexcept {
    if (nodeType.IsEmpty()) {
        return false;
    }

    for (const material::MaterialUnrealClassEntry& entry : material::MaterialUnrealClassEntries()) {
        if (entry.node == nodeType) {
            return true;
        }
    }

    return false;
}

LinearColor MaterialSubstrateOperatorColor0() noexcept {
    return MaterialEditorByteColor(MaterialEditorAccentBlueBytes);
}

LinearColor MaterialSubstrateOperatorColor1() noexcept {
    return MaterialEditorByteColor(MaterialEditorAccentGreenBytes);
}

Result<SharedPtr<const GraphVisualRegistry>>
MakeMaterialEditorVisuals(Allocator& allocator,
                          const nodegraph::NodeTypeRegistry& registry) noexcept {
    auto visuals = SharedPtr<GraphVisualRegistry>::TryMake(allocator, allocator);
    if (!visuals) {
        return Result<SharedPtr<const GraphVisualRegistry>>::Failure(visuals.Error());
    }

    MaterialEditorLogTableErrors(registry,
                                 MaterialEditorFindName(registry, material::MaterialDomainName));
    for (const StringView domainText : MaterialEditorVisualDomains) {
        const Name domain = MaterialEditorFindName(registry, domainText);
        if (domain.IsNone() || registry.FindSchema(domain) == nullptr) {
            Log::Error(LogEditorMaterial,
                       "The material node registry has no {Domain} schema; the material graph "
                       "colors are not built",
                       domainText);
            return Result<SharedPtr<const GraphVisualRegistry>>::Failure(ErrorCode::NotFound);
        }

        if (auto registered = MaterialEditorRegisterDomain(*visuals.Value(), registry, domain);
            !registered) {
            return Result<SharedPtr<const GraphVisualRegistry>>::Failure(registered.Error());
        }
    }

    return Result<SharedPtr<const GraphVisualRegistry>>::Success(
        SharedPtr<const GraphVisualRegistry>(Move(visuals.Value())));
}

} // namespace rocks::editor
