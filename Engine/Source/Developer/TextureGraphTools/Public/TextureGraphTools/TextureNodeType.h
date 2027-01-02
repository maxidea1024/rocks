#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <TextureGraphTools/TextureNodePin.h>

// 텍스처 그래프 노드 종류 표다(Docs/Design/TextureGraph.ko.md 5장). 등록(TextureGraphCatalog), 핀
// 값 편집(TextureGraphSchema), 계산(TextureGraphEvaluator)이 같은 표를 읽는다.
//
// 종류를 더하려면 TextureNodeOp에 값을, TextureNodeType.cpp의 표에 행을, TextureNodeKernels.cpp의
// 분기에 계산을 더한다. 이미 있는 type과 핀 key는 문서에 저장되므로 바꾸지 않는다.
namespace rocks::texturegraph {

enum class TextureNodeOp : uint8 {
    // 입력
    Texture,
    Float,
    Color,
    Vector,
    // 다른 그래프가 이 그래프를 부를 때 값을 받는 입력
    InputImage,
    InputFloat,
    InputColor,
    // 다른 그래프
    Graph,
    // 머티리얼을 구운 그림
    Material,
    MaterialFunction,
    // 생성
    Noise,
    Shape,
    Gradient,
    Checker,
    Bricks,
    TileSampler,
    Cells,
    // 수식
    Add,
    Subtract,
    Multiply,
    Divide,
    Minimum,
    Maximum,
    Power,
    Lerp,
    MultiplyAdd,
    Dot,
    Cross,
    IfThenElse,
    Absolute,
    Ceil,
    Floor,
    Round,
    Square,
    Cube,
    SquareRoot,
    CubeRoot,
    Exponential,
    Logarithm,
    Logarithm2,
    Logarithm10,
    Clamp,
    SmoothStep,
    Trigonometry,
    // 조정
    BrightnessContrast,
    HueSaturation,
    Levels,
    Invert,
    Grayscale,
    Threshold,
    HistogramScan,
    AutoLevels,
    GradientMap,
    Posterize,
    RgbToHsv,
    HsvToRgb,
    MaterialId,
    // 합성
    Blend,
    NormalBlend,
    // 필터
    Blur,
    Warp,
    NormalFromHeight,
    AmbientOcclusion,
    Curvature,
    Distance,
    EdgeDetect,
    SlopeBlur,
    DirectionalWarp,
    Swirl,
    Transform,
    Mirror,
    MakeSeamless,
    // 채널
    SplitChannels,
    CombineChannels,
    // 출력
    OutputSettings,
    Output
};

// 노드 하나가 가질 수 있는 핀 수다.
inline constexpr usize MaxTextureNodeInputs = 12;
inline constexpr usize MaxTextureNodeOutputs = 4;

// 값 하나를 내는 입력 노드인지다. 값 칸이 이미 결과를 보이므로 그림을 보이지 않는다.
constexpr bool IsTextureValueNode(TextureNodeOp op) noexcept {
    return op == TextureNodeOp::Float || op == TextureNodeOp::Color ||
           op == TextureNodeOp::Vector || op == TextureNodeOp::InputFloat ||
           op == TextureNodeOp::InputColor;
}

// 에셋을 읽은 그림이 결과인 노드인지다. 그림은 TextureImageLoader가 준다.
constexpr bool IsTextureAssetNode(TextureNodeOp op) noexcept {
    return op == TextureNodeOp::Texture || op == TextureNodeOp::Material ||
           op == TextureNodeOp::MaterialFunction;
}

// 그림이 있는 노드인지다. 설정만 주는 노드는 보일 것이 없다.
constexpr bool HasTextureImage(TextureNodeOp op) noexcept {
    return op != TextureNodeOp::OutputSettings;
}

// 그래프를 노드로 부를 때 핀이 되는 입력인지다.
constexpr bool IsTextureGraphInput(TextureNodeOp op) noexcept {
    return op == TextureNodeOp::InputImage || op == TextureNodeOp::InputFloat ||
           op == TextureNodeOp::InputColor;
}

struct TextureNodeType {
    // 문서의 노드 종류 이름이다("Texture.<이름>").
    StringView type;
    TextureNodeOp op = TextureNodeOp::Output;
    StringView displayName;
    StringView category;
    StringView keywords;
    StringView tooltip;
    Span<const TextureNodePin> inputs;
    Span<const TextureNodePin> outputs;
};

// 도메인 이름이다(GraphDocument::domain).
inline constexpr StringView TextureGraphDomainName = "Texture";
// 다른 그래프를 부르는 노드 종류다.
inline constexpr StringView TextureGraphCallNodeName = "Texture.Graph";
// 노드 서술의 버전이다.
inline constexpr uint32 TextureNodeVersion = 1;

// Output 노드의 입력 핀 순서다.
inline constexpr usize TextureOutputImagePin = 0;
inline constexpr usize TextureOutputNamePin = 1;
inline constexpr usize TextureOutputKindPin = 2;
inline constexpr usize TextureOutputWidthPin = 3;
inline constexpr usize TextureOutputHeightPin = 4;
inline constexpr usize TextureOutputSettingsPin = 5;

// Output Settings 노드의 입력 핀 순서다.
inline constexpr usize TextureSettingsKindPin = 0;
inline constexpr usize TextureSettingsWidthPin = 1;
inline constexpr usize TextureSettingsHeightPin = 2;

// 그래프를 부를 때 핀이 되는 입력 노드(IsTextureGraphInput)의 입력 핀 순서다.
inline constexpr usize TextureInputDefaultPin = 0;
inline constexpr usize TextureInputNamePin = 1;

// Graph 노드의 부를 에셋 핀이다.
inline constexpr usize TextureGraphAssetPin = 0;
// Material과 MaterialFunction 노드의 입력 핀 자리다. 둘째 핀은 속성이나 출력 번호다.
inline constexpr usize TextureMaterialAssetPin = 0;
inline constexpr usize TextureMaterialSelectPin = 1;

// 모든 노드 종류다. 프로세스가 끝날 때까지 산다.
ROCKS_TEXTUREGRAPHTOOLS_API Span<const TextureNodeType> TextureNodeTypes() noexcept;

} // namespace rocks::texturegraph
