#pragma once

#include <Base/Types.h>
#include <Core/Math/Color.h>
#include <Core/Math/Vector4.h>
#include <Core/Text/StringView.h>
#include <Graphics/DeviceTypes.h>
#include <GraphicsTypes/Sampler.h>
#include <GraphicsTypes/VertexFormat.h>
#include <ShaderCore/ShaderType.h>

// UserInterface 영역 머티리얼을 그리는 셰이더의 이름과 상수다(Docs/Design/RenderTargetTexture
// 7.3절). 이 영역의 머티리얼을 그리는 자리가 둘이라 여기 둔다: UI(UiRender)와, 머티리얼을 render
// target에 그리는 렌더러(Renderer)다. 셰이더 타입의 desc와 거르기는 UiRender가 등록한다
// (UiShaderTypes.h). 원문은 /Engine/Private/Ui/UiMaterial.rsf다.
//
// 사용 예(render target에 그리는 셰이더를 찾는다):
//   auto pixel = project.FindMaterialEntry(
//       bundle, UiMaterialPixelType.hash, shader::NoVertexInputType,
//       UiMaterialPixelPermutation(UiMaterialShape::Default, false));
namespace rocks::render {

// UI 머티리얼 pass다(Docs/Design/UiToolkit 41.4절 b1, UE FSlateMaterialShaderVS·PS). 머티리얼
// 셰이더 타입(정점 입력 축 없음)이라 머티리얼 쿠킹이 UserInterface 영역 머티리얼과 엔진 기본
// 머티리얼마다 컴파일하고, Project 셰이더 집합에서 FindMaterialEntry(묶음, 타입,
// NoVertexInputType, 순열)로 찾는다.
ROCKS_SHADER_TYPE_NAME(UiMaterialVertexType, "UiMaterialVertex");
ROCKS_SHADER_TYPE_NAME(UiMaterialPixelType, "UiMaterialPixel");

// UiMaterialPixel 순열 UI_MATERIAL_SHAPE다(UE ST_Default·ST_RoundedBox 머티리얼 순열).
enum class UiMaterialShape : uint32 {
    // 사각형(Image·Box·Border).
    Default = 0,
    // 둥근 상자 덮임률 × 머티리얼 색, 외곽선은 상수 색.
    RoundedBox = 1
};

inline constexpr uint32 UiMaterialShapeCount = 2;

// UiMaterialPixel 순열 수다(모양 × 대상 공간).
inline constexpr uint32 UiMaterialPixelPermutationCount = UiMaterialShapeCount * 2;

// UiMaterialPixel 순열 id다(UI_MATERIAL_SHAPE, UI_OUTPUT_GAMMA). outputGamma는 대상이 감마 공간이라
// 셰이더가 끝에서 rgb를 sRGB로 부호화하는 것이다.
inline constexpr uint32 UiMaterialPixelPermutation(UiMaterialShape shape,
                                                   bool outputGamma) noexcept {
    return static_cast<uint32>(shape) + (outputGamma ? UiMaterialShapeCount : 0u);
}

// UiMaterial.rsf UiMaterialConstants다(루트 상수 96 byte — float4 여섯, UiToolkit 41.11절 b3b
// 9항).
struct UiMaterialConstants {
    // 픽셀 → clip 변환(xy 배율, zw 이동)이다.
    Vec4 screen;
    // 대상 크기와 그 역수(폭, 높이, 1/폭, 1/높이)다.
    Vec4 target;
    // (time, realTime, deltaTime, 0)이다.
    Vec4 time;
    // x는 색의 상한이다(0 = 자르지 않음). 나머지는 RoundedBox 모양의 외곽선 두께와 상자 로컬 크기
    // x, y다.
    Vec4 params;
    // RoundedBox 모양의 모서리 반경이다.
    Vec4 radii;
    // RoundedBox 모양의 외곽선 색(linear)이다.
    LinearColor outline;
};

// 16 bit float 대상에 그릴 때 params.x에 주는 상한이다. 대상이 담는 가장 큰 유한 값이다(UE
// GetEmissiveMaxValueForPixelFormat).
inline constexpr float UiMaterialMaxHalfColor = 65504.0f;

// UiMaterialConstants의 byte 수다(파이프라인 drawConstantBytes — 셰이더 선언과 같아야 한다).
inline constexpr uint32 UiMaterialConstantBytes = 96;
static_assert(sizeof(UiMaterialConstants) == UiMaterialConstantBytes,
              "UiMaterialConstants must match UiMaterial.rsf");

// UiMaterial.rsf UiMaterialInput의 정점 값(위치, 색, uv, material) 수다.
inline constexpr uint32 UiMaterialAttributeCount = 4;

// 정점 구조체 안 네 값의 자리(byte)로 정점 attribute를 만든다. 위치와 uv는 float2, 색과
// material(로컬 uv xy, 요소의 픽셀 크기 zw)은 float4다.
constexpr void MakeUiMaterialVertexAttributes(
    uint32 position, uint32 color, uint32 uv, uint32 material,
    graphics::VertexAttribute (&out)[UiMaterialAttributeCount]) noexcept {
    out[0] = {0, graphics::VertexFormat::Float2, 0, position};
    out[1] = {1, graphics::VertexFormat::Float4, 0, color};
    out[2] = {2, graphics::VertexFormat::Float2, 0, uv};
    out[3] = {3, graphics::VertexFormat::Float4, 0, material};
}

// noise 시스템 텍스처 수와 순서다(UiToolkit 41.17절 — 0 gradient 2D, 1 3D). 이름은
// UiMaterialSupply.rsh의 선언과 같다.
inline constexpr uint32 UiMaterialNoiseCount = 2;
inline constexpr StringView UiMaterialNoiseTextureNames[UiMaterialNoiseCount] = {
    StringView("uiMaterialPerlinNoiseGradient"), StringView("uiMaterialPerlinNoise3D")};
inline constexpr StringView UiMaterialNoiseSamplerNames[UiMaterialNoiseCount] = {
    StringView("uiMaterialPerlinNoiseGradientSampler"),
    StringView("uiMaterialPerlinNoise3DSampler")};

// noise 텍스처의 샘플러다(UE View: gradient 2D point, 3D bilinear, 둘 다 wrap, 이방성 없음).
constexpr graphics::SamplerDesc UiMaterialNoiseSampler(uint32 noise) noexcept {
    graphics::SamplerDesc desc;
    desc.filter = noise == 0 ? graphics::Filter::Point : graphics::Filter::Bilinear;
    desc.addressU = graphics::AddressMode::Wrap;
    desc.addressV = graphics::AddressMode::Wrap;
    desc.addressW = graphics::AddressMode::Wrap;
    desc.maxAnisotropy = 1;
    return desc;
}

} // namespace rocks::render
