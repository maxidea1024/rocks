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
    Polygon = 2,
    Ring = 3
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
    Difference = 9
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

// 출력 한 변의 화소 수 범위다.
inline constexpr uint32 MinTextureOutputSize = 64;
inline constexpr uint32 DefaultTextureOutputSize = 1024;
inline constexpr uint32 MaxTextureOutputSize = 4096;

} // namespace rocks::texturegraph
