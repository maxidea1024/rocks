#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>
#include <RenderData/MaterialEnums.h>

// GBuffer 인코딩·해독의 CPU 쪽이다(Docs/Design/Renderer 7.1절·25.3절 RS2a). 셰이더
// /Engine/Private/Deferred/GBufferEncoding.rsh와 같은 식이고 렌더 타깃 형식의 양자화까지 흉내 낸다
// — 시험과 Deferred self-test의 CPU 참조(DecodeGBuffer(EncodeGBuffer(표면)))가 쓴다. 배치(UE
// r.GBufferFormat 1 — EncodeGBuffer, DeferredShadingCommon.ush:968–1030):
//   A RGB10A2Unorm   rgb = 법선·0.5 + 0.5, a = 프리미티브 GBuffer 값
//   B RGBA8Unorm     (metallic, specular, roughness, (shading model & 0xF) / 255)
//   C RGBA8UnormSrgb rgb = base color(sRGB 인코딩), a = 머티리얼 AO
//   D RGBA8Unorm     GBuffer D 모델만(32.3절 RS9a1 — UE SetGBufferForShadingModel): Subsurface·
//                    TwoSidedFoliage rgb = √subsurface 색, a = opacity / ClearCoat (coat, coat
//                    roughness, 0, 0) / Cloth rgb = √fuzz 색, a = cloth. 나머지 모델은 0(해독도
//                    0)이다.
// Unlit은 A = 0, B = (0, 0, 0, Unlit), C = 0이다(UE SetGBufferForUnlit).
//
// 사용 예(Deferred 조명 CPU 참조):
//   render::GBufferSurface surface;
//   surface.normal = normal;
//   surface.baseColor = baseColor;
//   const render::GBufferSurface stored = render::DecodeGBuffer(render::EncodeGBuffer(surface));
namespace rocks::render {

// shading model 칸의 bit mask다(4 bit — UE SHADINGMODELID_MASK).
inline constexpr uint32 GBufferShadingModelMask = MaxShadingModelCount - 1;
// GBufferA 법선 채널의 최댓값(10 bit UNORM)과 alpha 최댓값(2 bit)이다.
inline constexpr uint32 GBufferNormalMax = 1023;
inline constexpr uint32 GBufferAlphaMax = 3;

// shading model 번호는 UE와 같고 셰이더 상수(SurfaceAttributes.rsh ShadingModelUnlit 0·
// ShadingModelDefaultLit 1)와 같아야 한다 — 지운 GBufferB(0)가 Unlit으로 읽혀 조명 pass가 건너뛴다.
static_assert(static_cast<uint32>(ShadingModel::Unlit) == 0 &&
                  static_cast<uint32>(ShadingModel::DefaultLit) == 1,
              "ShadingModel numbers must match UE and the shader constants");
static_assert(GBufferShadingModelMask == 0xF, "the GBuffer shading model field is 4 bits");

// GBuffer가 담는 표면 값이다(UE FGBufferData의 기본 profile 몫).
struct GBufferSurface {
    // world 법선이다. 해독 값은 단위 벡터다(길이 0이면 0 벡터).
    Vec3 normal{0.0f, 0.0f, 1.0f};
    // 선형 base color다.
    Vec3 baseColor;
    float metallic = 0.0f;
    float specular = 0.5f;
    float roughness = 0.5f;
    float ambientOcclusion = 1.0f;
    // shading model 번호(ShadingModel 값 — 해독은 0–15 아무 값이나 낸다)다.
    uint32 shadingModel = static_cast<uint32>(ShadingModel::DefaultLit);
    // 프리미티브 GBuffer 값(UE PerObjectGBufferData — RS7 전에는 0)이다.
    float perObjectData = 0.0f;
    // GBuffer D 모델 값(32.3절 RS9a1 — SurfaceAttributes 같은 이름 필드, [0, 1]): subsurface
    // 색(Cloth는 fuzz 색), opacity, customData0·1(ClearCoat coat·coat roughness, Cloth cloth)이다.
    // 해독은 그 모델이 쓰는 필드만 채우고 나머지는 0이다.
    Vec3 subsurfaceColor;
    float opacity = 0.0f;
    float customData0 = 0.0f;
    float customData1 = 0.0f;
};

// 렌더 타깃 텍셀 셋의 byte 값이다.
struct GBufferTexels {
    // RGB10A2Unorm: r bit 0–9, g 10–19, b 20–29, a 30–31(DXGI R10G10B10A2 배치).
    uint32 a = 0;
    // RGBA8Unorm(r, g, b, a 순)이다.
    uint8 b[4] = {};
    // RGBA8UnormSrgb의 저장 byte(rgb는 sRGB 인코딩)다.
    uint8 c[4] = {};
    // GBuffer D RGBA8Unorm(r, g, b, a 순 — D 모델이 아니면 0)이다.
    uint8 d[4] = {};
};

// GBuffer D를 쓰는 shading model인가다(셰이더 ShadingModelUsesCustomData와 같다).
ROCKS_RENDERER_API bool ShadingModelUsesGBufferD(uint32 shadingModel) noexcept;

// 표면을 GBuffer 텍셀로 인코딩한다. 값은 UNORM 범위 [0, 1]로 자르고(NaN은 0) 가장 가까운 정수로
// 반올림한다(GPU float → UNORM 변환). shading model은 mask 0xF를 적용한다.
ROCKS_RENDERER_API GBufferTexels EncodeGBuffer(const GBufferSurface& surface) noexcept;

// 텍셀을 해독한다(UE DecodeGBufferData): 법선은 정규화, shading model은 round(B.a·255) & 0xF,
// base color는 sRGB 해독(IEC 61966-2-1)이다.
ROCKS_RENDERER_API GBufferSurface DecodeGBuffer(const GBufferTexels& texels) noexcept;

} // namespace rocks::render
