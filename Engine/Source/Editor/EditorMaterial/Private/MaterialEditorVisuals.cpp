#include "MaterialEditorVisuals.h"

#include "EditorMaterialLog.h"

#include <Core/Containers/Array.h>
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

// UE 5.8 클래스 계층으로 GetNodeTitleColor 규칙을 판정한 테이블이다(MaterialNodeCatalog.json의
// 노드가 있는 클래스 중 기본 PureFunctionCall 색이 아닌 것 — 5.8절 ME1c2b 세부 1). 순서는 목록 파일
// 순이다.
constexpr MaterialTitleRuleEntry MaterialEditorTitleRules[] = {
    {"UMaterialExpressionConstant", MaterialTitleRule::Float},
    {"UMaterialExpressionConstant2Vector", MaterialTitleRule::Vector},
    {"UMaterialExpressionConstant3Vector", MaterialTitleRule::Vector},
    {"UMaterialExpressionConstant4Vector", MaterialTitleRule::Vector},
    {"UMaterialExpressionStaticBool", MaterialTitleRule::Bool},
    {"UMaterialExpressionTextureCoordinate", MaterialTitleRule::Event},
    {"UMaterialExpressionVertexInterpolator", MaterialTitleRule::Result},
    {"UMaterialExpressionScalarParameter", MaterialTitleRule::Float},
    {"UMaterialExpressionVectorParameter", MaterialTitleRule::Vector},
    {"UMaterialExpressionDoubleVectorParameter", MaterialTitleRule::Parameter},
    {"UMaterialExpressionChannelMaskParameter", MaterialTitleRule::Vector},
    {"UMaterialExpressionStaticBoolParameter", MaterialTitleRule::Bool},
    {"UMaterialExpressionStaticSwitchParameter", MaterialTitleRule::Parameter},
    {"UMaterialExpressionStaticComponentMaskParameter", MaterialTitleRule::Parameter},
    {"UMaterialExpressionCollectionParameter", MaterialTitleRule::Parameter},
    {"UMaterialExpressionCollectionTransform", MaterialTitleRule::Parameter},
    {"UMaterialExpressionCurveAtlasRowParameter", MaterialTitleRule::Float},
    {"UMaterialExpressionTextureObject", MaterialTitleRule::Object},
    {"UMaterialExpressionTextureObjectParameter", MaterialTitleRule::Object},
    {"UMaterialExpressionTextureSample", MaterialTitleRule::Object},
    {"UMaterialExpressionTextureSampleParameter2D", MaterialTitleRule::Object},
    {"UMaterialExpressionTextureSampleParameter2DArray", MaterialTitleRule::Object},
    {"UMaterialExpressionTextureSampleParameterCube", MaterialTitleRule::Object},
    {"UMaterialExpressionTextureSampleParameterCubeArray", MaterialTitleRule::Object},
    {"UMaterialExpressionTextureSampleParameterVolume", MaterialTitleRule::Object},
    {"UMaterialExpressionTextureSampleParameterSubUV", MaterialTitleRule::Object},
    {"UMaterialExpressionAntialiasedTextureMask", MaterialTitleRule::Object},
    {"UMaterialExpressionTextureCollectionParameter", MaterialTitleRule::Parameter},
    {"UMaterialExpressionParticleSubUV", MaterialTitleRule::Object},
    {"UMaterialExpressionSparseVolumeTextureObject", MaterialTitleRule::Object},
    {"UMaterialExpressionSparseVolumeTextureObjectParameter", MaterialTitleRule::Object},
    {"UMaterialExpressionSparseVolumeTextureSample", MaterialTitleRule::Object},
    {"UMaterialExpressionSparseVolumeTextureSampleParameter", MaterialTitleRule::Object},
    {"UMaterialExpressionDynamicParameter", MaterialTitleRule::Parameter},
    {"UMaterialExpressionMaterialFunctionCall", MaterialTitleRule::FunctionCall},
    {"UMaterialExpressionFunctionInput", MaterialTitleRule::Event},
    {"UMaterialExpressionFunctionOutput", MaterialTitleRule::Result},
    {"UMaterialExpressionMaterialLayerOutput", MaterialTitleRule::Result},
    {"UMaterialExpressionMaterialAttributeLayers", MaterialTitleRule::FunctionCall},
    {"UMaterialExpressionLayerStack", MaterialTitleRule::FunctionCall},
    {"UMaterialExpressionSubstrateSlabBSDF", MaterialTitleRule::Substrate},
    {"UMaterialExpressionSubstrateSimpleClearCoatBSDF", MaterialTitleRule::Substrate},
    {"UMaterialExpressionSubstrateUnlitBSDF", MaterialTitleRule::Substrate},
    {"UMaterialExpressionSubstrateHairBSDF", MaterialTitleRule::Substrate},
    {"UMaterialExpressionSubstrateEyeBSDF", MaterialTitleRule::Substrate},
    {"UMaterialExpressionSubstrateSingleLayerWaterBSDF", MaterialTitleRule::Substrate},
    {"UMaterialExpressionSubstrateVolumetricFogCloudBSDF", MaterialTitleRule::Substrate},
    {"UMaterialExpressionSubstrateHorizontalMixing", MaterialTitleRule::Substrate},
    {"UMaterialExpressionSubstrateVerticalLayering", MaterialTitleRule::Substrate},
    {"UMaterialExpressionSubstrateAdd", MaterialTitleRule::Substrate},
    {"UMaterialExpressionSubstrateWeight", MaterialTitleRule::Substrate},
    {"UMaterialExpressionSubstrateSelect", MaterialTitleRule::Substrate},
    {"UMaterialExpressionSubstrateShadingModels", MaterialTitleRule::Substrate},
    {"UMaterialExpressionSubstrateConvertMaterialAttributes", MaterialTitleRule::Substrate},
    {"UMaterialExpressionSubstrateLightFunction", MaterialTitleRule::Substrate},
    {"UMaterialExpressionSubstratePostProcess", MaterialTitleRule::Substrate},
    {"UMaterialExpressionSubstrateUI", MaterialTitleRule::Substrate},
    {"UMaterialExpressionSubstrateConvertToDecal", MaterialTitleRule::Substrate},
    {"UMaterialExpressionSubstrateTransmittanceToMFP", MaterialTitleRule::Substrate},
    {"UMaterialExpressionSubstrateMetalnessToDiffuseAlbedoF0", MaterialTitleRule::Substrate},
    {"UMaterialExpressionSubstrateHazinessToSecondaryRoughness", MaterialTitleRule::Substrate},
    {"UMaterialExpressionSubstrateThinFilm", MaterialTitleRule::Substrate},
    {"UMaterialExpressionSubstrateToonBSDF", MaterialTitleRule::Substrate},
    {"UMaterialExpressionBentNormalCustomOutput", MaterialTitleRule::Result},
    {"UMaterialExpressionClearCoatNormalCustomOutput", MaterialTitleRule::Result},
    {"UMaterialExpressionTangentOutput", MaterialTitleRule::Result},
    {"UMaterialExpressionThinTranslucentMaterialOutput", MaterialTitleRule::Result},
    {"UMaterialExpressionAbsorptionMediumMaterialOutput", MaterialTitleRule::Result},
    {"UMaterialExpressionSubsurfaceMediumMaterialOutput", MaterialTitleRule::Result},
    {"UMaterialExpressionSingleLayerWaterMaterialOutput", MaterialTitleRule::Result},
    {"UMaterialExpressionVolumetricAdvancedMaterialOutput", MaterialTitleRule::Result},
    {"UMaterialExpressionVolumetricCloudEmptySpaceSkippingOutput", MaterialTitleRule::Result},
    {"UMaterialExpressionFirstPersonOutput", MaterialTitleRule::Result},
    {"UMaterialExpressionMotionVectorWorldOffsetOutput", MaterialTitleRule::Result},
    {"UMaterialExpressionTemporalResponsivenessOutput", MaterialTitleRule::Result},
    {"UMaterialExpressionRuntimeVirtualTextureOutput", MaterialTitleRule::Result},
    {"UMaterialExpressionNeuralNetworkInput", MaterialTitleRule::Result},
    {"UMaterialExpressionMaterialCache", MaterialTitleRule::Result},
    {"UMaterialExpressionRuntimeVirtualTextureSampleParameter", MaterialTitleRule::Parameter},
    {"UMaterialExpressionFontSample", MaterialTitleRule::Object},
    {"UMaterialExpressionFontSampleParameter", MaterialTitleRule::Object},
    {"UMaterialExpressionLandscapeGrassOutput", MaterialTitleRule::Result},
    {"UMaterialExpressionLandscapePhysicalMaterialOutput", MaterialTitleRule::Result},
    {"UMaterialExpressionMaterialXTextureSampleParameterBlur", MaterialTitleRule::Object},
    {"UMaterialExpressionSpriteTextureSampler", MaterialTitleRule::Object},
    {"UMaterialExpressionPhysicalMaterialOutput", MaterialTitleRule::Result},
};

// UE에서 bShowMaskColorsOnPin을 끄는 여섯 클래스와 그 파생 클래스다(UE는 생성자 값을 파생 클래스가
// 물려받는다 — RuntimeVirtualTextureSampleParameter·SparseVolumeTextureSampleParameter).
constexpr StringView MaterialEditorMaskColorlessClasses[] = {
    "UMaterialExpressionRuntimeVirtualTextureSample",
    "UMaterialExpressionRuntimeVirtualTextureSampleParameter",
    "UMaterialExpressionBreakMaterialAttributes",
    "UMaterialExpressionChannelMaskParameter",
    "UMaterialExpressionFontSignedDistance",
    "UMaterialExpressionMaterialCache",
    "UMaterialExpressionSparseVolumeTextureSample",
    "UMaterialExpressionSparseVolumeTextureSampleParameter"};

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

// UE 마스크 핀 색이다(MaterialGraphSchema — Red·Green·BluePinColor, AlphaPinColor).
constexpr LinearColor MaterialEditorRedMaskColor{1.0f, 0.0f, 0.0f, 1.0f};
constexpr LinearColor MaterialEditorGreenMaskColor{0.0f, 1.0f, 0.0f, 1.0f};
constexpr LinearColor MaterialEditorBlueMaskColor{0.0f, 0.0f, 1.0f, 1.0f};

// 마스크 출력 핀 열쇠와 색이다(UE PC_Mask — R·G·B·A).
struct MaterialEditorMaskPin {
    StringView key;
    LinearColor color;
};

constexpr MaterialEditorMaskPin MaterialEditorMaskPins[] = {{"R", MaterialEditorRedMaskColor},
                                                            {"G", MaterialEditorGreenMaskColor},
                                                            {"B", MaterialEditorBlueMaskColor},
                                                            {"A", MaterialAlphaPinColor}};

// UE 바이트 색(FColor)을 선형 색으로 옮긴다. UE는 FColor를 FLinearColor로 돌려줄 때 암시적
// 생성자가 sRGB decode를 한다(그래서 0·128·128은 0·0.2158·0.2158이다).
LinearColor MaterialEditorByteColor(Color bytes) noexcept {
    return LinearColor::FromSRGB(bytes);
}

// 도메인 둘이다(같은 테이블).
constexpr StringView MaterialEditorVisualDomains[] = {material::MaterialDomainName,
                                                      material::MaterialFunctionDomainName};

bool MaterialEditorIsMaskColorless(Span<const Name> colorless, Name type) noexcept {
    for (const Name name : colorless) {
        if (name == type) {
            return true;
        }
    }

    return false;
}

// 정적 테이블의 잘못된 줄(노드 없는 제목색 클래스·모르는 마스크 제외 클래스)을 한 번 Error 로그로
// 남긴다(도메인마다 되풀이하지 않는다 — 그 줄은 건너뛴다. 시험이 잡는다).
void MaterialEditorLogTableErrors() noexcept {
    for (const MaterialTitleRuleEntry& rule : MaterialEditorTitleRules) {
        const material::MaterialUnrealClassEntry* entry =
            material::FindMaterialNodeForUnrealClass(rule.unrealClass);
        if (entry == nullptr || entry->node.IsEmpty()) {
            Log::Error(LogEditorMaterial,
                       "The material title color table names {Class}, which has no node type",
                       rule.unrealClass);
        }
    }

    for (const StringView unrealClass : MaterialEditorMaskColorlessClasses) {
        if (material::FindMaterialNodeForUnrealClass(unrealClass) == nullptr) {
            Log::Error(
                LogEditorMaterial,
                "The material mask color exclusion names {Class}, which is not a known class",
                unrealClass);
        }
    }
}

// 노드 종류 이름을 찾는다. 등록된 적 없는 이름(pool에 없음)이면 빈 Name이다 — 그 종류가 등록부에
// 없다는 뜻이다(플러그인·선행 조건이 없는 노드 — MaterialUnrealClassEntry 계약).
Name MaterialEditorFindName(const nodegraph::NodeTypeRegistry& registry, StringView text) noexcept {
    auto found = registry.Names().TryFind(text);
    return found ? found.Value() : Name();
}

Result<void> MaterialEditorRegisterDomain(Allocator& allocator, GraphVisualRegistry& visuals,
                                          const nodegraph::NodeTypeRegistry& registry,
                                          Name domain) noexcept {
    // 핀은 UE 기본 모양(예전 HLSL 생성기)이라 흰색이고 Surface만 Substrate 색이다.
    LinearColor pinColors[material::MaterialPinTypeCount];
    for (LinearColor& color : pinColors) {
        color = MaterialActivePinColor;
    }

    pinColors[static_cast<uint32>(material::MaterialPinType::Surface)] = MaterialSubstrateColor;
    const GraphPinTypeColor wireColors[] = {
        {static_cast<nodegraph::PinTypeId>(material::MaterialPinType::Surface),
         MaterialSubstrateColor}};
    GraphDomainVisuals domainVisuals;
    domainVisuals.domain = domain;
    domainVisuals.pinTypeColors = pinColors;
    domainVisuals.defaultPinColor = MaterialActivePinColor;
    domainVisuals.wildcardPinColor = MaterialActivePinColor;
    domainVisuals.nodeTitleColor = MaterialPureFunctionTitleColor;
    domainVisuals.wireColorMode = GraphWireColorMode::Fixed;
    domainVisuals.wireColor = MaterialActivePinColor;
    domainVisuals.wireTypeColors = wireColors;
    domainVisuals.hoverDeemphasisDarkFraction = MaterialHoverDeemphasisDarkFraction;
    if (auto registered = visuals.RegisterDomain(domainVisuals); !registered) {
        return registered;
    }

    // 제목색: 등록부에 있는 종류만 단다. 노드가 없는 줄은 MaterialEditorLogTableErrors가 이미 Error
    // 로그를 남겼다(도메인마다 다시 남기지 않는다).
    for (const MaterialTitleRuleEntry& rule : MaterialEditorTitleRules) {
        const material::MaterialUnrealClassEntry* entry =
            material::FindMaterialNodeForUnrealClass(rule.unrealClass);
        if (entry == nullptr || entry->node.IsEmpty()) {
            continue;
        }

        const Name type = MaterialEditorFindName(registry, entry->node);
        if (type.IsNone() || registry.FindNodeType(domain, type) == nullptr) {
            continue;
        }

        if (auto set = visuals.SetNodeTitleColor(domain, type, MaterialTitleRuleColor(rule.rule));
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

    // 마스크 출력 핀 색: 정적 출력 핀 중 열쇠가 R·G·B·A이고 Float1인 핀이다.
    // 모르는 클래스는 MaterialEditorLogTableErrors가 이미 Error 로그를 남겼다.
    Array<Name> colorless(allocator);
    for (const StringView unrealClass : MaterialEditorMaskColorlessClasses) {
        const material::MaterialUnrealClassEntry* entry =
            material::FindMaterialNodeForUnrealClass(unrealClass);
        if (entry == nullptr || entry->node.IsEmpty()) {
            continue;
        }

        if (auto added = colorless.TryPushBack(MaterialEditorFindName(registry, entry->node));
            !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    const Span<const MaterialEditorMaskPin> maskPins(MaterialEditorMaskPins);
    Array<Name> maskKeys(allocator);
    for (const MaterialEditorMaskPin& maskPin : maskPins) {
        if (auto added = maskKeys.TryPushBack(MaterialEditorFindName(registry, maskPin.key));
            !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    Array<const nodegraph::RegisteredNodeType*> types(allocator);
    if (auto listed = registry.ListNodeTypes(domain, false, types); !listed) {
        return listed;
    }

    const nodegraph::PinTypeId float1 =
        static_cast<nodegraph::PinTypeId>(material::MaterialPinType::Float1);
    for (const nodegraph::RegisteredNodeType* type : types) {
        const nodegraph::NodeTypeDescriptor& descriptor = type->descriptor;
        if (MaterialEditorIsMaskColorless(colorless.View(), descriptor.type)) {
            continue;
        }

        for (const nodegraph::PinDescriptor& pin : descriptor.staticPins) {
            if (pin.direction != nodegraph::PinDirection::Output ||
                pin.kind != nodegraph::PinKind::Data || pin.type != float1) {
                continue;
            }

            for (usize index = 0; index < maskKeys.Size(); ++index) {
                if (maskKeys[index].IsNone() || pin.key != maskKeys[index]) {
                    continue;
                }

                if (auto set = visuals.SetPinColor(domain, descriptor.type, pin.key,
                                                   maskPins[index].color);
                    !set) {
                    return set;
                }
            }
        }
    }

    return Result<void>::Success();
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

Span<const StringView> MaterialMaskColorlessClasses() noexcept {
    return MaterialEditorMaskColorlessClasses;
}

Result<SharedPtr<const GraphVisualRegistry>>
MakeMaterialEditorVisuals(Allocator& allocator,
                          const nodegraph::NodeTypeRegistry& registry) noexcept {
    auto visuals = SharedPtr<GraphVisualRegistry>::TryMake(allocator, allocator);
    if (!visuals) {
        return Result<SharedPtr<const GraphVisualRegistry>>::Failure(visuals.Error());
    }

    MaterialEditorLogTableErrors();
    for (const StringView domainText : MaterialEditorVisualDomains) {
        const Name domain = MaterialEditorFindName(registry, domainText);
        if (domain.IsNone() || registry.FindSchema(domain) == nullptr) {
            Log::Error(LogEditorMaterial,
                       "The material node registry has no {Domain} schema; the material graph "
                       "colors are not built",
                       domainText);
            return Result<SharedPtr<const GraphVisualRegistry>>::Failure(ErrorCode::NotFound);
        }

        if (auto registered =
                MaterialEditorRegisterDomain(allocator, *visuals.Value(), registry, domain);
            !registered) {
            return Result<SharedPtr<const GraphVisualRegistry>>::Failure(registered.Error());
        }
    }

    return Result<SharedPtr<const GraphVisualRegistry>>::Success(
        SharedPtr<const GraphVisualRegistry>(Move(visuals.Value())));
}

} // namespace rocks::editor
