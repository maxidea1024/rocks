#pragma once

#include <Base/Types.h>

// 텍스처 그래프 셰이더의 계산 번호다(Docs/Design/TextureGraph.ko.md 6.4절). 위 byte가 묶음이고 아래
// byte가 묶음 안의 번호다. 원문(Engine/Shaders/Private/TextureGraph)의 #define과 같은 순서로 둔다.
// 저장하지 않으므로 두 곳을 함께 바꿔도 된다.
namespace rocks::texturegraph {

// 묶음이다. 값은 셰이더 퍼뮤테이션 TEXTURE_GRAPH_FAMILY다.
enum class TextureShaderFamily : uint8 {
    Color = 0,
    Generate = 1,
    Pattern = 2,
    Filter = 3,
    Step = 4,
    // 셰이더가 아니라 CPU가 읽은 그림을 올리는 일이다.
    Upload = 5
};

// 셰이더가 있는 묶음의 수다(Upload 앞).
inline constexpr uint32 TextureShaderFamilyCount = 5;

enum class TextureShaderKernel : uint16 {
    Add = 0x0000,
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
    Clamp,
    SmoothStep,
    Trigonometry,
    // 채널 * 배율 + 더할 값이다(밝기와 대비, 반전).
    ScaleOffset,
    HueSaturation,
    Levels,
    Grayscale,
    Threshold,
    HistogramScan,
    // 둘째 입력의 밝기 범위를 [0, 1]로 늘린다.
    StretchRange,
    GradientMap,
    Posterize,
    RgbToHsv,
    HsvToRgb,
    MaterialId,
    Blend,
    NormalBlend,
    SplitChannel,
    CombineChannels,

    Noise = 0x0100,
    Shape,
    Gradient,
    Checker,
    Bricks,

    Tiles = 0x0200,
    Cells,

    Warp = 0x0300,
    DirectionalWarp,
    Swirl,
    Transform,
    Mirror,
    MakeSeamless,
    SlopeBlur,
    LineBlur,
    EdgeDetect,
    Normal,
    Occlusion,
    Curvature,

    // 상자 흐림의 두 걸음이다.
    BoxBlocks = 0x0400,
    BoxSum,
    // 가장 가까운 흰 화소를 찾는 세 걸음이다.
    Seed,
    Flood,
    Distance,
    // 화소 8 x 8개의 밝기 범위를 하나로 모은다.
    Range,

    Upload = 0x0500
};

constexpr TextureShaderFamily TextureShaderFamilyOf(TextureShaderKernel kernel) noexcept {
    constexpr uint32 FamilyShift = 8;
    return static_cast<TextureShaderFamily>(static_cast<uint32>(kernel) >> FamilyShift);
}

// 묶음 안의 번호다.
constexpr uint32 TextureShaderIndexOf(TextureShaderKernel kernel) noexcept {
    constexpr uint32 IndexMask = 0xFF;
    return static_cast<uint32>(kernel) & IndexMask;
}

// Range 한 걸음이 모으는 한 변의 화소 수다.
inline constexpr uint32 TextureRangeBlock = 8;

} // namespace rocks::texturegraph
