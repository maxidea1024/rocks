#include "MaterialSceneShadingModels.h"

#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <MaterialSchema/MaterialConstantProgram.h>
#include <MaterialSchema/SubsurfaceProfileMath.h>
#include <Platform/Memory.h>
#include <Renderer/GBufferEncoding.h>
#include <Renderer/SubsurfaceSeparable.h>
#include <stdio.h>
#include <string.h>

namespace sandbox {

namespace {

using namespace rocks;

// golden 입력(32.3절 — UE 식을 독립으로 옮긴 계산, scratchpad 계산 스크립트와 같은 값)이다: 법선
// +Z, 시선 (0.3, −0.2, 1), 앞 광원 (−0.4, 0.3, 1), 뒤 광원 (0.25, −0.1, −1), 지평선 가까운 광원
// (0.9, 0.1, 0.12)(정규화 전), directional 색 1. source 반경(directional — sin 반각)은 0 또는
// GoldenSourceRadius다(구 광원 — horizon wrap·SphereMaxNoH Newton·EnergyNormalization, ClearCoat
// 위층 RoughnessCompensation). 범위 밖 행은 ClearCoat 큐브 표면의 roughness 1·coat 1.5·coat
// roughness 1.2다(범위 규칙 — 254/255·saturate).
constexpr double GoldenView[3] = {0.3, -0.2, 1.0};
constexpr double GoldenFront[3] = {-0.4, 0.3, 1.0};
constexpr double GoldenBack[3] = {0.25, -0.1, -1.0};
constexpr double GoldenGrazing[3] = {0.9, 0.1, 0.12};
constexpr float GoldenSourceRadius = 0.2f;
constexpr double GoldenOutOfRangeRoughness = 1.0;
constexpr double GoldenOutOfRangeCoat = 1.5;
constexpr double GoldenOutOfRangeCoatRoughness = 1.2;
// ClearCoat 아래 법선 golden(32.4절 RS9a2 — CLEAR_COAT_BOTTOM_NORMAL 1)의 아래 법선(정규화 전)이다.
// 위 법선은 +Z다.
constexpr double GoldenBottomNormal[3] = {0.35, -0.25, 0.9};
// 아래 법선 역광 행이다: V·L < 0인 광원(아래 층 VoL saturate가 값을 바꾼다)과 그 광원 쪽 아래 법선.
constexpr double GoldenBacklit[3] = {-0.9, 0.6, 0.25};
constexpr double GoldenBacklitBottomNormal[3] = {-0.6, 0.4, 0.7};
// 시선 반대로 기운 아래 법선(N·V < 0 — 아래 층 NoV saturate가 값을 바꾼다)이다.
constexpr double GoldenAwayBottomNormal[3] = {-0.8, 0.5, 0.2};
// Subsurface 뒷면 그림자 golden의 SSS 값이다.
constexpr double GoldenShadowedTransmission = 0.4;
// golden 허용(상대 — 두 계산 모두 double, 식 순서만 다르다)이다.
constexpr double GoldenTolerance = 1.0e-6;

struct GoldenCase {
    const char* name;
    uint32 cube;
    const double* light;
    double transmission;
    double expected[3];
    float sourceRadius = 0.0f;
    bool outOfRange = false;
    // 아래 법선 설정을 켜는 행의 아래 법선(없으면 꺼짐)이다.
    const double* bottomNormal = nullptr;
};

constexpr GoldenCase GoldenCases[] = {
    {"ClearCoat front",
     ShadingModelCubeClearCoat,
     GoldenFront,
     1.0,
     {2.678613616e-01, 7.241198034e-02, 7.241198034e-02}},
    {"Subsurface front",
     ShadingModelCubeSubsurface,
     GoldenFront,
     1.0,
     {4.255725074e-01, 2.780296636e-01, 2.297137715e-01}},
    {"Subsurface back",
     ShadingModelCubeSubsurface,
     GoldenBack,
     1.0,
     {1.939376006e-01, 6.464586688e-02, 4.309724459e-02}},
    {"Subsurface back shadowed",
     ShadingModelCubeSubsurface,
     GoldenBack,
     GoldenShadowedTransmission,
     {7.757504026e-02, 1.037403352e-02, 6.897615617e-03}},
    {"TwoSidedFoliage front",
     ShadingModelCubeTwoSidedFoliage,
     GoldenFront,
     1.0,
     {8.105051316e-02, 1.949325201e-01, 5.258001142e-02}},
    {"TwoSidedFoliage back",
     ShadingModelCubeTwoSidedFoliage,
     GoldenBack,
     1.0,
     {1.158910294e-01, 1.854256470e-01, 4.635641175e-02}},
    {"Cloth front",
     ShadingModelCubeCloth,
     GoldenFront,
     1.0,
     {1.168544845e-01, 1.132539681e-01, 2.058665062e-01}},
    {"ClearCoat front sphere",
     ShadingModelCubeClearCoat,
     GoldenFront,
     1.0,
     {4.885757781e-01, 3.199728765e-01, 3.199728765e-01},
     GoldenSourceRadius},
    {"ClearCoat grazing sphere",
     ShadingModelCubeClearCoat,
     GoldenGrazing,
     1.0,
     {1.048465258e-02, 1.549594305e-03, 1.549594305e-03},
     GoldenSourceRadius},
    {"Cloth front sphere",
     ShadingModelCubeCloth,
     GoldenFront,
     1.0,
     {1.164770961e-01, 1.128801864e-01, 2.054855110e-01},
     GoldenSourceRadius},
    {"ClearCoat out of range",
     ShadingModelCubeClearCoat,
     GoldenFront,
     1.0,
     {1.014394000e-01, 2.007158583e-02, 2.007158583e-02},
     0.0f,
     true},
    {"ClearCoat bottom normal front",
     ShadingModelCubeClearCoat,
     GoldenFront,
     1.0,
     {9.231282060e-02, 3.551913113e-02, 3.551913113e-02},
     0.0f,
     false,
     GoldenBottomNormal},
    {"ClearCoat bottom normal front sphere",
     ShadingModelCubeClearCoat,
     GoldenFront,
     1.0,
     {3.500322837e-01, 2.907331736e-01, 2.907331736e-01},
     GoldenSourceRadius,
     false,
     GoldenBottomNormal},
    {"ClearCoat bottom normal grazing sphere",
     ShadingModelCubeClearCoat,
     GoldenGrazing,
     1.0,
     {4.894420394e-02, 7.785845125e-03, 7.785845125e-03},
     GoldenSourceRadius,
     false,
     GoldenBottomNormal},
    {"ClearCoat bottom normal backlit sphere",
     ShadingModelCubeClearCoat,
     GoldenBacklit,
     1.0,
     {9.817616406e-02, 1.551135148e-02, 1.551135148e-02},
     GoldenSourceRadius,
     false,
     GoldenBacklitBottomNormal},
    {"ClearCoat bottom normal away sphere",
     ShadingModelCubeClearCoat,
     GoldenFront,
     1.0,
     {3.114704948e-01, 2.847022233e-01, 2.847022233e-01},
     GoldenSourceRadius,
     false,
     GoldenAwayBottomNormal},
};

// 대조 허용이다: CPU 참조(채널 2/255 + 2% — 24.5절과 같다), 두 경로(채널 8/255 + 2% — 32.3절 (b)),
// GBuffer D byte(±1 — 32.3절 (a)).
constexpr double ReferenceAbsoluteTolerance = 2.0 / 255.0;
constexpr double ReferenceRelativeTolerance = 0.02;
constexpr double PathAbsoluteTolerance = 8.0 / 255.0;
constexpr double PathRelativeTolerance = 0.02;
constexpr int32 CustomDataByteTolerance = 1;
// 큐브마다 대조해야 하는 안쪽 픽셀 수, 정면(광원 NoL 문턱 위)·스치는 각(NoV 문턱 아래)·뒷면 투과
// (directional NoL 문턱 아래, SSS 큐브) 픽셀 수 하한이다(공허한 통과 방지). 스치는 각은 전체 하한과
// ClearCoat·Cloth 큐브마다의 하한을 함께 본다(위층 Fresnel·sheen이 스치는 각에서 갈린다).
constexpr uint32 MinimumCubePixels = 200;
constexpr uint32 MinimumFrontPixels = 50;
// 장면 N(32.14절 RS9e1)에서 CPU 캡슐 기대값이 구 광원 기대값과 대조 허용보다 다른 픽셀 하한이다.
constexpr uint32 MinimumCapsuleChangedPixels = 256;
// 장면 이름을 넣은 검사 메시지 버퍼 크기다.
constexpr usize ShadingModelMessageCapacity = 192;
// 장면 L(32.12절 RS9d2): UE ThinTranslucent NoV 하한·F0 배율(0.08 × specular)·F90 배율(50 F0.g),
// 배경이 보인다고 볼 채널 합(× preExposure 장면 색)과 큐브마다 그 픽셀 하한이다.
constexpr double ThinNoVFloor = 1.0e-5;
constexpr double ThinDielectricF0Scale = 0.08;
constexpr double ThinF90Scale = 50.0;
constexpr double ThinBackdropVisible = 0.05;
constexpr uint32 ThinBackdropMinimumPixels = 200;
// 장면 M(32.13절 RS9d3a): UE 물 상수(셰이더 SingleLayerWater.rsh와 같다).
constexpr double WaterDielectricF0Scale = 0.08;
constexpr double WaterMaxF0 = 0.99;
constexpr double WaterColorScaleFade = 0.02;
constexpr double WaterExtinctionFloor = 1.0e-5;
constexpr double WaterSchlickK1 = 1.55;
constexpr double WaterSchlickK3 = 0.55;
constexpr uint32 MinimumGrazingPixels = 10;
constexpr uint32 MinimumCubeGrazingPixels = 3;
constexpr uint32 MinimumBackPixels = 50;
constexpr double FrontNoL = 0.5;
constexpr double GrazingNoV = 0.35;
constexpr double BackNoL = -0.2;
// 투과 대조(32.3절 (e))다: 픽셀은 directional 뒤(NoL < BackNoL)·point 앞(NoL > PointFrontNoL)이고
// 그림자 없는 directional 기여가 TransmissionMinimum보다 큰 곳이다. SSS 값 추정 s = 1 + (그림자
// 프레임 − 그림자 없는 프레임) ÷ 그림자 없는 directional 기여(채널 합)다. 밝기가 남음은 s 최댓값 >
// TransmissionVisible, 감쇠는 s 평균 < TransmissionMeanCeiling, 그림자 없는 프레임보다 밝지 않음은
// 차이가 참조 허용 안이다.
constexpr double PointFrontNoL = 0.2;
constexpr double TransmissionMinimum = 0.02;
constexpr double TransmissionVisible = 0.02;
constexpr double TransmissionMeanCeiling = 0.9;
constexpr uint32 MinimumTransmissionPixels = 30;
// 투과 색 수치 대조(32.3절 (e) — 리뷰 반영)다: 뒷면 픽셀(표면 항 0)의 그림자 directional 기여는
// f(y) = y × lerp(투과 색, subsurface 색, y)(TwoSidedFoliage는 y × 색)라, subsurface 색의 가장 큰
// 채널(그 채널에서 f가 단조)로 SSS 값 y를 이분법으로 풀고 세 채널을 CPU f(y)와 대조한다. 측정
// 기여는 그림자 프레임 − (그림자 없는 프레임 − CPU 그림자 없는 directional)이라 허용은 참조 허용 두
// 번 몫이다. y가 FitLowY 아래인 픽셀(lerp가 투과 색 쪽으로 기운 곳)이 큐브마다 MinimumFitLowPixels
// 이상이어야 한다(HSV 보정·투과 거리가 값에 들어간다).
constexpr uint32 TransmissionFitIterations = 48;
constexpr double TransmissionFitLowY = 0.5;
constexpr uint32 MinimumFitLowPixels = 10;
// GLES Deferred view에서 빠진 D 모델 그리기를 확인하는 픽셀은 Forward+ 색의 가장 큰 채널이 이 값을
// 넘는 곳이다(두 광원을 모두 등진 검은 면은 빠져도 배경과 구별되지 않는다). 그런 픽셀 수 하한은
// MinimumCubePixels다.
constexpr double SkippedDrawVisibleColor = 4.0 * PathAbsoluteTolerance;
// 겹침(f)마다 DefaultLit이 이긴 픽셀 수 하한이다.
constexpr uint32 MinimumOverlapPixels = 100;
// 출력할 첫 어긋남 수다.
constexpr uint32 PrintedMismatches = 3;
// 장면 J 그림자 프레임에서 "어두워진" 픽셀의 채널 합 차 문턱이다(32.10절 RS9b5a).
constexpr double EyeShadowDarkening = 0.02;
// 홍채 법선 설정의 차이 0 코드 byte(128/255)다.
constexpr uint8 EyeIrisNormalCenterByte = 128;
// 장면 H(32.4절 RS9a2b2)다: 아래 법선 = 위 법선이면 D z·a는 정확히 128이다(Encode(n, n) = 128/255).
// 출력 큐브는 z·a가 128에서 ShiftedCodeBytes보다 멀고, 아래 법선 켬 CPU 값이 끔 갈래와 참조 허용
// 두 배보다 크게 다른(아래 법선이 결과를 바꾸는) 안쪽 픽셀이 큐브마다 MinimumBottomShiftedPixels
// 이상이어야 한다(공허한 통과 방지).
constexpr uint8 ClearCoatBottomNormalCenterByte = 128;
constexpr int32 ShiftedCodeBytes = 4;
constexpr uint32 MinimumBottomShiftedPixels = 50;
// 장면 I profile 반사(32.6.13절 RS9b2a)다: atlas 이중 반사 열(Shared/SubsurfaceProfileLayout.h
// SubsurfaceDualSpecularColumn)과 Unorm16 해독 분모다. profile B 큐브는 CPU 이중 lobe와 단일 lobe의
// 차가 참조 허용보다 큰 안쪽 픽셀이 MinimumDualLobePixels 이상이어야 한다(공허한 통과 방지 —
// Deferred 대조가 단일 lobe로도 통과하지 않게).
constexpr usize SubsurfaceAtlasDualSpecularColumn = 5;
// 재합성 Tint 열(Shared/SubsurfaceProfileLayout.h SubsurfaceTintScaleColumn)이다.
constexpr uint32 SubsurfaceAtlasTintColumn = 0;
constexpr double ProfileAtlasUnormScale = 65535.0;
constexpr uint32 MinimumDualLobePixels = 50;
// 열 5 값이 이 값이면 lobe 배율이 1이다(값 × 최대 거칠기 2).
constexpr double UnitDualSpecularScale = 0.5;
// 장면 I 산란(32.6.13절 RS9b2b)이다: 재합성 뒤 색을 GPU 조명 pass readback에 CPU 재합성 식을 건
// 값과 대조하는 허용(half 반올림 두 번과 sRGB 해독 차 — 참조 허용보다 좁다)과, CPU 재합성 결과가
// 재합성 전 값과 참조 허용보다 다른 profile 픽셀 수 하한(공허한 통과 방지 — 저장 base color가
// 흰색에서 멀다)이다.
constexpr double RecombineAbsoluteTolerance = 1.0 / 512.0;
constexpr double RecombineRelativeTolerance = 0.005;
constexpr uint32 MinimumRecombineVisiblePixels = 50;
// 장면 I 반투명 profile 큐브(32.6.17절 RS9b2b3)다: GPU 두 view 차(Deferred − Forward+)와 CPU lobe
// 차(이중 − 단일)를 대조하는 허용이다(같은 셰이더·표면이라 공통 오차가 상쇄돼 half 반올림만
// 남는다 — 절대 1/512 + 두 값 가운데 큰 쪽 × half ULP 둘(2^-9)). CPU lobe 차가 절대 허용보다 큰
// 안쪽 픽셀이 MinimumDualLobePixels 이상이어야 한다.
constexpr double TranslucentLobeDeltaTolerance = 1.0 / 512.0;
constexpr double TranslucentLobeDeltaRelativeTolerance = 1.0 / 512.0;

// 세 값(x, y, z)의 단위 벡터다.
Vec3d Normalized(const double* value) noexcept {
    return Vec3d(value[0], value[1], value[2]).TryNormalize().Value();
}

double HalfAt(const Array<uint8>& bytes, usize pixel, uint32 channel) noexcept {
    uint16 half = 0;
    platform::MemoryCopy(&half, bytes.Data() + (pixel * 4 + channel) * sizeof(uint16),
                         sizeof(half));
    return Float16{half}.ToFloat();
}

Vec3d ColorAt(const Array<uint8>& bytes, usize pixel) noexcept {
    return Vec3d(HalfAt(bytes, pixel, 0), HalfAt(bytes, pixel, 1), HalfAt(bytes, pixel, 2));
}

double ChannelSum(const Vec3d& value) noexcept {
    return value.x + value.y + value.z;
}

Vec3 ToFloat(const Vec3d& value) noexcept {
    return Vec3(static_cast<float>(value.x), static_cast<float>(value.y),
                static_cast<float>(value.z));
}

Vec3d ToDouble(const Vec3& value) noexcept {
    return Vec3d(value.x, value.y, value.z);
}

// 표면의 GBuffer 인코딩 입력이다(법선은 픽셀 CPU 법선). 아래 법선은 설정이 켜졌을 때 표면 값,
// 아니면 픽셀 법선이다(셰이더 EvaluateMaterialClearCoatBottomNormal — 출력 없으면 픽셀 법선).
render::GBufferSurface EncodedSurface(const ReferenceSurface& surface,
                                      const Vec3d& normal) noexcept {
    render::GBufferSurface encoded;
    encoded.normal = ToFloat(normal);
    encoded.clearCoatBottomNormal =
        ToFloat(surface.clearCoatBottomNormalEnabled ? surface.clearCoatBottomNormal : normal);
    encoded.baseColor = ToFloat(surface.baseColor);
    encoded.metallic = static_cast<float>(surface.metallic);
    encoded.specular = static_cast<float>(surface.specular);
    encoded.roughness = static_cast<float>(surface.roughness);
    encoded.shadingModel = static_cast<uint32>(surface.shadingModel);
    encoded.subsurfaceColor = ToFloat(surface.subsurfaceColor);
    encoded.opacity = static_cast<float>(surface.opacity);
    encoded.customData0 = static_cast<float>(surface.customData0);
    encoded.customData1 = static_cast<float>(surface.customData1);
    encoded.irisPlaneNormalCode = Vec2(static_cast<float>(surface.irisPlaneNormalCode.x),
                                       static_cast<float>(surface.irisPlaneNormalCode.y));
    encoded.irisCausticCode = Vec2(static_cast<float>(surface.irisCausticCode.x),
                                   static_cast<float>(surface.irisCausticCode.y));
    return encoded;
}

// Deferred가 보는 표면(GBuffer 양자화 — DecodeGBuffer(EncodeGBuffer))과 그 법선·GBuffer AO다.
// 아래 법선 설정(surface.clearCoatBottomNormalEnabled)이 켜졌으면 아래 법선도 D z·a 왕복 값이다.
ReferenceSurface QuantizedSurface(const ReferenceSurface& surface, const Vec3d& normal,
                                  Vec3d& quantizedNormal, double& gbufferAo) noexcept {
    const bool bottomNormal = surface.clearCoatBottomNormalEnabled;
    const render::GBufferSurface stored =
        render::DecodeGBuffer(render::EncodeGBuffer(EncodedSurface(surface, normal),
                                                    {bottomNormal, surface.irisNormalEnabled}),
                              {bottomNormal, surface.irisNormalEnabled});
    ReferenceSurface out = surface;
    out.clearCoatBottomNormal = ToDouble(stored.clearCoatBottomNormal);
    out.baseColor = ToDouble(stored.baseColor);
    out.metallic = stored.metallic;
    out.specular = stored.specular;
    out.roughness = stored.roughness;
    out.subsurfaceColor = ToDouble(stored.subsurfaceColor);
    out.opacity = stored.opacity;
    out.customData0 = stored.customData0;
    out.customData1 = stored.customData1;
    out.irisPlaneNormalCode = Vec2d(stored.irisPlaneNormalCode.x, stored.irisPlaneNormalCode.y);
    out.irisCausticCode = Vec2d(stored.irisCausticCode.x, stored.irisCausticCode.y);
    quantizedNormal = ToDouble(stored.normal);
    gbufferAo = stored.ambientOcclusion;
    return out;
}

bool Within(const Vec3d& actual, const Vec3d& expected, double absolute, double relative) noexcept {
    for (uint32 channel = 0; channel < 3; ++channel) {
        if (!(math::Abs(actual[channel] - expected[channel]) <=
              absolute + relative * math::Abs(expected[channel]))) {
            return false;
        }
    }

    return true;
}

// 안쪽 픽셀(이웃 8 픽셀이 같은 큐브·같은 면)인가다.
bool Interior(const Array<ShadingModelPixel>& pixels, IntVec2 size, int32 x, int32 y) noexcept {
    if (x < 1 || y < 1 || x + 1 >= size.x || y + 1 >= size.y) {
        return false;
    }

    const uint32 id = pixels[static_cast<usize>(y) * size.x + x].id;
    if (id == ShadingModelSceneMiss) {
        return false;
    }

    for (int32 dy = -1; dy <= 1; ++dy) {
        for (int32 dx = -1; dx <= 1; ++dx) {
            if (pixels[static_cast<usize>(y + dy) * size.x + x + dx].id != id) {
                return false;
            }
        }
    }

    return true;
}

// 장면 색 알파가 기대와 다른가다(46.4절 HO1 — 불투명이 0, clear 배경이 1). 큐브 안쪽 픽셀은
// 0이어야 하고, 큐브 밖으로 분류된 픽셀(배경과 경계 1 픽셀 — ShadingModelSceneMiss)은 0이나 1이다.
bool SceneAlphaUnexpected(double alpha, bool cubeInterior) noexcept {
    return cubeInterior ? alpha != 0.0 : (alpha != 0.0 && alpha != 1.0);
}

// 픽셀이나 이웃 8 픽셀 가운데 큐브 cube의 픽셀이 있는가다(CPU 기하 — 경계 판정 여백).
bool NearCube(const Array<ShadingModelPixel>& pixels, IntVec2 size, int32 x, int32 y,
              uint32 cube) noexcept {
    for (int32 dy = -1; dy <= 1; ++dy) {
        for (int32 dx = -1; dx <= 1; ++dx) {
            const int32 nx = x + dx;
            const int32 ny = y + dy;
            if (nx < 0 || ny < 0 || nx >= size.x || ny >= size.y) {
                continue;
            }

            const uint32 id = pixels[static_cast<usize>(ny) * size.x + nx].id;
            if (id != ShadingModelSceneMiss && id / 8 == cube) {
                return true;
            }
        }
    }

    return false;
}

// 반투명 픽셀(늘 forward 조명 — 머티리얼 표면 그대로, 양자화 없음)의 CPU 직접광이다(모든 광원,
// 그림자 없음, × preExposure). dualLobe는 Deferred view다(32.6.13절 — 반투명 pass도 view 표지를
// 본다).
Vec3d ExpectedTranslucentDirect(const ShadingModelSceneReadback& run,
                                const ShadingModelPixel& pixel, const ReferenceSurface& surface,
                                bool dualLobe) noexcept {
    ReferenceSurface shaded = surface;
    shaded.subsurfaceProfileDualLobe = dualLobe;
    ReferenceLightingInputs inputs;
    inputs.subsurfaceTransmittanceDistance = run.view.subsurfaceTransmittanceDistance;
    inputs.rectAtlas = run.rectAtlasPresent ? &run.rectAtlas : nullptr;
    inputs.lightProfiles = run.lightProfilePresent
                               ? Span<const ReferenceLightProfile>(&run.lightProfile, 1)
                               : Span<const ReferenceLightProfile>();
    inputs.lightFunctions =
        run.lightFunctionsPresent
            ? Span<const ReferenceLightFunction>(run.lightFunctions, LightFunctionSceneSlotCount)
            : Span<const ReferenceLightFunction>();
    inputs.cameraLocation = run.view.cameraLocation;
    Vec3d total;
    for (uint32 light = 0; light < ShadingModelLightCount; ++light) {
        total =
            total + ReferenceLightContribution(shaded, pixel.position, pixel.normal, pixel.toCamera,
                                               run.lights[light], ReferenceLightShadow{}, inputs);
    }

    return total * run.view.preExposure;
}

// 표면 surface의 CPU 직접광 기여다(경로 0 Forward+ — 머티리얼 표면, 1 Deferred — GBuffer 양자화
// 표면). shadow는 모든 광원에 거는 그림자 값이다. 장면 H는 끔 갈래 표면을 넘긴다.
Vec3d ExpectedDirectOf(const ShadingModelSceneReadback& run, const ShadingModelPixel& pixel,
                       const ReferenceSurface& surface, uint32 path, uint32 lightMask,
                       const ReferenceLightShadow& shadow) noexcept {
    ReferenceSurface shaded = surface;
    Vec3d normal = pixel.normal;
    ReferenceLightingInputs inputs;
    inputs.subsurfaceTransmittanceDistance = run.view.subsurfaceTransmittanceDistance;
    inputs.rectAtlas = run.rectAtlasPresent ? &run.rectAtlas : nullptr;
    inputs.lightProfiles = run.lightProfilePresent
                               ? Span<const ReferenceLightProfile>(&run.lightProfile, 1)
                               : Span<const ReferenceLightProfile>();
    inputs.lightFunctions =
        run.lightFunctionsPresent
            ? Span<const ReferenceLightFunction>(run.lightFunctions, LightFunctionSceneSlotCount)
            : Span<const ReferenceLightFunction>();
    inputs.cameraLocation = run.view.cameraLocation;
    if (path == 1) {
        shaded = QuantizedSurface(surface, pixel.normal, normal, inputs.gbufferAmbientOcclusion);
    }

    // profile 반사는 Deferred view만 이중 lobe다(32.6.13절 RS9b2a — UE FORWARD_SHADING).
    shaded.subsurfaceProfileDualLobe = path == 1;

    Vec3d total;
    for (uint32 light = 0; light < ShadingModelLightCount; ++light) {
        if ((lightMask & (1u << light)) != 0) {
            total =
                total + ReferenceLightContribution(shaded, pixel.position, normal, pixel.toCamera,
                                                   run.lights[light], shadow, inputs);
        }
    }

    return total * run.view.preExposure;
}

// 산란 켬 Deferred view(32.6.13절 RS9b2b)의 CPU 조명 pass 값이다: GBuffer 양자화 표면, 이중 lobe,
// profile 픽셀은 base color 1(F0는 저장 base color)이다. lit은 장면 색(× preExposure), alpha는 산란
// 휘도(확산 몫 휘도 × preExposure — profile이 아니면 0), storedBaseColor는 재합성이 읽는 GBuffer
// base color, profile은 표면 규칙 뒤 모델이 SubsurfaceProfile인가다. 모든 광원·그림자 없음이다.
struct ScatterDirectExpected {
    Vec3d lit;
    double alpha = 0.0;
    Vec3d storedBaseColor;
    bool profile = false;
};

ScatterDirectExpected ExpectedScatterDirect(const ShadingModelSceneReadback& run,
                                            const ShadingModelPixel& pixel,
                                            const ReferenceSurface& surface) noexcept {
    ScatterDirectExpected expected;
    Vec3d normal = pixel.normal;
    ReferenceLightingInputs inputs;
    inputs.subsurfaceTransmittanceDistance = run.view.subsurfaceTransmittanceDistance;
    inputs.rectAtlas = run.rectAtlasPresent ? &run.rectAtlas : nullptr;
    inputs.lightProfiles = run.lightProfilePresent
                               ? Span<const ReferenceLightProfile>(&run.lightProfile, 1)
                               : Span<const ReferenceLightProfile>();
    inputs.lightFunctions =
        run.lightFunctionsPresent
            ? Span<const ReferenceLightFunction>(run.lightFunctions, LightFunctionSceneSlotCount)
            : Span<const ReferenceLightFunction>();
    inputs.cameraLocation = run.view.cameraLocation;
    ReferenceSurface shaded =
        QuantizedSurface(surface, pixel.normal, normal, inputs.gbufferAmbientOcclusion);
    shaded.subsurfaceProfileDualLobe = true;
    shaded.subsurfaceScatterAlbedo = true;
    expected.storedBaseColor = shaded.baseColor;
    expected.profile =
        ApplyReferenceSurfaceRules(shaded).shadingModel == ShadingModel::SubsurfaceProfile;
    Vec3d diffuse;
    Vec3d specular;
    for (uint32 light = 0; light < ShadingModelLightCount; ++light) {
        const ReferenceLightSplit split =
            ReferenceLightContributionSplit(shaded, pixel.position, normal, pixel.toCamera,
                                            run.lights[light], ReferenceLightShadow{}, inputs);
        diffuse = diffuse + split.diffuse;
        specular = specular + split.specular;
    }

    expected.lit = (diffuse + specular) * run.view.preExposure;
    expected.alpha = expected.profile ? ReferenceLuminance(diffuse) * run.view.preExposure : 0.0;
    return expected;
}

// 픽셀의 CPU 직접광 기여다(표면은 ShadingModelPixelSurface — 기본 그림자 없음).
Vec3d ExpectedDirect(const ShadingModelSceneReadback& run, const ShadingModelPixel& pixel,
                     uint32 path, uint32 lightMask,
                     const ReferenceLightShadow& shadow = ReferenceLightShadow{}) noexcept {
    return ExpectedDirectOf(run, pixel, ShadingModelPixelSurface(run, pixel), path, lightMask,
                            shadow);
}

double LightNoL(const ShadingModelSceneReadback& run, const ShadingModelPixel& pixel,
                uint32 light) noexcept {
    const render::RenderLightDesc& desc = run.lights[light];
    const Vec3d toLight = desc.kind == render::RenderLightKind::Directional
                              ? desc.direction
                              : (desc.position - pixel.position).TryNormalize().Value();
    return Dot(pixel.normal, toLight);
}

bool UsesTransmission(uint32 cube) noexcept {
    return cube == ShadingModelCubeSubsurface || cube == ShadingModelCubeTwoSidedFoliage;
}

double Channel(const Vec3d& value, uint32 channel) noexcept {
    return channel == 0 ? value.x : (channel == 1 ? value.y : value.z);
}

// 뒷면 픽셀의 그림자 directional 기여 measured에 맞는 SSS 값 y(표면·투과 그림자 모두 y)다. channel
// 위에서 y → 기여가 단조라 이분법으로 푼다(범위 밖이면 끝값).
double FitTransmissionShadow(const ShadingModelSceneReadback& run, const ShadingModelPixel& pixel,
                             uint32 path, uint32 channel, double measured) noexcept {
    const auto at = [&](double y) noexcept {
        return Channel(ExpectedDirect(run, pixel, path, 1u << ShadingModelLightDirectional,
                                      ReferenceLightShadow{y, y}),
                       channel);
    };
    double low = 0.0;
    double high = 1.0;
    if (measured <= at(low)) {
        return low;
    }

    if (measured >= at(high)) {
        return high;
    }

    for (uint32 iteration = 0; iteration < TransmissionFitIterations; ++iteration) {
        const double middle = 0.5 * (low + high);
        (at(middle) < measured ? low : high) = middle;
    }

    return 0.5 * (low + high);
}

void CheckCustomData(const char* label, const ShadingModelSceneReadback& run,
                     ShadingModelSceneCheck check) noexcept {
    const usize pixelCount = static_cast<usize>(run.size.x) * run.size.y;
    if (run.gbufferD.Size() != pixelCount * 4) {
        check(false, "the scene G Deferred GBuffer D reads back");
        return;
    }

    uint32 compared[ShadingModelCubeCount] = {};
    uint32 mismatches = 0;
    for (int32 y = 0; y < run.size.y; ++y) {
        for (int32 x = 0; x < run.size.x; ++x) {
            if (!Interior(run.pixels, run.size, x, y)) {
                continue;
            }

            const usize index = static_cast<usize>(y) * run.size.x + x;
            const ShadingModelPixel& pixel = run.pixels[index];
            const uint32 cube = pixel.id / 8;
            const render::GBufferTexels texels = render::EncodeGBuffer(
                EncodedSurface(ShadingModelPixelSurface(run, pixel), pixel.normal),
                {run.clearCoatBottomNormal});
            bool same = true;
            for (uint32 channel = 0; channel < 4; ++channel) {
                const int32 actual = run.gbufferD[index * 4 + channel];
                const int32 expected = texels.d[channel];
                same = same &&
                       math::Abs(static_cast<double>(actual - expected)) <= CustomDataByteTolerance;
            }

            ++compared[cube];
            if (!same && mismatches++ < PrintedMismatches) {
                printf(
                    "    %s scene G GBuffer D (%d, %d) cube %u = (%u, %u, %u, %u), expected (%u, "
                    "%u, %u, %u)\n",
                    label, x, y, cube, run.gbufferD[index * 4], run.gbufferD[index * 4 + 1],
                    run.gbufferD[index * 4 + 2], run.gbufferD[index * 4 + 3], texels.d[0],
                    texels.d[1], texels.d[2], texels.d[3]);
            }
        }
    }

    bool covered = true;
    for (uint32 cube = 0; cube < ShadingModelCubeCount; ++cube) {
        covered = covered && compared[cube] >= MinimumCubePixels;
    }

    if (!covered || mismatches != 0) {
        printf("    %s scene G GBuffer D: compared %u %u %u %u %u, mismatches %u\n", label,
               compared[0], compared[1], compared[2], compared[3], compared[4], mismatches);
    }

    check(covered, "scene G compares the GBuffer D of every cube over its interior");
    check(mismatches == 0, "scene G GBuffer D matches the CPU encoding (D models) and stays "
                           "cleared under DefaultLit (no D write)");
}

// 스치는 각에서 결과가 크게 갈리는 큐브다(ClearCoat 위층 Fresnel, Cloth sheen).
bool GrazingSensitive(uint32 cube) noexcept {
    return cube == ShadingModelCubeClearCoat || cube == ShadingModelCubeCloth;
}

// 직접광 프레임 대조(32.3절 (b)·(c))다. Forward+는 늘, Deferred는 형식이 D를 받을 때 CPU 참조와
// 대조한다. 받지 않으면(GLES) Deferred의 D 모델 픽셀이 Forward+와 다르고(그리기가 빠졌다)
// DefaultLit 픽셀은 CPU 참조와 같다.
void CheckDirect(const char* label, const ShadingModelSceneReadback& run,
                 ShadingModelSceneCheck check) noexcept {
    // 면 광원 장면(N·O — 32.14절)은 같은 큐브·대조에 point 자리 광원만 다르다. 메시지는 장면
    // 이름이다.
    const char* scene = ShadingModelSceneName(run);
    char message[ShadingModelMessageCapacity];
    uint32 compared[ShadingModelCubeCount] = {};
    uint32 front[ShadingModelCubeCount] = {};
    uint32 back[ShadingModelCubeCount] = {};
    uint32 grazing[ShadingModelCubeCount] = {};
    uint32 mismatches[2] = {};
    uint32 pathMismatches = 0;
    uint32 skippedDraws = 0;
    uint32 drawnDModels = 0;
    for (int32 y = 0; y < run.size.y; ++y) {
        for (int32 x = 0; x < run.size.x; ++x) {
            if (!Interior(run.pixels, run.size, x, y)) {
                continue;
            }

            const usize index = static_cast<usize>(y) * run.size.x + x;
            const ShadingModelPixel& pixel = run.pixels[index];
            const uint32 cube = pixel.id / 8;
            const bool dModel = cube < ShadingModelDModelCount;
            ++compared[cube];
            const double frontNoL = math::Max(LightNoL(run, pixel, ShadingModelLightDirectional),
                                              LightNoL(run, pixel, ShadingModelLightPoint));
            front[cube] += frontNoL > FrontNoL ? 1u : 0u;
            back[cube] += UsesTransmission(cube) &&
                                  LightNoL(run, pixel, ShadingModelLightDirectional) < BackNoL
                              ? 1u
                              : 0u;
            grazing[cube] += Dot(pixel.normal, pixel.toCamera) < GrazingNoV ? 1u : 0u;
            const Vec3d forward = ColorAt(run.directForward, index);
            const Vec3d deferred = ColorAt(run.directDeferred, index);
            const uint32 allLights = (1u << ShadingModelLightCount) - 1;
            const Vec3d emissive =
                ShadingModelPixelSurface(run, pixel).emissive * run.view.preExposure;
            const Vec3d expected[2] = {ExpectedDirect(run, pixel, 0, allLights) + emissive,
                                       ExpectedDirect(run, pixel, 1, allLights) + emissive};
            const Vec3d actual[2] = {forward, deferred};
            const bool deferredDrawn = run.deferredCustomData || !dModel;
            for (uint32 path = 0; path < 2; ++path) {
                if (path == 1 && !deferredDrawn) {
                    continue;
                }

                if (!Within(actual[path], expected[path], ReferenceAbsoluteTolerance,
                            ReferenceRelativeTolerance) &&
                    mismatches[path]++ < PrintedMismatches) {
                    printf("    %s %s %s (%d, %d) cube %u = (%.5f, %.5f, %.5f), CPU (%.5f, "
                           "%.5f, %.5f)\n",
                           label, scene, path == 0 ? "Forward+" : "Deferred", x, y, cube,
                           actual[path].x, actual[path].y, actual[path].z, expected[path].x,
                           expected[path].y, expected[path].z);
                }
            }

            if (deferredDrawn) {
                pathMismatches +=
                    Within(deferred, forward, PathAbsoluteTolerance, PathRelativeTolerance) ? 0u
                                                                                            : 1u;
            } else if (math::Max(forward.x, math::Max(forward.y, forward.z)) >
                       SkippedDrawVisibleColor) {
                ++drawnDModels;
                skippedDraws +=
                    Within(deferred, forward, PathAbsoluteTolerance, PathRelativeTolerance) ? 0u
                                                                                            : 1u;
            }
        }
    }

    uint32 grazingTotal = 0;
    bool covered = true;
    for (uint32 cube = 0; cube < ShadingModelCubeCount; ++cube) {
        grazingTotal += grazing[cube];
        covered = covered && compared[cube] >= MinimumCubePixels &&
                  front[cube] >= MinimumFrontPixels &&
                  (!UsesTransmission(cube) || back[cube] >= MinimumBackPixels) &&
                  (!GrazingSensitive(cube) || grazing[cube] >= MinimumCubeGrazingPixels);
    }

    covered = covered && grazingTotal >= MinimumGrazingPixels;
    printf("    %s %s direct: compared %u %u %u %u %u, front %u %u %u %u %u, back %u %u, "
           "grazing %u %u %u %u %u, mismatches %u/%u, path %u\n",
           label, scene, compared[0], compared[1], compared[2], compared[3], compared[4], front[0],
           front[1], front[2], front[3], front[4], back[ShadingModelCubeSubsurface],
           back[ShadingModelCubeTwoSidedFoliage], grazing[0], grazing[1], grazing[2], grazing[3],
           grazing[4], mismatches[0], mismatches[1], pathMismatches);
    snprintf(message, sizeof(message),
             "%s compares front, grazing and back-lit pixels of every cube", scene);
    check(covered, message);
    snprintf(message, sizeof(message), "%s Forward+ direct lighting matches the CPU BxDF reference",
             scene);
    check(mismatches[0] == 0, message);
    snprintf(message, sizeof(message),
             "%s Deferred direct lighting matches the CPU BxDF reference (GBuffer quantized "
             "surface)",
             scene);
    check(mismatches[1] == 0, message);
    snprintf(message, sizeof(message), "%s Forward+ and Deferred direct lighting match", scene);
    check(pathMismatches == 0, message);
    if (!run.deferredCustomData) {
        // 형식이 D를 받지 않으면(GLES — 결정 RN4) Deferred view는 D 모델을 그리지 않는다.
        printf("    %s %s Deferred skipped D model pixels %u of %u lit\n", label, scene,
               skippedDraws, drawnDModels);
        check(drawnDModels >= MinimumCubePixels && skippedDraws == drawnDModels,
              "scene G Deferred view skips the GBuffer D model draws on a format without GBuffer "
              "D (other draws are drawn)");
    }
}

// 투과 대조(32.3절 (e))다: 경로마다 SSS 큐브의 directional 뒷면 픽셀. 그림자 프레임도 두 경로가
// 서로 같다(채널 8/255 + 2% — Deferred가 D 모델을 그리는 형식만).
void CheckTransmission(const char* label, const ShadingModelSceneReadback& run,
                       ShadingModelSceneCheck check) noexcept {
    check(run.directionalShadowPlaced, "scene G places the directional shadow (CSM)");
    if (run.deferredCustomData) {
        uint32 compared = 0;
        uint32 differs = 0;
        for (int32 y = 0; y < run.size.y; ++y) {
            for (int32 x = 0; x < run.size.x; ++x) {
                if (!Interior(run.pixels, run.size, x, y)) {
                    continue;
                }

                const usize index = static_cast<usize>(y) * run.size.x + x;
                ++compared;
                differs += Within(ColorAt(run.shadowedDeferred, index),
                                  ColorAt(run.shadowedForward, index), PathAbsoluteTolerance,
                                  PathRelativeTolerance)
                               ? 0u
                               : 1u;
            }
        }

        printf("    %s scene G shadowed paths: compared %u, differs %u\n", label, compared,
               differs);
        check(compared >= MinimumCubePixels * ShadingModelCubeCount && differs == 0,
              "scene G shadowed Forward+ and Deferred match");
    }

    for (uint32 path = 0; path < 2; ++path) {
        if (path == 1 && !run.deferredCustomData) {
            continue;
        }

        const Array<uint8>& unshadowed = path == 0 ? run.directForward : run.directDeferred;
        const Array<uint8>& shadowed = path == 0 ? run.shadowedForward : run.shadowedDeferred;
        for (uint32 cube = ShadingModelCubeSubsurface; cube <= ShadingModelCubeTwoSidedFoliage;
             ++cube) {
            uint32 count = 0;
            uint32 brighter = 0;
            uint32 fitMismatches = 0;
            uint32 fitLow = 0;
            double largest = 0.0;
            double sum = 0.0;
            const Vec3d color = ShadingModelCubeSurface(cube).subsurfaceColor;
            const uint32 fitChannel =
                color.x >= color.y && color.x >= color.z ? 0u : (color.y >= color.z ? 1u : 2u);
            // 두께 중앙값을 몰라 두 번 돈다(첫 번째로 두께 평균을 얻는다).
            double thicknessSum = 0.0;
            for (int pass = 0; pass < 2; ++pass) {
                double thinSum = 0.0;
                double thickSum = 0.0;
                uint32 thin = 0;
                uint32 thick = 0;
                const double split = count > 0 ? thicknessSum / count : 0.0;
                for (int32 y = 0; y < run.size.y; ++y) {
                    for (int32 x = 0; x < run.size.x; ++x) {
                        if (!Interior(run.pixels, run.size, x, y)) {
                            continue;
                        }

                        const usize index = static_cast<usize>(y) * run.size.x + x;
                        const ShadingModelPixel& pixel = run.pixels[index];
                        if (pixel.id / 8 != cube ||
                            LightNoL(run, pixel, ShadingModelLightDirectional) >= BackNoL ||
                            LightNoL(run, pixel, ShadingModelLightPoint) <= PointFrontNoL) {
                            continue;
                        }

                        const Vec3d unshadowedDirectional =
                            ExpectedDirect(run, pixel, path, 1u << ShadingModelLightDirectional);
                        const double directional = ChannelSum(unshadowedDirectional);
                        if (!(directional > TransmissionMinimum)) {
                            continue;
                        }

                        const Vec3d before = ColorAt(unshadowed, index);
                        const Vec3d after = ColorAt(shadowed, index);
                        const double estimate =
                            1.0 + (ChannelSum(after) - ChannelSum(before)) / directional;
                        if (pass == 0) {
                            // 측정한 그림자 directional 기여로 y를 풀고 세 채널을 CPU와 대조한다.
                            const Vec3d measured = after - before + unshadowedDirectional;
                            const double fitted = FitTransmissionShadow(
                                run, pixel, path, fitChannel, Channel(measured, fitChannel));
                            const Vec3d predicted =
                                ExpectedDirect(run, pixel, path, 1u << ShadingModelLightDirectional,
                                               ReferenceLightShadow{fitted, fitted});
                            bool fits = true;
                            for (uint32 channel = 0; channel < 3; ++channel) {
                                const double allowed =
                                    2.0 * ReferenceAbsoluteTolerance +
                                    ReferenceRelativeTolerance *
                                        (math::Abs(Channel(predicted, channel)) +
                                         math::Abs(Channel(unshadowedDirectional, channel)));
                                fits = fits && math::Abs(Channel(measured, channel) -
                                                         Channel(predicted, channel)) <= allowed;
                            }

                            fitLow += fitted < TransmissionFitLowY ? 1u : 0u;
                            if (!fits && fitMismatches++ < PrintedMismatches) {
                                printf("    %s scene G %s transmission (%d, %d) cube %u y %.4f = "
                                       "(%.5f, %.5f, %.5f), CPU (%.5f, %.5f, %.5f)\n",
                                       label, path == 0 ? "Forward+" : "Deferred", x, y, cube,
                                       fitted, measured.x, measured.y, measured.z, predicted.x,
                                       predicted.y, predicted.z);
                            }

                            ++count;
                            thicknessSum += pixel.thickness;
                            largest = math::Max(largest, estimate);
                            sum += estimate;
                            brighter += Within(after, before, ReferenceAbsoluteTolerance,
                                               ReferenceRelativeTolerance) ||
                                                ChannelSum(after) <= ChannelSum(before)
                                            ? 0u
                                            : 1u;
                        } else if (pixel.thickness < split) {
                            thinSum += estimate;
                            ++thin;
                        } else {
                            thickSum += estimate;
                            ++thick;
                        }
                    }
                }

                if (pass == 1) {
                    const double thinMean = thin > 0 ? thinSum / thin : 0.0;
                    const double thickMean = thick > 0 ? thickSum / thick : 0.0;
                    const double mean = count > 0 ? sum / count : 1.0;
                    printf("    %s scene G %s transmission cube %u: %u pixels, largest %.4f, mean "
                           "%.4f, thin %.4f (%u), thick %.4f (%u), brighter %u, fitted low %u, "
                           "fit mismatches %u\n",
                           label, path == 0 ? "Forward+" : "Deferred", cube, count, largest, mean,
                           thinMean, thin, thickMean, thick, brighter, fitLow, fitMismatches);
                    check(fitMismatches == 0,
                          "scene G shadowed transmission color matches the CPU at the fitted "
                          "subsurface shadow value");
                    check(fitLow >= MinimumFitLowPixels,
                          "scene G transmission color fit covers strongly shadowed pixels");
                    check(count >= MinimumTransmissionPixels,
                          "scene G compares back-lit transmission pixels of each SSS cube");
                    check(largest > TransmissionVisible,
                          "scene G shadowed transmission keeps some back-face light");
                    check(mean < TransmissionMeanCeiling,
                          "scene G subsurface shadow attenuates the transmission");
                    check(brighter == 0,
                          "scene G shadowed transmission is never brighter than without shadows");
                    check(thin > 0 && thick > 0 && thinMean > thickMean,
                          "scene G transmission is darker where the light travels farther through "
                          "the cube");
                }
            }
        }
    }
}

bool SameProfileColor(const LinearColor& a, const LinearColor& b) noexcept {
    return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

// 두 profile 설정의 모든 칸이 같은가다(텍스트 원본의 같은 십진 값은 같은 float로 읽힌다).
bool SameProfileSettings(const material::SubsurfaceProfileSettings& a,
                         const material::SubsurfaceProfileSettings& b) noexcept {
    return SameProfileColor(a.surfaceAlbedo, b.surfaceAlbedo) &&
           SameProfileColor(a.meanFreePathColor, b.meanFreePathColor) &&
           a.meanFreePathDistance == b.meanFreePathDistance &&
           a.worldUnitScale == b.worldUnitScale && SameProfileColor(a.tint, b.tint) &&
           SameProfileColor(a.boundaryColorBleed, b.boundaryColorBleed) &&
           a.implementation == b.implementation && a.extinctionScale == b.extinctionScale &&
           a.normalScale == b.normalScale && a.distanceScale == b.distanceScale &&
           a.scatteringDistribution == b.scatteringDistribution && a.ior == b.ior &&
           a.roughness0 == b.roughness0 && a.roughness1 == b.roughness1 && a.lobeMix == b.lobeMix &&
           SameProfileColor(a.transmissionTintColor, b.transmissionTintColor);
}

// TestContent SP_SkinCustom(장면 I profile B)이 기본값에서 바꾼 칸이다(asset-new 인자와 같다).
constexpr LinearColor SkinCustomSurfaceAlbedo{0.7f, 0.5f, 0.4f, 1.0f};
constexpr LinearColor SkinCustomMeanFreePathColor{0.5f, 0.3f, 0.15f, 1.0f};
constexpr float SkinCustomMeanFreePathDistance = 0.4f;
constexpr LinearColor SkinCustomTint{0.6f, 0.5f, 0.4f, 1.0f};
constexpr float SkinCustomRoughness0 = 0.9f;
constexpr float SkinCustomRoughness1 = 1.6f;
constexpr float SkinCustomLobeMix = 0.6f;

// 장면 I profile(0 = A SP_SkinDefault — UE 기본 에셋 값, 1 = B SP_SkinCustom, 2 = T
// SP_Transmission)의 콘텐츠 정의 값이다.
material::SubsurfaceProfileSettings SubsurfaceProfileSceneSettings(uint32 profile) noexcept {
    material::SubsurfaceProfileSettings settings;
    if (profile == SubsurfaceProfileSceneTransmission) {
        settings.normalScale = SubsurfaceTransmissionProfileNormalScale;
    }

    if (profile == 1) {
        settings.surfaceAlbedo = SkinCustomSurfaceAlbedo;
        settings.meanFreePathColor = SkinCustomMeanFreePathColor;
        settings.meanFreePathDistance = SkinCustomMeanFreePathDistance;
        settings.tint = SkinCustomTint;
        settings.implementation = material::SubsurfaceImplementation::Separable;
        settings.roughness0 = SkinCustomRoughness0;
        settings.roughness1 = SkinCustomRoughness1;
        settings.lobeMix = SkinCustomLobeMix;
    }

    return settings;
}

} // namespace

uint32 SubsurfaceProfileCubeRow(const ShadingModelSceneReadback& run, uint32 cube) noexcept {
    switch (cube) {
    case SubsurfaceProfileCubeSkinDefault:
    case SubsurfaceProfileCubeBelowThreshold:
    case SubsurfaceProfileCubeTranslucent:
        return run.subsurfaceProfileRows[0];
    case SubsurfaceProfileCubeSkinCustom:
        return run.subsurfaceProfileRows[1];
    default:
        return 0;
    }
}

Vec4d SubsurfaceProfileAtlasTexel(const ShadingModelSceneReadback& run, uint32 row,
                                  uint32 column) noexcept {
    const usize rowValues = render::SubsurfaceAtlasRowValues;
    const uint32 clampedRow = row < run.subsurfaceAtlasHeight ? row : 0u;
    const usize first = clampedRow * rowValues + usize{column} * 4;
    if (run.subsurfaceAtlas.Size() < (first + 4) * sizeof(uint16)) {
        return Vec4d();
    }

    const bool unorm = run.subsurfaceAtlasFormat == graphics::PixelFormat::RGBA16Unorm;
    double values[4] = {};
    for (usize channel = 0; channel < 4; ++channel) {
        uint16 value = 0;
        platform::MemoryCopy(
            &value, run.subsurfaceAtlas.Data() + (first + channel) * sizeof(uint16), sizeof(value));
        values[channel] = unorm ? value / ProfileAtlasUnormScale : Float16{value}.ToFloat();
    }

    return Vec4d(values[0], values[1], values[2], values[3]);
}

namespace {

// atlas readback 행 row의 열 5(이중 반사 — Shared/SubsurfaceProfileLayout.h
// SubsurfaceDualSpecularColumn) xyz다.
Vec3d SubsurfaceProfileDualSpecularOf(const ShadingModelSceneReadback& run, uint32 row) noexcept {
    const Vec4d texel = SubsurfaceProfileAtlasTexel(
        run, row, static_cast<uint32>(SubsurfaceAtlasDualSpecularColumn));
    return Vec3d(texel.x, texel.y, texel.z);
}

// 이중 반사 값을 단일 lobe와 같게(두 lobe 배율 1 — 열 값 × 최대 거칠기 2, mix 0) 바꾼 표면이다
// (공허한 통과 방지 대조). R0 하한(0.02)보다 거친 표면에서만 단일 lobe와 같다 — 장면 I 큐브
// 거칠기는 그보다 크다(아래 static_assert).
static_assert(SubsurfaceProfileCubeRoughness > ReferenceSubsurfaceMinDualRoughness,
              "the unit dual specular surface equals a single lobe only above the R0 floor");
ReferenceSurface SingleLobeSurface(const ReferenceSurface& surface) noexcept {
    ReferenceSurface out = surface;
    out.subsurfaceProfileDualSpecular = Vec3d(UnitDualSpecularScale, UnitDualSpecularScale, 0.0);
    return out;
}

} // namespace

Vec3d ShadingModelColorAt(const Array<uint8>& bytes, usize pixel) noexcept {
    return ColorAt(bytes, pixel);
}

double ShadingModelAlphaAt(const Array<uint8>& bytes, usize pixel) noexcept {
    return HalfAt(bytes, pixel, 3);
}

ReferenceSurface ShadingModelQuantizedSurface(const ReferenceSurface& surface, const Vec3d& normal,
                                              Vec3d& quantizedNormal, double& gbufferAo) noexcept {
    return QuantizedSurface(surface, normal, quantizedNormal, gbufferAo);
}

ReferenceSurface ShadingModelCubeSurface(uint32 cube) noexcept {
    ReferenceSurface surface;
    switch (cube) {
    case ShadingModelCubeClearCoat:
        surface.shadingModel = ShadingModel::ClearCoat;
        surface.baseColor = Vec3d(0.6, 0.1, 0.1);
        surface.metallic = 0.5;
        surface.roughness = 0.6;
        surface.customData0 = 1.0;
        surface.customData1 = 0.1;
        break;
    case ShadingModelCubeSubsurface:
        surface.shadingModel = ShadingModel::Subsurface;
        surface.baseColor = Vec3d(0.7, 0.6, 0.5);
        surface.roughness = 0.5;
        surface.subsurfaceColor = Vec3d(0.9, 0.3, 0.2);
        surface.opacity = 0.5;
        break;
    case ShadingModelCubeTwoSidedFoliage:
        surface.shadingModel = ShadingModel::TwoSidedFoliage;
        surface.baseColor = Vec3d(0.2, 0.6, 0.1);
        surface.roughness = 0.6;
        surface.subsurfaceColor = Vec3d(0.5, 0.8, 0.2);
        surface.opacity = 0.6;
        break;
    case ShadingModelCubeCloth:
        surface.shadingModel = ShadingModel::Cloth;
        surface.baseColor = Vec3d(0.3, 0.3, 0.6);
        surface.roughness = 0.7;
        surface.subsurfaceColor = Vec3d(0.8, 0.7, 0.9);
        surface.customData0 = 0.8;
        break;
    default:
        // M_LitConstant(장면 E와 같은 DefaultLit — emissive 0.01).
        surface.baseColor = Vec3d(0.8, 0.5, 0.3);
        surface.metallic = 0.25;
        surface.roughness = 0.45;
        surface.emissive = Vec3d(0.01, 0.01, 0.01);
        surface.opacity = 0.0;
        break;
    }

    return surface;
}

ReferenceSurface ShadingModelPixelSurface(const ShadingModelSceneReadback& run,
                                          const ShadingModelPixel& pixel) noexcept {
    const uint32 cube = pixel.id / 8;
    if (run.kind == ShadingModelSceneKind::SubsurfaceProfile) {
        // profile 큐브(32.6.13절 RS9b2a): 이중 반사 값은 그 행의 atlas readback 열 5다(atlas는
        // CheckSubsurfaceProfileScene이 CPU 행과 bit로 대조한다). 문턱 큐브는 기준 규칙이
        // DefaultLit로 바꾼다.
        ReferenceSurface surface;
        surface.baseColor =
            Vec3d(SubsurfaceProfileCubeBaseColor[0], SubsurfaceProfileCubeBaseColor[1],
                  SubsurfaceProfileCubeBaseColor[2]);
        surface.roughness = SubsurfaceProfileCubeRoughness;
        surface.shadingModel = ShadingModel::SubsurfaceProfile;
        surface.opacity =
            cube == SubsurfaceProfileCubeBelowThreshold ? SubsurfaceProfileCubeThresholdOpacity
            : cube == SubsurfaceProfileCubeTranslucent  ? SubsurfaceProfileCubeTranslucentOpacity
                                                        : SubsurfaceProfileCubeOpacity;
        surface.subsurfaceProfileDualSpecular =
            SubsurfaceProfileDualSpecularOf(run, SubsurfaceProfileCubeRow(run, cube));
        return surface;
    }

    if (run.kind == ShadingModelSceneKind::Water) {
        // 물 큐브(32.13절 RS9d3a)다. BxDF는 DefaultLit이라 CPU 조명은 DefaultLit 표면이고 opacity는
        // 물 위 coverage다. 배경 큐브는 대조하지 않는다.
        ReferenceSurface surface;
        if (cube >= WaterCubeBackdropCount) {
            surface.baseColor =
                Vec3d(WaterCubeBaseColor[0], WaterCubeBaseColor[1], WaterCubeBaseColor[2]);
            surface.roughness = WaterCubeRoughness;
            surface.opacity = WaterCubeCoverage;
        }

        return surface;
    }

    if (run.kind == ShadingModelSceneKind::ThinTranslucent) {
        // ThinTranslucent 큐브(32.12절 RS9d2)다. BxDF는 DefaultLit이라 CPU 조명은 DefaultLit
        // 표면이다. 배경 큐브는 대조하지 않는다(배경 색은 GPU readback).
        ReferenceSurface surface;
        if (cube >= ThinCubeBackdropCount) {
            surface.baseColor =
                Vec3d(ThinCubeBaseColor[0], ThinCubeBaseColor[1], ThinCubeBaseColor[2]);
            surface.roughness = ThinCubeRoughness;
            surface.opacity = ThinCubeTopCoverage;
        }

        return surface;
    }

    if (run.kind == ShadingModelSceneKind::Hair) {
        // Hair 큐브(32.11절 RS9c)다: metallic = Scatter, customData0 = Backlit, specular 기본 0.5.
        ReferenceSurface surface;
        surface.baseColor = Vec3d(HairCubeBaseColor[0], HairCubeBaseColor[1], HairCubeBaseColor[2]);
        surface.metallic = HairCubeScatter[cube];
        surface.roughness = HairCubeRoughness[cube];
        surface.shadingModel = ShadingModel::Hair;
        surface.customData0 = HairCubeBacklit;
        return surface;
    }

    if (run.kind == ShadingModelSceneKind::Eye) {
        // Eye 큐브(32.10절 RS9b5a)다. TangentOutput 출력 큐브의 IrisPlaneNormal 코드는 정규화한
        // 출력의 팔면체 코드(Forward+ float 그대로, Deferred는 D 양자화 — QuantizedSurface)다.
        ReferenceSurface surface;
        surface.baseColor = Vec3d(EyeCubeBaseColor[0], EyeCubeBaseColor[1], EyeCubeBaseColor[2]);
        surface.roughness = EyeCubeRoughness;
        surface.shadingModel = ShadingModel::Eye;
        surface.customData0 = EyeCubeIrisMask;
        surface.customData1 = EyeCubeIrisDistance;
        const Vec3d plane =
            Vec3d(EyeCubeIrisPlaneNormal[0], EyeCubeIrisPlaneNormal[1], EyeCubeIrisPlaneNormal[2])
                .NormalizedOr(Vec3d(0.0, 0.0, 0.0));
        if (run.irisNormal) {
            // 홍채 법선 설정(32.10.4절 RS9b5b): 픽셀 법선 기준 차이 코드, specular 0.25. 출력 없는
            // 큐브는 두 법선이 픽셀 법선이라 코드가 128/255다.
            surface.irisNormalEnabled = true;
            surface.specular = render::IrisNormalSpecular;
            Vec3d causticNormal = pixel.normal;
            Vec3d irisNormal = pixel.normal;
            if (cube == EyeCubeTangent) {
                const double t = EyeCubeIrisMask * EyeCubeIrisDistance;
                causticNormal =
                    (plane * (1.0 - t) + pixel.normal * -t).NormalizedOr(Vec3d(0.0, 0.0, 0.0));
                const Vec3d bitangent = Cross(pixel.normal, pixel.tangent);
                irisNormal = (pixel.tangent * EyeCubeIrisNormalTangent[0] +
                              bitangent * EyeCubeIrisNormalTangent[1] +
                              pixel.normal * EyeCubeIrisNormalTangent[2])
                                 .NormalizedOr(Vec3d(0.0, 0.0, 0.0));
            }

            surface.irisCausticCode = ReferenceIrisNormalCode(causticNormal, pixel.normal);
            surface.irisPlaneNormalCode = ReferenceIrisNormalCode(irisNormal, pixel.normal);
        } else if (cube == EyeCubeTangent) {
            surface.irisPlaneNormalCode = ReferenceOctahedralCode(plane);
        }

        return surface;
    }

    const bool clearCoatNormal = run.kind == ShadingModelSceneKind::ClearCoatNormal;
    ReferenceSurface surface =
        ShadingModelCubeSurface(clearCoatNormal ? ShadingModelCubeClearCoat : cube);
    if (!run.clearCoatBottomNormal || surface.shadingModel != ShadingModel::ClearCoat) {
        return surface;
    }

    surface.clearCoatBottomNormalEnabled = true;
    surface.clearCoatBottomNormal = pixel.normal;
    if (clearCoatNormal && cube == ClearCoatNormalCubeOutput) {
        const Vec3d bitangent = Cross(pixel.normal, pixel.tangent);
        surface.clearCoatBottomNormal = (pixel.tangent * ClearCoatNormalTangentBottom[0] +
                                         bitangent * ClearCoatNormalTangentBottom[1] +
                                         pixel.normal * ClearCoatNormalTangentBottom[2])
                                            .TryNormalize()
                                            .Value();
    }

    return surface;
}

uint32 ShadingModelSceneCubeCount(const ShadingModelSceneReadback& run) noexcept {
    switch (run.kind) {
    case ShadingModelSceneKind::ClearCoatNormal:
        return ClearCoatNormalCubeCount;
    case ShadingModelSceneKind::SubsurfaceProfile:
        return SubsurfaceProfileCubeCount;
    case ShadingModelSceneKind::Eye:
        return EyeCubeCount;
    case ShadingModelSceneKind::Hair:
        return HairCubeCount;
    case ShadingModelSceneKind::ThinTranslucent:
        return ThinCubeCount;
    case ShadingModelSceneKind::Water:
        return WaterCubeCount;
    default:
        return ShadingModelCubeCount;
    }
}

bool ShadingModelCubeUsesGBufferD(const ShadingModelSceneReadback& run, uint32 cube) noexcept {
    if (ShadingModelCubeTranslucent(run, cube)) {
        return false;
    }

    const bool shadingModelCubes =
        run.kind == ShadingModelSceneKind::ShadingModels ||
        run.kind == ShadingModelSceneKind::Capsule || run.kind == ShadingModelSceneKind::Rect ||
        run.kind == ShadingModelSceneKind::RectBarnDoor ||
        run.kind == ShadingModelSceneKind::RectTexture ||
        run.kind == ShadingModelSceneKind::RectTextureScaled ||
        run.kind == ShadingModelSceneKind::IesPoint || run.kind == ShadingModelSceneKind::Spot ||
        run.kind == ShadingModelSceneKind::IesSpot || run.kind == ShadingModelSceneKind::IesRect ||
        run.kind == ShadingModelSceneKind::LightFunctionPoint ||
        run.kind == ShadingModelSceneKind::LightFunctionSpot ||
        run.kind == ShadingModelSceneKind::LightFunctionRect ||
        run.kind == ShadingModelSceneKind::LightFunctionFade ||
        run.kind == ShadingModelSceneKind::LightFunctionIncompatible;
    return !shadingModelCubes || cube < ShadingModelDModelCount;
}

bool ShadingModelCubeTranslucent(const ShadingModelSceneReadback& run, uint32 cube) noexcept {
    return (run.kind == ShadingModelSceneKind::SubsurfaceProfile &&
            cube == SubsurfaceProfileCubeTranslucent) ||
           (run.kind == ShadingModelSceneKind::ThinTranslucent && cube >= ThinCubeBackdropCount);
}

const char* ShadingModelSceneName(const ShadingModelSceneReadback& run) noexcept {
    switch (run.kind) {
    case ShadingModelSceneKind::ClearCoatNormal:
        return "scene H";
    case ShadingModelSceneKind::SubsurfaceProfile:
        return "scene I";
    case ShadingModelSceneKind::Eye:
        return "scene J";
    case ShadingModelSceneKind::Hair:
        return "scene K";
    case ShadingModelSceneKind::ThinTranslucent:
        return "scene L";
    case ShadingModelSceneKind::Water:
        return "scene M";
    case ShadingModelSceneKind::Capsule:
        return "scene N";
    case ShadingModelSceneKind::Rect:
        return "scene O";
    case ShadingModelSceneKind::RectBarnDoor:
        return "scene O barn door";
    case ShadingModelSceneKind::RectTexture:
        return "scene O texture";
    case ShadingModelSceneKind::RectTextureScaled:
        return "scene O scaled texture";
    case ShadingModelSceneKind::IesPoint:
        return "scene P point";
    case ShadingModelSceneKind::Spot:
        return "scene P spot without IES";
    case ShadingModelSceneKind::IesSpot:
        return "scene P spot";
    case ShadingModelSceneKind::IesRect:
        return "scene P rect";
    case ShadingModelSceneKind::LightFunctionPoint:
        return "scene Q point";
    case ShadingModelSceneKind::LightFunctionSpot:
        return "scene Q spot";
    case ShadingModelSceneKind::LightFunctionRect:
        return "scene Q rect";
    case ShadingModelSceneKind::LightFunctionFade:
        return "scene Q fade";
    case ShadingModelSceneKind::LightFunctionIncompatible:
        return "scene Q incompatible";
    case ShadingModelSceneKind::ScreenSpaceReflections:
        return "scene R";
    case ShadingModelSceneKind::ContactShadows:
        return "scene T";
    case ShadingModelSceneKind::IndirectLighting:
        return "scene U";
    default:
        return "scene G";
    }
}

void CheckClearCoatNormalScene(const char* label, const ShadingModelSceneReadback& run,
                               ShadingModelSceneCheck check) noexcept {
    const usize pixelCount = static_cast<usize>(run.size.x) * run.size.y;
    const usize colorBytes = pixelCount * 4 * sizeof(uint16);
    const bool ready = run.present && run.kind == ShadingModelSceneKind::ClearCoatNormal &&
                       run.pixels.Size() == pixelCount && run.directForward.Size() == colorBytes &&
                       run.directDeferred.Size() == colorBytes &&
                       (!run.deferredCustomData || run.gbufferD.Size() == pixelCount * 4);
    check(ready, "scene H frames read back");
    if (!ready) {
        return;
    }

    check(run.clearCoatBottomNormal,
          "the scene H cook enables the clear coat bottom normal shader setting");
    check(run.deferredHasCustomData == run.deferredCustomData,
          "scene H Deferred view creates GBuffer D when the format takes it");
    uint32 compared[ClearCoatNormalCubeCount] = {};
    uint32 front[ClearCoatNormalCubeCount] = {};
    uint32 grazing[ClearCoatNormalCubeCount] = {};
    uint32 shifted[ClearCoatNormalCubeCount] = {};
    uint32 codeMismatches = 0;
    uint32 centerMismatches = 0;
    uint32 codeShifted = 0;
    uint32 mismatches[2] = {};
    uint32 pathMismatches = 0;
    uint32 offMismatches = 0;
    const uint32 allLights = (1u << ShadingModelLightCount) - 1;
    for (int32 y = 0; y < run.size.y; ++y) {
        for (int32 x = 0; x < run.size.x; ++x) {
            if (!Interior(run.pixels, run.size, x, y)) {
                continue;
            }

            const usize index = static_cast<usize>(y) * run.size.x + x;
            const ShadingModelPixel& pixel = run.pixels[index];
            const uint32 cube = pixel.id / 8;
            if (cube >= ClearCoatNormalCubeCount) {
                continue;
            }

            ++compared[cube];
            front[cube] += math::Max(LightNoL(run, pixel, ShadingModelLightDirectional),
                                     LightNoL(run, pixel, ShadingModelLightPoint)) > FrontNoL
                               ? 1u
                               : 0u;
            grazing[cube] += Dot(pixel.normal, pixel.toCamera) < GrazingNoV ? 1u : 0u;
            const ReferenceSurface surface = ShadingModelPixelSurface(run, pixel);
            if (run.deferredCustomData) {
                // (a) D가 CPU 인코딩(아래 법선 켬)과 ±1이다. 출력 없는 큐브의 z·a는 정확히 128이다.
                const render::GBufferTexels texels = render::EncodeGBuffer(
                    EncodedSurface(surface, pixel.normal), {run.clearCoatBottomNormal});
                const uint8* stored = run.gbufferD.Data() + index * 4;
                bool same = true;
                for (uint32 channel = 0; channel < 4; ++channel) {
                    same = same && math::Abs(static_cast<double>(
                                       static_cast<int32>(stored[channel]) - texels.d[channel])) <=
                                       CustomDataByteTolerance;
                }

                if (!same && codeMismatches++ < PrintedMismatches) {
                    printf("    %s scene H GBuffer D (%d, %d) cube %u = (%u, %u, %u, %u), expected "
                           "(%u, %u, %u, %u)\n",
                           label, x, y, cube, stored[0], stored[1], stored[2], stored[3],
                           texels.d[0], texels.d[1], texels.d[2], texels.d[3]);
                }

                const int32 shiftZ =
                    static_cast<int32>(stored[2]) - ClearCoatBottomNormalCenterByte;
                const int32 shiftA =
                    static_cast<int32>(stored[3]) - ClearCoatBottomNormalCenterByte;
                if (cube == ClearCoatNormalCubeNoOutput) {
                    centerMismatches += shiftZ != 0 || shiftA != 0 ? 1u : 0u;
                } else {
                    codeShifted += math::Abs(static_cast<double>(shiftZ)) > ShiftedCodeBytes ||
                                           math::Abs(static_cast<double>(shiftA)) > ShiftedCodeBytes
                                       ? 1u
                                       : 0u;
                }
            }

            // (b)(c) 두 경로가 CPU 참조(아래 법선 켬 — Deferred는 D z·a 왕복 아래 법선)와 같다.
            const Vec3d forward = ColorAt(run.directForward, index);
            const Vec3d deferred = ColorAt(run.directDeferred, index);
            const Vec3d emissive = surface.emissive * run.view.preExposure;
            const ReferenceLightShadow unshadowed;
            const Vec3d expected[2] = {
                ExpectedDirectOf(run, pixel, surface, 0, allLights, unshadowed) + emissive,
                ExpectedDirectOf(run, pixel, surface, 1, allLights, unshadowed) + emissive};
            const Vec3d actual[2] = {forward, deferred};
            for (uint32 path = 0; path < 2; ++path) {
                if (path == 1 && !run.deferredCustomData) {
                    continue;
                }

                if (!Within(actual[path], expected[path], ReferenceAbsoluteTolerance,
                            ReferenceRelativeTolerance) &&
                    mismatches[path]++ < PrintedMismatches) {
                    printf("    %s scene H %s (%d, %d) cube %u = (%.5f, %.5f, %.5f), CPU (%.5f, "
                           "%.5f, %.5f)\n",
                           label, path == 0 ? "Forward+" : "Deferred", x, y, cube, actual[path].x,
                           actual[path].y, actual[path].z, expected[path].x, expected[path].y,
                           expected[path].z);
                }
            }

            if (run.deferredCustomData) {
                pathMismatches +=
                    Within(deferred, forward, PathAbsoluteTolerance, PathRelativeTolerance) ? 0u
                                                                                            : 1u;
            }

            // 아래 법선을 끈 같은 표면(UE r.ClearCoatNormal 0 갈래)이다. 출력 큐브는 결과가 달라야
            // 하고, 출력 없는 큐브는 위층 Newton·아래 층 saturate 차이뿐이라 참조 허용 안이다.
            ReferenceSurface off = surface;
            off.clearCoatBottomNormalEnabled = false;
            const Vec3d offExpected =
                ExpectedDirectOf(run, pixel, off, 0, allLights, unshadowed) + emissive;
            shifted[cube] += Within(expected[0], offExpected, 2.0 * ReferenceAbsoluteTolerance,
                                    2.0 * ReferenceRelativeTolerance)
                                 ? 0u
                                 : 1u;
            if (cube == ClearCoatNormalCubeNoOutput) {
                offMismatches += Within(forward, offExpected, ReferenceAbsoluteTolerance,
                                        ReferenceRelativeTolerance)
                                     ? 0u
                                     : 1u;
            }
        }
    }

    printf("    %s scene H direct: compared %u %u, front %u %u, grazing %u %u, bottom shifted %u "
           "%u, D code %u/%u/%u, mismatches %u/%u, path %u, off %u\n",
           label, compared[0], compared[1], front[0], front[1], grazing[0], grazing[1], shifted[0],
           shifted[1], codeMismatches, centerMismatches, codeShifted, mismatches[0], mismatches[1],
           pathMismatches, offMismatches);
    bool covered = true;
    for (uint32 cube = 0; cube < ClearCoatNormalCubeCount; ++cube) {
        covered =
            covered && compared[cube] >= MinimumCubePixels && front[cube] >= MinimumFrontPixels;
    }

    covered = covered && grazing[ClearCoatNormalCubeOutput] >= MinimumCubeGrazingPixels;
    check(covered, "scene H compares front and grazing pixels of both cubes");
    if (run.deferredCustomData) {
        check(codeMismatches == 0,
              "scene H GBuffer D matches the CPU encoding with the bottom normal (z, a)");
        check(centerMismatches == 0,
              "scene H GBuffer D z and a are 128 without a bottom normal output");
        check(codeShifted >= MinimumCubePixels,
              "scene H GBuffer D z and a carry the bottom normal output");
        check(mismatches[1] == 0, "scene H Deferred direct lighting matches the CPU reference with "
                                  "the decoded bottom normal");
        check(pathMismatches == 0, "scene H Forward+ and Deferred direct lighting match");
    }

    check(mismatches[0] == 0,
          "scene H Forward+ direct lighting matches the CPU reference with the bottom normal");
    check(shifted[ClearCoatNormalCubeOutput] >= MinimumBottomShiftedPixels,
          "scene H bottom normal output visibly changes the direct lighting");
    check(offMismatches == 0, "scene H cube without a bottom normal output matches the CPU "
                              "reference without the setting within tolerance");
}

ThinTranslucentExpected ExpectedThinTranslucent(const ReferenceSurface& surface,
                                                const Vec3d& normal, const Vec3d& toCamera,
                                                const Vec3d& diffuse,
                                                const Vec3d& specular) noexcept {
    // UE ThinTranslucentCommon.ush:20–74, F_Schlick(F90 = saturate(50 F0.g)).
    const double noV = math::Clamp(math::Abs(Dot(normal, toCamera)) + ThinNoVFloor, 0.0, 1.0);
    const double pathLength = 1.0 / noV;
    const double f0 = ThinDielectricF0Scale * surface.specular;
    const double f90 = math::Clamp(ThinF90Scale * f0, 0.0, 1.0);
    const double fresnelWeight = platform::PlatformMath::Pow(1.0 - noV, 5.0);
    const double fresnel = f90 * fresnelWeight + (1.0 - fresnelWeight) * f0;
    const double top = surface.opacity;
    double mul[3] = {};
    double add[3] = {};
    for (uint32 channel = 0; channel < 3; ++channel) {
        const double bottom =
            platform::PlatformMath::Pow(ThinCubeTransmittance[channel], pathLength);
        const double transmittance = (1.0 - fresnel) * bottom * (1.0 - fresnel) * (1.0 - top);
        mul[channel] = 1.0 + (transmittance - 1.0) * ThinCubeSurfaceCoverage;
        add[channel] = ((diffuse[channel] + surface.emissive[channel]) * top + specular[channel]) *
                       ThinCubeSurfaceCoverage;
    }

    ThinTranslucentExpected expected;
    expected.mul = Vec3d(mul[0], mul[1], mul[2]);
    expected.add = Vec3d(add[0], add[1], add[2]);
    return expected;
}

// 결과 = add + mul × 배경(채널마다)이다.
Vec3d ThinTranslucentResult(const ThinTranslucentExpected& expected,
                            const Vec3d& background) noexcept {
    return Vec3d(expected.add.x + expected.mul.x * background.x,
                 expected.add.y + expected.mul.y * background.y,
                 expected.add.z + expected.mul.z * background.z);
}

void CheckThinTranslucentScene(const char* label, const ShadingModelSceneReadback& backdrop,
                               const ShadingModelSceneReadback& run,
                               ShadingModelSceneCheck check) noexcept {
    const usize pixelCount = static_cast<usize>(run.size.x) * run.size.y;
    const usize colorBytes = pixelCount * 4 * sizeof(uint16);
    const bool ready =
        run.present && backdrop.present && run.kind == ShadingModelSceneKind::ThinTranslucent &&
        run.size.x == backdrop.size.x && run.size.y == backdrop.size.y &&
        run.pixels.Size() == pixelCount && run.directForward.Size() == colorBytes &&
        run.directDeferred.Size() == colorBytes && backdrop.directForward.Size() == colorBytes &&
        backdrop.directDeferred.Size() == colorBytes;
    check(ready, "scene L frames read back");
    if (!ready) {
        return;
    }

    uint32 compared[ThinCubeCount] = {};
    uint32 backed[ThinCubeCount] = {};
    uint32 mismatches[2] = {};
    ReferenceLightingInputs inputs;
    for (int32 y = 0; y < run.size.y; ++y) {
        for (int32 x = 0; x < run.size.x; ++x) {
            if (!Interior(run.pixels, run.size, x, y)) {
                continue;
            }

            const usize index = static_cast<usize>(y) * run.size.x + x;
            const ShadingModelPixel& pixel = run.pixels[index];
            const uint32 cube = pixel.id / 8;
            if (cube < ThinCubeBackdropCount || cube >= ThinCubeCount) {
                continue;
            }

            ++compared[cube];
            const ReferenceSurface surface = ShadingModelPixelSurface(run, pixel);
            Vec3d diffuse;
            Vec3d specular;
            for (uint32 light = 0; light < ShadingModelLightCount; ++light) {
                const ReferenceLightSplit split = ReferenceLightContributionSplit(
                    surface, pixel.position, pixel.normal, pixel.toCamera, run.lights[light],
                    ReferenceLightShadow{}, inputs);
                diffuse = diffuse + split.diffuse;
                specular = specular + split.specular;
            }

            const ThinTranslucentExpected expected = ExpectedThinTranslucent(
                surface, pixel.normal, pixel.toCamera, diffuse * run.view.preExposure,
                specular * run.view.preExposure);
            const Array<uint8>* results[2] = {&run.directForward, &run.directDeferred};
            const Array<uint8>* backgrounds[2] = {&backdrop.directForward,
                                                  &backdrop.directDeferred};
            for (uint32 path = 0; path < 2; ++path) {
                const Vec3d background = ColorAt(*backgrounds[path], index);
                if (path == 0 && ChannelSum(background) > ThinBackdropVisible) {
                    ++backed[cube];
                }

                const Vec3d want = ThinTranslucentResult(expected, background);

                const Vec3d actual = ColorAt(*results[path], index);
                if (!Within(actual, want, ReferenceAbsoluteTolerance, ReferenceRelativeTolerance) &&
                    mismatches[path]++ < PrintedMismatches) {
                    printf("    %s scene L %s (%d, %d) cube %u = (%.5f, %.5f, %.5f), CPU (%.5f, "
                           "%.5f, %.5f), background (%.5f, %.5f, %.5f)\n",
                           label, path == 0 ? "Forward+" : "Deferred", x, y, cube, actual.x,
                           actual.y, actual.z, want.x, want.y, want.z, background.x, background.y,
                           background.z);
                }
            }
        }
    }

    printf("    %s scene L direct: compared %u %u, background %u %u, mismatches %u/%u\n", label,
           compared[ThinCubeStandard], compared[ThinCubeAfterDof], backed[ThinCubeStandard],
           backed[ThinCubeAfterDof], mismatches[0], mismatches[1]);
    check(compared[ThinCubeStandard] >= MinimumCubePixels &&
              compared[ThinCubeAfterDof] >= MinimumCubePixels,
          "scene L compares both ThinTranslucent cubes");
    check(backed[ThinCubeStandard] >= ThinBackdropMinimumPixels &&
              backed[ThinCubeAfterDof] >= ThinBackdropMinimumPixels,
          "scene L ThinTranslucent cubes cover a lit background");
    check(mismatches[0] == 0,
          "scene L Forward+ ThinTranslucent matches the CPU add and transmittance");
    check(mismatches[1] == 0,
          "scene L Deferred ThinTranslucent matches the CPU add and transmittance");
}

Vec3d ExpectedWaterVolume(const WaterVolumeExpectedInputs& inputs) noexcept {
    // UE SingleLayerWaterShading.ush:96–239(FULL 품질, 물 위 카메라, WaterVisibility = 1 −
    // coverage).
    const double specular = 0.5;
    const double f0 = WaterDielectricF0Scale * specular;
    const double ior = 2.0 / (1.0 - platform::PlatformMath::Sqrt(math::Min(f0, WaterMaxF0))) - 1.0;
    const double volumeDepth = math::Max(0.0, inputs.behindDepth - inputs.waterDepth);
    const double colorFade = math::Clamp(volumeDepth * WaterColorScaleFade, 0.0, 1.0);
    const double eta = 1.0 / ior;
    const double cosI = Dot(inputs.toCamera, inputs.normal);
    const double cosT2 = 1.0 - eta * eta * (1.0 - cosI * cosI);
    double sunPhase = 0.0;
    if (cosT2 >= 0.0) {
        const double cosT = -(cosI >= 0.0 ? 1.0 : -1.0) * platform::PlatformMath::Sqrt(cosT2);
        const Vec3d ray = inputs.normal * (eta * cosI + cosT) - inputs.toCamera * eta;
        const double g = WaterCubePhaseG;
        const double k = WaterSchlickK1 * g - WaterSchlickK3 * g * g * g;
        const double factor = 1.0 + k * Dot(inputs.sunDirection * -1.0, ray);
        sunPhase = (1.0 - k * k) / (4.0 * math::Pi<double> * factor * factor);
    }

    const double behindZ = inputs.waterZ * (inputs.behindDepth / inputs.waterDepth);
    const double distanceToTop = math::Max(0.0, inputs.waterZ - behindZ);
    const double isotropic = 1.0 / (4.0 * math::Pi<double>);
    const double visibility = 1.0 - WaterCubeCoverage;
    double result[3] = {};
    for (uint32 channel = 0; channel < 3; ++channel) {
        const double scattering = WaterCubeScattering[channel];
        const double extinction = scattering + WaterCubeAbsorption[channel];
        const double meanToLight = platform::PlatformMath::Exp(-distanceToTop * extinction);
        const double behind = inputs.behindColor[channel] * meanToLight / inputs.preExposure;
        const double transmittance = platform::PlatformMath::Exp(-extinction * volumeDepth);
        const double incoming = isotropic * inputs.ambientIlluminance[channel] +
                                sunPhase * inputs.sunIlluminance[channel];
        const double amount = math::Clamp(scattering * (1.0 - transmittance) /
                                              math::Max(extinction, WaterExtinctionFloor),
                                          0.0, 1.0);
        const double scattered = incoming * amount * (1.0 - inputs.envBrdf[channel]);
        const double colorScale = 1.0 + (WaterCubeColorScale[channel] - 1.0) * colorFade;
        result[channel] = visibility * (scattered + transmittance * behind * colorScale);
    }

    return Vec3d(result[0], result[1], result[2]);
}

void CheckWaterGBuffer(const char* label, const ShadingModelSceneReadback& run,
                       ShadingModelSceneCheck check) noexcept {
    const usize pixelCount = static_cast<usize>(run.size.x) * run.size.y;
    const bool ready = run.present && run.pixels.Size() == pixelCount &&
                       run.indirectGbufferA.Size() == pixelCount * 4 &&
                       run.indirectGbufferB.Size() == pixelCount * 4 &&
                       run.indirectGbufferC.Size() == pixelCount * 4;
    check(ready, "scene M Deferred GBuffer reads back");
    if (!ready) {
        return;
    }

    uint32 compared = 0;
    uint32 mismatches = 0;
    for (int32 y = 0; y < run.size.y; ++y) {
        for (int32 x = 0; x < run.size.x; ++x) {
            if (!Interior(run.pixels, run.size, x, y)) {
                continue;
            }

            const usize index = static_cast<usize>(y) * run.size.x + x;
            const ShadingModelPixel& pixel = run.pixels[index];
            const uint32 cube = pixel.id / 8;
            if (cube < WaterCubeBackdropCount || cube >= WaterCubeCount) {
                continue;
            }

            ReferenceSurface surface = ShadingModelPixelSurface(run, pixel);
            surface.shadingModel = ShadingModel::SingleLayerWater;
            const render::GBufferTexels texels =
                render::EncodeGBuffer(EncodedSurface(surface, pixel.normal), {});
            // A는 RGB10A2(10-bit 칸 ±1 — 법선 팔면체·per-object), B·C는 8-bit(±1)다.
            uint32 storedA = 0;
            platform::MemoryCopy(&storedA, run.indirectGbufferA.Data() + index * 4, 4);
            const uint8* storedB = run.indirectGbufferB.Data() + index * 4;
            const uint8* storedC = run.indirectGbufferC.Data() + index * 4;
            bool same = true;
            for (uint32 field = 0; field < 4; ++field) {
                const uint32 shift = field * 10;
                const uint32 mask = field == 3 ? 0x3u : 0x3FFu;
                same = same && math::Abs(static_cast<int32>((storedA >> shift) & mask) -
                                         static_cast<int32>((texels.a >> shift) & mask)) <=
                                   CustomDataByteTolerance;
            }

            for (uint32 channel = 0; channel < 4; ++channel) {
                same = same &&
                       math::Abs(static_cast<int32>(storedB[channel]) - texels.b[channel]) <=
                           CustomDataByteTolerance &&
                       math::Abs(static_cast<int32>(storedC[channel]) - texels.c[channel]) <=
                           CustomDataByteTolerance;
            }

            ++compared;
            if (!same && mismatches++ < PrintedMismatches) {
                printf("    %s scene M GBuffer (%d, %d) cube %u A 0x%08x B (%u, %u, %u, %u) C (%u, "
                       "%u, "
                       "%u, %u), expected A 0x%08x B (%u, %u, %u, %u) C (%u, %u, %u, %u)\n",
                       label, x, y, cube, storedA, storedB[0], storedB[1], storedB[2], storedB[3],
                       storedC[0], storedC[1], storedC[2], storedC[3], texels.a, texels.b[0],
                       texels.b[1], texels.b[2], texels.b[3], texels.c[0], texels.c[1], texels.c[2],
                       texels.c[3]);
            }
        }
    }

    printf("    %s scene M GBuffer: compared %u, mismatches %u\n", label, compared, mismatches);
    check(compared >= MinimumCubePixels && mismatches == 0,
          "scene M Deferred GBuffer A, B and C match the CPU SingleLayerWater encoding");
}

Vec3d ShadingModelPixelNormal(const ShadingModelSceneReadback& run,
                              const ShadingModelPixel& pixel) noexcept {
    const uint32 cube = pixel.id / 8;
    if (run.kind != ShadingModelSceneKind::Hair || cube >= HairCubeCount) {
        return pixel.normal;
    }

    const Vec3d bitangent = Cross(pixel.normal, pixel.tangent);
    return (pixel.tangent * HairCubeTangent[cube][0] + bitangent * HairCubeTangent[cube][1] +
            pixel.normal * HairCubeTangent[cube][2])
        .NormalizedOr(pixel.normal);
}

void CheckHairScene(const char* label, const ShadingModelSceneReadback& run,
                    ShadingModelSceneCheck check) noexcept {
    const usize pixelCount = static_cast<usize>(run.size.x) * run.size.y;
    const usize colorBytes = pixelCount * 4 * sizeof(uint16);
    const bool ready =
        run.present && run.kind == ShadingModelSceneKind::Hair && run.pixels.Size() == pixelCount &&
        run.directForward.Size() == colorBytes && run.directDeferred.Size() == colorBytes &&
        run.shadowedForward.Size() == colorBytes && run.shadowedDeferred.Size() == colorBytes &&
        (!run.deferredCustomData || run.gbufferD.Size() == pixelCount * 4);
    check(ready, "scene K frames read back");
    if (!ready) {
        return;
    }

    check(run.deferredHasCustomData == run.deferredCustomData,
          "scene K Deferred view creates GBuffer D when the format takes it");
    uint32 compared[HairCubeCount] = {};
    uint32 codeMismatches = 0;
    uint32 mismatches[2] = {};
    uint32 pathMismatches = 0;
    uint32 shadowedPathMismatches = 0;
    uint32 darkened = 0;
    uint32 lit = 0;
    const uint32 allLights = (1u << ShadingModelLightCount) - 1;
    for (int32 y = 0; y < run.size.y; ++y) {
        for (int32 x = 0; x < run.size.x; ++x) {
            if (!Interior(run.pixels, run.size, x, y)) {
                continue;
            }

            const usize index = static_cast<usize>(y) * run.size.x + x;
            ShadingModelPixel pixel = run.pixels[index];
            const uint32 cube = pixel.id / 8;
            if (cube >= HairCubeCount) {
                continue;
            }

            ++compared[cube];
            // 셰이딩 법선은 hair tangent다(머티리얼 normal 입력 — GBuffer A·D xy가 이 값).
            pixel.normal = ShadingModelPixelNormal(run, run.pixels[index]);
            const ReferenceSurface surface = ShadingModelPixelSurface(run, pixel);
            if (run.deferredCustomData) {
                const render::GBufferTexels texels =
                    render::EncodeGBuffer(EncodedSurface(surface, pixel.normal), {});
                const uint8* stored = run.gbufferD.Data() + index * 4;
                bool same = true;
                for (uint32 channel = 0; channel < 4; ++channel) {
                    same = same && math::Abs(static_cast<double>(
                                       static_cast<int32>(stored[channel]) - texels.d[channel])) <=
                                       CustomDataByteTolerance;
                }

                if (!same && codeMismatches++ < PrintedMismatches) {
                    printf("    %s scene K GBuffer D (%d, %d) cube %u = (%u, %u, %u, %u), expected "
                           "(%u, %u, %u, %u)\n",
                           label, x, y, cube, stored[0], stored[1], stored[2], stored[3],
                           texels.d[0], texels.d[1], texels.d[2], texels.d[3]);
                }
            }

            const Vec3d forward = ColorAt(run.directForward, index);
            const Vec3d deferred = ColorAt(run.directDeferred, index);
            const ReferenceLightShadow unshadowed;
            const Vec3d expected[2] = {
                ExpectedDirectOf(run, pixel, surface, 0, allLights, unshadowed),
                ExpectedDirectOf(run, pixel, surface, 1, allLights, unshadowed)};
            lit += ChannelSum(expected[0]) > EyeShadowDarkening ? 1u : 0u;
            const Vec3d actual[2] = {forward, deferred};
            for (uint32 path = 0; path < 2; ++path) {
                if (path == 1 && !run.deferredCustomData) {
                    continue;
                }

                if (!Within(actual[path], expected[path], ReferenceAbsoluteTolerance,
                            ReferenceRelativeTolerance) &&
                    mismatches[path]++ < PrintedMismatches) {
                    printf("    %s scene K %s (%d, %d) cube %u = (%.5f, %.5f, %.5f), CPU (%.5f, "
                           "%.5f, %.5f)\n",
                           label, path == 0 ? "Forward+" : "Deferred", x, y, cube, actual[path].x,
                           actual[path].y, actual[path].z, expected[path].x, expected[path].y,
                           expected[path].z);
                }
            }

            if (run.deferredCustomData) {
                pathMismatches +=
                    Within(deferred, forward, PathAbsoluteTolerance, PathRelativeTolerance) ? 0u
                                                                                            : 1u;
                shadowedPathMismatches += Within(ColorAt(run.shadowedDeferred, index),
                                                 ColorAt(run.shadowedForward, index),
                                                 PathAbsoluteTolerance, PathRelativeTolerance)
                                              ? 0u
                                              : 1u;
            }

            darkened += ChannelSum(forward) - ChannelSum(ColorAt(run.shadowedForward, index)) >
                                EyeShadowDarkening
                            ? 1u
                            : 0u;
        }
    }

    printf("    %s scene K direct: compared %u %u, lit %u, D code %u, mismatches %u/%u, path %u, "
           "shadowed path %u, darkened %u\n",
           label, compared[0], compared[1], lit, codeMismatches, mismatches[0], mismatches[1],
           pathMismatches, shadowedPathMismatches, darkened);
    check(compared[0] >= MinimumCubePixels && compared[1] >= MinimumCubePixels &&
              lit >= MinimumFrontPixels,
          "scene K compares lit pixels of both Hair cubes");
    if (run.deferredCustomData) {
        check(codeMismatches == 0, "scene K GBuffer D matches the CPU Hair encoding");
        check(mismatches[1] == 0,
              "scene K Deferred direct lighting matches the CPU Hair reference");
        check(pathMismatches == 0, "scene K Forward+ and Deferred direct lighting match");
        check(shadowedPathMismatches == 0,
              "scene K Forward+ and Deferred shadowed lighting match (SSS shadow density 1)");
    }

    check(mismatches[0] == 0, "scene K Forward+ direct lighting matches the CPU Hair reference");
    check(darkened >= MinimumFrontPixels, "scene K shadows darken the Hair lighting");
}

void CheckEyeScene(const char* label, const ShadingModelSceneReadback& run,
                   ShadingModelSceneCheck check) noexcept {
    const usize pixelCount = static_cast<usize>(run.size.x) * run.size.y;
    const usize colorBytes = pixelCount * 4 * sizeof(uint16);
    const bool ready =
        run.present && run.kind == ShadingModelSceneKind::Eye && run.pixels.Size() == pixelCount &&
        run.directForward.Size() == colorBytes && run.directDeferred.Size() == colorBytes &&
        run.shadowedForward.Size() == colorBytes && run.shadowedDeferred.Size() == colorBytes &&
        (!run.deferredCustomData || run.gbufferD.Size() == pixelCount * 4);
    check(ready, "scene J frames read back");
    if (!ready) {
        return;
    }

    check(run.deferredHasCustomData == run.deferredCustomData,
          "scene J Deferred view creates GBuffer D when the format takes it");
    uint32 compared[EyeCubeCount] = {};
    uint32 front[EyeCubeCount] = {};
    uint32 codeMismatches = 0;
    uint32 zeroCodeMismatches = 0;
    uint32 mismatches[2] = {};
    uint32 pathMismatches = 0;
    uint32 shadowedPathMismatches = 0;
    uint32 darkened = 0;
    const uint32 allLights = (1u << ShadingModelLightCount) - 1;
    for (int32 y = 0; y < run.size.y; ++y) {
        for (int32 x = 0; x < run.size.x; ++x) {
            if (!Interior(run.pixels, run.size, x, y)) {
                continue;
            }

            const usize index = static_cast<usize>(y) * run.size.x + x;
            const ShadingModelPixel& pixel = run.pixels[index];
            const uint32 cube = pixel.id / 8;
            if (cube >= EyeCubeCount) {
                continue;
            }

            ++compared[cube];
            front[cube] += math::Max(LightNoL(run, pixel, ShadingModelLightDirectional),
                                     LightNoL(run, pixel, ShadingModelLightPoint)) > FrontNoL
                               ? 1u
                               : 0u;
            const ReferenceSurface surface = ShadingModelPixelSurface(run, pixel);
            if (run.deferredCustomData) {
                // (a) D g·b·a가 CPU 인코딩과 ±1이다(r은 profile 행 — 장면 I가 대조한다). 출력 없는
                // 큐브의 g·b는 정확히 0이다.
                const render::GBufferTexels texels =
                    render::EncodeGBuffer(EncodedSurface(surface, pixel.normal),
                                          {run.clearCoatBottomNormal, run.irisNormal});
                const uint8* stored = run.gbufferD.Data() + index * 4;
                bool same = true;
                for (uint32 channel = 1; channel < 4; ++channel) {
                    same = same && math::Abs(static_cast<double>(
                                       static_cast<int32>(stored[channel]) - texels.d[channel])) <=
                                       CustomDataByteTolerance;
                }

                if (!same && codeMismatches++ < PrintedMismatches) {
                    printf("    %s scene J GBuffer D (%d, %d) cube %u = (%u, %u, %u, %u), expected "
                           "(-, %u, %u, %u)\n",
                           label, x, y, cube, stored[0], stored[1], stored[2], stored[3],
                           texels.d[1], texels.d[2], texels.d[3]);
                }

                // 출력 없는 큐브의 g·b는 끄면 0, 켜면(차이 0) 128이다.
                const uint8 noOutputCode = run.irisNormal ? EyeIrisNormalCenterByte : uint8{0};
                if (cube == EyeCubeNoTangent) {
                    zeroCodeMismatches +=
                        stored[1] != noOutputCode || stored[2] != noOutputCode ? 1u : 0u;
                }
            }

            // (b) 두 경로가 CPU 참조(Deferred는 D 양자화 표면)와 같다. 산란 끔 view라 base color는
            // 실제 값이다.
            const Vec3d forward = ColorAt(run.directForward, index);
            const Vec3d deferred = ColorAt(run.directDeferred, index);
            const ReferenceLightShadow unshadowed;
            const Vec3d expected[2] = {
                ExpectedDirectOf(run, pixel, surface, 0, allLights, unshadowed),
                ExpectedDirectOf(run, pixel, surface, 1, allLights, unshadowed)};
            const Vec3d actual[2] = {forward, deferred};
            for (uint32 path = 0; path < 2; ++path) {
                if (path == 1 && !run.deferredCustomData) {
                    continue;
                }

                if (!Within(actual[path], expected[path], ReferenceAbsoluteTolerance,
                            ReferenceRelativeTolerance) &&
                    mismatches[path]++ < PrintedMismatches) {
                    printf("    %s scene J %s (%d, %d) cube %u = (%.5f, %.5f, %.5f), CPU (%.5f, "
                           "%.5f, %.5f)\n",
                           label, path == 0 ? "Forward+" : "Deferred", x, y, cube, actual[path].x,
                           actual[path].y, actual[path].z, expected[path].x, expected[path].y,
                           expected[path].z);
                }
            }

            if (run.deferredCustomData) {
                pathMismatches +=
                    Within(deferred, forward, PathAbsoluteTolerance, PathRelativeTolerance) ? 0u
                                                                                            : 1u;
                const Vec3d shadowedForward = ColorAt(run.shadowedForward, index);
                const Vec3d shadowedDeferred = ColorAt(run.shadowedDeferred, index);
                shadowedPathMismatches += Within(shadowedDeferred, shadowedForward,
                                                 PathAbsoluteTolerance, PathRelativeTolerance)
                                              ? 0u
                                              : 1u;
            }

            // (c) 그림자 프레임은 그림자 없는 프레임보다 밝지 않고, 일부 픽셀은 확실히 어둡다(Eye
            // 확산은 투과 몫이라 SSS 그림자 — density 1 — 를 받는다).
            const Vec3d shadowed = ColorAt(run.shadowedForward, index);
            darkened += ChannelSum(forward) - ChannelSum(shadowed) > EyeShadowDarkening ? 1u : 0u;
        }
    }

    printf("    %s scene J direct: compared %u %u, front %u %u, D code %u/%u, mismatches %u/%u, "
           "path %u, shadowed path %u, darkened %u\n",
           label, compared[0], compared[1], front[0], front[1], codeMismatches, zeroCodeMismatches,
           mismatches[0], mismatches[1], pathMismatches, shadowedPathMismatches, darkened);
    bool covered = true;
    for (uint32 cube = 0; cube < EyeCubeCount; ++cube) {
        covered =
            covered && compared[cube] >= MinimumCubePixels && front[cube] >= MinimumFrontPixels;
    }

    check(covered, "scene J compares front pixels of both Eye cubes");
    if (run.deferredCustomData) {
        check(codeMismatches == 0, "scene J GBuffer D matches the CPU Eye encoding");
        check(zeroCodeMismatches == 0,
              "scene J GBuffer D iris plane normal code is 0 without a TangentOutput output");
        check(mismatches[1] == 0, "scene J Deferred direct lighting matches the CPU Eye reference");
        check(pathMismatches == 0, "scene J Forward+ and Deferred direct lighting match");
        check(shadowedPathMismatches == 0,
              "scene J Forward+ and Deferred shadowed lighting match (SSS shadow density 1)");
    }

    check(mismatches[0] == 0, "scene J Forward+ direct lighting matches the CPU Eye reference");
    check(darkened >= MinimumFrontPixels, "scene J shadows darken the Eye diffuse");
}

void CheckSubsurfaceProfileScene(const char* label, const ShadingModelSceneReadback& run,
                                 ShadingModelSceneCheck check) noexcept {
    const usize pixelCount = static_cast<usize>(run.size.x) * run.size.y;
    const usize colorBytes = pixelCount * 4 * sizeof(uint16);
    const usize rowBytes = render::SubsurfaceAtlasRowValues * sizeof(uint16);
    const bool targets =
        !run.deferredCustomData ||
        (run.gbufferD.Size() == pixelCount * 4 && run.indirectGbufferB.Size() == pixelCount * 4 &&
         run.indirectGbufferD.Size() == pixelCount * 4 &&
         run.directScatterLit.Size() == colorBytes && run.directScatterFinal.Size() == colorBytes &&
         run.indirectScatterFinal.Size() == colorBytes &&
         !run.subsurfaceTiles[SubsurfaceTileFrameFullRes].halfRes &&
         run.subsurfaceTiles[SubsurfaceTileFrameFullRes].subpassTwo.Size() == colorBytes);
    const bool ready = run.present && run.kind == ShadingModelSceneKind::SubsurfaceProfile &&
                       run.pixels.Size() == pixelCount && run.directForward.Size() == colorBytes &&
                       run.directDeferred.Size() == colorBytes &&
                       run.indirectDeferred.Size() == colorBytes && targets &&
                       run.subsurfaceAtlasHeight >= render::SubsurfaceAtlasMinRowCount &&
                       run.subsurfaceAtlas.Size() == run.subsurfaceAtlasHeight * rowBytes;
    check(ready, "scene I frames and the subsurface profile atlas read back");
    if (!ready) {
        return;
    }

    // 행은 렌더러 표 상태에서 온다(번호를 가정하지 않는다 — 32.6.12절).
    const uint32 rowA = run.subsurfaceProfileRows[0];
    const uint32 rowB = run.subsurfaceProfileRows[1];
    const uint32 rowT = run.subsurfaceProfileRows[SubsurfaceProfileSceneTransmission];
    const bool rows = rowA != 0 && rowB != 0 && rowT != 0 && rowA != rowB && rowT != rowA &&
                      rowT != rowB && rowA < run.subsurfaceTableRows &&
                      rowB < run.subsurfaceTableRows && rowT < run.subsurfaceTableRows &&
                      run.subsurfaceTableRows <= run.subsurfaceAtlasHeight;
    check(rows, "scene I profiles have distinct registered rows inside the profile table");
    // 쿠킹된 profile 값이 콘텐츠 정의와 같다(atlas 대조는 같은 값의 CPU 행이라 값 자체는 여기서
    // 본다): A는 UE 기본 에셋 값(SubsurfaceProfileSettings 기본값), B는
    // SubsurfaceProfileSceneSettings.
    check(SameProfileSettings(run.subsurfaceProfiles[0], SubsurfaceProfileSceneSettings(0)),
          "scene I profile A holds the UE default asset values");
    check(SameProfileSettings(run.subsurfaceProfiles[1], SubsurfaceProfileSceneSettings(1)),
          "scene I profile B holds its changed mean free path, Separable and dual specular "
          "values");
    check(SameProfileSettings(run.subsurfaceProfiles[SubsurfaceProfileSceneTransmission],
                              SubsurfaceProfileSceneSettings(SubsurfaceProfileSceneTransmission)),
          "scene I profile T holds its changed transmission normal scale");
    check(run.deferredHasCustomData == run.deferredCustomData,
          "scene I Deferred view creates GBuffer D when the format takes it");

    // 반투명 큐브는 GBuffer를 쓰지 않아 D 인코딩 대조에서 빠진다(행·opacity는 표면 값만 쓴다).
    const uint32 cubeRows[SubsurfaceProfileCubeCount] = {rowA, rowB, 0, rowA, rowA};
    const double cubeOpacity[SubsurfaceProfileCubeCount] = {
        SubsurfaceProfileCubeOpacity, SubsurfaceProfileCubeOpacity, SubsurfaceProfileCubeOpacity,
        SubsurfaceProfileCubeThresholdOpacity, SubsurfaceProfileCubeTranslucentOpacity};
    uint32 compared[SubsurfaceProfileCubeCount] = {};
    uint32 front[SubsurfaceProfileCubeCount] = {};
    uint32 codeMismatches = 0;
    uint32 modelMismatches = 0;
    uint32 thresholdViolations = 0;
    uint32 mismatches[2] = {};
    uint32 pathMismatches = 0;
    uint32 dualLobeDiffers = 0;
    uint32 scatterProfilePixels = 0;
    uint32 scatterLitMismatches = 0;
    uint32 scatterFinalMismatches = 0;
    uint32 recombineMismatches = 0;
    uint32 recombineVisible = 0;
    // 직접광 프레임(FullRes 산란 — 32.8.5절 RS9b3c) 재합성이 같은 입력의 Bypass 식과 다른
    // 정도다(출력만 — 안쪽 픽셀은 조명이 매끄러워 산란 결과가 확산 몫과 허용 안에서 같다(측정).
    // 산란 식이 SubpassTwo를 쓰는지의 비공허는 합성 self-test가 본다).
    uint32 scatterChanged = 0;
    double scatterChangeMaximum = 0.0;
    uint32 offAlphaPixels = 0;
    uint32 finalAlphaPixels = 0;
    uint32 translucentMismatches[3] = {};
    uint32 translucentDualDiffers = 0;
    uint32 translucentDeltaMismatches = 0;
    const uint32 allLights = (1u << ShadingModelLightCount) - 1;
    const bool scatterFinalRead = run.directScatterFinal.Size() == colorBytes;
    for (int32 y = 0; y < run.size.y; ++y) {
        for (int32 x = 0; x < run.size.x; ++x) {
            // 산란 끔 view와 재합성 뒤 장면 색의 알파는 큐브 픽셀이 0, 배경은 clear 1이다(조명 pass
            // 알파는 산란 켬 view의 profile 픽셀만, 재합성이 0으로 쓴다 — 32.6.13절 RS9b2b, 46.4절
            // HO1). 반투명 큐브와 그 이웃 픽셀은 반투명 blend가 알파를 쓰므로 보지 않는다.
            const usize pixelIndex = static_cast<usize>(y) * run.size.x + x;
            const bool alphaChecked =
                !NearCube(run.pixels, run.size, x, y, SubsurfaceProfileCubeTranslucent);
            // GBuffer D가 없는 형식(GLES)은 Deferred view가 profile 큐브를 그리지 않아 그 픽셀이
            // 배경(0 또는 clear 1)이다.
            const bool cubeInterior =
                run.pixels[pixelIndex].id != ShadingModelSceneMiss && run.deferredCustomData;
            if (alphaChecked) {
                offAlphaPixels +=
                    SceneAlphaUnexpected(HalfAt(run.directDeferred, pixelIndex, 3), cubeInterior) ||
                            SceneAlphaUnexpected(HalfAt(run.indirectDeferred, pixelIndex, 3),
                                                 cubeInterior)
                        ? 1u
                        : 0u;
            }

            if (alphaChecked && run.deferredCustomData) {
                finalAlphaPixels +=
                    SceneAlphaUnexpected(HalfAt(run.directScatterFinal, pixelIndex, 3),
                                         cubeInterior) ||
                            SceneAlphaUnexpected(HalfAt(run.indirectScatterFinal, pixelIndex, 3),
                                                 cubeInterior)
                        ? 1u
                        : 0u;
            }

            if (!Interior(run.pixels, run.size, x, y)) {
                continue;
            }

            const usize index = static_cast<usize>(y) * run.size.x + x;
            const ShadingModelPixel& pixel = run.pixels[index];
            const uint32 cube = pixel.id / 8;
            if (cube >= SubsurfaceProfileCubeCount) {
                continue;
            }

            ++compared[cube];
            front[cube] += math::Max(LightNoL(run, pixel, ShadingModelLightDirectional),
                                     LightNoL(run, pixel, ShadingModelLightPoint)) > FrontNoL
                               ? 1u
                               : 0u;
            const ReferenceSurface surface = ShadingModelPixelSurface(run, pixel);
            // 반투명 profile 큐브(32.6.17절 RS9b2b3): 늘 forward 조명이라 GBuffer를 보지 않는다.
            // Forward+ view는 단일 lobe, 산란 끔·켬 Deferred view(켬은 재합성 뒤 — 반투명은 그
            // 뒤에 그린다)는 이중 lobe·실제 base color(양자화 없음)다. opacity 1 Translucent
            // blend라 장면 색은 조명 값 그대로다. GBuffer D가 없는 장치도 반투명은 그린다.
            if (cube == SubsurfaceProfileCubeTranslucent) {
                const Vec3d single = ExpectedTranslucentDirect(run, pixel, surface, false);
                const Vec3d dual = ExpectedTranslucentDirect(run, pixel, surface, true);
                const Vec3d actual[3] = {
                    ColorAt(run.directForward, index), ColorAt(run.directDeferred, index),
                    scatterFinalRead ? ColorAt(run.directScatterFinal, index) : dual};
                const char* names[3] = {"Forward+", "Deferred", "scattering Deferred"};
                for (uint32 view = 0; view < 3; ++view) {
                    const Vec3d& expected = view == 0 ? single : dual;
                    if (!Within(actual[view], expected, ReferenceAbsoluteTolerance,
                                ReferenceRelativeTolerance) &&
                        translucentMismatches[view]++ < PrintedMismatches) {
                        printf("    %s scene I translucent %s (%d, %d) = (%.5f, %.5f, %.5f), CPU "
                               "(%.5f, %.5f, %.5f)\n",
                               label, names[view], x, y, actual[view].x, actual[view].y,
                               actual[view].z, expected.x, expected.y, expected.z);
                    }
                }

                // 두 view는 같은 셰이더·표면이라 공통 오차가 상쇄된다: GPU 차(Deferred −
                // Forward+)가 CPU 차(이중 − 단일 lobe)와 좁은 허용 안이고, CPU 차가 그 허용보다 큰
                // 픽셀이 있어야 한다(어두운 면은 lobe 차가 참조 허용보다 작다).
                const Vec3d gpuDelta = actual[1] - actual[0];
                const Vec3d cpuDelta = dual - single;
                bool deltaWithin = true;
                for (uint32 channel = 0; channel < 3; ++channel) {
                    // 두 readback이 각각 half로 반올림되므로 허용은 큰 쪽 값의 half ULP 둘만큼
                    // 커진다.
                    const double magnitude =
                        math::Max(math::Abs(actual[0][channel]), math::Abs(actual[1][channel]));
                    deltaWithin =
                        deltaWithin && math::Abs(gpuDelta[channel] - cpuDelta[channel]) <=
                                           TranslucentLobeDeltaTolerance +
                                               TranslucentLobeDeltaRelativeTolerance * magnitude;
                }

                if (!deltaWithin && translucentDeltaMismatches++ < PrintedMismatches) {
                    printf("    %s scene I translucent lobe delta (%d, %d) = (%.5f, %.5f, %.5f), "
                           "CPU (%.5f, %.5f, %.5f)\n",
                           label, x, y, gpuDelta.x, gpuDelta.y, gpuDelta.z, cpuDelta.x, cpuDelta.y,
                           cpuDelta.z);
                }

                translucentDualDiffers +=
                    Within(dual, single, TranslucentLobeDeltaTolerance, 0.0) ? 0u : 1u;
                continue;
            }

            if (run.deferredCustomData) {
                // D(r = 행/255, a = opacity)와 B의 shading model이 셰이더와 같은 규칙의 CPU
                // 인코딩과 bit다. 문턱 큐브는 규칙이 DefaultLit으로 바꿔 D가 0이다. D는 두
                // 프레임(직접광·간접광) 모두 보고, shading model·문턱은 간접광 프레임의 B·D(한
                // 프레임의 GBuffer)로 본다.
                render::GBufferSurface encoded = EncodedSurface(surface, pixel.normal);
                encoded.shadingModel = static_cast<uint32>(ShadingModel::SubsurfaceProfile);
                encoded.opacity = static_cast<float>(cubeOpacity[cube]);
                encoded.subsurfaceProfile =
                    static_cast<float>(cubeRows[cube]) / material::SubsurfaceProfileRowDivisor;
                const render::GBufferSurface applied =
                    render::ApplyShadingModelSurfaceRules(encoded);
                const render::GBufferTexels texels = render::EncodeGBuffer(applied, {});
                const Array<uint8>* frames[] = {&run.gbufferD, &run.indirectGbufferD};
                for (const Array<uint8>* frame : frames) {
                    const uint8* code = frame->Data() + index * 4;
                    if (memcmp(code, texels.d, sizeof(texels.d)) != 0 &&
                        codeMismatches++ < PrintedMismatches) {
                        printf("    %s scene I GBuffer D (%d, %d) cube %u = (%u, %u, %u, %u), "
                               "expected (%u, %u, %u, %u)\n",
                               label, x, y, cube, code[0], code[1], code[2], code[3], texels.d[0],
                               texels.d[1], texels.d[2], texels.d[3]);
                    }
                }

                const uint8* stored = run.indirectGbufferD.Data() + index * 4;
                const uint32 storedModel =
                    run.indirectGbufferB[index * 4 + 3] & render::GBufferShadingModelMask;
                modelMismatches += storedModel != applied.shadingModel ? 1u : 0u;
                if (cube == SubsurfaceProfileCubeBelowThreshold) {
                    thresholdViolations +=
                        applied.shadingModel != static_cast<uint32>(ShadingModel::DefaultLit) ||
                                storedModel != static_cast<uint32>(ShadingModel::DefaultLit) ||
                                stored[0] != 0 || stored[1] != 0 || stored[2] != 0 || stored[3] != 0
                            ? 1u
                            : 0u;
                }
            }

            // 두 경로 직접광이 profile BxDF CPU 참조(Forward+ 단일 lobe, Deferred 이중 lobe —
            // GBuffer 양자화 표면, 32.6.13절 RS9b2a)와 같다. 문턱 큐브는 DefaultLit이다.
            const Vec3d forward = ColorAt(run.directForward, index);
            const Vec3d deferred = ColorAt(run.directDeferred, index);
            const ReferenceLightShadow unshadowed;
            const Vec3d expected[2] = {
                ExpectedDirectOf(run, pixel, surface, 0, allLights, unshadowed),
                ExpectedDirectOf(run, pixel, surface, 1, allLights, unshadowed)};
            // 공허한 통과 방지는 Deferred 이중 lobe 대조가 도는 장치만 센다(GBuffer D 대상이 없으면
            // Deferred 대조를 건너뛴다 — 리뷰 반영).
            if (run.deferredCustomData && cube == SubsurfaceProfileCubeSkinCustom) {
                // 같은 양자화 표면의 단일 lobe 값(Deferred 경로 표면에 이중 lobe만 끈다)이다.
                const Vec3d singleLobe = ExpectedDirectOf(run, pixel, SingleLobeSurface(surface), 1,
                                                          allLights, unshadowed);
                dualLobeDiffers += Within(expected[1], singleLobe, ReferenceAbsoluteTolerance,
                                          ReferenceRelativeTolerance)
                                       ? 0u
                                       : 1u;
            }

            const Vec3d actual[2] = {forward, deferred};
            for (uint32 path = 0; path < 2; ++path) {
                if (path == 1 && !run.deferredCustomData) {
                    continue;
                }

                if (!Within(actual[path], expected[path], ReferenceAbsoluteTolerance,
                            ReferenceRelativeTolerance) &&
                    mismatches[path]++ < PrintedMismatches) {
                    printf("    %s scene I %s (%d, %d) cube %u = (%.5f, %.5f, %.5f), CPU (%.5f, "
                           "%.5f, %.5f)\n",
                           label, path == 0 ? "Forward+" : "Deferred", x, y, cube, actual[path].x,
                           actual[path].y, actual[path].z, expected[path].x, expected[path].y,
                           expected[path].z);
                }
            }

            // 두 경로가 같은 식인 문턱 큐브(DefaultLit)만 서로 대조한다(profile 큐브는 lobe 수가
            // 다르다).
            if (run.deferredCustomData && cube == SubsurfaceProfileCubeBelowThreshold) {
                pathMismatches +=
                    Within(deferred, forward, PathAbsoluteTolerance, PathRelativeTolerance) ? 0u
                                                                                            : 1u;
            }

            // 산란 켬 Deferred view(32.6.13절 RS9b2b): 조명 pass 뒤(재합성 전)는 base color 1
            // 이중 lobe CPU와 산란 휘도 알파(profile이 아니면 정확히 0)다. 직접광 프레임은 FullRes
            // 산란(32.8.5절 RS9b3c)이라 재합성 뒤는 산란 식(LerpFactor 1)이다: SSS는 GPU SubpassTwo
            // readback의 같은 texel(FullRes는 픽셀 중심 bilinear = 그 texel), Tint는 atlas
            // readback 큐브 행의 열 0이다. CPU 조명 값에 건 결과와 참조 허용으로, GPU 조명 pass
            // 값에 건 결과와 좁은 허용으로 같다.
            if (run.deferredCustomData) {
                const ScatterDirectExpected scatter = ExpectedScatterDirect(run, pixel, surface);
                const Vec3d lit = ColorAt(run.directScatterLit, index);
                const double litAlpha = HalfAt(run.directScatterLit, index, 3);
                const Vec3d recombined = ColorAt(run.directScatterFinal, index);
                const Array<uint8>& subpassTwo =
                    run.subsurfaceTiles[SubsurfaceTileFrameFullRes].subpassTwo;
                const Vec4d sss(HalfAt(subpassTwo, index, 0), HalfAt(subpassTwo, index, 1),
                                HalfAt(subpassTwo, index, 2), HalfAt(subpassTwo, index, 3));
                const Vec4d tintTexel =
                    SubsurfaceProfileAtlasTexel(run, cubeRows[cube], SubsurfaceAtlasTintColumn);
                const Vec3d tint(tintTexel.x, tintTexel.y, tintTexel.z);
                const double fullResLerp = 1.0;
                const Vec3d finalExpected =
                    scatter.profile
                        ? render::SubsurfaceRecombineColor(
                              Vec4d(scatter.lit.x, scatter.lit.y, scatter.lit.z, scatter.alpha),
                              scatter.storedBaseColor, sss, tint, fullResLerp)
                        : scatter.lit;
                const Vec3d fromGpu = scatter.profile
                                          ? render::SubsurfaceRecombineColor(
                                                Vec4d(lit.x, lit.y, lit.z, litAlpha),
                                                scatter.storedBaseColor, sss, tint, fullResLerp)
                                          : lit;
                if (scatter.profile) {
                    const Vec3d bypass =
                        ReferenceSubsurfaceRecombine(lit, litAlpha, scatter.storedBaseColor);
                    scatterChanged += Within(fromGpu, bypass, RecombineAbsoluteTolerance,
                                             RecombineRelativeTolerance)
                                          ? 0u
                                          : 1u;
                    for (uint32 channel = 0; channel < 3; ++channel) {
                        scatterChangeMaximum = math::Max(
                            scatterChangeMaximum, math::Abs(fromGpu[channel] - bypass[channel]));
                    }
                }

                const bool alphaSame =
                    scatter.profile ? math::Abs(litAlpha - scatter.alpha) <=
                                          ReferenceAbsoluteTolerance +
                                              ReferenceRelativeTolerance * math::Abs(scatter.alpha)
                                    : litAlpha == 0.0;
                const bool litSame =
                    alphaSame && Within(lit, scatter.lit, ReferenceAbsoluteTolerance,
                                        ReferenceRelativeTolerance);
                if (!litSame && scatterLitMismatches++ < PrintedMismatches) {
                    printf("    %s scene I scattering lit (%d, %d) cube %u = (%.5f, %.5f, %.5f, "
                           "%.5f), CPU (%.5f, %.5f, %.5f, %.5f)\n",
                           label, x, y, cube, lit.x, lit.y, lit.z, litAlpha, scatter.lit.x,
                           scatter.lit.y, scatter.lit.z, scatter.alpha);
                }

                if (!Within(recombined, finalExpected, ReferenceAbsoluteTolerance,
                            ReferenceRelativeTolerance) &&
                    scatterFinalMismatches++ < PrintedMismatches) {
                    printf("    %s scene I scattering recombined (%d, %d) cube %u = (%.5f, %.5f, "
                           "%.5f), CPU (%.5f, %.5f, %.5f)\n",
                           label, x, y, cube, recombined.x, recombined.y, recombined.z,
                           finalExpected.x, finalExpected.y, finalExpected.z);
                }

                if (!Within(recombined, fromGpu, RecombineAbsoluteTolerance,
                            RecombineRelativeTolerance) &&
                    recombineMismatches++ < PrintedMismatches) {
                    printf("    %s scene I recombine (%d, %d) cube %u = (%.5f, %.5f, %.5f), "
                           "from the lit readback (%.5f, %.5f, %.5f)\n",
                           label, x, y, cube, recombined.x, recombined.y, recombined.z, fromGpu.x,
                           fromGpu.y, fromGpu.z);
                }

                if (scatter.profile) {
                    ++scatterProfilePixels;
                    recombineVisible +=
                        Within(finalExpected, scatter.lit, ReferenceAbsoluteTolerance,
                               ReferenceRelativeTolerance)
                            ? 0u
                            : 1u;
                }
            }
        }
    }

    // atlas: 표 안 행은 그 행 설정의 CPU 행(장치 형식 갈래), 표 밖 행은 0이다.
    const render::SubsurfaceAtlasEncoding encoding =
        render::SubsurfaceAtlasEncodingFor(run.subsurfaceAtlasFormat);
    const bool atlasFormat = run.subsurfaceAtlasFormat == graphics::PixelFormat::RGBA16Unorm ||
                             run.subsurfaceAtlasFormat == graphics::PixelFormat::RGBA16Float;
    const material::SubsurfaceProfileSettings defaultSkin =
        material::DefaultSkinSubsurfaceProfile();
    uint16 expectedRow[render::SubsurfaceAtlasRowValues];
    uint16 actualRow[render::SubsurfaceAtlasRowValues];
    uint32 rowMismatches = 0;
    bool built = true;
    bool customDiffers = false;
    for (uint32 row = 0; row < run.subsurfaceAtlasHeight; ++row) {
        platform::MemoryCopy(actualRow, run.subsurfaceAtlas.Data() + row * rowBytes, rowBytes);
        if (row < run.subsurfaceTableRows) {
            const material::SubsurfaceProfileSettings settings =
                row == 0      ? defaultSkin
                : row == rowA ? run.subsurfaceProfiles[0]
                : row == rowB ? run.subsurfaceProfiles[1]
                : row == rowT ? run.subsurfaceProfiles[SubsurfaceProfileSceneTransmission]
                              : material::SubsurfaceProfileSettings{};
            built =
                built && render::BuildSubsurfaceProfileRow(settings, SubsurfaceProfileSceneChannel,
                                                           encoding, Span<uint16>(expectedRow))
                             .IsOk();
        } else {
            platform::MemoryZero(expectedRow, rowBytes);
        }

        if (row == rowB) {
            const uint8* first = run.subsurfaceAtlas.Data();
            customDiffers = memcmp(first, actualRow, rowBytes) != 0;
        }

        if (memcmp(expectedRow, actualRow, rowBytes) == 0) {
            continue;
        }

        if (rowMismatches++ < PrintedMismatches) {
            for (usize value = 0; value < render::SubsurfaceAtlasRowValues; ++value) {
                if (expectedRow[value] != actualRow[value]) {
                    printf("    %s scene I atlas row %u value %zu = %u, CPU %u\n", label, row,
                           value, actualRow[value], expectedRow[value]);
                    break;
                }
            }
        }
    }

    printf("    %s scene I: rows %u %u of %u (atlas %u, %s), compared %u %u %u %u, front %u %u %u "
           "%u, D %u, model %u, threshold %u, mismatches %u/%u, path %u, dual lobe %u, atlas rows "
           "%u\n",
           label, rowA, rowB, run.subsurfaceTableRows, run.subsurfaceAtlasHeight,
           encoding == render::SubsurfaceAtlasEncoding::Unorm16 ? "Unorm16" : "Float16",
           compared[0], compared[1], compared[2], compared[3], front[0], front[1], front[2],
           front[3], codeMismatches, modelMismatches, thresholdViolations, mismatches[0],
           mismatches[1], pathMismatches, dualLobeDiffers, rowMismatches);
    bool covered = true;
    for (uint32 cube = 0; cube < SubsurfaceProfileCubeCount; ++cube) {
        covered =
            covered && compared[cube] >= MinimumCubePixels && front[cube] >= MinimumFrontPixels;
    }

    printf("    %s scene I scattering: recombine pass Deferred %u off %u Forward+ %u, order frame "
           "%u (recombine passes %u, after lighting %u, before atmosphere %u, atmosphere before "
           "fog %u), profile %u, mismatches lit %u recombined %u from lit %u, recombine visible "
           "%u, scatter changed %u (max %.5f), alpha off %u recombined %u\n",
           label, run.deferredRecombined ? 1u : 0u, run.scatterOffRecombined ? 1u : 0u,
           run.forwardRecombined ? 1u : 0u, run.passOrderPresent ? 1u : 0u, run.recombinePasses,
           run.recombineAfterLighting ? 1u : 0u, run.atmosphereAfterRecombine ? 1u : 0u,
           run.fogAfterAtmosphere ? 1u : 0u, scatterProfilePixels, scatterLitMismatches,
           scatterFinalMismatches, recombineMismatches, recombineVisible, scatterChanged,
           scatterChangeMaximum, offAlphaPixels, finalAlphaPixels);
    // 재합성 pass는 산란 켬 Deferred view에 profile 그리기가 있을 때만 붙는다(GBuffer D가 없는
    // 장치는 profile 그리기가 빠져 mask에 없다 — 32.6.14절).
    check(run.deferredRecombined == run.deferredCustomData,
          "scene I scattering Deferred view adds the recombine pass exactly when its profile "
          "materials draw");
    check(!run.scatterOffRecombined, "scene I Deferred view without scattering has no recombine "
                                     "pass");
    check(!run.forwardRecombined, "scene I Forward+ view has no recombine pass");
    check(run.passOrderPresent, "scene I pass order frame with height fog renders");
    check(run.recombinePasses == (run.deferredCustomData ? 1u : 0u),
          "scene I pass order frame has one recombine pass for the scattering view only");
    if (run.deferredCustomData) {
        check(run.recombineAfterLighting,
              "scene I recombine pass directly follows the Deferred lighting pass");
        check(run.atmosphereAfterRecombine,
              "scene I sky atmosphere pass comes after the recombine pass");
        check(run.fogAfterAtmosphere,
              "scene I height fog pass comes after the sky atmosphere pass");
    }

    // 반투명 profile 큐브(32.6.17절 RS9b2b3)는 GBuffer D가 없는 장치도 본다.
    printf("    %s scene I translucent: compared %u, front %u, mismatches Forward+ %u Deferred %u "
           "scattering Deferred %u, lobe delta %u, dual lobe %u\n",
           label, compared[SubsurfaceProfileCubeTranslucent],
           front[SubsurfaceProfileCubeTranslucent], translucentMismatches[0],
           translucentMismatches[1], translucentMismatches[2], translucentDeltaMismatches,
           translucentDualDiffers);
    check(scatterFinalRead, "scene I scattering Deferred view color reads back");
    check(translucentMismatches[0] == 0, "scene I translucent profile cube matches the single "
                                         "lobe CPU reference in the Forward+ view");
    check(translucentMismatches[1] == 0 && translucentMismatches[2] == 0,
          "scene I translucent profile cube matches the dual lobe real base color CPU reference "
          "in both Deferred views");
    check(translucentDeltaMismatches == 0,
          "scene I translucent profile cube Deferred minus Forward+ matches the CPU dual minus "
          "single lobe difference");
    check(translucentDualDiffers >= MinimumDualLobePixels,
          "scene I translucent profile cube dual lobe differs visibly from a single lobe");
    check(offAlphaPixels == 0, "scene I Deferred view without scattering keeps SceneColor alpha 0");
    check(covered, "scene I compares the front pixels of every cube");
    if (run.deferredCustomData) {
        check(codeMismatches == 0,
              "scene I GBuffer D carries the profile row and opacity of the CPU encoding");
        check(modelMismatches == 0, "scene I GBuffer B shading model matches the CPU rules");
        check(thresholdViolations == 0,
              "scene I cube at the opacity threshold shades as DefaultLit with GBuffer D 0");
        check(mismatches[1] == 0, "scene I Deferred view without scattering matches the dual lobe "
                                  "subsurface profile CPU reference with the real base color");
        check(scatterProfilePixels >= MinimumCubePixels,
              "scene I scattering view compares profile pixels");
        check(scatterLitMismatches == 0,
              "scene I scattering view lighting pass matches the base color 1 dual lobe CPU "
              "reference and its scatter luminance alpha");
        check(scatterFinalMismatches == 0,
              "scene I recombined direct lighting matches the CPU scattering recombine of the "
              "SubpassTwo readback");
        check(recombineMismatches == 0,
              "scene I recombine pass applies the FullRes scattering formula to the lighting pass "
              "output");
        check(finalAlphaPixels == 0, "scene I recombined SceneColor alpha is 0");
        check(recombineVisible >= MinimumRecombineVisiblePixels,
              "scene I recombine visibly changes the lit profile pixels");
        check(pathMismatches == 0,
              "scene I Forward+ and Deferred direct lighting match on the DefaultLit cube");
        check(dualLobeDiffers >= MinimumDualLobePixels,
              "scene I custom profile dual lobe differs visibly from a single lobe");
    }

    check(mismatches[0] == 0, "scene I Forward+ direct lighting matches the single lobe "
                              "subsurface profile CPU reference");
    check(atlasFormat, "scene I atlas uses RGBA16Unorm or RGBA16Float");
    check(built, "scene I CPU atlas rows build");
    check(rowMismatches == 0, "scene I atlas matches the CPU rows of the profile table");
    check(customDiffers, "scene I custom profile row differs from the default skin row");
}

void CheckShadingModelReferenceGolden(ShadingModelSceneCheck check) noexcept {
    const Vec3d normal(0.0, 0.0, 1.0);
    const Vec3d view = Normalized(GoldenView);
    bool same = true;
    for (const GoldenCase& golden : GoldenCases) {
        render::RenderLightDesc light;
        light.kind = render::RenderLightKind::Directional;
        light.direction = Normalized(golden.light);
        light.color = Vec3d(1.0, 1.0, 1.0);
        light.sourceRadius = golden.sourceRadius;
        ReferenceLightShadow shadow;
        shadow.transmission = golden.transmission;
        ReferenceSurface surface = ShadingModelCubeSurface(golden.cube);
        if (golden.outOfRange) {
            surface.roughness = GoldenOutOfRangeRoughness;
            surface.customData0 = GoldenOutOfRangeCoat;
            surface.customData1 = GoldenOutOfRangeCoatRoughness;
        }

        if (golden.bottomNormal != nullptr) {
            surface.clearCoatBottomNormalEnabled = true;
            surface.clearCoatBottomNormal = Normalized(golden.bottomNormal);
        }

        const Vec3d value = ReferenceLightContribution(surface, Vec3d(), normal, view, light,
                                                       shadow, ReferenceLightingInputs{});
        const Vec3d expected(golden.expected[0], golden.expected[1], golden.expected[2]);
        if (!Within(value, expected, 0.0, GoldenTolerance)) {
            same = false;
            printf("    BxDF golden %s = (%.9e, %.9e, %.9e), expected (%.9e, %.9e, %.9e)\n",
                   golden.name, value.x, value.y, value.z, expected.x, expected.y, expected.z);
        }
    }

    check(same, "the CPU BxDF reference matches the independently computed UE golden values");
}

void CheckShadingModelScene(const char* label, const ShadingModelSceneReadback& run,
                            Allocator& allocator, ShadingModelSceneCheck check) noexcept {
    (void)allocator;
    const usize pixelCount = static_cast<usize>(run.size.x) * run.size.y;
    const usize colorBytes = pixelCount * 4 * sizeof(uint16);
    const bool ready =
        run.present && run.pixels.Size() == pixelCount && run.directForward.Size() == colorBytes &&
        run.directDeferred.Size() == colorBytes && run.shadowedForward.Size() == colorBytes &&
        run.shadowedDeferred.Size() == colorBytes;
    check(ready, "scene G frames read back");
    if (!ready) {
        return;
    }

    // (d): D 모델을 보는 Deferred view만 D를 만든다(형식이 받을 때).
    check(run.deferredHasCustomData == run.deferredCustomData,
          "scene G Deferred view creates GBuffer D when it draws a D model (and the format takes "
          "it)");
    check(!run.defaultLitViewHasCustomData,
          "scene G Deferred view of DefaultLit only creates no GBuffer D");
    // (d2): DefaultLit만 보는 Deferred view는 전용 조명 PS, D 모델을 그린 view는 범용 PS다(43.5b절
    // BW2 — 두 view의 픽셀 대조는 아래 기존 참조가 그대로 본다). 형식이 D를 받지 않으면(GLES — 렌더
    // 타깃 5 미만) D 모델은 Deferred에서 그리지 않아 그 view도 DefaultLit만 남는다.
    check(run.defaultLitViewDefaultLitLighting,
          "scene G Deferred view of DefaultLit only uses the DefaultLit lighting shader");
    check(run.deferredDefaultLitLighting == !run.deferredCustomData,
          "scene G Deferred view uses the general lighting shader exactly when it draws a D model");
    if (run.deferredCustomData) {
        CheckCustomData(label, run, check);
    }

    // profile 머티리얼이 없는 장면은 재합성 pass가 없고, Deferred 장면 색 알파(GBuffer pass
    // emissive — M_LitConstant 큐브 emissive 0.01 — 와 조명 pass 가산)는 큐브 픽셀이 0, 배경은
    // clear 1이다(32.6.13절 RS9b2b, 46.4절 HO1). GBuffer D가 없는 형식(GLES)은 Deferred view가 D
    // 모델 큐브를 그리지 않아 그 픽셀이 배경이다.
    uint32 alphaPixels = 0;
    for (usize pixel = 0; pixel < pixelCount; ++pixel) {
        const uint32 id = run.pixels[pixel].id;
        const bool cubeInterior = id != ShadingModelSceneMiss &&
                                  (run.deferredCustomData || id / 8 >= ShadingModelDModelCount);
        alphaPixels +=
            SceneAlphaUnexpected(HalfAt(run.directDeferred, pixel, 3), cubeInterior) ||
                    SceneAlphaUnexpected(HalfAt(run.shadowedDeferred, pixel, 3), cubeInterior)
                ? 1u
                : 0u;
    }

    printf("    %s scene G recombine pass Deferred %u Forward+ %u, Deferred alpha pixels %u\n",
           label, run.deferredRecombined ? 1u : 0u, run.forwardRecombined ? 1u : 0u, alphaPixels);
    check(!run.deferredRecombined && !run.forwardRecombined,
          "scene G views without subsurface profile materials have no recombine pass");
    check(alphaPixels == 0, "scene G Deferred SceneColor alpha stays 0 with emissive and lighting");
    CheckDirect(label, run, check);
    CheckTransmission(label, run, check);
}

void CheckRectLightModels(const char* label, const ShadingModelSceneReadback& comparison,
                          const ShadingModelSceneReadback& run,
                          ShadingModelSceneCheck check) noexcept {
    const char* scene = ShadingModelSceneName(run);
    char message[ShadingModelMessageCapacity];
    const usize pixelCount = static_cast<usize>(run.size.x) * run.size.y;
    const usize colorBytes = pixelCount * 4 * sizeof(uint16);
    const uint32 cubes = ShadingModelSceneCubeCount(run);
    const bool ready = run.present && run.rectLight && run.pixels.Size() == pixelCount &&
                       run.directForward.Size() == colorBytes &&
                       run.directDeferred.Size() == colorBytes && comparison.present &&
                       comparison.kind == run.kind && !comparison.rectLight &&
                       cubes <= ShadingModelCubeCount;
    snprintf(message, sizeof(message), "%s rect light frames read back", scene);
    check(ready, message);
    if (!ready) {
        return;
    }

    uint32 compared[ShadingModelCubeCount] = {};
    uint32 changed[ShadingModelCubeCount] = {};
    uint32 mismatches[2] = {};
    const uint32 allLights = (1u << ShadingModelLightCount) - 1;
    for (int32 y = 0; y < run.size.y; ++y) {
        for (int32 x = 0; x < run.size.x; ++x) {
            if (!Interior(run.pixels, run.size, x, y)) {
                continue;
            }

            const usize index = static_cast<usize>(y) * run.size.x + x;
            ShadingModelPixel pixel = run.pixels[index];
            const uint32 cube = pixel.id / 8;
            if (cube >= cubes) {
                continue;
            }

            ++compared[cube];
            pixel.normal = ShadingModelPixelNormal(run, run.pixels[index]);
            const ReferenceSurface surface = ShadingModelPixelSurface(run, pixel);
            const ReferenceLightShadow unshadowed;
            // 반투명 큐브는 두 view 모두 forward 조명이고 Deferred view만 이중 lobe다.
            const bool translucent = ShadingModelCubeTranslucent(run, cube);
            const auto expect = [&](const ShadingModelSceneReadback& lit, uint32 path) noexcept {
                return translucent
                           ? ExpectedTranslucentDirect(lit, pixel, surface, path == 1)
                           : ExpectedDirectOf(lit, pixel, surface, path, allLights, unshadowed);
            };
            const Vec3d actual[2] = {ColorAt(run.directForward, index),
                                     ColorAt(run.directDeferred, index)};
            for (uint32 path = 0; path < 2; ++path) {
                if (path == 1 && !run.deferredCustomData && !translucent) {
                    continue;
                }

                const Vec3d expected = expect(run, path);
                if (!Within(actual[path], expected, ReferenceAbsoluteTolerance,
                            ReferenceRelativeTolerance) &&
                    mismatches[path]++ < PrintedMismatches) {
                    printf("    %s %s rect light %s (%d, %d) cube %u = (%.5f, %.5f, %.5f), CPU "
                           "(%.5f, %.5f, %.5f)\n",
                           label, scene, path == 0 ? "Forward+" : "Deferred", x, y, cube,
                           actual[path].x, actual[path].y, actual[path].z, expected.x, expected.y,
                           expected.z);
                }
            }

            changed[cube] += Within(expect(run, 0), expect(comparison, 0),
                                    ReferenceAbsoluteTolerance, ReferenceRelativeTolerance)
                                 ? 0u
                                 : 1u;
        }
    }

    bool covered = true;
    printf("    %s %s rect light: compared/changed", label, scene);
    for (uint32 cube = 0; cube < cubes; ++cube) {
        printf(" %u/%u", compared[cube], changed[cube]);
        covered =
            covered && compared[cube] >= MinimumCubePixels && changed[cube] >= MinimumFrontPixels;
    }

    printf(", mismatches %u/%u\n", mismatches[0], mismatches[1]);
    snprintf(message, sizeof(message),
             "%s rect light changes the CPU reference of every cube beyond the tolerance", scene);
    check(covered, message);
    snprintf(message, sizeof(message),
             "%s rect light Forward+ direct lighting matches the CPU BxDF reference", scene);
    check(mismatches[0] == 0, message);
    snprintf(message, sizeof(message),
             "%s rect light Deferred direct lighting matches the CPU BxDF reference", scene);
    check(mismatches[1] == 0, message);
}

void CheckAreaLightScene(const char* label, const ShadingModelSceneReadback& comparison,
                         const ShadingModelSceneReadback& run,
                         ShadingModelSceneCheck check) noexcept {
    const char* scene = ShadingModelSceneName(run);
    char message[ShadingModelMessageCapacity];
    const usize pixelCount = static_cast<usize>(run.size.x) * run.size.y;
    const usize colorBytes = pixelCount * 4 * sizeof(uint16);
    const bool ready = run.present && run.pixels.Size() == pixelCount &&
                       run.directForward.Size() == colorBytes &&
                       run.directDeferred.Size() == colorBytes && comparison.present &&
                       comparison.pixels.Size() == pixelCount;
    snprintf(message, sizeof(message), "%s frames read back", scene);
    check(ready, message);
    if (!ready) {
        return;
    }

    CheckDirect(label, run, check);
    // 텍스처 판인데 CPU atlas가 없으면 GLES 장치다(32.14.5절 — 셰이더가 source texture를 읽지
    // 않는다): 두 경로 화면이 텍스처 없는 비교 판과 byte까지 같다.
    // 비호환 광원 함수(32.14.7절 RS9e4)는 렌더러가 빼므로 두 경로 화면이 광원 함수 없는 비교 판과
    // byte까지 같다.
    const bool incompatible = run.kind == ShadingModelSceneKind::LightFunctionIncompatible;
    const bool textured = run.kind == ShadingModelSceneKind::RectTexture ||
                          run.kind == ShadingModelSceneKind::RectTextureScaled;
    if (incompatible || (textured && !run.rectAtlasPresent)) {
        const bool same =
            comparison.directForward.Size() == colorBytes &&
            comparison.directDeferred.Size() == colorBytes &&
            memcmp(run.directForward.Data(), comparison.directForward.Data(), colorBytes) == 0 &&
            memcmp(run.directDeferred.Data(), comparison.directDeferred.Data(), colorBytes) == 0;
        printf("    %s %s %s matches %s: %u\n", label, scene,
               incompatible ? "without its light function" : "without the source texture",
               ShadingModelSceneName(comparison), same ? 1u : 0u);
        snprintf(message, sizeof(message), "%s %s matches the comparison frame", scene,
                 incompatible ? "without its light function" : "without the source texture (GLES)");
        check(same, message);
        return;
    }

    // CPU 기대값이 comparison 판(같은 큐브·카메라·표면)의 CPU 기대값과 대조 허용보다 다른 픽셀
    // 수다: 이 광원 갈래를 비교 판처럼 그리는 구현이면 위 대조에서 이 픽셀들이 어긋난다.
    uint32 changed = 0;
    const uint32 allLights = (1u << ShadingModelLightCount) - 1;
    for (int32 y = 0; y < run.size.y; ++y) {
        for (int32 x = 0; x < run.size.x; ++x) {
            if (!Interior(run.pixels, run.size, x, y)) {
                continue;
            }

            const usize index = static_cast<usize>(y) * run.size.x + x;
            const ShadingModelPixel& pixel = run.pixels[index];
            changed += Within(ExpectedDirect(run, pixel, 0, allLights),
                              ExpectedDirect(comparison, pixel, 0, allLights),
                              ReferenceAbsoluteTolerance, ReferenceRelativeTolerance)
                           ? 0u
                           : 1u;
        }
    }

    printf("    %s %s changes %u pixels from %s\n", label, scene, changed,
           ShadingModelSceneName(comparison));
    snprintf(message, sizeof(message),
             "%s light changes the CPU reference beyond the comparison tolerance", scene);
    check(changed >= MinimumCapsuleChangedPixels, message);
    // 그림자 프레임(rect는 point와 같은 cube 그림자 — 32.14절 RS9e2b)은 두 경로가 같다.
    if (run.shadowedForward.Size() == colorBytes && run.shadowedDeferred.Size() == colorBytes) {
        uint32 compared = 0;
        uint32 differs = 0;
        for (int32 y = 0; y < run.size.y; ++y) {
            for (int32 x = 0; x < run.size.x; ++x) {
                if (!Interior(run.pixels, run.size, x, y)) {
                    continue;
                }

                const usize index = static_cast<usize>(y) * run.size.x + x;
                const uint32 cube = run.pixels[index].id / 8;
                if (!run.deferredCustomData && cube < ShadingModelDModelCount) {
                    continue;
                }

                ++compared;
                differs += Within(ColorAt(run.shadowedDeferred, index),
                                  ColorAt(run.shadowedForward, index), PathAbsoluteTolerance,
                                  PathRelativeTolerance)
                               ? 0u
                               : 1u;
            }
        }

        printf("    %s %s shadowed paths: compared %u, differs %u\n", label, scene, compared,
               differs);
        snprintf(message, sizeof(message), "%s shadowed Forward+ and Deferred match", scene);
        check(compared >= MinimumCubePixels && differs == 0, message);
    }
}

void CheckShadingModelOverlap(const char* label, const ShadingModelOverlapReadback& run,
                              ShadingModelSceneCheck check) noexcept {
    const usize pixelCount = run.winners.Size();
    const bool ready = run.present && pixelCount > 0 &&
                       run.withCustomData.Size() == pixelCount * 4 * sizeof(uint16) &&
                       run.withoutCustomData.Size() == run.withCustomData.Size();
    check(ready, "scene G overlap frames read back");
    if (!ready) {
        return;
    }

    check(run.overlapHasCustomData == run.deferredCustomData,
          "scene G overlap frame has GBuffer D (D model cubes drawn)");
    check(!run.removedHasCustomData, "scene G frame without D model cubes has no GBuffer D");
    uint32 compared[2] = {};
    uint32 differs = 0;
    for (usize pixel = 0; pixel < pixelCount; ++pixel) {
        const uint32 order = run.winners[pixel];
        if (order == ShadingModelSceneMiss) {
            continue;
        }

        ++compared[order];
        const usize offset = pixel * 4 * sizeof(uint16);
        if (memcmp(run.withCustomData.Data() + offset, run.withoutCustomData.Data() + offset,
                   4 * sizeof(uint16)) != 0 &&
            differs++ < PrintedMismatches) {
            printf("    %s scene G overlap pixel %llu (order %u) differs: (%.5f, %.5f, %.5f) vs "
                   "(%.5f, %.5f, %.5f)\n",
                   label, static_cast<unsigned long long>(pixel), order,
                   HalfAt(run.withCustomData, pixel, 0), HalfAt(run.withCustomData, pixel, 1),
                   HalfAt(run.withCustomData, pixel, 2), HalfAt(run.withoutCustomData, pixel, 0),
                   HalfAt(run.withoutCustomData, pixel, 1),
                   HalfAt(run.withoutCustomData, pixel, 2));
        }
    }

    printf("    %s scene G overlap: compared %u (D model first) %u (DefaultLit first), differs "
           "%u\n",
           label, compared[0], compared[1], differs);
    check(compared[0] >= MinimumOverlapPixels && compared[1] >= MinimumOverlapPixels,
          "scene G overlap compares DefaultLit pixels of both draw orders");
    check(differs == 0, "scene G DefaultLit pixels over a D model are bit identical to the frame "
                        "without D (write mask, pipeline key and decode guard)");
}

} // namespace sandbox
