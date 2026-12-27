#include <MaterialSchema/MaterialOutputPins.h>

#include <MaterialSchema/Nodes/MaterialAttributes/ShadingModelProperties.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/ShadingModelProperties.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/NodePropertyReader.h>

// 결과 노드 핀 테이블과 UE 판정 함수의 이식이다(Docs/Design/MaterialSystem 5.6.1절 MS11). 갈래
// 순서·조건은 UE 원본과 같게 둔다(대조 시험이 UE 함수 갈래에서 만든 기대 테이블이다).
namespace rocks::material {

namespace {

using Pin = MaterialOutputPin;

// Customized UV 툴팁은 UE CustomizedUVTooltip(MaterialGraph.cpp:203–205)의 Rocks 이름판이다(5.6.1절
// — Texture Coordinate 노드, Texture Sample의 constCoordinate 속성).
constexpr MaterialOutputPinInfo PinTable[MaterialOutputPinCount] = {
    {Pin::BaseColor, "BaseColor", "Base Color",
     "Defines the overall color of the Material. Each channel is automatically clamped between 0 "
     "and 1",
     true},
    {Pin::Metallic, "Metallic", "Metallic", "Controls how \"metal-like\" your surface looks like",
     true},
    {Pin::Specular, "Specular", "Specular",
     "Used to scale the current amount of specularity on non-metallic surfaces and is a value "
     "between 0 and 1, default at 0.5",
     true},
    {Pin::Roughness, "Roughness", "Roughness",
     "Controls how rough the Material is. Roughness of 0 (smooth) is a mirror reflection and 1 "
     "(rough) is completely matte or diffuse",
     true},
    {Pin::Anisotropy, "Anisotropy", "Anisotropy",
     "Determines the extent the specular highlight is stretched along the tangent. Anisotropy "
     "from 0 to 1 results in a specular highlight that stretches from uniform to maximally "
     "stretched along the tangent direction.",
     false},
    {Pin::EmissiveColor, "EmissiveColor", "Emissive Color",
     "Controls which parts of your Material will appear to glow", true},
    {Pin::Opacity, "Opacity", "Opacity",
     "Controls the translucency of the Material. When the Surface input is connected, this input "
     "overrides alpha blending over the background when AlphaComposite blend mode is selected.",
     true},
    {Pin::OpacityMask, "OpacityMask", "Opacity Mask",
     "When in Masked mode, a Material is either completely visible or completely invisible", true},
    {Pin::Normal, "Normal", "Normal", "Takes the input of a normal map", true},
    {Pin::Tangent, "Tangent", "Tangent",
     "Takes the input of a tangent map. Useful for specifying anisotropy direction.", true},
    {Pin::WorldPositionOffset, "WorldPositionOffset", "World Position Offset",
     "Allows for the vertices of a mesh to be manipulated in world space by the Material", false},
    {Pin::SubsurfaceColor, "SubsurfaceColor", "Subsurface Color",
     "Allows you to add a color to your Material to simulate shifts in color when light passes "
     "through the surface",
     true},
    {Pin::CustomData0, "CustomData0", "Custom Data 0", "Custom Data 0", true},
    {Pin::CustomData1, "CustomData1", "Custom Data 1", "Custom Data 1", true},
    {Pin::AmbientOcclusion, "AmbientOcclusion", "Ambient Occlusion",
     "Simulate the self-shadowing that happens within crevices of a surface, or of a volume for "
     "volumetric clouds only",
     true},
    {Pin::Refraction, "Refraction", "Refraction",
     "Takes in a texture or value that simulates the index of refraction of the surface", true},
    {Pin::CustomizedUv0, "CustomizedUv0", "Customized UV0",
     "Customized UV0 allows running calculations in the vertex shader to increase "
     "performance over running them per-pixel.\nUse the Texture Coordinate node with "
     "Coordinate Index 0 (or Const Coordinate 0 in the Texture Sample node) to access "
     "the interpolated custom UV in the pixel shader.",
     false},
    {Pin::CustomizedUv1, "CustomizedUv1", "Customized UV1",
     "Customized UV1 allows running calculations in the vertex shader to increase "
     "performance over running them per-pixel.\nUse the Texture Coordinate node with "
     "Coordinate Index 1 (or Const Coordinate 1 in the Texture Sample node) to access "
     "the interpolated custom UV in the pixel shader.",
     false},
    {Pin::CustomizedUv2, "CustomizedUv2", "Customized UV2",
     "Customized UV2 allows running calculations in the vertex shader to increase "
     "performance over running them per-pixel.\nUse the Texture Coordinate node with "
     "Coordinate Index 2 (or Const Coordinate 2 in the Texture Sample node) to access "
     "the interpolated custom UV in the pixel shader.",
     false},
    {Pin::CustomizedUv3, "CustomizedUv3", "Customized UV3",
     "Customized UV3 allows running calculations in the vertex shader to increase "
     "performance over running them per-pixel.\nUse the Texture Coordinate node with "
     "Coordinate Index 3 (or Const Coordinate 3 in the Texture Sample node) to access "
     "the interpolated custom UV in the pixel shader.",
     false},
    {Pin::CustomizedUv4, "CustomizedUv4", "Customized UV4",
     "Customized UV4 allows running calculations in the vertex shader to increase "
     "performance over running them per-pixel.\nUse the Texture Coordinate node with "
     "Coordinate Index 4 (or Const Coordinate 4 in the Texture Sample node) to access "
     "the interpolated custom UV in the pixel shader.",
     false},
    {Pin::CustomizedUv5, "CustomizedUv5", "Customized UV5",
     "Customized UV5 allows running calculations in the vertex shader to increase "
     "performance over running them per-pixel.\nUse the Texture Coordinate node with "
     "Coordinate Index 5 (or Const Coordinate 5 in the Texture Sample node) to access "
     "the interpolated custom UV in the pixel shader.",
     false},
    {Pin::CustomizedUv6, "CustomizedUv6", "Customized UV6",
     "Customized UV6 allows running calculations in the vertex shader to increase "
     "performance over running them per-pixel.\nUse the Texture Coordinate node with "
     "Coordinate Index 6 (or Const Coordinate 6 in the Texture Sample node) to access "
     "the interpolated custom UV in the pixel shader.",
     false},
    {Pin::CustomizedUv7, "CustomizedUv7", "Customized UV7",
     "Customized UV7 allows running calculations in the vertex shader to increase "
     "performance over running them per-pixel.\nUse the Texture Coordinate node with "
     "Coordinate Index 7 (or Const Coordinate 7 in the Texture Sample node) to access "
     "the interpolated custom UV in the pixel shader.",
     false},
    {Pin::PixelDepthOffset, "PixelDepthOffset", "Pixel Depth Offset", "Pixel Depth Offset", false},
    {Pin::ShadingModel, "ShadingModel", "Shading Model",
     "Selects which shading model should be used per pixel", false},
    {Pin::SurfaceThickness, "SurfaceThickness", "Surface Thickness",
     "Defines the surface's thickness when Thin Surface is enabled on the material.", true},
    {Pin::Displacement, "Displacement", "Displacement", "Specifies scalar vertex displacement.",
     false},
    {Pin::Attributes, "Attributes", "Material Attributes", "Material Attributes", false},
    {Pin::Surface, "Surface", "Surface", "Specify the front facing material", false},
};

bool IsCustomizedUvPin(Pin pin) noexcept {
    return pin >= Pin::CustomizedUv0 && pin <= Pin::CustomizedUv7;
}

uint32 CustomizedUvIndex(Pin pin) noexcept {
    return static_cast<uint32>(pin) - static_cast<uint32>(Pin::CustomizedUv0);
}

// UE IsTranslucentBlendMode다.
bool IsTranslucentBlend(BlendMode mode) noexcept {
    return mode != BlendMode::Opaque && mode != BlendMode::Masked;
}

constexpr uint32 ModelBit(ShadingModelPreset model) noexcept {
    return 1u << static_cast<uint32>(model);
}

// UE HasAnyShadingModel이다.
bool HasAnyModel(MaterialShadingModelSet set, uint32 models) noexcept {
    return (set.bits & models) != 0;
}

constexpr uint32 DefaultLitOrClearCoat =
    ModelBit(ShadingModelPreset::DefaultLit) | ModelBit(ShadingModelPreset::ClearCoat);
// UE IsSubsurfaceShadingModel(MaterialShared.h:124–129)이다.
constexpr uint32 SubsurfaceModels =
    ModelBit(ShadingModelPreset::Subsurface) | ModelBit(ShadingModelPreset::PreintegratedSkin) |
    ModelBit(ShadingModelPreset::SubsurfaceProfile) |
    ModelBit(ShadingModelPreset::TwoSidedFoliage) | ModelBit(ShadingModelPreset::Cloth) |
    ModelBit(ShadingModelPreset::Eye);
constexpr uint32 SubsurfaceColorModels =
    ModelBit(ShadingModelPreset::Subsurface) | ModelBit(ShadingModelPreset::PreintegratedSkin) |
    ModelBit(ShadingModelPreset::TwoSidedFoliage) | ModelBit(ShadingModelPreset::Cloth);
constexpr uint32 CustomData0Models =
    ModelBit(ShadingModelPreset::ClearCoat) | ModelBit(ShadingModelPreset::Hair) |
    ModelBit(ShadingModelPreset::Cloth) | ModelBit(ShadingModelPreset::Eye) |
    ModelBit(ShadingModelPreset::SubsurfaceProfile);
constexpr uint32 CustomData1Models =
    ModelBit(ShadingModelPreset::ClearCoat) | ModelBit(ShadingModelPreset::Eye);

// UE bUsesDistortion이다. 저장한 값이 아니라 굴절 방식에서 정한다(Material.cpp:5392).
bool HasRefractionMethod(const MaterialTraitsDesc& traits) noexcept {
    return traits.refractionMethod != RefractionMethod::None;
}

// 굴절 핀 활성 조건이다(UE Material.cpp:7979·8016 — 두 갈래가 같다).
bool RefractionActive(const MaterialTraitsDesc& traits, MaterialShadingModelSet models) noexcept {
    const BlendMode blend = traits.blendMode;
    return (IsTranslucentBlend(blend) && blend != BlendMode::AlphaHoldout &&
            blend != BlendMode::Modulate && HasRefractionMethod(traits) &&
            traits.refractionMethod != RefractionMethod::IndexOfRefractionFromF0) ||
           models.Has(ShadingModelPreset::SingleLayerWater);
}

// UE IsPropertyActive_Internal의 DeferredDecal 고전 갈래(Material.cpp:7820–7878)다.
bool DecalClassicActive(Pin pin, BlendMode blend) noexcept {
    if (IsCustomizedUvPin(pin) || pin == Pin::Attributes || pin == Pin::WorldPositionOffset) {
        return true;
    }

    switch (blend) {
    case BlendMode::Translucent:
    case BlendMode::TranslucentColoredTransmittance:
        return pin == Pin::EmissiveColor || pin == Pin::Normal || pin == Pin::Metallic ||
               pin == Pin::Specular || pin == Pin::BaseColor || pin == Pin::Roughness ||
               pin == Pin::Opacity || pin == Pin::AmbientOcclusion;
    case BlendMode::AlphaComposite:
        // AlphaComposite decal은 노멀을 쓰지 않는다.
        return pin == Pin::EmissiveColor || pin == Pin::Metallic || pin == Pin::Specular ||
               pin == Pin::BaseColor || pin == Pin::Roughness || pin == Pin::Opacity;
    case BlendMode::Modulate:
        return pin == Pin::EmissiveColor || pin == Pin::Normal || pin == Pin::Metallic ||
               pin == Pin::Specular || pin == Pin::BaseColor || pin == Pin::Roughness ||
               pin == Pin::Opacity;
    default:
        return false;
    }
}

// UE Surface 영역 Substrate 갈래(Material.cpp:7972–8011 — bIsSupported는 숨은 변환이라 참)다.
bool SurfaceLayeredActive(Pin pin, const MaterialOutputPinState& state) noexcept {
    const MaterialTraitsDesc& traits = state.traits;
    const bool translucent = IsTranslucentBlend(traits.blendMode);
    if (IsCustomizedUvPin(pin)) {
        return true;
    }

    switch (pin) {
    case Pin::Refraction:
        return RefractionActive(traits, state.shadingModels);
    case Pin::Opacity:
        // AlphaComposite 블렌딩의 알파 덮어쓰기다.
        return traits.blendMode == BlendMode::AlphaComposite;
    case Pin::OpacityMask:
        return traits.blendMode == BlendMode::Masked;
    case Pin::AmbientOcclusion:
        return state.shadingModels.IsLit();
    case Pin::WorldPositionOffset:
        return true;
    case Pin::Displacement:
        return traits.displacement.enableTessellation;
    case Pin::PixelDepthOffset:
        return !translucent || traits.outputTranslucentVelocity;
    case Pin::SurfaceThickness:
        return traits.thinSurface;
    case Pin::Surface:
    case Pin::Attributes:
        return true;
    default:
        return false;
    }
}

// UE Surface 영역 고전 갈래(Material.cpp:8012–8081)다.
bool SurfaceClassicActive(Pin pin, const MaterialOutputPinState& state) noexcept {
    const MaterialTraitsDesc& traits = state.traits;
    const MaterialShadingModelSet models = state.shadingModels;
    const BlendMode blend = traits.blendMode;
    const bool translucent = IsTranslucentBlend(blend);
    const TranslucencyLightingMode lighting = traits.translucency.lightingMode;
    const bool nonDirectional =
        lighting == TranslucencyLightingMode::VolumetricNonDirectional ||
        lighting == TranslucencyLightingMode::VolumetricPerVertexNonDirectional;
    const bool volumetric =
        lighting == TranslucencyLightingMode::VolumetricNonDirectional ||
        lighting == TranslucencyLightingMode::VolumetricDirectional ||
        lighting == TranslucencyLightingMode::VolumetricPerVertexNonDirectional ||
        lighting == TranslucencyLightingMode::VolumetricPerVertexDirectional;
    switch (pin) {
    case Pin::Refraction:
        return RefractionActive(traits, models);
    case Pin::Opacity:
        return (translucent && blend != BlendMode::Modulate) ||
               models.Has(ShadingModelPreset::SingleLayerWater) ||
               HasAnyModel(models, SubsurfaceModels);
    case Pin::OpacityMask:
        return blend == BlendMode::Masked;
    case Pin::BaseColor:
    case Pin::AmbientOcclusion:
        return models.IsLit();
    case Pin::Specular:
    case Pin::Roughness:
    case Pin::Metallic:
        // subsurface 모델은 GBuffer의 Metallic 자리에 opacity를 둔다(UE 주석).
        return models.IsLit() && (!translucent || !volumetric);
    case Pin::Anisotropy:
    case Pin::Tangent:
        return HasAnyModel(models, DefaultLitOrClearCoat) && (!translucent || !volumetric);
    case Pin::Normal:
        return (models.IsLit() && (!translucent || !nonDirectional)) || HasRefractionMethod(traits);
    case Pin::SubsurfaceColor:
        return HasAnyModel(models, SubsurfaceColorModels);
    case Pin::CustomData0:
        return HasAnyModel(models, CustomData0Models);
    case Pin::CustomData1:
        return HasAnyModel(models, CustomData1Models);
    case Pin::EmissiveColor:
        // Emissive는 AlphaHoldout 밖에서 늘 활성이다.
        return blend != BlendMode::AlphaHoldout;
    case Pin::WorldPositionOffset:
        return true;
    case Pin::Displacement:
        return traits.displacement.enableTessellation;
    case Pin::PixelDepthOffset:
        return !translucent || traits.outputTranslucentVelocity;
    case Pin::ShadingModel:
        return traits.shadingModel == ShadingModelPreset::FromMaterialExpression;
    case Pin::SurfaceThickness:
        // Surface 핀이 연결됐을 때만 쓴다.
        return false;
    default:
        // Surface(숨은 변환)·Attributes·Customized UV다.
        return true;
    }
}

// shading model별 이름 하나다(UE CustomPinNames).
struct ModelName {
    ShadingModelPreset model;
    StringView name;
};

void AppendLabel(MaterialOutputPinLabel& label, StringView text) noexcept {
    for (char character : text) {
        // 버퍼는 가장 긴 조합(CustomData0 여섯 이름)보다 크다.
        if (label.size + 1 >= MaterialOutputPinLabel::Capacity) {
            return;
        }

        label.text[label.size++] = character;
    }
}

// UE GetPinNameFromShadingModelFieldInLock(MaterialAttributeDefinitionMap.cpp:603–637)이다: 맞는
// 모델 이름을 " or "로 잇고, 이름을 바꾸지 않는 모델이 남으면 기본 이름을 붙인다.
MaterialOutputPinLabel ModelPinName(MaterialShadingModelSet models, Span<const ModelName> names,
                                    StringView fallback) noexcept {
    MaterialOutputPinLabel label;
    MaterialShadingModelSet rest = models;
    for (const ModelName& item : names) {
        if (!rest.Has(item.model)) {
            continue;
        }

        if (label.size != 0) {
            AppendLabel(label, " or ");
        }

        AppendLabel(label, item.name);
        rest.bits = static_cast<uint16>(rest.bits & ~ModelBit(item.model));
    }

    if (!rest.IsEmpty() || label.size == 0) {
        if (label.size != 0) {
            AppendLabel(label, " or ");
        }

        AppendLabel(label, fallback);
    }

    return label;
}

MaterialOutputPinLabel PlainLabel(StringView text) noexcept {
    MaterialOutputPinLabel label;
    AppendLabel(label, text);
    return label;
}

// UE MaterialGraphNode_Root의 굴절 방식 꼬리(MaterialGraphNode_Root.cpp:235–258)다.
StringView RefractionSuffix(RefractionMethod method) noexcept {
    switch (method) {
    case RefractionMethod::None:
        return "Disabled";
    case RefractionMethod::IndexOfRefraction:
        return "IOR";
    case RefractionMethod::PixelNormalOffset:
        return "Pixel Normal Offset";
    case RefractionMethod::Offset2D:
        return "2D Offset";
    case RefractionMethod::IndexOfRefractionFromF0:
        return "IOR from F0";
    }

    return "UNKNOWN ERefractionMode";
}

} // namespace

Span<const MaterialOutputPinInfo> MaterialOutputPins() noexcept {
    return PinTable;
}

const MaterialOutputPinInfo& MaterialOutputPinInfoOf(MaterialOutputPin pin) noexcept {
    const usize index = static_cast<usize>(pin);
    return PinTable[index < MaterialOutputPinCount ? index : 0];
}

Optional<MaterialOutputPin> FindMaterialOutputPin(StringView key) noexcept {
    for (const MaterialOutputPinInfo& info : PinTable) {
        if (info.key == key) {
            return info.pin;
        }
    }

    return {};
}

MaterialShadingModelSet
MaterialShadingModelsForDomain(const MaterialTraitsDesc& traits,
                               MaterialShadingModelSet graphModels) noexcept {
    switch (traits.domain) {
    case MaterialDomain::PostProcess:
    case MaterialDomain::LightFunction:
    case MaterialDomain::UserInterface:
        // post process·light function은 Unlit으로 그린다(UE 주석).
        return MaterialShadingModelSet::Of(ShadingModelPreset::Unlit);
    case MaterialDomain::DeferredDecal:
        return MaterialShadingModelSet::Of(ShadingModelPreset::DefaultLit);
    case MaterialDomain::Surface:
    case MaterialDomain::Volume:
        break;
    }

    if (traits.shadingModel != ShadingModelPreset::FromMaterialExpression) {
        return MaterialShadingModelSet::Of(traits.shadingModel);
    }

    return graphModels.IsEmpty() ? MaterialShadingModelSet::Of(ShadingModelPreset::DefaultLit)
                                 : graphModels;
}

Result<MaterialShadingModelSet> MaterialGraphShadingModels(const nodegraph::GraphDocument& document,
                                                           Name shadingModelType,
                                                           Allocator& scratch) noexcept {
    MaterialShadingModelSet models;
    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (!(node.type == shadingModelType)) {
                continue;
            }

            auto reader = nodegraph::NodePropertyReader::Open(
                scratch, node.properties.bytes.View(),
                GeneratedType<ShadingModelProperties>::Schema());
            if (!reader) {
                return Result<MaterialShadingModelSet>::Failure(
                    reader.Error() == ErrorCode::OutOfMemory ? reader.Error()
                                                             : ErrorCode::CorruptData);
            }

            auto value = reader.Value().ReadInteger(
                "shadingModel", static_cast<int64>(ShadingModelPreset::DefaultLit));
            if (!value) {
                return Result<MaterialShadingModelSet>::Failure(
                    value.Error() == ErrorCode::OutOfMemory ? value.Error()
                                                            : ErrorCode::CorruptData);
            }

            // UE는 MSM_NUM 밖 값을 건너뛴다(Material.cpp:5809–5812).
            const int64 model = value.Value();
            if (model >= static_cast<int64>(ShadingModelPreset::Unlit) &&
                model <= static_cast<int64>(ShadingModelPreset::ThinTranslucent)) {
                models.Add(static_cast<ShadingModelPreset>(model));
            }
        }
    }

    return Result<MaterialShadingModelSet>::Success(models);
}

bool IsMaterialOutputPinVisible(MaterialOutputPin pin,
                                const MaterialOutputPinState& state) noexcept {
    const MaterialTraitsDesc& traits = state.traits;
    const bool layered = state.surfaceConnected;
    if (traits.useMaterialAttributes) {
        // 속성 집합이면 Attributes와 Surface만 보인다.
        return pin == Pin::Attributes || pin == Pin::Surface;
    }

    if (traits.domain == MaterialDomain::UserInterface) {
        // 숨은 변환이면 Surface는 늘 보인다.
        if (pin == Pin::Surface) {
            return true;
        }

        if (pin == Pin::Opacity || pin == Pin::OpacityMask || pin == Pin::WorldPositionOffset) {
            return true;
        }

        if (!layered && pin == Pin::EmissiveColor) {
            return true;
        }

        if (IsCustomizedUvPin(pin)) {
            return CustomizedUvIndex(pin) < traits.customizedUvCount;
        }

        return false;
    }

    if (pin == Pin::Attributes) {
        return false;
    }

    if (IsCustomizedUvPin(pin)) {
        return CustomizedUvIndex(pin) < traits.customizedUvCount;
    }

    if (layered) {
        // Surface가 연결되면 보이는 핀은 이것뿐이다.
        return pin == Pin::Opacity || pin == Pin::OpacityMask || pin == Pin::WorldPositionOffset ||
               pin == Pin::AmbientOcclusion || pin == Pin::Refraction ||
               pin == Pin::PixelDepthOffset || pin == Pin::Surface ||
               pin == Pin::SurfaceThickness || pin == Pin::Displacement;
    }

    return true;
}

bool IsMaterialOutputPinActive(MaterialOutputPin pin,
                               const MaterialOutputPinState& state) noexcept {
    // 숨은 변환이면 Surface는 늘 활성이다(BSDF를 언제든 꽂을 수 있게).
    if (pin == Pin::Surface) {
        return true;
    }

    const MaterialTraitsDesc& traits = state.traits;
    const bool layered = state.surfaceConnected;
    const BlendMode blend = traits.blendMode;
    const bool opacityOverride = blend == BlendMode::AlphaComposite;
    switch (traits.domain) {
    case MaterialDomain::PostProcess:
        if (layered) {
            return pin == Pin::Opacity && opacityOverride;
        }

        return pin == Pin::EmissiveColor || (traits.postProcess.outputAlpha && pin == Pin::Opacity);
    case MaterialDomain::LightFunction:
        // light function은 WPO도 쓰지 않는다.
        return !layered && pin == Pin::EmissiveColor;
    case MaterialDomain::DeferredDecal:
        if (layered) {
            return pin == Pin::WorldPositionOffset || pin == Pin::AmbientOcclusion ||
                   (pin == Pin::Opacity && opacityOverride);
        }

        return DecalClassicActive(pin, blend);
    case MaterialDomain::Volume:
        if (layered) {
            return false;
        }

        return pin == Pin::EmissiveColor || pin == Pin::SubsurfaceColor || pin == Pin::BaseColor ||
               pin == Pin::AmbientOcclusion;
    case MaterialDomain::UserInterface:
        if (pin == Pin::WorldPositionOffset || IsCustomizedUvPin(pin) ||
            (pin == Pin::OpacityMask && blend == BlendMode::Masked)) {
            return true;
        }

        if (layered) {
            return pin == Pin::Opacity && opacityOverride;
        }

        return pin == Pin::EmissiveColor ||
               (pin == Pin::Opacity && IsTranslucentBlend(blend) && blend != BlendMode::Modulate);
    case MaterialDomain::Surface:
        break;
    }

    return layered ? SurfaceLayeredActive(pin, state) : SurfaceClassicActive(pin, state);
}

MaterialOutputPinLabel MaterialOutputPinDisplayName(MaterialOutputPin pin,
                                                    const MaterialOutputPinState& state) noexcept {
    const MaterialTraitsDesc& traits = state.traits;
    const MaterialShadingModelSet models = state.shadingModels;
    const bool ui = traits.domain == MaterialDomain::UserInterface;
    const bool volume = traits.domain == MaterialDomain::Volume;
    switch (pin) {
    case Pin::EmissiveColor:
        return PlainLabel(ui ? StringView("Final Color") : StringView("Emissive Color"));
    case Pin::Opacity:
        return PlainLabel(state.surfaceConnected ? StringView("Opacity Override")
                                                 : StringView("Opacity"));
    case Pin::BaseColor:
        return PlainLabel(volume ? StringView("Albedo") : StringView("Base Color"));
    case Pin::Metallic: {
        const ModelName names[] = {{ShadingModelPreset::Hair, "Scatter"},
                                   {ShadingModelPreset::Eye, "Curvature"}};
        return ModelPinName(models, names, "Metallic");
    }

    case Pin::Normal: {
        const ModelName names[] = {{ShadingModelPreset::Hair, "Tangent"}};
        return ModelPinName(models, names, "Normal");
    }

    case Pin::WorldPositionOffset:
        return PlainLabel(ui ? StringView("Screen Position") : StringView("World Position Offset"));
    case Pin::SubsurfaceColor: {
        if (volume) {
            return PlainLabel("Extinction");
        }

        const ModelName names[] = {{ShadingModelPreset::Cloth, "Fuzz Color"}};
        return ModelPinName(models, names, "Subsurface Color");
    }

    case Pin::CustomData0: {
        const ModelName names[] = {{ShadingModelPreset::ClearCoat, "Clear Coat"},
                                   {ShadingModelPreset::Hair, "Backlit"},
                                   {ShadingModelPreset::Cloth, "Cloth"},
                                   {ShadingModelPreset::Eye, "Iris Mask"},
                                   {ShadingModelPreset::SubsurfaceProfile, "Curvature"}};
        return ModelPinName(models, names, "Custom Data 0");
    }

    case Pin::CustomData1: {
        const ModelName names[] = {{ShadingModelPreset::ClearCoat, "Clear Coat Roughness"},
                                   {ShadingModelPreset::Eye, "Iris Distance"}};
        return ModelPinName(models, names, "Custom Data 1");
    }

    case Pin::Refraction: {
        MaterialOutputPinLabel label = PlainLabel("Refraction (");
        AppendLabel(label, RefractionSuffix(traits.refractionMethod));
        AppendLabel(label, ")");
        return label;
    }

    default:
        return PlainLabel(MaterialOutputPinInfoOf(pin).displayName);
    }
}

} // namespace rocks::material
