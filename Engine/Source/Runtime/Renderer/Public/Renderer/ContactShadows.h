#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <ShaderCore/ShaderParameterTypes.h>

// Deferred 조명의 contact shadow CPU 참조다(Docs/Design/Renderer 34.2절 RS10e — 셰이더
// Deferred/ContactShadows.rsh, UE ScreenSpaceShadowRayCast.ush CastScreenSpaceShadowRay 고전 갈래·
// DeferredLightingCommon.ush ApplyContactShadowWithShadowTerms). 셰이더는 광원 데이터 칸
// 9(LightGrid PackForwardLightData)와 장면 깊이·GBuffer A·B를 읽고, 참조는 같은 값을 readback해
// 같은 추적을 한다 (self-test·EngineTests 대조).
//
// 사용 예(self-test — 셰이더가 읽은 광원 데이터와 readback):
//   const render::ContactShadowLight light = render::ContactShadowLightFromPacked(lightData +
//   base); render::ContactShadowReferenceInputs inputs{...};
//   render::ComputeContactShadowReference(light, inputs, occlusion, ambiguous);
//   // 기대 장면 색 = 광원 끈 판 + (contact 끈 판 − 광원 끈 판) × (1 − occlusion)
namespace rocks::render {

// 추적 step 수(UE 8)와 비교 허용 배율(UE ShadowRayCast CompareToleranceScale 2)이다.
inline constexpr uint32 ContactShadowSteps = 8;
inline constexpr double ContactShadowCompareToleranceScale = 2.0;
// 읽은 깊이가 시작 면보다 앞이라고 볼 최소 차이(비교 허용에 곱한다)다. 시작 면보다 앞이 아닌
// 깊이는 가리지 않는다(UE에는 없다 — 34.2절). 맞은 면의 두 문턱은 투영 행렬에서 구하므로 상수가
// 없다.
inline constexpr double ContactShadowSelfPlaneScale = 0.05;
// 맞은 면이 시작 면과 이어진 한 표면이라고 볼 각이다(34.2절 "이어진 면" — UE에는 없다). 두 면의
// 각도는 20도까지, 시작점이 맞은 면보다 내려간 각은 3도까지다. 빛이 시작 면을 스치면(면에서 솟은
// 각의 사인이 ContactShadowGrazingSine보다 작으면) 두 각 모두 30도까지다.
inline constexpr double ContactShadowJoinedCosine = 0.93969262;
inline constexpr double ContactShadowJoinedBelowSine = 0.05233596;
inline constexpr double ContactShadowGrazingSine = 0.18;
inline constexpr double ContactShadowGrazingCosine = 0.86602540;
inline constexpr double ContactShadowGrazingBelowSine = 0.5;
// 시작 texel에서 이 texel 수 안에 있는 것은 가림으로 치지 않는다(34.2절 "이웃 texel" — UE에는
// 없다).
inline constexpr int32 ContactShadowNearTexels = 1;
// 동적 그림자가 없는 광원의 Hair 묵시 길이(화면 배율 곱)와 Eye 길이(world cm)다(UE).
inline constexpr double ContactShadowHairScreenLength = 0.2;
inline constexpr double ContactShadowEyeWorldLength = 0.5;
// contact shadow를 켠 반투명 머티리얼의 길이(화면 배율 곱 — UE MATERIAL_CONTACT_SHADOWS, 34.2절
// RS10f)다.
inline constexpr double ContactShadowMaterialScreenLength = 0.2;
// GBuffer A.a 2 bit 해독 배율(UE CastContactShadow)이다.
inline constexpr float ContactShadowPerObjectScale = 3.999f;

// 셰이더가 읽는 광원 하나의 contact shadow 값이다(광원 데이터 칸 0·2·5·9 — LightGrid.h 24.4절 표).
struct ContactShadowLight {
    // 칸 9: 길이(cm 또는 화면 배율 — WS면 음수), 시전·비시전 세기, 평가 대상이다.
    float length = 0.0f;
    float castingIntensity = 1.0f;
    float nonCastingIntensity = 0.0f;
    bool eligible = false;
    // 구운 그림자까지 포함해 그림자가 있는 광원인가(칸 5 z bit 0 — UE ShadowedBits != 0)다.
    bool castsShadows = false;
    // 동적 그림자가 있는 광원인가(ForwardLightFlagMaskOnly가 없다 — UE ShadowedBits > 1)다.
    bool castsDynamicShadows = false;
    // directional이면 direction(광원 쪽 단위 벡터), 아니면 position(translated world)으로 L을
    // 만든다.
    bool directional = true;
    Vec3d direction{0.0, 0.0, 1.0};
    Vec3d position;
};

// 묶은 광원 데이터 한 광원(ForwardLightFloat4Count개 — PackForwardLightData 출력)의 contact shadow
// 값이다.
ROCKS_RENDERER_API ContactShadowLight
ContactShadowLightFromPacked(const shader::ShaderFloat4* lightData) noexcept;

// 맞은 픽셀 표면이 contact shadow를 드리우는가다(UE CastContactShadow — GBuffer A.a의 bit 0이고
// Eye가 아님). perObjectData는 해독한 A.a([0, 1]), shadingModel은 RenderData ShadingModel 값이다.
ROCKS_RENDERER_API bool ContactShadowCasts(float perObjectData, uint32 shadingModel) noexcept;

// 픽셀 하나의 해독한 GBuffer 값이다(valid = 하늘·Unlit 아님 — 조명 pass가 평가하는 픽셀).
struct ContactShadowSurface {
    uint32 shadingModel = 0;
    // GBuffer D a(Subsurface·TwoSidedFoliage opacity — UE ContactShadowOpacity)다.
    double opacity = 0.0;
    // 이 픽셀에 맞으면 시전 세기인가(ContactShadowCasts — valid가 아닌 픽셀도 GBuffer 값으로
    // 채운다: 셰이더는 맞은 texel의 GBuffer를 그대로 읽는다)다.
    bool casts = false;
    bool valid = false;
};

struct ContactShadowReferenceInputs {
    // 장면 버퍼 크기와 device Z·표면(행 우선, bufferSize)이다.
    IntVec2 bufferSize;
    Span<const float> deviceZ;
    Span<const ContactShadowSurface> surfaces;
    // view 사각형(원점·크기 — 셰이더 viewRectMin·renderSize)이다.
    IntVec2 viewRectMin;
    IntVec2 viewRectSize;
    // view 행렬(translated world — 셰이더 View 상수 그대로)이다.
    Mat4d translatedWorldToClip;
    Mat4d translatedWorldToView;
    Mat4d viewToClip;
    Mat4d clipToView;
    Mat4d clipToTranslatedWorld;
    uint32 frameIndexMod8 = 0;
    // 픽셀 셰이딩 위치(translated world, bufferSize — 34.2절 RS10f 반투명 표면)다. 비면 device Z와
    // 픽셀 중심에서 다시 만들고(Deferred 조명), 주면 device Z가 0인(하늘 위) 픽셀도 평가한다.
    Span<const Vec3d> positions;
    // 반투명 머티리얼 규칙(셰이더 DIRECT_LIGHTING_MATERIAL_CONTACT_SHADOWS — 평가 대상 표지를 보지
    // 않고 모든 광원이 0.2 × 화면 배율)이다. Deferred view 대조만 켠다(Forward+ view는 contact가
    // 없다).
    bool materialRule = false;
};

// 픽셀마다 광원 하나의 contact shadow 가림(0이면 없음 — 조명 pass가
// SurfaceShadow·TransmissionShadow에 1 − 가림을 곱한다)과 결정이 경계에 걸린 픽셀 표지(texel·맞음
// 판정·화면 끝 여유가 문턱 안 — GPU float와 갈릴 수 있다)를 쓴다. occlusion·ambiguous는 bufferSize
// 크기이고 view 사각형 밖·평가하지 않는 픽셀은 0이다. 오류: 크기가 맞지 않으면 false.
ROCKS_RENDERER_API bool ComputeContactShadowReference(const ContactShadowLight& light,
                                                      const ContactShadowReferenceInputs& inputs,
                                                      Span<float> occlusion,
                                                      Span<uint8> ambiguous) noexcept;

} // namespace rocks::render
