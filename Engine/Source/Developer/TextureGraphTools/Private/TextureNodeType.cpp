#include <TextureGraphTools/TextureNodeOptions.h>
#include <TextureGraphTools/TextureNodeType.h>

// 텍스처 그래프 노드 종류 표다(Docs/Design/TextureGraph.ko.md 5장).
namespace rocks::texturegraph {

namespace {

using nodegraph::GraphPinEnumEntry;

constexpr LinearColor OpaqueBlack{0.0f, 0.0f, 0.0f, 1.0f};
// 평평한 노멀이다.
constexpr LinearColor FlatNormal{0.5f, 0.5f, 1.0f, 1.0f};
constexpr LinearColor OpaqueWhite{1.0f, 1.0f, 1.0f, 1.0f};
// 매끄러움과 두께처럼 그림 폭에 대한 비율인 값의 상한이다.
constexpr float MaxHalfWidth = 0.5f;
constexpr float MaxAmount = 100.0f;
constexpr float MaxSeed = 65535.0f;
constexpr float MaxCells = 256.0f;
constexpr float HalfTurn = 180.0f;
constexpr float FullTurn = 360.0f;

template <typename E>
constexpr GraphPinEnumEntry Entry(E value, StringView name) noexcept {
    return {static_cast<int64>(value), name};
}

constexpr GraphPinEnumEntry NoiseEntries[] = {Entry(TextureNoiseKind::Perlin, "Perlin"),
                                              Entry(TextureNoiseKind::Value, "Value"),
                                              Entry(TextureNoiseKind::Worley, "Worley")};
constexpr GraphPinEnumEntry ShapeEntries[] = {
    Entry(TextureShapeKind::Circle, "Circle"),     Entry(TextureShapeKind::Rectangle, "Rectangle"),
    Entry(TextureShapeKind::Polygon, "Polygon"),   Entry(TextureShapeKind::Ring, "Ring"),
    Entry(TextureShapeKind::Segment, "Segment"),   Entry(TextureShapeKind::Triangle, "Triangle"),
    Entry(TextureShapeKind::Pentagon, "Pentagon"), Entry(TextureShapeKind::Hexagon, "Hexagon")};
constexpr GraphPinEnumEntry GradientEntries[] = {
    Entry(TextureGradientKind::Horizontal, "Horizontal"),
    Entry(TextureGradientKind::Vertical, "Vertical"), Entry(TextureGradientKind::Radial, "Radial"),
    Entry(TextureGradientKind::Angular, "Angular")};
constexpr GraphPinEnumEntry BlendEntries[] = {Entry(TextureBlendMode::Normal, "Normal"),
                                              Entry(TextureBlendMode::Add, "Add"),
                                              Entry(TextureBlendMode::Subtract, "Subtract"),
                                              Entry(TextureBlendMode::Multiply, "Multiply"),
                                              Entry(TextureBlendMode::Screen, "Screen"),
                                              Entry(TextureBlendMode::Overlay, "Overlay"),
                                              Entry(TextureBlendMode::SoftLight, "Soft Light"),
                                              Entry(TextureBlendMode::Darken, "Darken"),
                                              Entry(TextureBlendMode::Lighten, "Lighten"),
                                              Entry(TextureBlendMode::Difference, "Difference"),
                                              Entry(TextureBlendMode::Divide, "Divide"),
                                              Entry(TextureBlendMode::Step, "Step")};
constexpr GraphPinEnumEntry BlurEntries[] = {Entry(TextureBlurKind::Gaussian, "Gaussian"),
                                             Entry(TextureBlurKind::Directional, "Directional"),
                                             Entry(TextureBlurKind::Radial, "Radial")};
constexpr GraphPinEnumEntry TrigonometryEntries[] = {
    Entry(TextureTrigonometryKind::Sine, "Sin"),
    Entry(TextureTrigonometryKind::Cosine, "Cos"),
    Entry(TextureTrigonometryKind::Tangent, "Tan"),
    Entry(TextureTrigonometryKind::ArcSine, "ArcSin"),
    Entry(TextureTrigonometryKind::ArcCosine, "ArcCos"),
    Entry(TextureTrigonometryKind::ArcTangent, "ArcTan")};
constexpr GraphPinEnumEntry CompareEntries[] = {Entry(TextureCompareKind::Greater, "A > B"),
                                                Entry(TextureCompareKind::GreaterOrEqual, "A >= B"),
                                                Entry(TextureCompareKind::Less, "A < B"),
                                                Entry(TextureCompareKind::LessOrEqual, "A <= B"),
                                                Entry(TextureCompareKind::Equal, "A = B"),
                                                Entry(TextureCompareKind::NotEqual, "A != B")};
constexpr GraphPinEnumEntry CompareChannelEntries[] = {
    Entry(TextureCompareChannels::PerChannel, "Every Channel"),
    Entry(TextureCompareChannels::Luminance, "Luminance")};
constexpr GraphPinEnumEntry NormalFormatEntries[] = {
    Entry(TextureNormalFormat::DirectX, "DirectX (Y-)"),
    Entry(TextureNormalFormat::OpenGl, "OpenGL (Y+)")};
constexpr GraphPinEnumEntry MirrorEntries[] = {Entry(TextureMirrorAxis::Horizontal, "Horizontal"),
                                               Entry(TextureMirrorAxis::Vertical, "Vertical"),
                                               Entry(TextureMirrorAxis::Both, "Both")};
constexpr GraphPinEnumEntry OutputKindEntries[] = {
    Entry(TextureOutputKind::Color, "Color (sRGB)"), Entry(TextureOutputKind::Mask, "Linear Mask"),
    Entry(TextureOutputKind::NormalMap, "Normal Map"),
    Entry(TextureOutputKind::Grayscale, "Grayscale"), Entry(TextureOutputKind::Hdr, "HDR")};
// 값은 화소 수다. 처음과 끝은 MinTextureOutputSize와 MaxTextureOutputSize다.
constexpr GraphPinEnumEntry SizeEntries[] = {{64, "64"},    {128, "128"},   {256, "256"},
                                             {512, "512"},  {1024, "1024"}, {2048, "2048"},
                                             {4096, "4096"}};
static_assert(SizeEntries[0].value == MinTextureOutputSize &&
              SizeEntries[sizeof(SizeEntries) / sizeof(SizeEntries[0]) - 1].value ==
                  MaxTextureOutputSize);

constexpr TextureNodePin ImagePin(StringView key, StringView name,
                                  LinearColor value = OpaqueBlack) noexcept {
    return {.key = key, .displayName = name, .type = TexturePinType::Image, .value = value};
}

constexpr TextureNodePin FloatPin(StringView key, StringView name, float value,
                                  float minValue = 0.0f, float maxValue = 0.0f) noexcept {
    return {.key = key,
            .displayName = name,
            .type = TexturePinType::Float,
            .value = LinearColor(value, 0.0f, 0.0f, 0.0f),
            .minValue = minValue,
            .maxValue = maxValue};
}

constexpr TextureNodePin VectorPin(StringView key, StringView name, float x, float y,
                                   float minValue = 0.0f, float maxValue = 0.0f) noexcept {
    return {.key = key,
            .displayName = name,
            .type = TexturePinType::Vector2,
            .value = LinearColor(x, y, 0.0f, 0.0f),
            .minValue = minValue,
            .maxValue = maxValue};
}

constexpr TextureNodePin ColorPin(StringView key, StringView name, LinearColor value) noexcept {
    return {.key = key, .displayName = name, .type = TexturePinType::Color, .value = value};
}

constexpr TextureNodePin IntegerPin(StringView key, StringView name, int32 value, float minValue,
                                    float maxValue) noexcept {
    return {.key = key,
            .displayName = name,
            .type = TexturePinType::Integer,
            .integer = value,
            .minValue = minValue,
            .maxValue = maxValue};
}

template <usize N>
constexpr TextureNodePin EnumPin(StringView key, StringView name, int64 value,
                                 const GraphPinEnumEntry (&entries)[N]) noexcept {
    return {.key = key,
            .displayName = name,
            .type = TexturePinType::Enum,
            .integer = static_cast<int32>(value),
            .entries = Span<const GraphPinEnumEntry>(entries)};
}

// 그림 하나를 내는 노드의 출력이다.
constexpr TextureNodePin ImageOutput[] = {ImagePin("Output", "Output")};

constexpr TextureNodePin TextureInputs[] = {
    {.key = "Texture", .displayName = "Texture", .type = TexturePinType::Texture}};
constexpr TextureNodePin FloatInputs[] = {FloatPin("Value", "Value", 0.0f)};
constexpr TextureNodePin FloatOutputs[] = {FloatPin("Output", "Output", 0.0f)};
constexpr TextureNodePin ColorInputs[] = {ColorPin("Value", "Value", OpaqueWhite)};
constexpr TextureNodePin ColorOutputs[] = {ColorPin("Output", "Output", OpaqueWhite)};

constexpr TextureNodePin VectorInputs[] = {FloatPin("X", "X", 0.0f), FloatPin("Y", "Y", 0.0f),
                                           FloatPin("Z", "Z", 0.0f), FloatPin("W", "W", 1.0f)};
constexpr TextureNodePin NoiseInputs[] = {EnumPin("Kind", "Type", 0, NoiseEntries),
                                          IntegerPin("Scale", "Scale", 8, 1.0f, MaxCells),
                                          IntegerPin("Octaves", "Octaves", 4, 1.0f, 10.0f),
                                          IntegerPin("Lacunarity", "Lacunarity", 2, 1.0f, 8.0f),
                                          FloatPin("Persistence", "Persistence", 0.5f, 0.0f, 1.0f),
                                          IntegerPin("Seed", "Seed", 0, 0.0f, MaxSeed)};
constexpr TextureNodePin ShapeInputs[] = {EnumPin("Kind", "Type", 0, ShapeEntries),
                                          VectorPin("Center", "Center", 0.5f, 0.5f),
                                          VectorPin("Size", "Size", 0.75f, 0.75f, 0.0f, 2.0f),
                                          FloatPin("Rotation", "Rotation", 0.0f),
                                          FloatPin("Softness", "Softness", 0.01f, 0.0f, 1.0f),
                                          IntegerPin("Sides", "Sides", 6, 3.0f, 32.0f),
                                          FloatPin("Thickness", "Thickness", 0.1f, 0.0f, 1.0f)};
constexpr TextureNodePin GradientInputs[] = {EnumPin("Kind", "Type", 0, GradientEntries),
                                             VectorPin("Center", "Center", 0.5f, 0.5f),
                                             IntegerPin("Repeat", "Repeat", 1, 1.0f, MaxCells)};
constexpr TextureNodePin CheckerInputs[] = {IntegerPin("Columns", "Columns", 8, 1.0f, MaxCells),
                                            IntegerPin("Rows", "Rows", 8, 1.0f, MaxCells),
                                            ColorPin("ColorA", "Color A", OpaqueBlack),
                                            ColorPin("ColorB", "Color B", OpaqueWhite)};
constexpr TextureNodePin BricksInputs[] = {
    IntegerPin("Columns", "Columns", 4, 1.0f, MaxCells),
    IntegerPin("Rows", "Rows", 8, 1.0f, MaxCells),
    FloatPin("RowOffset", "Row Offset", 0.5f, 0.0f, 1.0f),
    FloatPin("Mortar", "Mortar Width", 0.01f, 0.0f, MaxHalfWidth),
    FloatPin("Bevel", "Bevel Width", 0.01f, 0.0f, MaxHalfWidth),
    IntegerPin("Seed", "Seed", 0, 0.0f, MaxSeed)};
constexpr TextureNodePin BricksOutputs[] = {ImagePin("Mask", "Mask"), ImagePin("Random", "Random")};

constexpr TextureNodePin TileSamplerInputs[] = {
    ImagePin("Pattern", "Pattern", OpaqueWhite),
    IntegerPin("Columns", "Columns", 8, 1.0f, MaxCells),
    IntegerPin("Rows", "Rows", 8, 1.0f, MaxCells),
    FloatPin("Scale", "Scale", 0.8f, 0.0f, 2.0f),
    FloatPin("ScaleRandom", "Scale Random", 0.0f, 0.0f, 1.0f),
    FloatPin("Rotation", "Rotation", 0.0f, -FullTurn, FullTurn),
    FloatPin("RotationRandom", "Rotation Random", 0.0f, 0.0f, 1.0f),
    FloatPin("OffsetRandom", "Offset Random", 0.0f, 0.0f, 1.0f),
    FloatPin("ValueRandom", "Value Random", 0.0f, 0.0f, 1.0f),
    FloatPin("RowOffset", "Row Offset", 0.0f, 0.0f, 1.0f),
    IntegerPin("Seed", "Seed", 0, 0.0f, MaxSeed)};
constexpr TextureNodePin TileSamplerOutputs[] = {ImagePin("Output", "Output"),
                                                 ImagePin("Random", "Random")};
constexpr TextureNodePin CellsInputs[] = {IntegerPin("Scale", "Scale", 8, 1.0f, MaxCells),
                                          FloatPin("Jitter", "Jitter", 1.0f, 0.0f, 1.0f),
                                          IntegerPin("Seed", "Seed", 0, 0.0f, MaxSeed)};
constexpr TextureNodePin CellsOutputs[] = {ImagePin("Distance", "Distance"),
                                           ImagePin("Edge", "Edge"), ImagePin("Random", "Random")};

constexpr TextureNodePin SumInputs[] = {ImagePin("A", "A"), ImagePin("B", "B")};
constexpr TextureNodePin ProductInputs[] = {ImagePin("A", "A", OpaqueWhite),
                                            ImagePin("B", "B", OpaqueWhite)};
constexpr TextureNodePin PowerInputs[] = {ImagePin("Base", "Base"),
                                          ImagePin("Exponent", "Exponent", OpaqueWhite)};
constexpr TextureNodePin LerpInputs[] = {ImagePin("A", "A"), ImagePin("B", "B", OpaqueWhite),
                                         ImagePin("Alpha", "Alpha")};

constexpr TextureNodePin MultiplyAddInputs[] = {
    ImagePin("A", "A", OpaqueWhite), ImagePin("B", "B", OpaqueWhite), ImagePin("C", "C")};
constexpr TextureNodePin IfThenElseInputs[] = {
    ImagePin("A", "A"),
    ImagePin("B", "B"),
    ImagePin("Then", "Then", OpaqueWhite),
    ImagePin("Else", "Else"),
    EnumPin("Operator", "Operator", 0, CompareEntries),
    EnumPin("Compare", "Compare", 0, CompareChannelEntries)};
constexpr TextureNodePin RangeInputs[] = {ImagePin("Image", "Image"), FloatPin("Min", "Min", 0.0f),
                                          FloatPin("Max", "Max", 1.0f)};
constexpr TextureNodePin TrigonometryInputs[] = {
    ImagePin("Image", "Image"), EnumPin("Function", "Function", 0, TrigonometryEntries)};
constexpr TextureNodePin MaterialIdInputs[] = {
    ImagePin("Image", "Image"),
    IntegerPin("Count", "Color Count", 1, 1.0f, 4.0f),
    ColorPin("ColorA", "Color A", {1.0f, 0.0f, 0.0f, 1.0f}),
    ColorPin("ColorB", "Color B", {0.0f, 1.0f, 0.0f, 1.0f}),
    ColorPin("ColorC", "Color C", {0.0f, 0.0f, 1.0f, 1.0f}),
    ColorPin("ColorD", "Color D", {1.0f, 1.0f, 0.0f, 1.0f}),
    FloatPin("Tolerance", "Tolerance", 0.05f, 0.0f, 2.0f)};

constexpr TextureNodePin BrightnessContrastInputs[] = {
    ImagePin("Image", "Image"), FloatPin("Brightness", "Brightness", 0.0f, -1.0f, 1.0f),
    FloatPin("Contrast", "Contrast", 1.0f, 0.0f, 10.0f)};
constexpr TextureNodePin HueSaturationInputs[] = {
    ImagePin("Image", "Image"), FloatPin("Hue", "Hue Shift", 0.0f, -HalfTurn, HalfTurn),
    FloatPin("Saturation", "Saturation", 1.0f, 0.0f, 10.0f),
    FloatPin("Value", "Value", 1.0f, 0.0f, 10.0f)};
constexpr TextureNodePin LevelsInputs[] = {ImagePin("Image", "Image"),
                                           FloatPin("InBlack", "Input Black", 0.0f),
                                           FloatPin("InWhite", "Input White", 1.0f),
                                           FloatPin("Gamma", "Gamma", 1.0f, 0.01f, 10.0f),
                                           FloatPin("OutBlack", "Output Black", 0.0f),
                                           FloatPin("OutWhite", "Output White", 1.0f)};
constexpr TextureNodePin ImageInputs[] = {ImagePin("Image", "Image")};
constexpr TextureNodePin ThresholdInputs[] = {ImagePin("Image", "Image"),
                                              FloatPin("Threshold", "Threshold", 0.5f),
                                              FloatPin("Softness", "Softness", 0.0f, 0.0f, 1.0f)};

constexpr TextureNodePin HistogramScanInputs[] = {
    ImagePin("Image", "Image"), FloatPin("Position", "Position", 0.5f, 0.0f, 1.0f),
    FloatPin("Contrast", "Contrast", 0.5f, 0.0f, 1.0f)};
constexpr TextureNodePin GradientMapInputs[] = {
    ImagePin("Image", "Image"),
    ColorPin("ColorA", "Color A", OpaqueBlack),
    ColorPin("ColorB", "Color B", {0.333f, 0.333f, 0.333f, 1.0f}),
    ColorPin("ColorC", "Color C", {0.667f, 0.667f, 0.667f, 1.0f}),
    ColorPin("ColorD", "Color D", OpaqueWhite),
    FloatPin("PositionB", "Position B", 0.333f, 0.0f, 1.0f),
    FloatPin("PositionC", "Position C", 0.667f, 0.0f, 1.0f)};
constexpr TextureNodePin PosterizeInputs[] = {ImagePin("Image", "Image"),
                                              IntegerPin("Levels", "Levels", 4, 2.0f, 256.0f)};

constexpr TextureNodePin BlendInputs[] = {
    ImagePin("Background", "Background"), ImagePin("Foreground", "Foreground"),
    ImagePin("Mask", "Mask", OpaqueWhite), EnumPin("Mode", "Mode", 0, BlendEntries),
    FloatPin("Opacity", "Opacity", 1.0f, 0.0f, 1.0f)};

constexpr TextureNodePin NormalBlendInputs[] = {
    ImagePin("Base", "Base", FlatNormal), ImagePin("Detail", "Detail", FlatNormal),
    FloatPin("Strength", "Detail Strength", 1.0f, 0.0f, 10.0f)};

constexpr TextureNodePin OcclusionInputs[] = {ImagePin("Height", "Height"),
                                              FloatPin("Radius", "Radius", 0.05f, 0.0f, 0.25f),
                                              FloatPin("Depth", "Height Depth", 0.05f, 0.0f, 1.0f),
                                              FloatPin("Strength", "Strength", 1.0f, 0.0f, 10.0f)};
constexpr TextureNodePin CurvatureInputs[] = {
    ImagePin("Height", "Height"), FloatPin("Width", "Width", 0.004f, 0.0f, 0.1f),
    FloatPin("Strength", "Strength", 4.0f, 0.0f, MaxAmount)};
constexpr TextureNodePin DistanceInputs[] = {
    ImagePin("Mask", "Mask"), FloatPin("Threshold", "Threshold", 0.5f, 0.0f, 1.0f),
    FloatPin("Distance", "Distance", 0.05f, 0.0f, MaxHalfWidth)};
constexpr TextureNodePin SlopeBlurInputs[] = {
    ImagePin("Image", "Image"), ImagePin("Slope", "Slope"),
    FloatPin("Intensity", "Intensity", 0.02f, -MaxHalfWidth, MaxHalfWidth),
    IntegerPin("Samples", "Samples", 8, 1.0f, 32.0f)};
constexpr TextureNodePin DirectionalWarpInputs[] = {
    ImagePin("Image", "Image"), ImagePin("Amount", "Amount", OpaqueWhite),
    FloatPin("Angle", "Angle", 0.0f, -FullTurn, FullTurn),
    FloatPin("Intensity", "Intensity", 0.1f, -2.0f, 2.0f)};
constexpr TextureNodePin SwirlInputs[] = {
    ImagePin("Image", "Image"), VectorPin("Center", "Center", 0.5f, 0.5f),
    FloatPin("Angle", "Angle", 180.0f), FloatPin("Radius", "Radius", 0.5f, 0.0f, 2.0f)};
constexpr TextureNodePin MirrorInputs[] = {ImagePin("Image", "Image"),
                                           EnumPin("Axis", "Axis", 0, MirrorEntries)};
constexpr TextureNodePin SeamlessInputs[] = {
    ImagePin("Image", "Image"), FloatPin("Width", "Blend Width", 0.15f, 0.0f, MaxHalfWidth)};
constexpr TextureNodePin BlurInputs[] = {
    ImagePin("Image", "Image"), FloatPin("Radius", "Radius", 0.01f, 0.0f, 0.25f),
    EnumPin("Kind", "Type", 0, BlurEntries), FloatPin("Angle", "Angle", 0.0f, -FullTurn, FullTurn),
    VectorPin("Center", "Center", 0.5f, 0.5f)};
constexpr TextureNodePin WarpInputs[] = {ImagePin("Image", "Image"),
                                         ImagePin("Offset", "Offset", {0.5f, 0.5f, 0.0f, 1.0f}),
                                         FloatPin("Intensity", "Intensity", 0.1f, -2.0f, 2.0f)};
constexpr TextureNodePin NormalInputs[] = {ImagePin("Height", "Height"),
                                           FloatPin("Strength", "Strength", 1.0f, 0.0f, MaxAmount),
                                           EnumPin("Format", "Format", 0, NormalFormatEntries)};
constexpr TextureNodePin EdgeInputs[] = {ImagePin("Image", "Image"),
                                         FloatPin("Width", "Width", 0.004f, 0.0f, 0.1f),
                                         FloatPin("Strength", "Strength", 1.0f, 0.0f, MaxAmount)};
constexpr TextureNodePin TransformInputs[] = {
    ImagePin("Image", "Image"), VectorPin("Offset", "Offset", 0.0f, 0.0f),
    FloatPin("Rotation", "Rotation", 0.0f, -FullTurn, FullTurn),
    VectorPin("Tiling", "Tiling", 1.0f, 1.0f, -64.0f, 64.0f)};

constexpr TextureNodePin SplitOutputs[] = {ImagePin("R", "R"), ImagePin("G", "G"),
                                           ImagePin("B", "B"), ImagePin("A", "A")};
constexpr TextureNodePin CombineInputs[] = {ImagePin("R", "R"), ImagePin("G", "G"),
                                            ImagePin("B", "B"), ImagePin("A", "A", OpaqueWhite)};

constexpr TextureNodePin TextPin(StringView key, StringView name, StringView value) noexcept {
    return {.key = key, .displayName = name, .type = TexturePinType::Text, .text = value};
}

constexpr TextureNodePin SettingsPin(StringView key, StringView name) noexcept {
    return {.key = key, .displayName = name, .type = TexturePinType::Settings};
}

// 핀 이름이 될 입력이다. 기본값은 이 그래프만 열었을 때와 부르는 쪽이 비워 둔 때의 값이다.
constexpr TextureNodePin InputImageInputs[] = {ImagePin("Default", "Default"),
                                               TextPin("Name", "Name", "Image")};
constexpr TextureNodePin InputFloatInputs[] = {FloatPin("Default", "Default", 0.0f),
                                               TextPin("Name", "Name", "Value")};
constexpr TextureNodePin InputColorInputs[] = {ColorPin("Default", "Default", OpaqueWhite),
                                               TextPin("Name", "Name", "Color")};
static_assert(InputImageInputs[TextureInputNamePin].type == TexturePinType::Text &&
              InputFloatInputs[TextureInputNamePin].type == TexturePinType::Text &&
              InputColorInputs[TextureInputNamePin].type == TexturePinType::Text);

constexpr TextureNodePin GraphInputs[] = {
    {.key = "Graph", .displayName = "Graph", .type = TexturePinType::Graph}};

constexpr GraphPinEnumEntry MaterialAttributeEntries[] = {
    Entry(TextureMaterialAttribute::BaseColor, "Base Color"),
    Entry(TextureMaterialAttribute::Metallic, "Metallic"),
    Entry(TextureMaterialAttribute::Specular, "Specular"),
    Entry(TextureMaterialAttribute::Roughness, "Roughness"),
    Entry(TextureMaterialAttribute::Normal, "Normal"),
    Entry(TextureMaterialAttribute::AmbientOcclusion, "Ambient Occlusion"),
    Entry(TextureMaterialAttribute::EmissiveColor, "Emissive Color"),
    Entry(TextureMaterialAttribute::Opacity, "Opacity"),
    Entry(TextureMaterialAttribute::OpacityMask, "Opacity Mask"),
    Entry(TextureMaterialAttribute::Anisotropy, "Anisotropy"),
    Entry(TextureMaterialAttribute::Tangent, "Tangent"),
    Entry(TextureMaterialAttribute::SubsurfaceColor, "Subsurface Color")};
static_assert(sizeof(MaterialAttributeEntries) / sizeof(MaterialAttributeEntries[0]) ==
                  TextureMaterialAttributeCount,
              "every material attribute needs an entry");
constexpr TextureNodePin MaterialInputs[] = {
    {.key = "Material", .displayName = "Material", .type = TexturePinType::Material},
    EnumPin("Attribute", "Attribute", 0, MaterialAttributeEntries)};
constexpr TextureNodePin MaterialFunctionInputs[] = {
    {.key = "Function", .displayName = "Function", .type = TexturePinType::MaterialFunction},
    IntegerPin("Index", "Output Index", 0, 0.0f,
               static_cast<float>(MaxTextureMaterialFunctionOutput))};
static_assert(MaterialInputs[TextureMaterialSelectPin].key == StringView("Attribute") &&
              MaterialFunctionInputs[TextureMaterialSelectPin].key == StringView("Index"));

constexpr TextureNodePin OutputSettingsInputs[] = {
    EnumPin("Kind", "Type", 0, OutputKindEntries),
    EnumPin("Width", "Width", DefaultTextureOutputSize, SizeEntries),
    EnumPin("Height", "Height", DefaultTextureOutputSize, SizeEntries)};
constexpr TextureNodePin OutputSettingsOutputs[] = {SettingsPin("Settings", "Settings")};
static_assert(OutputSettingsInputs[TextureSettingsKindPin].key == StringView("Kind") &&
              OutputSettingsInputs[TextureSettingsWidthPin].key == StringView("Width") &&
              OutputSettingsInputs[TextureSettingsHeightPin].key == StringView("Height"));

constexpr TextureNodePin OutputInputs[] = {
    ImagePin("Image", "Image"),
    TextPin("Name", "Name", "Output"),
    EnumPin("Kind", "Type", 0, OutputKindEntries),
    EnumPin("Width", "Width", DefaultTextureOutputSize, SizeEntries),
    EnumPin("Height", "Height", DefaultTextureOutputSize, SizeEntries),
    SettingsPin("Settings", "Settings")};
static_assert(OutputInputs[TextureOutputImagePin].type == TexturePinType::Image &&
              OutputInputs[TextureOutputNamePin].type == TexturePinType::Text &&
              OutputInputs[TextureOutputKindPin].key == StringView("Kind") &&
              OutputInputs[TextureOutputWidthPin].key == StringView("Width") &&
              OutputInputs[TextureOutputHeightPin].key == StringView("Height") &&
              OutputInputs[TextureOutputSettingsPin].type == TexturePinType::Settings);

constexpr StringView InputCategory = "Input";
constexpr StringView GeneratorCategory = "Generators";
constexpr StringView MathCategory = "Math";
constexpr StringView AdjustCategory = "Adjustments";
constexpr StringView FilterCategory = "Filters";
constexpr StringView ChannelCategory = "Channels";
constexpr StringView OutputCategory = "Output";

constexpr TextureNodeType NodeTypes[] = {
    {"Texture.Texture", TextureNodeOp::Texture, "Texture", InputCategory, "sample asset image",
     "Reads a texture asset", TextureInputs, ImageOutput},
    {"Texture.Float", TextureNodeOp::Float, "Float", InputCategory, "scalar constant number",
     "A number", FloatInputs, FloatOutputs},
    {"Texture.Color", TextureNodeOp::Color, "Color", InputCategory, "constant solid",
     "A single color", ColorInputs, ColorOutputs},
    {"Texture.Vector", TextureNodeOp::Vector, "Vector", InputCategory,
     "constant xyzw float4 number", "Four numbers as the four channels of a color", VectorInputs,
     ColorOutputs},
    {"Texture.InputImage", TextureNodeOp::InputImage, "Input Image", InputCategory,
     "parameter expose argument", "An image that a graph using this graph can connect",
     InputImageInputs, ImageOutput},
    {"Texture.InputFloat", TextureNodeOp::InputFloat, "Input Float", InputCategory,
     "parameter expose argument scalar", "A number that a graph using this graph can set",
     InputFloatInputs, FloatOutputs},
    {"Texture.InputColor", TextureNodeOp::InputColor, "Input Color", InputCategory,
     "parameter expose argument", "A color that a graph using this graph can set", InputColorInputs,
     ColorOutputs},
    {TextureGraphCallNodeName,
     TextureNodeOp::Graph,
     "Texture Graph",
     InputCategory,
     "subgraph function call instance reuse",
     "Runs another texture graph. Its input nodes and outputs become the pins of this node",
     GraphInputs,
     {}},
    {"Texture.Material", TextureNodeOp::Material, "Material", InputCategory,
     "bake render shader instance attribute",
     "Bakes one attribute of a material drawn on a flat square", MaterialInputs, ImageOutput},
    {"Texture.MaterialFunction", TextureNodeOp::MaterialFunction, "Material Function",
     InputCategory, "bake render shader", "Bakes one output of a material function",
     MaterialFunctionInputs, ImageOutput},

    {"Texture.Noise", TextureNodeOp::Noise, "Noise", GeneratorCategory,
     "perlin value worley cellular fractal", "Fractal noise that tiles", NoiseInputs, ImageOutput},
    {"Texture.Shape", TextureNodeOp::Shape, "Shape", GeneratorCategory,
     "circle rectangle polygon ring", "A white shape on black", ShapeInputs, ImageOutput},
    {"Texture.Gradient", TextureNodeOp::Gradient, "Gradient", GeneratorCategory,
     "ramp linear radial angular", "A ramp from black to white", GradientInputs, ImageOutput},
    {"Texture.Checker", TextureNodeOp::Checker, "Checker", GeneratorCategory, "grid board",
     "A checker board of two colors", CheckerInputs, ImageOutput},
    {"Texture.Bricks", TextureNodeOp::Bricks, "Bricks", GeneratorCategory, "tile wall mortar",
     "A brick wall. Random gives every brick its own value", BricksInputs, BricksOutputs},
    {"Texture.TileSampler", TextureNodeOp::TileSampler, "Tile Sampler", GeneratorCategory,
     "scatter splatter repeat instance tile random",
     "Repeats Pattern on a grid with random size, rotation, position and value. Random gives every "
     "tile its own value",
     TileSamplerInputs, TileSamplerOutputs},
    {"Texture.Cells", TextureNodeOp::Cells, "Cells", GeneratorCategory,
     "voronoi worley cellular crystal crack",
     "Cells around scattered points. Edge is black on the borders, Random gives every cell its own "
     "value",
     CellsInputs, CellsOutputs},

    {"Texture.Add", TextureNodeOp::Add, "Add", MathCategory, "+ sum plus",
     "A + B. The alpha is the alpha of A", SumInputs, ImageOutput},
    {"Texture.Subtract", TextureNodeOp::Subtract, "Subtract", MathCategory, "- minus",
     "A - B. The alpha is the alpha of A", SumInputs, ImageOutput},
    {"Texture.Multiply", TextureNodeOp::Multiply, "Multiply", MathCategory, "* times",
     "A * B. The alpha is the alpha of A", ProductInputs, ImageOutput},
    {"Texture.Divide", TextureNodeOp::Divide, "Divide", MathCategory, "/",
     "A / B. Dividing by zero gives zero. The alpha is the alpha of A", ProductInputs, ImageOutput},
    {"Texture.Minimum", TextureNodeOp::Minimum, "Min", MathCategory, "minimum darken",
     "The smaller of A and B. The alpha is the alpha of A", ProductInputs, ImageOutput},
    {"Texture.Maximum", TextureNodeOp::Maximum, "Max", MathCategory, "maximum lighten",
     "The larger of A and B. The alpha is the alpha of A", SumInputs, ImageOutput},
    {"Texture.Power", TextureNodeOp::Power, "Power", MathCategory, "exponent gamma",
     "Base raised to Exponent. The alpha is the alpha of Base", PowerInputs, ImageOutput},
    {"Texture.Lerp", TextureNodeOp::Lerp, "Lerp", MathCategory, "mix interpolate linear",
     "Goes from A to B by the red channel of Alpha", LerpInputs, ImageOutput},
    {"Texture.MultiplyAdd", TextureNodeOp::MultiplyAdd, "Multiply Add", MathCategory, "mad",
     "A * B + C. The alpha is the alpha of A", MultiplyAddInputs, ImageOutput},
    {"Texture.Dot", TextureNodeOp::Dot, "Dot", MathCategory, "product scalar",
     "The dot product of the RGB of A and B as a gray image", SumInputs, ImageOutput},
    {"Texture.Cross", TextureNodeOp::Cross, "Cross", MathCategory, "product vector",
     "The cross product of the RGB of A and B. The alpha is the alpha of A", SumInputs,
     ImageOutput},
    {"Texture.IfThenElse", TextureNodeOp::IfThenElse, "If Then Else", MathCategory,
     "compare branch select greater less equal",
     "Then where A and B pass the comparison, Else everywhere else", IfThenElseInputs, ImageOutput},
    {"Texture.Absolute", TextureNodeOp::Absolute, "Abs", MathCategory, "absolute magnitude",
     "The distance from zero. The alpha is kept", ImageInputs, ImageOutput},
    {"Texture.Ceil", TextureNodeOp::Ceil, "Ceil", MathCategory, "round up",
     "The next whole number. The alpha is kept", ImageInputs, ImageOutput},
    {"Texture.Floor", TextureNodeOp::Floor, "Floor", MathCategory, "round down",
     "The previous whole number. The alpha is kept", ImageInputs, ImageOutput},
    {"Texture.Round", TextureNodeOp::Round, "Round", MathCategory, "nearest whole",
     "The nearest whole number. The alpha is kept", ImageInputs, ImageOutput},
    {"Texture.Square", TextureNodeOp::Square, "Square", MathCategory, "power two",
     "Image * Image. The alpha is kept", ImageInputs, ImageOutput},
    {"Texture.Cube", TextureNodeOp::Cube, "Cube", MathCategory, "power three",
     "Image * Image * Image. The alpha is kept", ImageInputs, ImageOutput},
    {"Texture.SquareRoot", TextureNodeOp::SquareRoot, "Square Root", MathCategory, "sqrt",
     "The square root. Negative values give zero. The alpha is kept", ImageInputs, ImageOutput},
    {"Texture.CubeRoot", TextureNodeOp::CubeRoot, "Cube Root", MathCategory, "cbrt",
     "The cube root. The alpha is kept", ImageInputs, ImageOutput},
    {"Texture.Exponential", TextureNodeOp::Exponential, "Exp", MathCategory, "power e exponent",
     "e raised to Image. The alpha is kept", ImageInputs, ImageOutput},
    {"Texture.Logarithm", TextureNodeOp::Logarithm, "Log", MathCategory, "natural ln",
     "The natural logarithm. Zero and negative values give zero. The alpha is kept", ImageInputs,
     ImageOutput},
    {"Texture.Logarithm2", TextureNodeOp::Logarithm2, "Log 2", MathCategory, "logarithm",
     "The logarithm of base 2. Zero and negative values give zero. The alpha is kept", ImageInputs,
     ImageOutput},
    {"Texture.Logarithm10", TextureNodeOp::Logarithm10, "Log 10", MathCategory, "logarithm",
     "The logarithm of base 10. Zero and negative values give zero. The alpha is kept", ImageInputs,
     ImageOutput},
    {"Texture.Clamp", TextureNodeOp::Clamp, "Clamp", MathCategory, "limit saturate",
     "Keeps every channel between Min and Max. The alpha is kept", RangeInputs, ImageOutput},
    {"Texture.SmoothStep", TextureNodeOp::SmoothStep, "Smooth Step", MathCategory, "hermite ease",
     "A smooth ramp from 0 at Min to 1 at Max. The alpha is kept", RangeInputs, ImageOutput},
    {"Texture.Trigonometry", TextureNodeOp::Trigonometry, "Trigonometry", MathCategory,
     "sin cos tan asin acos atan sine wave",
     "Applies Function to every channel. Angles are radians. The alpha is kept", TrigonometryInputs,
     ImageOutput},

    {"Texture.BrightnessContrast", TextureNodeOp::BrightnessContrast, "Brightness / Contrast",
     AdjustCategory, "", "Contrast scales around 0.5, then Brightness is added",
     BrightnessContrastInputs, ImageOutput},
    {"Texture.HueSaturation", TextureNodeOp::HueSaturation, "Hue / Saturation / Value",
     AdjustCategory, "hsv color", "Turns the hue and scales the saturation and the value",
     HueSaturationInputs, ImageOutput},
    {"Texture.Levels", TextureNodeOp::Levels, "Levels", AdjustCategory, "range remap gamma",
     "Maps the input range to the output range", LevelsInputs, ImageOutput},
    {"Texture.Invert", TextureNodeOp::Invert, "Invert", AdjustCategory, "one minus negative",
     "1 - Image. The alpha is kept", ImageInputs, ImageOutput},
    {"Texture.Grayscale", TextureNodeOp::Grayscale, "Grayscale", AdjustCategory,
     "luminance desaturate", "The luminance of the image", ImageInputs, ImageOutput},
    {"Texture.Threshold", TextureNodeOp::Threshold, "Threshold", AdjustCategory, "step binary",
     "White where the luminance is at least Threshold", ThresholdInputs, ImageOutput},
    {"Texture.HistogramScan", TextureNodeOp::HistogramScan, "Histogram Scan", AdjustCategory,
     "grow shrink mask contrast", "Grows or shrinks a grayscale mask by Position",
     HistogramScanInputs, ImageOutput},
    {"Texture.AutoLevels", TextureNodeOp::AutoLevels, "Auto Levels", AdjustCategory,
     "normalize stretch range", "Stretches the luminance so that it uses the whole range",
     ImageInputs, ImageOutput},
    {"Texture.GradientMap", TextureNodeOp::GradientMap, "Gradient Map", AdjustCategory,
     "color ramp palette colorize", "Colors the luminance with a gradient of four colors",
     GradientMapInputs, ImageOutput},
    {"Texture.Posterize", TextureNodeOp::Posterize, "Posterize", AdjustCategory,
     "quantize steps levels", "Reduces every channel to a number of levels", PosterizeInputs,
     ImageOutput},
    {"Texture.RgbToHsv", TextureNodeOp::RgbToHsv, "RGB to HSV", AdjustCategory,
     "convert hue saturation value",
     "Hue, saturation and value as red, green and blue. A full turn of the hue is 1", ImageInputs,
     ImageOutput},
    {"Texture.HsvToRgb", TextureNodeOp::HsvToRgb, "HSV to RGB", AdjustCategory,
     "convert hue saturation value",
     "Reads red, green and blue as hue, saturation and value. A full turn of the hue is 1",
     ImageInputs, ImageOutput},
    {"Texture.MaterialId", TextureNodeOp::MaterialId, "Material ID Mask", AdjustCategory,
     "color select mask pick id", "White where the image has one of the chosen colors",
     MaterialIdInputs, ImageOutput},

    {"Texture.Blend", TextureNodeOp::Blend, "Blend", FilterCategory,
     "layer composite overlay screen multiply", "Lays Foreground over Background", BlendInputs,
     ImageOutput},
    {"Texture.NormalBlend", TextureNodeOp::NormalBlend, "Normal Blend", FilterCategory,
     "combine detail normal", "Adds the slopes of Detail to the normal map Base", NormalBlendInputs,
     ImageOutput},
    {"Texture.Blur", TextureNodeOp::Blur, "Blur", FilterCategory,
     "gaussian smooth motion directional radial zoom",
     "Blurs the image evenly, along Angle or away from Center. Radius is a fraction of the image "
     "width",
     BlurInputs, ImageOutput},
    {"Texture.Warp", TextureNodeOp::Warp, "Warp", FilterCategory, "distort displace",
     "Moves the image by the red (X) and green (Y) channels of Offset. 0.5 does not move",
     WarpInputs, ImageOutput},
    {"Texture.NormalFromHeight", TextureNodeOp::NormalFromHeight, "Normal From Height",
     FilterCategory, "bump", "Makes a normal map from the red channel of Height", NormalInputs,
     ImageOutput},
    {"Texture.AmbientOcclusion", TextureNodeOp::AmbientOcclusion, "Ambient Occlusion",
     FilterCategory, "ao cavity shadow height",
     "Darkens the places that the surrounding Height hides from the sky", OcclusionInputs,
     ImageOutput},
    {"Texture.Curvature", TextureNodeOp::Curvature, "Curvature", FilterCategory,
     "convex concave wear edge", "Bumps are brighter and dents are darker than 0.5",
     CurvatureInputs, ImageOutput},
    {"Texture.Distance", TextureNodeOp::Distance, "Distance", FilterCategory,
     "bevel grow outline glow sdf", "Fades from white to black around the white part of Mask",
     DistanceInputs, ImageOutput},
    {"Texture.EdgeDetect", TextureNodeOp::EdgeDetect, "Edge Detect", FilterCategory,
     "sobel outline", "White where the luminance changes", EdgeInputs, ImageOutput},
    {"Texture.SlopeBlur", TextureNodeOp::SlopeBlur, "Slope Blur", FilterCategory,
     "erosion chip damage flow", "Smears the image down the slopes of Slope", SlopeBlurInputs,
     ImageOutput},
    {"Texture.DirectionalWarp", TextureNodeOp::DirectionalWarp, "Directional Warp", FilterCategory,
     "distort displace angle", "Moves the image along Angle by the red channel of Amount",
     DirectionalWarpInputs, ImageOutput},
    {"Texture.Swirl", TextureNodeOp::Swirl, "Swirl", FilterCategory, "twist spiral rotate",
     "Twists the image around Center", SwirlInputs, ImageOutput},
    {"Texture.Transform", TextureNodeOp::Transform, "Transform", FilterCategory,
     "offset rotate scale tile", "Moves, turns and repeats the image around its center",
     TransformInputs, ImageOutput},
    {"Texture.Mirror", TextureNodeOp::Mirror, "Mirror", FilterCategory,
     "flip symmetry kaleidoscope", "Copies one half of the image to the other half", MirrorInputs,
     ImageOutput},
    {"Texture.MakeSeamless", TextureNodeOp::MakeSeamless, "Make Seamless", FilterCategory,
     "tile photo border seam", "Hides the borders so that the image tiles", SeamlessInputs,
     ImageOutput},

    {"Texture.SplitChannels", TextureNodeOp::SplitChannels, "Split Channels", ChannelCategory,
     "break rgba", "Gives every channel as a gray image", ImageInputs, SplitOutputs},
    {"Texture.CombineChannels", TextureNodeOp::CombineChannels, "Combine Channels", ChannelCategory,
     "make rgba pack orm", "Packs the red channels of four images into one", CombineInputs,
     ImageOutput},

    {"Texture.OutputSettings", TextureNodeOp::OutputSettings, "Output Settings", OutputCategory,
     "size resolution type format shared", "One type and size for every Output it is connected to",
     OutputSettingsInputs, OutputSettingsOutputs},
    {"Texture.Output",
     TextureNodeOp::Output,
     "Output",
     OutputCategory,
     "export result",
     "An image that Export Textures writes to a texture asset",
     OutputInputs,
     {}}};

// 핀 수가 계산의 고정 배열을 넘지 않는지 본다.
constexpr bool FitsPinLimits() noexcept {
    for (const TextureNodeType& type : NodeTypes) {
        if (type.inputs.Size() > MaxTextureNodeInputs ||
            type.outputs.Size() > MaxTextureNodeOutputs) {
            return false;
        }
    }

    return true;
}

static_assert(FitsPinLimits(), "a texture node has too many pins");

} // namespace

Span<const TextureNodeType> TextureNodeTypes() noexcept {
    return Span<const TextureNodeType>(NodeTypes);
}

} // namespace rocks::texturegraph
