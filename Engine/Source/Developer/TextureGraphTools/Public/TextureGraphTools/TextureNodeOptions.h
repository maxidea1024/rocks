#pragma once

#include <Base/Types.h>

// 텍스처 그래프 노드의 선택 값이다(Docs/Design/TextureGraph.ko.md 5장). 값은 문서에 저장되므로
// 바꾸지 않는다.
namespace rocks::texturegraph {

enum class TextureNoiseKind : uint8 {
    Perlin = 0,
    Value = 1,
    // 칸마다 하나씩 흩은 점까지의 거리다.
    Worley = 2
};

enum class TextureShapeKind : uint8 {
    Circle = 0,
    Rectangle = 1,
    // 변의 수는 Sides다.
    Polygon = 2,
    Ring = 3,
    // 가로로 놓인 끝이 둥근 선이다. 굵기는 Thickness다.
    Segment = 4,
    Triangle = 5,
    Pentagon = 6,
    Hexagon = 7
};

enum class TextureGradientKind : uint8 {
    Horizontal = 0,
    Vertical = 1,
    Radial = 2,
    Angular = 3
};

enum class TextureBlendMode : uint8 {
    Normal = 0,
    Add = 1,
    Subtract = 2,
    Multiply = 3,
    Screen = 4,
    Overlay = 5,
    SoftLight = 6,
    Darken = 7,
    Lighten = 8,
    Difference = 9,
    Divide = 10,
    // 배경이 전경보다 어두우면 검정, 아니면 흰색이다.
    Step = 11
};

enum class TextureBlurKind : uint8 {
    Gaussian = 0,
    // Angle 방향으로 번진다.
    Directional = 1,
    // Center에서 멀수록 바깥쪽으로 크게 번진다.
    Radial = 2
};

enum class TextureTrigonometryKind : uint8 {
    Sine = 0,
    Cosine = 1,
    Tangent = 2,
    ArcSine = 3,
    ArcCosine = 4,
    ArcTangent = 5
};

enum class TextureCompareKind : uint8 {
    Greater = 0,
    GreaterOrEqual = 1,
    Less = 2,
    LessOrEqual = 3,
    Equal = 4,
    NotEqual = 5
};

// If Then Else가 무엇을 비교하는지다.
enum class TextureCompareChannels : uint8 {
    // 빨강, 초록, 파랑을 따로 비교해 채널마다 고른다.
    PerChannel = 0,
    // 밝기를 비교해 색을 통째로 고른다.
    Luminance = 1
};

// 노멀 맵 초록 채널의 방향이다.
enum class TextureNormalFormat : uint8 {
    // 초록이 그림 아래쪽이다(엔진 기본 — UE와 같다).
    DirectX = 0,
    // 초록이 그림 위쪽이다.
    OpenGl = 1
};

enum class TextureMirrorAxis : uint8 {
    // 왼쪽 반을 오른쪽에 뒤집는다.
    Horizontal = 0,
    // 위쪽 반을 아래쪽에 뒤집는다.
    Vertical = 1,
    Both = 2
};

// 출력 텍스처의 쓰임이다. 원본 형식과 압축과 sRGB를 정한다(6.2절).
enum class TextureOutputKind : uint8 {
    Color = 0,
    // 채널마다 뜻이 다른 선형 값이다(ORM 등).
    Mask = 1,
    NormalMap = 2,
    // 빨강 채널 하나다.
    Grayscale = 3,
    Hdr = 4
};

// Material 노드가 굽는 속성이다. 이름은 머티리얼의 결과 노드의 핀과 같다.
enum class TextureMaterialAttribute : uint8 {
    BaseColor = 0,
    Metallic = 1,
    Specular = 2,
    Roughness = 3,
    Normal = 4,
    AmbientOcclusion = 5,
    EmissiveColor = 6,
    Opacity = 7,
    OpacityMask = 8,
    Anisotropy = 9,
    Tangent = 10,
    SubsurfaceColor = 11
};

inline constexpr uint32 TextureMaterialAttributeCount = 12;
// MaterialFunction 노드가 고를 수 있는 가장 큰 출력 번호다.
inline constexpr int32 MaxTextureMaterialFunctionOutput = 63;

// 출력 한 변의 화소 수 범위다.
inline constexpr uint32 MinTextureOutputSize = 64;
inline constexpr uint32 DefaultTextureOutputSize = 1024;
inline constexpr uint32 MaxTextureOutputSize = 4096;

} // namespace rocks::texturegraph
