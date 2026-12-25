#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <RenderData/MaterialEnums.h>
#include <RenderData/RenderLightDesc.h>

#include "../../../Engine/Shaders/Shared/SubsurfaceProfileLayout.h"
#include "ToonShadingReference.h"

namespace sandbox {

// SubsurfaceProfile 투과 값(atlas 열 3 — 셰이더 SubsurfaceProfileTransmissionParams, UE
// FTransmissionProfileParams)이다: 해독한 소광 배율, 법선 배율, 산란 분포(HG g, −1–1), 1 / IOR.
struct ReferenceTransmissionParams {
    double extinctionScale = 1.0;
    double normalScale = 0.0;
    double scatteringDistribution = 0.0;
    double oneOverIor = 1.0;
};

// 표면 값이다(머티리얼 출력 — UE GBuffer 칸). shadingModel이 GBuffer D 모델(Docs/Design/Renderer
// 32.3절 RS9a1)이면 subsurfaceColor·opacity·customData0·1을 읽는다: Subsurface·TwoSidedFoliage는
// subsurface 색·opacity, ClearCoat는 customData0 = coat·customData1 = coat roughness, Cloth는
// subsurfaceColor = fuzz 색·customData0 = cloth다. 값은 셰이더 ApplyShadingModelSurfaceRules를 거친
// 값으로 준다(범위 안).
struct ReferenceSurface {
    rocks::Vec3d baseColor;
    double metallic = 0.0;
    double specular = 0.5;
    double roughness = 0.5;
    rocks::Vec3d emissive;
    rocks::ShadingModel shadingModel = rocks::ShadingModel::DefaultLit;
    rocks::Vec3d subsurfaceColor;
    double opacity = 1.0;
    double customData0 = 0.0;
    double customData1 = 0.0;
    // Toon의 profile 값이다(shadingModel이 Toon이면 있어야 한다 — 없으면 직접광이 0이다). 이방성과
    // ramp offset은 다루지 않는다.
    const ReferenceToonSurface* toon = nullptr;
    // ClearCoat 아래 법선(32.4절 RS9a2 — 셰이더 CLEAR_COAT_BOTTOM_NORMAL)이다. 켜지면
    // clearCoatBottomNormal(단위 world 벡터)이 바닥층 BxDF·area 법선이고 normal 인자는 위층
    // 법선이다. 꺼지면 둘 다 normal이다.
    bool clearCoatBottomNormalEnabled = false;
    rocks::Vec3d clearCoatBottomNormal{0.0, 0.0, 1.0};
    // SubsurfaceProfile(32.6.13절 RS9b2a)의 반사 lobe다: subsurfaceProfileDualLobe(Deferred view —
    // UE FORWARD_SHADING 0)면 subsurfaceProfileDualSpecular(atlas 열 5의 xyz — Roughness0 / 2,
    // Roughness1 / 2, LobeMix를 장치 형식으로 해독한 값)와 opacity로 이중 lobe, 아니면 단일 lobe다.
    bool subsurfaceProfileDualLobe = false;
    rocks::Vec3d subsurfaceProfileDualSpecular;
    // SubsurfaceProfile 산란 켬 Deferred view(32.6.13절 RS9b2b — UE GBuffer.BaseColor 1)다: 켜지면
    // F0는 baseColor로 구하고 확산 색은 (1, 1, 1) × (1 − metallic)이다. 표면 규칙 뒤 모델이
    // SubsurfaceProfile일 때만 듣는다(opacity 문턱으로 DefaultLit이 된 표면은 그대로).
    bool subsurfaceScatterAlbedo = false;
    // SubsurfaceProfile 투과(32.6.19절 RS9b2c1 — Deferred 조명 pass 셰이더
    // DIRECT_LIGHTING_TRANSMISSION, UE USE_TRANSMISSION)다. 켜지면 투과 광원(transmission ∧
    // castShadows — point는 32.7절 RS9b2c2)에서
    // ReferenceLightShadow::transmission을 부호화 광학 깊이(1 − od / 5 — 셰이더 그림자 y)로 읽어
    // 투과 항(투과 profile(od) × falloff × ApproximateHG(−L · refract(V, −N, 1 / IOR), g))을
    // 만든다. 누적은 다른 투과와 같다(× transmission). subsurfaceTransmissionParams는 atlas 열 3,
    // subsurfaceTransmissionProfile은 열 34–65의 rgb를 장치 형식으로 해독한 값이다.
    bool subsurfaceProfileTransmission = false;
    // Eye(32.10절 RS9b5a)의 IrisPlaneNormal 팔면체 코드(GBuffer D yz 값 — 0이면 (0, 0, −1))다.
    // Eye는 customData0 = IrisMask, customData1 = IrisDistance다.
    rocks::Vec2d irisPlaneNormalCode;
    // Eye 홍채 법선 설정(32.10.4절 RS9b5b — 셰이더 IRIS_NORMAL)이다. 켜지면 irisPlaneNormalCode·
    // irisCausticCode는 픽셀 법선 기준 차이 코드(ReferenceIrisNormalCode)이고 specular는 0.25여야
    // 한다.
    bool irisNormalEnabled = false;
    rocks::Vec2d irisCausticCode;
    ReferenceTransmissionParams subsurfaceTransmissionParams;
    rocks::Vec3d subsurfaceTransmissionProfile[rocks::render::SubsurfaceTransmissionProfileSize];
};

// 이중 반사 lobe 0의 거칠기 하한이다(UE GetSubsurfaceProfileDualSpecular — CPU 기준 상수, 셰이더는
// Shared/SubsurfaceProfileLayout.h SubsurfaceDualSpecularMinRoughness).
inline constexpr double ReferenceSubsurfaceMinDualRoughness = 0.02;

// 광원 하나의 그림자 항이다(UE SurfaceShadow·TransmissionShadow — 그림자 없는 광원은 surface =
// 그림자 없는 광원 항(Forward 1·Deferred 화면 AO), transmission = 1).
struct ReferenceLightShadow {
    double surface = 1.0;
    double transmission = 1.0;
};

// 표면 밖 조명 입력이다: GBuffer AO(Subsurface back scatter — UE GBufferAO)와 Subsurface 투과 기준
// 거리(m — view subsurfaceTransmittanceDistance, UE
// r.SSS.SubSurfaceColorAsTansmittanceAtDistance)다.
// rect light source texture atlas의 CPU 짝이다(Docs/Design/Renderer 32.14.5절 RS9e2c — 셰이더
// RectLight.rsh SampleRectLightAtlas가 읽는 값). texels는 mip 0부터 이어 붙인 선형 RGB(행 우선, mip
// m의 한 변은 resolution >> m)이고, uvOffset·uvScale·maxMip은 광원 데이터 칸 8·5.w(렌더러
// RectLightAtlasSlotUvOf 값)다.
struct ReferenceRectAtlas {
    explicit ReferenceRectAtlas(rocks::Allocator& allocator) noexcept : texels(allocator) {
    }

    rocks::uint32 resolution = 0;
    rocks::uint32 mipCount = 0;
    rocks::Array<rocks::Vec3d> texels;
    double uvOffset[2] = {};
    double uvScale[2] = {};
    double maxMip = 0.0;
};

// source texture 하나(선형 RGB width × height, mip 하나)로 렌더러와 같은 atlas를 만든다: 배치는
// 렌더러 BuildRectLightAtlasLayout, mip 0은 채움 PS(슬롯 texel 중심 UV × 배율 + offset을 bilinear
// clamp로 표본, 음수 0), 위 mip은 필터 PS(슬롯 안 2×2 평균)다. RG11B10 양자화는 두지 않는다(0·1
// 값은 그대로 저장된다). mip bias가 0이 아니거나(원천 mip 하나라 GPU와 달라진다) 메모리가 없으면
// false다.
bool BuildReferenceRectAtlas(rocks::Span<const rocks::Vec3d> source, rocks::uint32 width,
                             rocks::uint32 height, const float scaleOffset[4],
                             ReferenceRectAtlas& out) noexcept;

// IES light profile의 CPU 짝이다(Docs/Design/Renderer 32.14.6절 RS9e3 — 셰이더 IesProfile.rsh
// ComputeLightProfileMultiplier가 읽는 atlas slice). values는 쿠킹 R16F texel(half → float, 행 우선
// — 행 = 수평각, 열 = 수직각)이고 texture는 광원 iesTexture와 맞춰 찾는 handle이다. atlas 한 변이
// 원 크기와 같으면 atlas 채우기(texel 중심 bilinear)가 원 texel 그대로라 이 값을 bilinear clamp로
// 표본한다.
struct ReferenceLightProfile {
    explicit ReferenceLightProfile(rocks::Allocator& allocator) noexcept : values(allocator) {
    }

    rocks::render::RenderTextureRef texture;
    rocks::uint32 width = 0;
    rocks::uint32 height = 0;
    rocks::Array<float> values;
};

// 광원 함수 slot의 CPU 짝이다(Docs/Design/Renderer 32.14.7절 RS9e4 — 셰이더 LightFunction.rsh가
// 읽는 atlas slot). values는 slot texel(LightFunctionAtlasSlotResolution² — 행 우선, 저장 값 = R8
// 양자화한 √회색값)이고 material은 광원 lightFunctionMaterial과 맞춰 찾는 id다.
struct ReferenceLightFunction {
    explicit ReferenceLightFunction(rocks::Allocator& allocator) noexcept : values(allocator) {
    }

    rocks::render::RenderMaterialId material;
    rocks::Array<float> values;
};

// 광원 함수 머티리얼의 emissive다(인자는 slot texel의 광원 벡터 — UE LightFunctionAtlasRender 구면
// 좌표 벡터).
using ReferenceLightFunctionEmissive = rocks::Vec3d (*)(const rocks::Vec3d& lightVector);

// UE LightFunctionAtlasRender 식으로 slot texel을 만든다: texel (i, j)의 UV = (i, j) ÷ (한 변 − 1),
// 광원 벡터 = 구면 좌표(θ = 2πU − π, φ = πV), 값 = round(saturate(√max(채널 평균, 0)) × 255) ÷ 255.
// 메모리가 없으면 false다.
bool BuildReferenceLightFunctionSlot(ReferenceLightFunctionEmissive emissive,
                                     ReferenceLightFunction& out) noexcept;

struct ReferenceLightingInputs {
    double gbufferAmbientOcclusion = 1.0;
    double subsurfaceTransmittanceDistance = 0.15;
    // source texture가 있는 rect 광원(rectSourceTexture가 null이 아님)이 읽는 atlas다(null이면
    // texture 없음 — GLES 형식과 같다, 32.14.5절).
    const ReferenceRectAtlas* rectAtlas = nullptr;
    // local 광원의 iesTexture가 가리키는 profile들이다(32.14.6절 — 없는 handle이면 IES 없음).
    rocks::Span<const ReferenceLightProfile> lightProfiles{};
    // 광원 lightFunctionMaterial이 가리키는 slot들(32.14.7절 — 없는 id면 광원 함수 없음)과 fade가
    // 재는 카메라 world 위치다.
    rocks::Span<const ReferenceLightFunction> lightFunctions{};
    rocks::Vec3d cameraLocation;
};

// shading model 범위 규칙을 적용한 표면이다(셰이더 SurfaceShading.rsh ApplyShadingModelSurfaceRules
// — UE SetGBufferForShadingModel): ClearCoat customData0·1 saturate·바닥 roughness ≤ 254/255, Cloth
// customData0 saturate, GBuffer D 모델의 subsurfaceColor·opacity saturate, SubsurfaceProfile은
// opacity가 문턱(0.1) 이하면 DefaultLit. 다른 칸은 그대로다.
ReferenceSurface ApplyReferenceSurfaceRules(const ReferenceSurface& surface) noexcept;

// 광원 하나의 직접광 기여의 CPU 참조다(Engine/Shaders/Private/Lighting/DirectLighting.rsh
// ForwardLightContribution과 같은 식을 double로: UE DefaultLitBxDF·ClearCoatBxDF·SubsurfaceBxDF·
// TwoSidedBxDF·ClothBxDF·SubsurfaceProfileBxDF(투과는 subsurfaceProfileTransmission — RS9b2c1),
// SpecularGGX·DualSpecularGGX·
// Diffuse_Burley·EnergyNormalization·SphereMaxNoH·SphereHorizonCosWrap·
// GetLocalLightAttenuation). light는 렌더러에 보낸 desc 그대로(world 위치), position은 world
// 위치, normal·toCamera는 단위 벡터다. lighting channel 0(bit 0)이 없는 광원은 0이다. 반환은 광원
// 색 × mask × (surface × (확산 + 반사) + transmission × 투과)다(emissive 제외).
rocks::Vec3d ReferenceLightContribution(const ReferenceSurface& surface,
                                        const rocks::Vec3d& position, const rocks::Vec3d& normal,
                                        const rocks::Vec3d& toCamera,
                                        const rocks::render::RenderLightDesc& light,
                                        const ReferenceLightShadow& shadow,
                                        const ReferenceLightingInputs& inputs) noexcept;

// 광원 하나의 기여를 확산·반사로 나눈 값이다(셰이더 LightingSplit — UE LightAccumulator_AddSplit).
// diffuse = 색 × mask × (확산 × surface + 투과 × transmission) × diffuseScale, specular = 색 ×
// mask × 반사 × surface × specularScale이고 합이 ReferenceLightContribution이다.
struct ReferenceLightSplit {
    rocks::Vec3d diffuse;
    rocks::Vec3d specular;
    // Toon의 광원 무게와 무게 × ramp 자리다(ToonShading 6.2절).
    rocks::Vec2d toonRamp;
};

ReferenceLightSplit ReferenceLightContributionSplit(
    const ReferenceSurface& surface, const rocks::Vec3d& position, const rocks::Vec3d& normal,
    const rocks::Vec3d& toCamera, const rocks::render::RenderLightDesc& light,
    const ReferenceLightShadow& shadow, const ReferenceLightingInputs& inputs) noexcept;

// UE CalculateOpticalDepth(셰이더 SubsurfaceOpticalDepth)다: (receiver − stored) × extinction에
// 법선 배율을 더해(0 이하면 × NoL 뒤) [0.15, 5]로 자르고 0.25를 더한다. stored·receiver는 정규화
// 그림자 깊이, extinction은 소광 배율 × 깊이 범위(cm — point는 × 10)다. NoL은 directional·spot 1,
// point saturate(−L·N)다.
double ReferenceSubsurfaceOpticalDepth(double stored, double receiver, double extinction,
                                       double normalScale, double NoL) noexcept;

// 작업 색 공간(Rec.709) 휘도다(셰이더 ColorSpaces.rsh Luminance — UE LuminanceFactors).
double ReferenceLuminance(const rocks::Vec3d& linearRgb) noexcept;

// Unlit 보기 모드의 선형 색이다(셰이더 Common/ViewMode.rsh ViewModeUnlitColor + emissive — UE
// BasePassPixelShader.usf UnlitViewmodeMask): 확산 색 + 0.45·F0 + emissive, Unlit shading model은
// emissive만이다.
rocks::Vec3d ReferenceUnlitViewColor(const ReferenceSurface& surface) noexcept;

// 단위 벡터의 팔면체 코드([0, 1]² — 셰이더 EncodeOctahedral × 0.5 + 0.5)와 그 해독(셰이더
// DecodeOctahedral(코드 × 2 − 1))이다(32.10절 RS9b5a Eye IrisPlaneNormal).
rocks::Vec2d ReferenceOctahedralCode(const rocks::Vec3d& unit) noexcept;
rocks::Vec3d ReferenceOctahedralDecode(const rocks::Vec2d& code) noexcept;

// Hair BSDF(32.11절 RS9c — 셰이더 Shading/HairShading.rsh HairShading)다. N은 hair tangent,
// shadow는 SSS 그림자, backlit은 입력 Backlit, area는 lobe 폭 더함이다. 표면은 표면 규칙을 거친
// 값이다.
rocks::Vec3d ReferenceHairShading(const ReferenceSurface& surface, const rocks::Vec3d& L,
                                  const rocks::Vec3d& V, const rocks::Vec3d& N, double shadow,
                                  double backlit, double area) noexcept;

// Hair sky 확산 색(셰이더 HairEnvDiffuseColor — UE EvaluateEnvHair)과 SH 조회 방향이다.
rocks::Vec3d ReferenceHairEnvDiffuseColor(const ReferenceSurface& surface, const rocks::Vec3d& V,
                                          const rocks::Vec3d& N, rocks::Vec3d& lookup) noexcept;

// 홍채 법선 설정의 차이 코드((oct(법선) − oct(픽셀 법선)) × 0.5 + 128/255)와 해독(셰이더
// IrisNormal.rsh)이다.
rocks::Vec2d ReferenceIrisNormalCode(const rocks::Vec3d& normal,
                                     const rocks::Vec3d& pixelNormal) noexcept;
rocks::Vec3d ReferenceIrisNormalDecode(const rocks::Vec2d& code,
                                       const rocks::Vec3d& pixelNormal) noexcept;

// SubsurfaceProfile Bypass 재합성(셰이더 SubsurfaceRecombine.rsf — UE SubsurfaceRecombinePS의
// NO_SCATTERING 갈래)이다: L = 휘도(color), DF = L > 0 ? saturate(alpha / L) : 0, 결과 = color × DF
// × storedBaseColor + color × (1 − DF). color·alpha는 base color 1로 조명한 SceneColor와 그
// 알파(확산 몫 휘도), storedBaseColor는 GBuffer에 저장된 base color다.
rocks::Vec3d ReferenceSubsurfaceRecombine(const rocks::Vec3d& color, double alpha,
                                          const rocks::Vec3d& storedBaseColor) noexcept;

// Forward+ 직접광의 CPU 참조다(Docs/Design/Renderer 24.5절 RS1d·32.3절 RS9a1): 모든 광원의
// ReferenceLightContribution 합이다(그림자 없음 — grid는 보지 않는다, 모든 광원 — grid는 보수적이라
// 같은 결과다).
rocks::Vec3d ReferenceDirectLighting(const ReferenceSurface& surface, const rocks::Vec3d& position,
                                     const rocks::Vec3d& normal, const rocks::Vec3d& toCamera,
                                     rocks::Span<const rocks::render::RenderLightDesc> lights,
                                     const ReferenceLightingInputs& inputs = {}) noexcept;

// 분기 없는 RGB → HSV(셰이더 RgbToHsvBranchless — UE LinearRGB_2_HSV)와 HSV → RGB(셰이더
// HsvToRgb)의 CPU 짝이다.
rocks::Vec3d ReferenceRgbToHsvBranchless(const rocks::Vec3d& rgb) noexcept;
rocks::Vec3d ReferenceHsvToRgb(const rocks::Vec3d& hsv) noexcept;

} // namespace sandbox
