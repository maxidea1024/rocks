#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <RenderData/MaterialEnums.h>

// GBuffer 인코딩·해독의 CPU 쪽이다(Docs/Design/Renderer 7.1절·25.3절 RS2a). 셰이더
// /Engine/Private/Deferred/GBufferEncoding.rsh와 같은 식이고 렌더 타깃 형식의 양자화까지 흉내 낸다
// — 시험과 Deferred self-test의 CPU 참조(DecodeGBuffer(EncodeGBuffer(표면)))가 쓴다. 배치(UE
// r.GBufferFormat 1 — EncodeGBuffer, DeferredShadingCommon.ush:968–1030):
//   A RGB10A2Unorm   rgb = 법선·0.5 + 0.5, a = 프리미티브 GBuffer 값
//   B RGBA8Unorm     (metallic, specular, roughness, (shading model & 0xF) / 255 — bit 4 여러
//   closure,
//                    bit 5 라이트맵)
//   C RGBA8UnormSrgb rgb = base color(sRGB 인코딩), a = 머티리얼 AO. 구운 조명이 있는 view는
//                    a = 로그로 부호화한 간접 조도 × AO다(30.6.8절 RS7e3)
//   D RGBA8Unorm     GBuffer D 모델만(32.3절 RS9a1 — UE SetGBufferForShadingModel): Subsurface·
//                    TwoSidedFoliage rgb = √subsurface 색, a = opacity / ClearCoat (coat, coat
//                    roughness, 0, 0 — 아래 법선 설정이 켜지면 z·a = 아래 법선, 32.4절 RS9a2) /
//                    Cloth rgb = √fuzz 색, a = cloth / SubsurfaceProfile (profile 행 / 255, 0, 0,
//                    opacity — 32.6.5절 RS9b1b3). 나머지 모델은 0(해독도 0)이다.
// Unlit은 A = 0, B = (0, 0, 0, Unlit), C = 0이다(UE SetGBufferForUnlit).
//
// 사용 예(Deferred 조명 CPU 참조):
//   render::GBufferSurface surface;
//   surface.normal = normal;
//   surface.baseColor = baseColor;
//   const bool bottomNormal = false; // 셰이더 설정 CLEAR_COAT_BOTTOM_NORMAL과 같은 값
//   const render::GBufferSurface stored =
//       render::DecodeGBuffer(render::EncodeGBuffer(surface, {bottomNormal}), {bottomNormal});
namespace rocks::render {

// shading model 칸의 bit mask다(4 bit — UE SHADINGMODELID_MASK).
inline constexpr uint32 GBufferShadingModelMask = MaxShadingModelCount - 1;
// B a의 정적 조명 표지다(셰이더 GBufferShadingModel.rsh와 같다 — 30.6.7절 RS7e1·30.6.10절 RS7e4c).
// 라이트맵으로 그려 GBuffer E에 그림자 mask 넷이 있다.
inline constexpr uint32 GBufferStaticLightingBit = 0x20;
// 하늘 확산을 base pass가 이미 더했다(볼륨 정책).
inline constexpr uint32 GBufferBaseSkyDiffuseBit = 0x40;
// GBuffer E의 채널 0이 directional의 한 점 그림자다(볼륨 정책).
inline constexpr uint32 GBufferSingleSampleShadowBit = 0x80;
inline constexpr uint32 GBufferStaticLightingMarksMask =
    GBufferStaticLightingBit | GBufferBaseSkyDiffuseBit | GBufferSingleSampleShadowBit;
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
    // 정적 간접 조도의 휘도(확산 색을 곱하기 전, 노출 전 단위)다. 구운 조명이 있는 view만 저장하고,
    // 그 해독은 AO를 1로 낸다. 없는 view의 해독은 1이다.
    float indirectIrradiance = 0.0f;
    // shading model 번호(ShadingModel 값 — 해독은 0–15 아무 값이나 낸다)다.
    uint32 shadingModel = static_cast<uint32>(ShadingModel::DefaultLit);
    // B a의 정적 조명 표지(GBufferStaticLightingMarksMask 안의 bit)다. Unlit은 싣지 않는다.
    uint32 staticLightingMarks = 0;
    // 프리미티브 GBuffer 값(UE PerObjectGBufferData — RS7 전에는 0)이다.
    float perObjectData = 0.0f;
    // GBuffer D 모델 값(32.3절 RS9a1 — SurfaceAttributes 같은 이름 필드, [0, 1]): subsurface
    // 색(Cloth는 fuzz 색), opacity, customData0·1(ClearCoat coat·coat roughness, Cloth cloth)이다.
    // 해독은 그 모델이 쓰는 필드만 채우고 나머지는 0이다.
    Vec3 subsurfaceColor;
    float opacity = 0.0f;
    // Toon은 customData0·1 = 패턴 UV, subsurfaceProfile = profile 번호 / 255다(D 네 byte에 UV 12
    // bit씩과 번호 8 bit — Docs/Design/ToonShading 6.4절).
    float customData0 = 0.0f;
    float customData1 = 0.0f;
    // ClearCoat 아래 법선(world, 32.4절 RS9a2 — SurfaceAttributes 같은 이름 필드)이다. 인코딩은
    // 아래 법선 설정이 켜진 ClearCoat에서만 쓰고 0 벡터는 정의하지 않는다. 해독 값은 단위
    // 벡터이고, 설정이 꺼졌거나 ClearCoat가 아니면 해독한 normal과 같다(셰이더
    // GBufferSurfaceAttributes와 같다).
    Vec3 clearCoatBottomNormal{0.0f, 0.0f, 1.0f};
    // SubsurfaceProfile 모델의 profile 행 / 255([0, 1] — SurfaceAttributes 같은 이름
    // 필드, 32.6.5절)다.
    float subsurfaceProfile = 0.0f;
    // Eye IrisPlaneNormal의 팔면체 코드(D yz 값 — SurfaceAttributes 같은 이름 필드, 32.10절
    // RS9b5a)다. Eye는 customData0 = IrisMask, customData1 = IrisDistance(B r에 저장)를 쓴다. 홍채
    // 법선 설정이 켜지면 홍채 법선의 픽셀 법선 기준 차이 코드다(32.10.4절 RS9b5b).
    Vec2 irisPlaneNormalCode;
    // 홍채 법선 설정의 caustic 법선 차이 코드(B r·g 값 — 32.10.4절 RS9b5b)다. 끄면 쓰지 않는다.
    Vec2 irisCausticCode;
};

// GBuffer 인코딩·해독이 따르는 프로젝트 셰이더 설정이다(셰이더 정의 CLEAR_COAT_BOTTOM_NORMAL·
// IRIS_NORMAL과 같은 값 — 32.4절 RS9a2·32.10.4절 RS9b5b). 예: EncodeGBuffer(surface, {}),
// EncodeGBuffer(surface, {true, false}).
struct GBufferShaderSettings {
    bool clearCoatBottomNormal = false;
    bool irisNormal = false;
    // 구운 조명이 있는 view인가와 그 view의 preExposure다(셰이더 GBufferOcclusionStorage —
    // 30.6.8절 RS7e3). 셰이더가 저장할 때 더하는 반 칸 dither는 없다. GPU 값과 비교할 때는 한 칸을
    // 허용한다.
    bool bakedLighting = false;
    float preExposure = 1.0f;
};

// 간접 조도의 저장 값(UNORM으로 자르기 전)과 그 역이다(셰이더 Deferred/GBufferOcclusion.rsh — UE
// EncodeIndirectIrradiance·DecodeIndirectIrradiance). 조도 0은 0이고 되돌린 값도 0이다.
ROCKS_RENDERER_API float EncodeGBufferIrradiance(float irradiance, float preExposure) noexcept;
ROCKS_RENDERER_API float DecodeGBufferIrradiance(float encoded, float preExposure) noexcept;

// 홍채 법선 설정의 caustic 법선·홍채 법선 차이 코드 해독 배율·중심(셰이더 IrisNormal.rsh — UE
// 2·256/255)과 조명 specular(UE 0.25)다.
inline constexpr float IrisNormalDecodeScale = 2.0f;
inline constexpr float IrisNormalDecodeBias = 256.0f / 255.0f;
inline constexpr float IrisNormalEncodeScale = 0.5f;
inline constexpr float IrisNormalEncodeBias = 128.0f / 255.0f;
inline constexpr float IrisNormalSpecular = 0.25f;

// ClearCoat 아래 법선의 GBuffer D 저장 값(UNORM으로 자르기 전 float)이다. a는 D.a, z는 D.z다.
struct ClearCoatBottomNormalCode {
    float a = 0.0f;
    float z = 0.0f;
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

// SubsurfaceProfile 표면이 DefaultLit로 바뀌는 opacity 문턱이다(이 값 이하 — UE
// SSSS_OPACITY_THRESHOLD_EPS, 셰이더 SUBSURFACE_PROFILE_OPACITY_EPS와 같다 — static_assert).
inline constexpr float SubsurfaceProfileOpacityThreshold = 0.1f;

// 표면을 GBuffer가 담는 범위로 맞춘다(셰이더 SurfaceShading.rsh ApplyShadingModelSurfaceRules와
// 같은 규칙 — UE SetGBufferForShadingModel): ClearCoat customData0·1을 [0, 1]로·roughness를 254/255
// 아래로, Cloth customData0을 [0, 1]로, Toon 패턴 UV·profile 값을 [0, 1]로, D 모델의
// subsurfaceColor·opacity를 [0, 1]로, SubsurfaceProfile의 profile 값을 [0, 1]로 자르고 opacity가
// 문턱 이하이면 DefaultLit으로 바꾼다. EncodeGBuffer는 이 규칙을 거친 값을 받는다(셰이더도 인코딩
// 전에 부른다). 예: opacity 0.1인 SubsurfaceProfile 표면 → shadingModel DefaultLit, D는 0으로
// 인코딩된다.
ROCKS_RENDERER_API GBufferSurface ApplyShadingModelSurfaceRules(GBufferSurface surface) noexcept;

// ClearCoat 아래 법선을 위 법선 기준 팔면체 좌표 차이로 인코딩한다(셰이더 ClearCoatBottomNormal.rsh
// EncodeClearCoatBottomNormal, UE ShadingModelsMaterial.ush:102–121과 같은 식): (oct(아래) −
// oct(위)) × 0.25 + 128/255. 두 법선은 정규화하지 않아도 되고(팔면체 사상이 L1 정규화를 한다) 0
// 벡터는 정의하지 않는다. 반환 값은 [0, 1] 밖일 수 있다 — UNORM 저장이 자른다.
// 예: EncodeClearCoatBottomNormal(n, n)은 (128/255, 128/255)다.
ROCKS_RENDERER_API ClearCoatBottomNormalCode
EncodeClearCoatBottomNormal(const Vec3& bottomNormal, const Vec3& topNormal) noexcept;

// 저장 값과 위 법선에서 단위 아래 법선을 되돌린다(UE GetClearCoatBottomNormal): oct⁻¹((a, z) × 4 −
// 512/255 + oct(위)). 위 법선은 GBuffer A에서 해독한 법선이다(인코딩과 다른 값 — UE와 같은
// 비대칭).
ROCKS_RENDERER_API Vec3 DecodeClearCoatBottomNormal(const ClearCoatBottomNormalCode& code,
                                                    const Vec3& topNormal) noexcept;

// 표면을 GBuffer 텍셀로 인코딩한다. 값은 UNORM 범위 [0, 1]로 자르고(NaN은 0) 가장 가까운 정수로
// 반올림한다(GPU float → UNORM 변환). shading model은 mask 0xF를 적용한다. clearCoatBottomNormal은
// 셰이더 설정 CLEAR_COAT_BOTTOM_NORMAL(UE r.ClearCoatNormal, 기본 꺼짐)이다 — 켜지면 ClearCoat의
// D.z·a에 아래 법선을 위 법선 surface.normal(양자화 전) 기준으로 쓴다. 기본값이 없다 — 호출자가
// 셰이더와 같은 설정을 늘 넘긴다(빠뜨린 배선이 허용 오차 안에서 조용히 지나가지 않게). irisNormal이
// 켜지면 Eye의 B r·g에 irisCausticCode, D g·b에 irisPlaneNormalCode(차이 코드)를 쓴다(32.10.4절).
ROCKS_RENDERER_API GBufferTexels EncodeGBuffer(const GBufferSurface& surface,
                                               const GBufferShaderSettings& settings) noexcept;

// 텍셀을 해독한다(UE DecodeGBufferData): 법선은 정규화, shading model은 round(B.a·255) & 0xF,
// base color는 sRGB 해독(IEC 61966-2-1)이다. clearCoatBottomNormal이 켜지면 ClearCoat의 아래
// 법선을 해독한 위 법선 기준으로 되돌린다. 꺼졌으면 아래 법선은 위 법선과 같다. 설정은
// EncodeGBuffer처럼 늘 넘긴다. irisNormal이 켜지면 Eye의 irisCausticCode = (B r, B g), specular =
// 0.25, customData1 = 0이다(IrisDistance는 저장하지 않는다).
ROCKS_RENDERER_API GBufferSurface DecodeGBuffer(const GBufferTexels& texels,
                                                const GBufferShaderSettings& settings) noexcept;

} // namespace rocks::render
