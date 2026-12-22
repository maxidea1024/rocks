#pragma once

#include <Base/NumericLimits.h>
#include <Core/Text/StringView.h>
#include <MaterialSchema/MaterialParameterMetadata.h>

// 머티리얼 그래프 번역의 교환 쪽 표다(Docs/Design/UnrealExchange 8.7절 14번 3·4·5·6·7). 노드 찾기의
// 정본은 머티리얼 카탈로그(UE 클래스 표)이고, 여기에는 카탈로그 규칙으로 풀리지 않는 UE 쪽 사실만
// 둔다: UMaterialExpression 공용 칸, 이름·모양이 다른 속성, UE OverridingInputProperty 상수 칸, UE
// EMaterialParameterType, 머티리얼 출력 칸, 이 단계에서 번역하지 않는 클래스.
namespace rocks::exchange_material_graph {

// UE 덤프의 키·클래스·값 이름이다.
constexpr StringView CommentClass = "MaterialExpressionComment";
constexpr StringView PinBaseClass = "MaterialExpressionPinBase";
// 판정 문서 자리 노드의 이름 없는 핀 접두와 스키마 버전이다(8.7절 14번 UX4b1b4b 1).
constexpr StringView PlaceholderInput = "Input";
constexpr StringView PlaceholderOutput = "Output";
constexpr uint32 PlaceholderSchemaVersion = 1;
constexpr StringView CompositeClass = "MaterialExpressionComposite";
constexpr StringView RerouteClass = "MaterialExpressionReroute";
// Composite·PinBase 칸이다(UX4b1b4a 1 — MaterialExpressionComposite.h·MaterialExpressionPinBase.h).
constexpr StringView SubgraphNameKey = "SubgraphName";
constexpr StringView InputExpressionsKey = "InputExpressions";
constexpr StringView OutputExpressionsKey = "OutputExpressions";
constexpr StringView ReroutePinsKey = "ReroutePins";
constexpr StringView ReroutePinNameKey = "Name";
constexpr StringView ReroutePinExpressionKey = "Expression";
constexpr StringView PinDirectionKey = "PinDirection";
// 입력 쪽 PinBase는 출력 핀만 있는 EGPD_Output, 출력 쪽은 EGPD_Input이다.
constexpr StringView InputBaseDirection = "EGPD_Output";
constexpr StringView OutputBaseDirection = "EGPD_Input";
constexpr StringView NamedRerouteUsageClass = "MaterialExpressionNamedRerouteUsage";
constexpr StringView NamedRerouteDeclarationClass = "MaterialExpressionNamedRerouteDeclaration";
constexpr StringView SlabClass = "MaterialExpressionSubstrateSlabBSDF";
constexpr StringView ShadingModelsClass = "MaterialExpressionSubstrateShadingModels";
constexpr StringView ExpressionGuidKey = "ExpressionGUID";
constexpr StringView DeclarationKey = "Declaration";
constexpr StringView SubgraphKey = "SubgraphExpression";
constexpr StringView ParameterNameKey = "ParameterName";
constexpr StringView ParameterGroupKey = "Group";
constexpr StringView SortPriorityKey = "SortPriority";
constexpr StringView DescriptionKey = "Desc";
constexpr StringView CollapsedKey = "bCollapsed";
constexpr StringView BubbleVisibleKey = "bCommentBubbleVisible";
constexpr StringView CommentWidthKey = "SizeX";
constexpr StringView CommentHeightKey = "SizeY";
constexpr StringView CommentTextKey = "Text";
constexpr StringView CommentColorKey = "CommentColor";
constexpr StringView CommentFontKey = "FontSize";
constexpr StringView NoneName = "None";
constexpr StringView ObjectPathKey = "objectPath";
constexpr StringView SubobjectKey = "subobject";
constexpr StringView PositionKey = "position";
// 일반 용도 함수의 파라미터 공유 칸이다(8.7절 14번 UX4b1b3a 3).
constexpr StringView SharedKey = "shared";
constexpr StringView SharedTrueJson = "{\"shared\": true}";
// UE EMaterialShadingModel 값(접두를 뗀 이름)이다.

// UMaterialExpression의 공용 칸이다(버림 — Desc·bCollapsed·bCommentBubbleVisible은 layout으로
// 옮기고 버린다).
constexpr StringView IgnoredKeys[] = {DescriptionKey,
                                      CollapsedKey,
                                      BubbleVisibleKey,
                                      "MenuCategories",
                                      SubgraphKey,
                                      "bHidePreviewWindow",
                                      "bIsParameterExpression",
                                      "bRealtimePreview",
                                      "bShaderInputData",
                                      "bShowInputs",
                                      "bShowMaskColorsOnPin",
                                      "bShowOutputNameOnPin",
                                      "bShowOutputs",
                                      "bNeedToUpdatePreview",
                                      "MaterialExpressionEditorX",
                                      "MaterialExpressionEditorY",
                                      "MaterialExpressionGuid",
                                      "Material",
                                      "Function"};

// 함수 호출·컬렉션·함수 입출력 노드다(8.7절 14번 UX4b1b3a 1·2·3).
constexpr StringView FunctionCallClass = "MaterialExpressionMaterialFunctionCall";
constexpr StringView CollectionParameterClass = "MaterialExpressionCollectionParameter";
constexpr StringView CollectionTransformClass = "MaterialExpressionCollectionTransform";
constexpr StringView FunctionInputClass = "MaterialExpressionFunctionInput";
constexpr StringView FunctionOutputClass = "MaterialExpressionFunctionOutput";
constexpr StringView CollectionKey = "Collection";
constexpr StringView FunctionInputsKey = "FunctionInputs";
constexpr StringView FunctionOutputsKey = "FunctionOutputs";
constexpr StringView ExpressionInputIdKey = "ExpressionInputId";
constexpr StringView ExpressionOutputIdKey = "ExpressionOutputId";
constexpr StringView CallOutputKey = "Output";
constexpr StringView CallOutputNameKey = "OutputName";

// 다른 에셋을 가리키는 칸이다. 대상이 없으면 그 노드는 번역 못 한 노드다(UX4b1b3a 1·2).
struct RequiredReference {
    StringView ueClass;
    StringView key;
};

constexpr RequiredReference RequiredReferences[] = {
    {FunctionCallClass, "MaterialFunction"},
    {CollectionParameterClass, CollectionKey},
    {CollectionTransformClass, CollectionKey},
};

// 그래프 하나가 쓸 수 있는 서로 다른 컬렉션 수다(UE MaxNumParameterCollectionsPerMaterial —
// RE/Public/ParameterCollection.h:18).
constexpr usize MaxCollectionsPerGraph = 2;

// 함수 호출 입력 이름 끝 괄호 안의 종류 약자다(UE GetInputTypeName — MaterialExpressions.cpp:15863,
// EFunctionInputType 순서)와 같은 순서의 Rocks FunctionInputType 이름이다.
constexpr StringView FunctionInputTypeAbbreviations[] = {
    "S", "V2", "V3", "V4", "T2d", "TCube", "T2dArr", "TVol", "SB", "MA", "TExt", "B", "Stra"};
constexpr StringView FunctionInputTypeNames[] = {
    "Scalar",          "Vector2",        "Vector3",   "Vector4",    "Texture2D",
    "TextureCube",     "Texture2DArray", "Texture3D", "StaticBool", "MaterialAttributes",
    "TextureExternal", "Bool",           "Surface"};
static_assert(sizeof(FunctionInputTypeAbbreviations) == sizeof(FunctionInputTypeNames),
              "Function input type tables must have the same length");
// 입력 이름과 약자를 가르는 앞 괄호·닫는 괄호다(UE "%s (%s)").
constexpr StringView FunctionInputTypeOpen = " (";
constexpr StringView FunctionInputTypeClose = ")";

// 공용 접두 떼기(대문자·숫자 접두)로 풀리지 않는 enum 값 접두다(UE 값 → 접두를 뗀 이름).
struct EnumValuePrefix {
    StringView ueClass;
    StringView ueKey;
    StringView prefix;
};

constexpr EnumValuePrefix EnumValuePrefixes[] = {
    {FunctionInputClass, "InputType", "FunctionInput_"},
};

// 접두를 뗀 뒤에도 이름이 다른 enum 값이다(UE 값 → Rocks 도구 이름).
struct EnumValueAlias {
    StringView ueClass;
    StringView ueKey;
    StringView ueValue;
    StringView rocksValue;
};

constexpr EnumValueAlias EnumValueAliases[] = {
    {FunctionInputClass, "InputType", "VolumeTexture", "Texture3D"},
    {FunctionInputClass, "InputType", "Substrate", "Surface"},
};

// 지형 노드다(8.7절 15번).
constexpr StringView TerrainLayerBlendClass = "MaterialExpressionLandscapeLayerBlend";
constexpr StringView TerrainLayerWeightClass = "MaterialExpressionLandscapeLayerWeight";
constexpr StringView TerrainLayerSampleClass = "MaterialExpressionLandscapeLayerSample";
constexpr StringView TerrainLayerSwitchClass = "MaterialExpressionLandscapeLayerSwitch";
constexpr StringView TerrainGrassOutputClass = "MaterialExpressionLandscapeGrassOutput";
constexpr StringView TerrainPhysicalMaterialOutputClass =
    "MaterialExpressionLandscapePhysicalMaterialOutput";

// 칠 layer 이름을 담는 칸이다. 구멍 layer의 이름이 UE와 Rocks에서 다르다.
struct PaintLayerNameKey {
    StringView ueClass;
    StringView ueKey;
};

constexpr PaintLayerNameKey PaintLayerNameKeys[] = {
    {TerrainLayerBlendClass, "LayerName"},
    {TerrainLayerWeightClass, ParameterNameKey},
    {TerrainLayerSampleClass, ParameterNameKey},
    {TerrainLayerSwitchClass, ParameterNameKey},
};

constexpr StringView UnrealHoleLayerName = "__LANDSCAPE_VISIBILITY__";
constexpr StringView RocksHoleLayerName = "Hole";

// 속성 규칙의 종류다.
enum class KeyRuleKind : uint8 {
    // 이름만 바꾼다.
    Rename,
    // UE FGuid `{A,B,C,D}` → 맞춘 parameterId(7).
    Guid,
    // 이름 있는 reroute 선언 참조 → 선언 노드의 결정적 id.
    Declaration,
    // 버린다.
    Ignore,
    // Substrate 프로젝트의 UE 로드가 변환한 deprecated 칸이다: 버리고, Substrate가 꺼진
    // 프로젝트에서 참이면(변환되지 않은 옛 값) UnsupportedSetting이다(8.8절 9번 3).
    SubstrateConverted,
    // UE FGuid `{A,B,C,D}` → 그 값 그대로의 Guid(맞춤 없음 — 함수 입출력 Id, 컬렉션 ParameterId).
    UnrealGuid,
    // 함수 호출 FunctionInputs·FunctionOutputs → inputs·outputs(UX4b1b3a 1).
    FunctionInputs,
    FunctionOutputs,
    // 원소마다 입력 핀을 만드는 struct 배열이다. 원소에 결정적 id를 넣는다(8.7절 15번).
    PinElements
};

// 이름·모양이 다른 속성 하나다(ueClass가 비면 모든 클래스).
struct KeyRule {
    StringView ueClass;
    StringView ueKey;
    StringView rocksKey;
    KeyRuleKind kind;
};

// 클래스 규칙이 공용 규칙보다 앞이다(처음 맞는 규칙을 쓴다).
constexpr KeyRule KeyRules[] = {
    {CollectionParameterClass, ExpressionGuidKey, {}, KeyRuleKind::Ignore},
    {CollectionTransformClass, ExpressionGuidKey, {}, KeyRuleKind::Ignore},
    {CollectionParameterClass, "ParameterId", "parameterId", KeyRuleKind::UnrealGuid},
    {CollectionTransformClass, "ParameterId", "parameterId", KeyRuleKind::UnrealGuid},
    {FunctionInputClass, "Id", "id", KeyRuleKind::UnrealGuid},
    {FunctionOutputClass, "Id", "id", KeyRuleKind::UnrealGuid},
    {FunctionOutputClass, "bLastPreviewed", {}, KeyRuleKind::Ignore},
    {FunctionCallClass, FunctionInputsKey, "inputs", KeyRuleKind::FunctionInputs},
    {FunctionCallClass, FunctionOutputsKey, "outputs", KeyRuleKind::FunctionOutputs},
    {TerrainLayerBlendClass, "Layers", "layers", KeyRuleKind::PinElements},
    {TerrainGrassOutputClass, "GrassTypes", "grassTypes", KeyRuleKind::PinElements},
    {TerrainPhysicalMaterialOutputClass, "Inputs", "inputs", KeyRuleKind::PinElements},
    {{}, ExpressionGuidKey, "parameterId", KeyRuleKind::Guid},
    {NamedRerouteUsageClass, DeclarationKey, "declaration", KeyRuleKind::Declaration},
    {NamedRerouteUsageClass, "DeclarationGuid", {}, KeyRuleKind::Ignore},
    {NamedRerouteDeclarationClass, "VariableGuid", {}, KeyRuleKind::Ignore},
    {SlabClass, "bUseSSSDiffusion", {}, KeyRuleKind::SubstrateConverted},
};

// UE OverridingInputProperty 상수 칸 하나다(미연결 입력 핀의 값 — UE 5.8 헤더 전수, component는 그
// 칸이 채우는 성분). UV 채널 번호 ConstCoordinate(BumpOffset·Panner·Rotator·TextureSample)와
// StaticSwitch DefaultValue는 핀 값이 아니라 속성이라 넣지 않는다.
struct ConstInput {
    StringView ueClass;
    StringView ueKey;
    StringView pin;
    uint8 component;
};

constexpr ConstInput ConstInputs[] = {
    {"MaterialExpressionAdd", "ConstA", "A", 0},
    {"MaterialExpressionAdd", "ConstB", "B", 0},
    {"MaterialExpressionBumpOffset", "HeightRatio", "HeightRatioInput", 0},
    {"MaterialExpressionClamp", "MinDefault", "Min", 0},
    {"MaterialExpressionClamp", "MaxDefault", "Max", 0},
    {"MaterialExpressionColorRamp", "ConstInput", "Input", 0},
    {"MaterialExpressionDecalMipmapLevel", "ConstWidth", "TextureSize", 0},
    {"MaterialExpressionDecalMipmapLevel", "ConstHeight", "TextureSize", 1},
    {"MaterialExpressionDepthFade", "OpacityDefault", "InOpacity", 0},
    {"MaterialExpressionDepthFade", "FadeDistanceDefault", "FadeDistance", 0},
    {"MaterialExpressionDistanceFieldApproxAO", "BaseDistanceDefault", "BaseDistance", 0},
    {"MaterialExpressionDistanceFieldApproxAO", "RadiusDefault", "Radius", 0},
    {"MaterialExpressionDivide", "ConstA", "A", 0},
    {"MaterialExpressionDivide", "ConstB", "B", 0},
    {"MaterialExpressionFirstPersonOutput", "ConstFirstPersonInterpolationAlpha",
     "FirstPersonInterpolationAlpha", 0},
    {"MaterialExpressionFresnel", "Exponent", "ExponentIn", 0},
    {"MaterialExpressionFresnel", "BaseReflectFraction", "BaseReflectFractionIn", 0},
    {"MaterialExpressionIf", "ConstB", "B", 0},
    {"MaterialExpressionInverseLinearInterpolate", "ConstA", "A", 0},
    {"MaterialExpressionInverseLinearInterpolate", "ConstB", "B", 0},
    {"MaterialExpressionInverseLinearInterpolate", "ConstValue", "Value", 0},
    {"MaterialExpressionLinearInterpolate", "ConstA", "A", 0},
    {"MaterialExpressionLinearInterpolate", "ConstB", "B", 0},
    {"MaterialExpressionLinearInterpolate", "ConstAlpha", "Alpha", 0},
    {"MaterialExpressionMax", "ConstA", "A", 0},
    {"MaterialExpressionMax", "ConstB", "B", 0},
    {"MaterialExpressionMin", "ConstA", "A", 0},
    {"MaterialExpressionMin", "ConstB", "B", 0},
    {"MaterialExpressionMultiply", "ConstA", "A", 0},
    {"MaterialExpressionMultiply", "ConstB", "B", 0},
    {"MaterialExpressionPanner", "SpeedX", "Speed", 0},
    {"MaterialExpressionPanner", "SpeedY", "Speed", 1},
    {"MaterialExpressionPerInstanceCustomData", "ConstDefaultValue", "DefaultValue", 0},
    {"MaterialExpressionPostVolumeUserFlagTest", "ConstBitIndex", "BitIndex", 0},
    {"MaterialExpressionPower", "ConstExponent", "Exponent", 0},
    {"MaterialExpressionSceneColor", "ConstInput", "Input", 0},
    {"MaterialExpressionSceneDepth", "ConstInput", "Input", 0},
    {"MaterialExpressionSceneDepthWithoutWater", "ConstInput", "Input", 0},
    {"MaterialExpressionSmoothStep", "ConstMin", "Min", 0},
    {"MaterialExpressionSmoothStep", "ConstMax", "Max", 0},
    {"MaterialExpressionSmoothStep", "ConstValue", "Value", 0},
    {"MaterialExpressionSobol", "ConstIndex", "Index", 0},
    {"MaterialExpressionSobol", "ConstSeed", "Seed", 0},
    {"MaterialExpressionSphereMask", "AttenuationRadius", "Radius", 0},
    {"MaterialExpressionSphereMask", "HardnessPercent", "Hardness", 0},
    {"MaterialExpressionSphericalParticleOpacity", "ConstantDensity", "Density", 0},
    {"MaterialExpressionStep", "ConstX", "X", 0},
    {"MaterialExpressionStep", "ConstY", "Y", 0},
    {"MaterialExpressionSubtract", "ConstA", "A", 0},
    {"MaterialExpressionSubtract", "ConstB", "B", 0},
    {"MaterialExpressionSwitch", "ConstSwitchValue", "SwitchValue", 0},
    {"MaterialExpressionSwitch", "ConstDefault", "Default", 0},
    {"MaterialExpressionTemporalSobol", "ConstIndex", "Index", 0},
    {"MaterialExpressionTemporalSobol", "ConstSeed", "Seed", 0},
    {"MaterialExpressionTextureObjectFromCollection", "ConstCollectionIndex", "CollectionIndex", 0},
    {"MaterialExpressionTransformPosition", "ConstFirstPersonInterpolationAlpha",
     "FirstPersonInterpolationAlpha", 0},
    {"MaterialExpressionTransformPosition", "ConstPeriodicWorldTileSize", "PeriodicWorldTileSize",
     0},
    {"MaterialExpressionVolumetricAdvancedMaterialOutput", "ConstPhaseG", "PhaseG", 0},
    {"MaterialExpressionVolumetricAdvancedMaterialOutput", "ConstPhaseG2", "PhaseG2", 0},
    {"MaterialExpressionVolumetricAdvancedMaterialOutput", "ConstPhaseBlend", "PhaseBlend", 0},
    {"MaterialExpressionVolumetricAdvancedMaterialOutput", "ConstMultiScatteringContribution",
     "MultiScatteringContribution", 0},
    {"MaterialExpressionVolumetricAdvancedMaterialOutput", "ConstMultiScatteringOcclusion",
     "MultiScatteringOcclusion", 0},
    {"MaterialExpressionVolumetricAdvancedMaterialOutput", "ConstMultiScatteringEccentricity",
     "MultiScatteringEccentricity", 0},
};

// UE EMaterialParameterType이다(같은 이름은 같은 종류일 때만 한 파라미터 — 7). 이름은 고정
// parameterId 유도에 쓴다(바꾸지 않는다).
enum class ParameterKind : uint8 {
    Scalar,
    Vector,
    DoubleVector,
    Texture,
    Font,
    RuntimeVirtualTexture,
    StaticSwitch,
    StaticComponentMask
};

constexpr StringView ParameterKindNames[] = {"Scalar",       "Vector",
                                             "DoubleVector", "Texture",
                                             "Font",         "RuntimeVirtualTexture",
                                             "StaticSwitch", "StaticComponentMask"};

// 기본값 칸의 최대 수다(StaticComponentMask R·G·B·A).
constexpr usize MaxDefaultKeys = 4;
// 함수 쪽 값의 수 칸 수다(ExchangeFunctionParameter::defaults — UX4b1b3b2 2)와 UE 색·벡터 칸
// 이름이다(FLinearColor·FVector4d 덤프).
constexpr usize FunctionValueComponents = material::MaterialParameterComponents;
constexpr StringView ColorComponentKeys[FunctionValueComponents] = {"R", "G", "B", "A"};
constexpr StringView VectorComponentKeys[FunctionValueComponents] = {"X", "Y", "Z", "W"};

// 파라미터 UE 클래스 하나와 그 종류·기본값 칸이다(빈 칸은 끝).
struct ParameterClass {
    StringView ueClass;
    ParameterKind kind;
    StringView defaultKeys[MaxDefaultKeys];
};

constexpr ParameterClass ParameterClasses[] = {
    {"MaterialExpressionScalarParameter", ParameterKind::Scalar, {"DefaultValue"}},
    {"MaterialExpressionCurveAtlasRowParameter", ParameterKind::Scalar, {"DefaultValue"}},
    {"MaterialExpressionVectorParameter", ParameterKind::Vector, {"DefaultValue"}},
    {"MaterialExpressionChannelMaskParameter", ParameterKind::Vector, {"DefaultValue"}},
    {"MaterialExpressionDoubleVectorParameter", ParameterKind::DoubleVector, {"DefaultValue"}},
    {"MaterialExpressionTextureObjectParameter", ParameterKind::Texture, {"Texture"}},
    {"MaterialExpressionTextureSampleParameter2D", ParameterKind::Texture, {"Texture"}},
    {"MaterialExpressionTextureSampleParameterCube", ParameterKind::Texture, {"Texture"}},
    {"MaterialExpressionTextureSampleParameter2DArray", ParameterKind::Texture, {"Texture"}},
    {"MaterialExpressionTextureSampleParameterCubeArray", ParameterKind::Texture, {"Texture"}},
    {"MaterialExpressionTextureSampleParameterVolume", ParameterKind::Texture, {"Texture"}},
    {"MaterialExpressionTextureSampleParameterSubUV", ParameterKind::Texture, {"Texture"}},
    {"MaterialExpressionAntialiasedTextureMask", ParameterKind::Texture, {"Texture"}},
    {"MaterialExpressionMaterialXTextureSampleParameterBlur", ParameterKind::Texture, {"Texture"}},
    {"MaterialExpressionFontSampleParameter", ParameterKind::Font, {"Font", "FontTexturePage"}},
    {"MaterialExpressionRuntimeVirtualTextureSampleParameter",
     ParameterKind::RuntimeVirtualTexture,
     {"VirtualTexture"}},
    {"MaterialExpressionStaticBoolParameter", ParameterKind::StaticSwitch, {"DefaultValue"}},
    {"MaterialExpressionStaticSwitchParameter", ParameterKind::StaticSwitch, {"DefaultValue"}},
    {"MaterialExpressionStaticComponentMaskParameter",
     ParameterKind::StaticComponentMask,
     {"DefaultR", "DefaultG", "DefaultB", "DefaultA"}},
};

// 머티리얼 출력 칸이 가는 곳이다(6).
enum class OutputTarget : uint8 {
    // SurfaceFromShadingModel 입력(domain이 Surface·DeferredDecal일 때).
    Surface,
    // Material.Output 입력.
    Output,
    // 둘 다(Opacity — UE는 표면 쪽 Opacity도 읽는다).
    Both,
    // FrontMaterial(Substrate 모드의 표면 — 8.8절 8번 3).
    Front
};

// domain 변환 노드가 바로 받는 칸이다(Surface·DeferredDecal 밖의 domain).
enum class DomainInput : uint8 {
    None,
    Emissive,
    Opacity,
    BaseColor,
    Subsurface,
    Occlusion
};

struct OutputSlot {
    StringView ueName;
    StringView pin;
    OutputTarget target;
    DomainInput domainInput;
    // UE가 상수를 쓰지 않는 칸이다(WPO·Anisotropy·PDO·Displacement — MaterialShared.cpp:635-647).
    bool constantIgnored;
};

constexpr StringView OpacitySlot = "Opacity";
constexpr StringView AttributesSlot = "MaterialAttributes";
constexpr StringView FrontSlot = "FrontMaterial";
constexpr StringView ShadingModelSlot = "ShadingModelFromMaterialExpression";

constexpr OutputSlot OutputSlots[] = {
    {"BaseColor", "BaseColor", OutputTarget::Surface, DomainInput::BaseColor, false},
    {"Metallic", "Metallic", OutputTarget::Surface, DomainInput::None, false},
    {"Specular", "Specular", OutputTarget::Surface, DomainInput::None, false},
    {"Roughness", "Roughness", OutputTarget::Surface, DomainInput::None, false},
    {"Anisotropy", "Anisotropy", OutputTarget::Surface, DomainInput::None, true},
    {"EmissiveColor", "EmissiveColor", OutputTarget::Surface, DomainInput::Emissive, false},
    {"Normal", "Normal", OutputTarget::Surface, DomainInput::None, false},
    {"Tangent", "Tangent", OutputTarget::Surface, DomainInput::None, false},
    {"SubsurfaceColor", "SubSurfaceColor", OutputTarget::Surface, DomainInput::Subsurface, false},
    {"ClearCoat", "ClearCoat", OutputTarget::Surface, DomainInput::None, false},
    {"ClearCoatRoughness", "ClearCoatRoughness", OutputTarget::Surface, DomainInput::None, false},
    {ShadingModelSlot, "ShadingModel", OutputTarget::Surface, DomainInput::None, false},
    {OpacitySlot, "Opacity", OutputTarget::Both, DomainInput::Opacity, false},
    {"OpacityMask", "OpacityMask", OutputTarget::Output, DomainInput::None, false},
    {"AmbientOcclusion", "AmbientOcclusion", OutputTarget::Output, DomainInput::Occlusion, false},
    {"WorldPositionOffset", "WorldPositionOffset", OutputTarget::Output, DomainInput::None, true},
    {"PixelDepthOffset", "PixelDepthOffset", OutputTarget::Output, DomainInput::None, true},
    {"Refraction", "Refraction", OutputTarget::Output, DomainInput::None, false},
    {"Displacement", "Displacement", OutputTarget::Output, DomainInput::None, true},
    {"SurfaceThickness", "SurfaceThickness", OutputTarget::Output, DomainInput::None, false},
    {"CustomizedUVs[0]", "CustomizedUv0", OutputTarget::Output, DomainInput::None, false},
    {"CustomizedUVs[1]", "CustomizedUv1", OutputTarget::Output, DomainInput::None, false},
    {"CustomizedUVs[2]", "CustomizedUv2", OutputTarget::Output, DomainInput::None, false},
    {"CustomizedUVs[3]", "CustomizedUv3", OutputTarget::Output, DomainInput::None, false},
    {"CustomizedUVs[4]", "CustomizedUv4", OutputTarget::Output, DomainInput::None, false},
    {"CustomizedUVs[5]", "CustomizedUv5", OutputTarget::Output, DomainInput::None, false},
    {"CustomizedUVs[6]", "CustomizedUv6", OutputTarget::Output, DomainInput::None, false},
    {"CustomizedUVs[7]", "CustomizedUv7", OutputTarget::Output, DomainInput::None, false},
    {AttributesSlot, "Attributes", OutputTarget::Output, DomainInput::None, false},
    {FrontSlot, {}, OutputTarget::Front, DomainInput::None, false},
};

// Substrate 모드에서 domain이 읽는 출력 칸이다(8.8절 8번 3 — UE IsPropertyActive_Internal의
// Substrate 분기에서 조건을 뗀 것, CustomizedUVs는 접두로 본다). 속성 집합의 MaterialAttributes
// 칸은 표가 아니라 domain과 상관없이 잇는다(8.8절 9번 1).
constexpr StringView CustomizedUvPrefix = "CustomizedUVs[";
constexpr StringView SubstrateSurfaceSlots[] = {
    "Refraction",          "Opacity",      "OpacityMask",      "AmbientOcclusion",
    "WorldPositionOffset", "Displacement", "PixelDepthOffset", "SurfaceThickness",
    CustomizedUvPrefix};
constexpr StringView SubstrateDecalSlots[] = {"WorldPositionOffset", "AmbientOcclusion", "Opacity"};
constexpr StringView SubstratePostProcessSlots[] = {"Opacity"};
constexpr StringView SubstrateInterfaceSlots[] = {"WorldPositionOffset", "OpacityMask", "Opacity",
                                                  CustomizedUvPrefix};

// 핀 별칭(UE 입력 이름 → Rocks 핀 key — UXR13이 메울 때까지)이다.
struct PinAlias {
    StringView ueClass;
    StringView ueName;
    StringView pin;
};

constexpr PinAlias PinAliases[] = {
    {"MaterialExpressionReroute", "Input", "In"},
};

// 접미 별칭이다: 이 접미를 떼고 다시 맞춘다(Slab glint 입력 — 플랫폼 glint 지원에 따라 붙는다,
// MaterialExpressionSubstrate.cpp:1166-1170, 8.8절 9번 2).
struct PinSuffixAlias {
    StringView ueClass;
    StringView suffix;
};

constexpr PinSuffixAlias PinSuffixAliases[] = {
    {SlabClass, " (Disabled)"},
};

// 번호 별칭이다: 속성에 따라 이름이 바뀌는 입력을 UE 입력 번호로 맞춘다(이름 맞춤보다 먼저 —
// MaterialExpressionSubstrate.cpp:442-527, 8.8절 9번 2).
struct PinIndexAlias {
    StringView ueClass;
    usize index;
    StringView pin;
};

constexpr PinIndexAlias PinIndexAliases[] = {
    {ShadingModelsClass, 8, "SubSurfaceColor"},     {ShadingModelsClass, 9, "ClearCoat"},
    {ShadingModelsClass, 10, "ClearCoatRoughness"}, {ShadingModelsClass, 17, "ClearCoatNormal"},
    {ShadingModelsClass, 18, "CustomTangent"},
};

// Substrate 한도(8.8절 9번 4)다: 연산 수는 UE SUBSTRATE_MAX_OPERATOR_COUNT
// (Shaders/Shared/SubstrateDefinitions.h:22), 깊이는 SUBSTRATE_TREE_MAX_DEPTH(EngineTypes.h:840).
constexpr uint64 SubstrateMaxOperatorCount = 15;
constexpr uint64 SubstrateTreeMaxDepth = 48;
// 셈의 포화 값이다(경고 detail에서 연산 수·깊이가 32비트씩).
constexpr uint64 SubstrateTallyCap = NumericLimits<uint32>::Max();
constexpr uint32 SubstrateLimitDetailShift = 32;
constexpr StringView ParameterBlendingKey = "bUseParameterBlending";

// UE SubstrateCompilationRegisterOperator를 부르는 연산 클래스다(MaterialExpressionSubstrate.cpp).
// blending이면 parameter blending 속성을 보고, always면 늘 접는다(Select, ConvertToDecal —
// MaterialExpressionSubstrate.cpp:2013).
struct SubstrateOperatorClass {
    StringView ueClass;
    bool blending;
    bool always;
};

constexpr SubstrateOperatorClass SubstrateOperatorClasses[] = {
    {SlabClass, false, false},
    {"MaterialExpressionSubstrateSimpleClearCoatBSDF", false, false},
    {"MaterialExpressionSubstrateVolumetricFogCloudBSDF", false, false},
    {"MaterialExpressionSubstrateUnlitBSDF", false, false},
    {"MaterialExpressionSubstrateHairBSDF", false, false},
    {"MaterialExpressionSubstrateEyeBSDF", false, false},
    {"MaterialExpressionSubstrateSingleLayerWaterBSDF", false, false},
    {"MaterialExpressionSubstrateLightFunction", false, false},
    {"MaterialExpressionSubstratePostProcess", false, false},
    {"MaterialExpressionSubstrateUI", false, false},
    {"MaterialExpressionSubstrateConvertToDecal", true, true},
    {ShadingModelsClass, false, false},
    {"MaterialExpressionSubstrateConvertMaterialAttributes", false, false},
    {"MaterialExpressionSubstrateToonBSDF", false, false},
    {"MaterialExpressionSubstrateAdd", true, false},
    {"MaterialExpressionSubstrateWeight", false, false},
    {"MaterialExpressionSubstrateHorizontalMixing", true, false},
    {"MaterialExpressionSubstrateVerticalLayering", true, false},
    {"MaterialExpressionSubstrateSelect", true, true},
};

// Substrate 트리에서 입력마다 센 값의 최대를 쓰는 분기 노드다(UE
// SubstrateGenerateMaterialTopologyTree 구현 클래스).
constexpr StringView SubstrateSwitchClasses[] = {
    "MaterialExpressionStaticSwitch",
    "MaterialExpressionStaticSwitchParameter",
    "MaterialExpressionQualitySwitch",
    "MaterialExpressionShadingPathSwitch",
    "MaterialExpressionDataDrivenShaderPlatformInfoSwitch",
    "MaterialExpressionPathTracingQualitySwitch",
    "MaterialExpressionPathTracingRayTypeSwitch",
    "MaterialExpressionRayTracingQualitySwitch",
};

} // namespace rocks::exchange_material_graph
