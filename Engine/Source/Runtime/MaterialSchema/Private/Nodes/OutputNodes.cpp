#include "MaterialBuiltinNodes.h"

#include <MaterialSchema/MaterialGraphSchema.h>

// 출력 노드 정의다(Docs/Design/MaterialSystem 5.6·5.6.1·19.8절 — MS11). 핀은 UE 결과 노드
// (UnrealEd MaterialGraph.cpp:185–218)와 같은 30개·같은 순서이고, 키·표시 이름·툴팁은
// MaterialOutputPins 테이블과 같다(시험이 대조한다). 기본값은 UE 속성 정의
// (RE/Private/Materials/MaterialAttributeDefinitionMap.cpp:394–430)와 같다. Surface(UE
// FrontMaterial)가 연결되지 않으면 고전 핀이 숨은 변환 고전 표면이다(결정 MD1 보완).
namespace rocks::material::detail {

namespace {

// UE SUBSTRATE_LAYER_DEFAULT_THICKNESS_CM(SH/Shared/SubstrateDefinitions.h:48)과 같다.
constexpr float DefaultSurfaceThicknessCm = 0.01f;
// UE Displacement 기본값(중립 높이)이다.
constexpr float DefaultDisplacement = 0.5f;
// UE CustomData1(clear coat roughness) 기본값이다.
constexpr float DefaultCustomData1 = 0.1f;
// UE Specular·Roughness 기본값이다.
constexpr float DefaultSpecular = 0.5f;
constexpr float DefaultRoughness = 0.5f;

// UE-219232(MaterialShared.cpp:635–638)로 상수 값을 쓰지 않는 핀은 값 상자를 감춘다. Customized
// UV는 기본값이 없다: 연결이 없으면 정점 입력의 같은 UV 채널을 그대로 쓴다(UE와 같음 — 값 상자는
// Rocks 편차로 감춘다).
constexpr MaterialPinFlags NoValue = MaterialPinFlags::HideValue;
// UE UMaterialGraphNode_Root::CreateInputPins가 PSC_RGBA로 만드는 핀이다(색 견본).
constexpr MaterialPinFlags ColorValue = MaterialPinFlags::ColorValue;

// 핀 타입은 UE 속성 타입과 같다(MaterialAttributeDefinitionMap.cpp:395–430). 수 군끼리는 연결 때
// 막지 않고 번역의 V1이 폭을 맞춘다(5.3절). 키가 UE 이름과 다른 핀은 그 옆에 적는다(19.5절).
constexpr MaterialPinDefinition OutputPins[] = {
    MaterialInput("BaseColor", MaterialPinType::Float3, "Base Color",
                  MaterialPinDefault::Vector3(0.0f, 0.0f, 0.0f), ColorValue),
    MaterialInput("Metallic", MaterialPinType::Float1, "Metallic",
                  MaterialPinDefault::Scalar(0.0f)),
    MaterialInput("Specular", MaterialPinType::Float1, "Specular",
                  MaterialPinDefault::Scalar(DefaultSpecular)),
    MaterialInput("Roughness", MaterialPinType::Float1, "Roughness",
                  MaterialPinDefault::Scalar(DefaultRoughness)),
    MaterialInput("Anisotropy", MaterialPinType::Float1, "Anisotropy",
                  MaterialPinDefault::Scalar(0.0f), NoValue),
    MaterialInput("EmissiveColor", MaterialPinType::Float3, "Emissive Color",
                  MaterialPinDefault::Vector3(0.0f, 0.0f, 0.0f), ColorValue),
    MaterialInput("Opacity", MaterialPinType::Float1, "Opacity", MaterialPinDefault::Scalar(1.0f)),
    MaterialInput("OpacityMask", MaterialPinType::Float1, "Opacity Mask",
                  MaterialPinDefault::Scalar(1.0f)),
    MaterialInput("Normal", MaterialPinType::Float3, "Normal",
                  MaterialPinDefault::Vector3(0.0f, 0.0f, 1.0f)),
    MaterialInput("Tangent", MaterialPinType::Float3, "Tangent",
                  MaterialPinDefault::Vector3(1.0f, 0.0f, 0.0f)),
    MaterialInput("WorldPositionOffset", MaterialPinType::Float3, "World Position Offset",
                  MaterialPinDefault::Vector3(0.0f, 0.0f, 0.0f), NoValue),
    MaterialInput("SubsurfaceColor", MaterialPinType::Float3, "Subsurface Color",
                  MaterialPinDefault::Vector3(1.0f, 1.0f, 1.0f), ColorValue),
    MaterialInput("CustomData0", MaterialPinType::Float1, "Custom Data 0",
                  MaterialPinDefault::Scalar(1.0f)),
    MaterialInput("CustomData1", MaterialPinType::Float1, "Custom Data 1",
                  MaterialPinDefault::Scalar(DefaultCustomData1)),
    MaterialInput("AmbientOcclusion", MaterialPinType::Float1, "Ambient Occlusion",
                  MaterialPinDefault::Scalar(1.0f)),
    MaterialInput("Refraction", MaterialPinType::Float3, "Refraction",
                  MaterialPinDefault::Vector3(1.0f, 0.0f, 0.0f)),
    MaterialInput("CustomizedUv0", MaterialPinType::Float2, "Customized UV0", {}, NoValue),
    MaterialInput("CustomizedUv1", MaterialPinType::Float2, "Customized UV1", {}, NoValue),
    MaterialInput("CustomizedUv2", MaterialPinType::Float2, "Customized UV2", {}, NoValue),
    MaterialInput("CustomizedUv3", MaterialPinType::Float2, "Customized UV3", {}, NoValue),
    MaterialInput("CustomizedUv4", MaterialPinType::Float2, "Customized UV4", {}, NoValue),
    MaterialInput("CustomizedUv5", MaterialPinType::Float2, "Customized UV5", {}, NoValue),
    MaterialInput("CustomizedUv6", MaterialPinType::Float2, "Customized UV6", {}, NoValue),
    MaterialInput("CustomizedUv7", MaterialPinType::Float2, "Customized UV7", {}, NoValue),
    MaterialInput("PixelDepthOffset", MaterialPinType::Float1, "Pixel Depth Offset",
                  MaterialPinDefault::Scalar(0.0f), NoValue),
    // 연결이 없으면 traits.shadingModel이다(FromMaterialExpression일 때만 활성).
    MaterialInput("ShadingModel", MaterialPinType::ShadingModel, "Shading Model", {}, NoValue),
    MaterialInput("SurfaceThickness", MaterialPinType::Float1, "Surface Thickness",
                  MaterialPinDefault::Scalar(DefaultSurfaceThicknessCm)),
    MaterialInput("Displacement", MaterialPinType::Float1, "Displacement",
                  MaterialPinDefault::Scalar(DefaultDisplacement), NoValue),
    // UE MaterialAttributes. 기본 속성 useMaterialAttributes일 때만 쓴다(5.6절).
    MaterialInput("Attributes", MaterialPinType::MaterialAttributes, "Material Attributes", {},
                  NoValue),
    // UE FrontMaterial. UE처럼 맨 끝이다.
    MaterialInput("Surface", MaterialPinType::Surface, "Surface", {}, NoValue),
};

constexpr MaterialNodeDefinition OutputDefinitions[] = {
    MaterialNode(MaterialOutputNodeTypeName)
        .Pins(OutputPins)
        .Menu("Material Output", "Output", "result root",
              "The material's outputs. Connect classic inputs, or a surface to the Surface input.")
        // 문서당 하나, 지울 수 없음(UE 머티리얼 결과 노드와 같다).
        .Capabilities(nodegraph::NodeCapabilities::SinglePerDocument)
        .Flags(MaterialNodeFlags::HiddenFromPalette)
        .GraphKinds(ToMask(MaterialGraphKind::Material)),
};

} // namespace

Span<const MaterialNodeDefinition> OutputNodeDefinitions() noexcept {
    return OutputDefinitions;
}

} // namespace rocks::material::detail
