#include "SkyLightSelfTest.h"

#include "SandboxShaders.h"
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/FrameArena.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/RenderLane.h>
#include <RenderBase/ShaderParameters.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderGraph/GraphResourcePool.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/HeightFog.h>
#include <Renderer/InstanceCullingGpu.h>
#include <Renderer/ReflectionBrightnessGpu.h>
#include <Renderer/SkyAtmosphere.h>
#include <Renderer/SkyAtmosphereGpu.h>
#include <Renderer/SkyLight.h>
#include <Renderer/SkyLightGpu.h>
#include <Renderer/VirtualShadowReads.h>
#include <Renderer/VolumetricCloud.h>
#include <Renderer/VolumetricCloudGpu.h>
#include <Renderer/VolumetricCloudShadow.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <stdio.h>

namespace sandbox {

namespace {

using namespace rocks;

uint32 skyFailures = 0;
const char* skyBackendName = "";

void SkyCheck(bool condition, const char* what) noexcept {
    if (!condition) {
        ++skyFailures;
        printf("  [FAIL] %s: %s\n", skyBackendName, what);
    }
}

// 시험 cube 크기(mip 6 — SH는 mip 1, 16×16 face)다.
constexpr uint32 SkyTestSize = 32;
// 필터 복사 경로(roughness < 0.01 — mip 0이 1024 cube에서만)를 보는 큰 cube 크기와 최대 mip 수다.
constexpr uint32 SkyCopyTestSize = 1024;
constexpr uint32 SkyTestMaxMips = 11;
// capture 노출(real-time — 2⁻⁴)과 capture 위치 고도 둘(cm)이다.
constexpr float SkyTestExposure = 1.0f / 16.0f;
constexpr double SkyTestLowAltitude = 20000.0;
constexpr double SkyTestHighAltitude = 900000.0;
// 대조 허용(half 저장 상대 2⁻¹¹ + float 연산 순서 — 절대 하한 1e-5)과 동점 폭(면·texel·mip)이다.
constexpr float SkyRelativeTolerance = 2.0e-3f;
constexpr float SkyAbsoluteTolerance = 1.0e-5f;
constexpr double SkyFaceTieWidth = 1.0e-5;
// texel·mip 동점 폭은 D3D가 허용하는 subtexel·LOD 정밀도(1/256)보다 넓다.
constexpr double SkyTexelTieWidth = 4.0e-3;
constexpr double SkyMipTieWidth = 4.0e-3;
// half 정규 최솟값(2⁻¹⁴)과 subnormal 간격(2⁻²⁴)이다.
constexpr float SkyHalfMinNormal = 6.103515625e-05f;
constexpr float SkyHalfSubnormalStep = 5.9604644775390625e-08f;
// 태양 방향 texel과 이웃의 비 상한(원반이 있으면 수천 배)이다.
constexpr float SkyMaxSunSpike = 8.0f;
// 먼 하늘빛 LUT GPU·CPU 비교 허용(28.8절 RS5g — fp16 LUT·float 적분, 측정 차 0.15% 이하)이다.
constexpr double SkyDistantLightRelativeTolerance = 0.01;
constexpr double SkyDistantLightAbsoluteTolerance = 1.0e-4;
// 대기 광원 1 capture 대칭·선형 대조의 상대 허용(28.9절 RS5g2 — fp16 cube 둘의 합이라 한 칸 대조의
// 두 배)이다.
constexpr float SkySecondLightRelativeTolerance = 4.0e-3f;
// 무한 거리 안개 광선 길이(셰이더 SkyCaptureFogDistance)다.
constexpr double SkyCaptureFogDistance = 5.0e10;
// half 최댓값(유한 검사)이다.
constexpr float SkyHalfMax = 65504.0f;
// 태양을 둔 +X face texel(texel 중심 방향 — 원반이 그 texel을 덮는다)과 원반 sin 반각(약 2.9° —
// texel 폭 약 2.8°), 비교 이웃까지의 texel 수다.
constexpr uint32 SkySunX = 10;
constexpr uint32 SkySunY = 12;
constexpr float SkySunSinHalfAngle = 0.05f;
constexpr uint32 SkySunNeighbourOffset = 3;
// 셰이더 상수의 CPU 짝(SkyLightCapture.rsf)이다.
constexpr float SkyDownsampleDiagonal = 0.7f;
constexpr float SkyDownsampleWeight = 0.375f;
constexpr float SkyFilterCopyRoughness = 0.01f;
constexpr float SkyFilterCosineRoughness = 0.99f;
constexpr float SkyFilterLowRoughness = 0.1f;
constexpr uint32 SkyFilterLowSamples = 32;
constexpr uint32 SkyFilterSamples = 64;
constexpr float SkyFilterHammersleyClamp = 0.995f;
constexpr float SkyFilterMinPdf = 1.0e-20f;
constexpr double SkyShBand0Basis = 0.282095;
constexpr double SkyChannelAverage = 0.3333;
// 아래 반구 시험 색·비율(대칭이 아닌 비율 — a와 1 − a가 바뀌면 드러난다)이다.
constexpr float SkyLowerCoverage = 0.25f;
// 불변 시험의 view 값(capture는 view를 읽지 않아야 한다)이다.
constexpr float SkyOtherViewPreExposure = 4.0f;
// 지정 cube 시험(f — 30.3절 RS7b5b): 원본 cube 크기·mip 수, capture 크기, face가 분명한 방향의
// 주축 ÷ 둘째 축 하한(bilinear 표본이 이웃 face에 닿지 않는다 — 원본 8 texel에서 face 좌표 0.8은
// 가장자리 texel 중심 안쪽), 회전 각(도)과 아래 반구 색·비율이다.
constexpr uint32 SkySourceSize = 8;
constexpr uint32 SkySourceMips = 2;
constexpr uint32 SkySpecifiedSize = 16;
constexpr float SkyFaceMajorRatio = 1.25f;
// face가 분명한 texel이 전체의 이 몫 이상 비교돼야 한다(face 가운데 영역 — 회전해도 같다).
constexpr uint32 SkyFaceComparedDivisor = 4;
constexpr float SkySpecifiedAngle = 90.0f;
constexpr float SkySpecifiedLower[3] = {0.3f, 0.2f, 0.1f};
constexpr float SkySpecifiedCoverage = 0.5f;
// 원본 face 색(+X·−X·+Y·−Y·+Z·−Z — −X는 음수라 0으로 잘린다, 1보다 큰 값은 자르지 않는다)과 mip
// 1 색(복사는 mip 0만 읽으니 나오면 안 된다 — 모든 face 색보다 크다)이다.
constexpr float SkySourceFaceColors[6][3] = {{1.0f, 0.1f, 0.1f}, {-1.0f, -0.5f, -2.0f},
                                             {0.1f, 1.0f, 0.1f}, {0.1f, 0.1f, 1.0f},
                                             {2.0f, 2.0f, 0.5f}, {0.5f, 0.25f, 4.0f}};
constexpr float SkySourceMipColor = 5.0f;
// 기울기 시험(i — 53.12절): 원본 색이 방향의 일차식 a + b · 방향이다. 채널마다 b가 달라 한 face
// 안의 u·v 뒤집기와 전치가 드러난다. 원본 한 변, 복사의 허용 오차, 축소·필터 밉이 a + k·b ·
// 방향에서 벗어나는 허용 오차, k를 비교하는 밉의 최소 한 변이다.
constexpr uint32 SkyGradientSize = 64;
constexpr double SkyGradientBase = 1.0;
constexpr double SkyGradientSlope[3][3] = {{0.5, 0.15, 0.0}, {0.0, 0.5, 0.15}, {0.15, 0.0, 0.5}};
constexpr double SkyGradientCopyTolerance = 0.003;
// UE 축소는 탄젠트 평면에서 두 texel까지 흩어 읽어 일차식을 조금 휜다. 같은 식을 CPU로 계산하면
// 밉 1–3의 최대 차이가 0.0115·0.0250·0.0427이다. 방향이 어긋나면 0.1을 넘는다.
constexpr double SkyGradientMipTolerance = 0.05;
constexpr double SkyGradientOrderTolerance = 0.005;
constexpr uint32 SkyGradientSmallestMip = 4;
// slot 시험(h)의 배열 cube 수다(slot 0 지우기·slot 1 쓰기).
constexpr uint32 SkySlotTestCubes = 2;
// 대기 ray march capture 대조(j·k — 44.5d절 VC4b5b)의 허용이다: 노출 전 값의 상대 2%와 절대
// 1e-4(fp16 LUT·float 적분 대 double — 먼 하늘빛 LUT·장면 E 대기 대조와 같은 크기).
constexpr double SkyRayMarchRelativeTolerance = 0.02;
constexpr double SkyRayMarchAbsoluteTolerance = 1.0e-4;
// 합성 구름 그림자 맵(k): 한 변 texel 수, u ≥ 0.5 반쪽 texel의 평균 소멸(1/m)·최대 광학 깊이다. 앞
// 깊이는 capture 위치의 맵 깊이라 capture 위치를 지나는 광원 수직 평면 뒤가 그림자다.
constexpr uint32 SkyCloudMapSize = 64;
constexpr float SkyCloudMapExtinction = 1.0e-3f;
constexpr float SkyCloudMapMaxOpticalDepth = 4.0f;
// 대조 실패를 찍는 texel 수 상한이다.
constexpr uint32 SkyRayMarchReportLimit = 4;

// cube 한 벌(mip마다 6면 × size² × RGBA float — readback 순서)이다.
struct SkyCube {
    explicit SkyCube(Allocator& allocator) noexcept
        : mips{Array<float>(allocator), Array<float>(allocator), Array<float>(allocator),
               Array<float>(allocator), Array<float>(allocator), Array<float>(allocator),
               Array<float>(allocator), Array<float>(allocator), Array<float>(allocator),
               Array<float>(allocator), Array<float>(allocator)} {
        static_assert(SkyTestMaxMips == 11 && (1u << (SkyTestMaxMips - 1)) == SkyCopyTestSize,
                      "the sky cube holds every mip of the largest test cube");
    }

    uint32 size = 0;
    uint32 mipCount = 0;
    Array<float> mips[SkyTestMaxMips];

    uint32 MipSize(uint32 mip) const noexcept {
        return size >> mip;
    }

    float At(uint32 mip, uint32 face, uint32 x, uint32 y, uint32 channel) const noexcept {
        const uint32 s = MipSize(mip);
        return mips[mip][((usize{face} * s + y) * s + x) * 4 + channel];
    }
};

// capture의 대기 광원 구성이다(28.9절 RS5g2): 태양만(광원 0), 태양 + 달(광원 1), 달만 광원 0,
// 달만 광원 1.
enum class SkyTestLights : uint8 {
    Sun,
    SunAndMoon,
    MoonAsFirst,
    MoonAsSecond,
};

// 합성 구름 그림자 맵이다(44.5d절 VC4b5b): 대기 광원 0(시험 태양)의 맵 공간과 texel(행 우선 — CPU
// double, GPU는 같은 값의 RGBA16Float), 태양의 대기 강도다.
struct SkyCloudMap {
    explicit SkyCloudMap(Allocator& allocator) noexcept : texels(allocator), halves(allocator) {
    }

    render::VolumetricCloudShadowMap space;
    Array<render::VolumetricCloudShadowTexel> texels;
    Array<uint16> halves;
    float atmosphereStrength = 1.0f;
};

struct SkyRunDesc {
    SkyTestLights lights = SkyTestLights::Sun;
    uint32 size = SkyTestSize;
    float exposure = SkyTestExposure;
    bool atmosphere = true;
    bool fog = false;
    double altitude = SkyTestLowAltitude;
    Vec4 lowerHemisphere{0.0f, 0.0f, 0.0f, -1.0f};
    // View 상수(capture는 읽지 않아야 한다 — 불변 시험)와 읽을 mip 수(0이면 전부)다.
    float viewPreExposure = 1.0f;
    Vec3 viewCamera;
    uint32 readMips = 0;
    // 지정 cube(null이 아니면 capture 대신 복사 — 30.3절 RS7b5b), 그 mip 수와 Z축 회전(도)이다.
    render::RenderHandle specifiedCubemap;
    uint32 specifiedMips = 0;
    float sourceCubemapAngle = 0.0f;
    // capture CS가 곱할 구름 그림자 맵(44.5d절 VC4b5b)이다. null이면 맵 없음(검정 1×1·표본 값 있음
    // 0 — 렌더러의 구름 없는 장면과 같다).
    const SkyCloudMap* cloud = nullptr;
};

struct SkyRunResult {
    explicit SkyRunResult(Allocator& allocator) noexcept
        : capture(allocator), convolved(allocator) {
    }

    SkyCube capture;
    SkyCube convolved;
    Vec4d irradiance[render::SkyIrradianceElementCount];
    // 먼 하늘빛 LUT readback(28.8절 RS5g — 대기가 없는 run은 0)이다.
    Vec3d distantSkyLight;
};

struct SkyRig {
    SkyRig(graphics::Device& device, Allocator& allocator) noexcept
        : device(device), allocator(allocator), handles(allocator), pool(allocator, device),
          arena(allocator), cache(allocator, device), removals(allocator) {
    }

    graphics::Device& device;
    Allocator& allocator;
    render::RenderHandleTable handles;
    render::GraphResourcePool pool;
    FrameArena arena;
    render::PipelineCache cache;
    render::SkyLightShaders sky;
    render::SkyAtmosphereShaders atmosphere;
    Array<render::RenderHandle> removals;
    uint64 frame = 0;

    void Retire(render::RenderHandle handle) noexcept {
        if (handle.IsNull()) {
            return;
        }

        auto begun = handles.BeginRetire(handle);
        if (begun) {
            render::ReleaseRetiredResource(device, handle, begun.Value());
            (void)removals.TryPushBack(handle);
        }
    }
};

// 시험 대기·태양·안개다.
// UE 기본 대기(MaterialSceneSelfTest 장면 E와 같은 값)이고 행성 중심은 world 원점 아래 바닥
// 반경이다 (capture 위치 Z = 고도).
render::RenderSkyAtmosphereDesc SkyTestAtmosphere() noexcept {
    render::RenderSkyAtmosphereDesc atmosphere;
    atmosphere.present = true;
    atmosphere.rayleighScattering = Vec3d(0.005802, 0.013558, 0.0331);
    atmosphere.mieScattering = Vec3d(0.003996, 0.003996, 0.003996);
    atmosphere.mieAbsorption = Vec3d(0.000444, 0.000444, 0.000444);
    atmosphere.mieExtinction = atmosphere.mieScattering + atmosphere.mieAbsorption;
    atmosphere.absorptionExtinction = Vec3d(0.00065, 0.001881, 0.000085);
    atmosphere.absorptionDensity0LayerWidth = 25.0f;
    atmosphere.absorptionDensity0LinearTerm = 1.0f / 15.0f;
    atmosphere.absorptionDensity0ConstantTerm = 1.0f - 25.0f / 15.0f;
    atmosphere.absorptionDensity1LinearTerm = -1.0f / 15.0f;
    atmosphere.absorptionDensity1ConstantTerm = 1.0f + 25.0f / 15.0f;
    atmosphere.groundAlbedo = Vec3d(0.4, 0.4, 0.4);
    atmosphere.planetCenterKm = Vec3d(0.0, 0.0, -atmosphere.bottomRadiusKm);
    return atmosphere;
}

render::RenderLightDesc SkyTestSun() noexcept {
    render::RenderLightDesc sun;
    sun.kind = render::RenderLightKind::Directional;
    // 태양 쪽 방향은 +X face texel (SkySunX, SkySunY)의 중심 방향이다(원반이 있으면 그 texel을
    // 덮는다).
    const Vec3d toward = render::CubemapVector(
        Vec2d((SkySunX + 0.5) / SkyTestSize * 2.0 - 1.0, (SkySunY + 0.5) / SkyTestSize * 2.0 - 1.0),
        0);
    sun.direction =
        toward / math::Sqrt(toward.x * toward.x + toward.y * toward.y + toward.z * toward.z);
    sun.color = Vec3d(10.0, 10.0, 10.0);
    sun.sourceRadius = SkySunSinHalfAngle;
    return sun;
}

render::RenderHeightFogDesc SkyTestFog() noexcept {
    render::RenderHeightFogDesc fog;
    fog.present = true;
    // 실제 장면 범위의 값(MaterialSceneSelfTest와 같은 크기 — falloff는 cm 단위라 작다; 큰 값은
    // 원점 접기를 float denormal로 만들어 GPU가 0으로 내린다)이다.
    fog.density[0] = 0.0008f;
    fog.heightFalloff[0] = 0.0005f;
    fog.height[0] = 0.0;
    fog.inscatteringColor = Vec3d(0.3, 0.4, 0.6);
    fog.maxOpacity = 0.8f;
    return fog;
}

// 시험 안개의 대기 몫이다(28.8절 RS5g — 대기가 있으면 대기 기여와 태양의 지면 transmittance 뒤
// 조도, 없으면 기본값).
render::HeightFogAtmosphereInputs SkyTestFogAtmosphere(bool atmosphere) noexcept {
    render::HeightFogAtmosphereInputs inputs;
    if (!atmosphere) {
        return inputs;
    }

    const render::RenderSkyAtmosphereDesc sky = SkyTestAtmosphere();
    const render::RenderLightDesc sun = SkyTestSun();
    const Vec3d transmittance = render::ComputeSkyTransmittanceAtGround(sky, sun.direction);
    inputs.heightFogContribution = sky.heightFogContribution;
    inputs.lightPresent[0] = true;
    inputs.lightIlluminanceOnGround[0] =
        Vec3d(sun.color.x * transmittance.x, sun.color.y * transmittance.y,
              sun.color.z * transmittance.z);
    inputs.lightDirection[0] = sun.direction;
    return inputs;
}

bool ReadCube(SkyRig& rig, render::RenderHandle handle, uint32 size, uint32 readMips,
              SkyCube& out) noexcept {
    auto texture = rig.handles.Texture(handle);
    if (!texture) {
        return false;
    }

    out.size = size;
    out.mipCount = render::SkyLightCubeMipCount(size);
    if (readMips != 0 && readMips < out.mipCount) {
        out.mipCount = readMips;
    }

    Array<uint16> halves(rig.allocator);
    for (uint32 mip = 0; mip < out.mipCount; ++mip) {
        const uint32 s = size >> mip;
        const usize count = usize{6} * s * s * 4;
        if (!halves.TryResize(count) || !out.mips[mip].TryResize(count) ||
            !rig.device
                 .ReadTexture(texture.Value(), mip, 0,
                              Span<uint8>(reinterpret_cast<uint8*>(halves.Data()),
                                          halves.Size() * sizeof(uint16)))
                 .IsOk()) {
            return false;
        }

        for (usize index = 0; index < count; ++index) {
            out.mips[mip][index] = platform::PlatformMath::HalfToFloat(halves[index]);
        }
    }

    return true;
}

// 대기 광원 1 시험의 달이다(28.9절 RS5g2): 태양과 다른 쪽 높은 하늘, 원반 없음.
render::RenderLightDesc SkyTestMoon() noexcept {
    render::RenderLightDesc moon;
    moon.kind = render::RenderLightKind::Directional;
    moon.direction = Vec3d(-0.5, 0.3, 0.81).TryNormalize().Value();
    moon.color = Vec3d(4.0, 4.0, 4.0);
    return moon;
}

// 구성의 대기 광원 둘이다.
void SkyTestAtmosphereLights(
    SkyTestLights lights,
    render::SkyAtmosphereLight (&out)[render::RenderAtmosphereLightCount]) noexcept {
    const render::RenderLightDesc sun = SkyTestSun();
    const render::RenderLightDesc moon = SkyTestMoon();
    const bool sunFirst = lights == SkyTestLights::Sun || lights == SkyTestLights::SunAndMoon;
    out[0] = render::MakeSkyAtmosphereLight(
        sunFirst ? &sun : (lights == SkyTestLights::MoonAsFirst ? &moon : nullptr));
    out[1] = render::MakeSkyAtmosphereLight(
        lights == SkyTestLights::SunAndMoon || lights == SkyTestLights::MoonAsSecond ? &moon
                                                                                     : nullptr);
}

// 시험 태양(대기 광원 0)의 구름 그림자 맵 기술이다(맵 공간은 기본 구름 층·설정과 capture 위치).
render::RenderLightDesc SkyCloudSun(float atmosphereStrength) noexcept {
    render::RenderLightDesc sun = SkyTestSun();
    sun.atmosphereSunLightIndex = 0;
    sun.castCloudShadows = true;
    sun.cloudShadowOnAtmosphereStrength = atmosphereStrength;
    return sun;
}

// 합성 맵(k)을 만든다: u ≥ 0.5 반쪽 texel은 앞 깊이 = capture 위치의 맵 깊이(fp16 반올림)·
// SkyCloudMapExtinction·SkyCloudMapMaxOpticalDepth, 나머지는 앞 깊이 = far(그림자 없음)·0·0이다.
bool BuildSkyCloudMap(const Vec3d& capturePosition, float atmosphereStrength,
                      SkyCloudMap& out) noexcept {
    const render::RenderLightDesc sun = SkyCloudSun(atmosphereStrength);
    const render::VolumetricCloudLayer layer =
        render::VolumetricCloudLayerOf(render::RenderVolumetricCloudDesc{}, SkyTestAtmosphere());
    out.space = render::VolumetricCloudShadowMapOf(layer, sun, render::VolumetricCloudSettings{},
                                                   capturePosition, 0);
    out.atmosphereStrength = atmosphereStrength;
    const Mat4d toClip = render::VolumetricCloudShadowTranslatedToClip(out.space, capturePosition);
    const Vec4d clip = toClip.TransformVector4(Vec4d(0.0, 0.0, 0.0, 1.0));
    const double captureDepthKm = math::Clamp(1.0 - clip.z, 0.0, 1.0) * out.space.farDepthKm;
    const auto halfOf = [](double value) noexcept {
        return platform::PlatformMath::FloatToHalf(static_cast<float>(value));
    };
    const uint16 shadowed[4] = {halfOf(captureDepthKm), halfOf(SkyCloudMapExtinction),
                                halfOf(SkyCloudMapMaxOpticalDepth), halfOf(0.0)};
    const uint16 clear[4] = {halfOf(out.space.farDepthKm), halfOf(0.0), halfOf(0.0), halfOf(0.0)};
    const usize count = usize{SkyCloudMapSize} * SkyCloudMapSize;
    if (!out.texels.TryResize(count) || !out.halves.TryResize(count * 4)) {
        return false;
    }

    for (uint32 y = 0; y < SkyCloudMapSize; ++y) {
        for (uint32 x = 0; x < SkyCloudMapSize; ++x) {
            const usize index = usize{y} * SkyCloudMapSize + x;
            const uint16* value = x >= SkyCloudMapSize / 2 ? shadowed : clear;
            for (uint32 channel = 0; channel < 4; ++channel) {
                out.halves[index * 4 + channel] = value[channel];
            }

            out.texels[index].frontDepthKm = platform::PlatformMath::HalfToFloat(value[0]);
            out.texels[index].meanExtinction = platform::PlatformMath::HalfToFloat(value[1]);
            out.texels[index].maxOpticalDepth = platform::PlatformMath::HalfToFloat(value[2]);
        }
    }

    return true;
}

// capture CS의 구름 그림자 입력을 그래프에 넣는다(44.5d절 VC4b5b — 렌더러와 같은 모양: 맵 없는
// 광원은 검정 1×1, 표본 값은 capture 위치 기준 상수를 올린 buffer).
bool AddSkyTestCloudShadow(render::RenderGraph& graph, const SkyRunDesc& desc,
                           const Vec3d& capturePosition,
                           render::SkyAtmosphereCloudShadow& out) noexcept {
    const render::VolumetricCloudShadowMap* spaces[render::VolumetricCloudShadowMaxLights] = {};
    render::RenderLightDesc lights[render::VolumetricCloudShadowMaxLights] = {};
    const int32 directional[render::VolumetricCloudShadowMaxLights] = {-1, -1};
    auto black = render::CreateVolumetricCloudShadowBlackTexture(graph);
    if (!black) {
        return false;
    }

    out.maps[0] = black.Value();
    out.maps[1] = black.Value();
    // 이 시험 capture에는 구름 sky AO 맵이 없다(44.5e절 VC5b — 표본 값 present 0, 1×1 검정).
    out.skyAo = black.Value();
    if (desc.cloud != nullptr) {
        graphics::TextureDesc mapDesc;
        mapDesc.width = SkyCloudMapSize;
        mapDesc.height = SkyCloudMapSize;
        mapDesc.format = render::VolumetricCloudShadowFormat;
        mapDesc.usage = graphics::TextureUsage::Sampled;
        auto map = graph.CreateTexture(mapDesc, "SkyTestCloudShadowMap");
        if (!map ||
            !graph
                 .UploadTexture(
                     map.Value(), 0,
                     Span<const uint8>(reinterpret_cast<const uint8*>(desc.cloud->halves.Data()),
                                       desc.cloud->halves.Size() * sizeof(uint16)))
                 .IsOk()) {
            return false;
        }

        out.maps[0] = map.Value();
        spaces[0] = &desc.cloud->space;
        lights[0] = SkyCloudSun(desc.cloud->atmosphereStrength);
    }

    shader::ShaderFloat4 rows[render::CloudShadowSamplingBufferFloat4Count];
    render::PackCloudShadowSamplingBuffer(
        render::ComputeCloudShadowSamplingConstants(spaces, lights, directional, 0u,
                                                    capturePosition),
        render::ComputeCloudSkyAoSamplingConstants(nullptr, capturePosition), rows);
    auto sampling = render::UploadFloat4Buffer(graph, Span<const shader::ShaderFloat4>(rows),
                                               "SkyTestCloudShadowSampling");
    const auto virtualShadows = render::CreateEmptyVirtualShadowReads(graph);
    if (!sampling || !virtualShadows) {
        return false;
    }

    out.opaqueVirtualShadows = virtualShadows.Value();
    out.sampling = sampling.Value();
    return true;
}

// 한 capture를 돌리고 readback한다.
bool RunSkyCapture(SkyRig& rig, render::ShaderSet& set, const SkyRunDesc& desc,
                   SkyRunResult& out) noexcept {
    const render::RenderSkyAtmosphereDesc atmosphere = SkyTestAtmosphere();
    const render::RenderLightDesc sun = SkyTestSun();
    render::SkyAtmosphereLight lights[render::RenderAtmosphereLightCount];
    SkyTestAtmosphereLights(desc.lights, lights);
    const Vec3d capturePosition(0.0, 0.0, desc.altitude);
    const render::SkyAtmosphereViewData viewData = render::ComputeSkyAtmosphereViewData(
        atmosphere, capturePosition, Vec3d(1.0, 0.0, 0.0), 5.0);
    const render::SkyAtmosphereConstants skyConstants =
        render::ComputeSkyAtmosphereConstants(atmosphere, viewData, lights);
    const render::HeightFogConstants fogConstants = render::ComputeHeightFogConstants(
        SkyTestFog(), capturePosition.z, &sun, SkyTestFogAtmosphere(desc.atmosphere));
    render::ViewConstants viewConstants{};
    viewConstants.preExposure = desc.viewPreExposure;
    viewConstants.cameraPositionHigh = {desc.viewCamera.x, desc.viewCamera.y, desc.viewCamera.z};

    render::ConstantBlock viewBlock(rig.allocator,
                                    shader::ShaderParameterLayoutOf<render::ViewConstants>(),
                                    render::ConstantBlockLifetime::PerFrame);
    render::ConstantBlock skyBlock(
        rig.allocator, shader::ShaderParameterLayoutOf<render::SkyAtmosphereConstants>(),
        render::ConstantBlockLifetime::PerFrame);
    render::ConstantBlock fogBlock(rig.allocator,
                                   shader::ShaderParameterLayoutOf<render::HeightFogConstants>(),
                                   render::ConstantBlockLifetime::PerFrame);
    const render::SharedConstantSlotTable& slots = shaders::Host().SharedConstantSlots();
    render::SharedConstantBindings bindings(slots);
    bool ok = viewBlock.Initialize().IsOk() && skyBlock.Initialize().IsOk() &&
              fogBlock.Initialize().IsOk() && viewBlock.SetStruct(viewConstants).IsOk() &&
              skyBlock.SetStruct(skyConstants).IsOk() && fogBlock.SetStruct(fogConstants).IsOk() &&
              viewBlock.Commit(rig.device).IsOk() && skyBlock.Commit(rig.device).IsOk() &&
              fogBlock.Commit(rig.device).IsOk() && bindings.Bind("View", &viewBlock).IsOk() &&
              bindings.Bind("SkyAtmosphere", &skyBlock).IsOk() &&
              bindings.Bind("Fog", &fogBlock).IsOk();
    SkyCheck(ok, "the sky light capture constants are bound");
    render::RenderHandle captureHandle;
    render::RenderHandle convolvedHandle;
    render::RenderHandle irradianceHandle;
    render::RenderHandle irradianceRowsHandle;
    render::RenderHandle distantHandle;
    render::GraphTexture distantLut;
    if (ok) {
        auto cleared = rig.arena.Reset();
        (void)cleared;
        render::RenderGraphDesc graphDesc;
        graphDesc.device = &rig.device;
        graphDesc.handles = &rig.handles;
        graphDesc.pool = &rig.pool;
        graphDesc.arena = &rig.arena;
        graphDesc.frame = ++rig.frame;
        render::RenderGraph graph(graphDesc);
        render::SkyLightCaptureInputs inputs;
        inputs.bindings = &bindings;
        inputs.size = desc.size;
        inputs.exposure = desc.exposure;
        inputs.atmosphere = desc.atmosphere;
        inputs.fog = desc.fog;
        inputs.lowerHemisphere = desc.lowerHemisphere;
        if (!desc.specifiedCubemap.IsNull()) {
            auto imported = render::ImportSkyLightSpecifiedCubemap(
                rig.device, rig.handles, graph,
                render::RenderTextureRef{desc.specifiedCubemap.slot}, desc.specifiedMips);
            ok = imported.IsOk();
            SkyCheck(ok, "the specified sky cubemap imports into the graph");
            if (ok) {
                inputs.specifiedCubemap = imported.Value();
                inputs.sourceCubemapAngle = desc.sourceCubemapAngle;
            }
        }

        if (ok && desc.specifiedCubemap.IsNull()) {
            ok = AddSkyTestCloudShadow(graph, desc, capturePosition, inputs.cloudShadow);
            SkyCheck(ok, "the sky light capture cloud shadow inputs are added");
        }

        if (ok && desc.atmosphere) {
            auto luts = render::AddSkyAtmosphereSceneLutPasses(graph, rig.cache, set,
                                                               rig.atmosphere, bindings);
            ok = luts.IsOk();
            if (ok) {
                inputs.transmittanceLut = luts.Value().transmittance;
                inputs.multiScatteringLut = luts.Value().multiScattering;
                inputs.distantSkyLightLut = luts.Value().distantSkyLight;
                distantLut = luts.Value().distantSkyLight;
            }
        }

        auto captured =
            ok ? render::AddSkyLightCapturePasses(graph, rig.cache, set, rig.sky, inputs)
               : Result<render::SkyLightCaptureOutputs>::Failure(ErrorCode::InvalidArgument);
        SkyCheck(captured.IsOk(), "the sky light capture passes are added");
        if (captured) {
            auto capture =
                graph.ExportTexture(captured.Value().capture, graphics::ResourceAccess::SrvCompute);
            auto convolved = graph.ExportTexture(captured.Value().convolved,
                                                 graphics::ResourceAccess::SrvCompute);
            auto irradiance = graph.ExportTexture(captured.Value().irradiance,
                                                  graphics::ResourceAccess::SrvCompute);
            // 구운 조명 정책이 읽는 조도 행(Renderer 30.6.12절)이다.
            auto rows = render::AddSkyIrradianceRowsPass(graph, rig.cache, set, rig.sky, bindings,
                                                         captured.Value().irradiance);
            SkyCheck(rows && !rows.Value().IsNull(), "the sky irradiance rows pass is added");
            auto exportedRows =
                rows && !rows.Value().IsNull()
                    ? graph.ExportBuffer(rows.Value(), graphics::ResourceAccess::CopySource)
                    : Result<render::RenderHandle>::Failure(ErrorCode::NotFound);
            irradianceRowsHandle = exportedRows ? exportedRows.Value() : render::RenderHandle{};
            ok = capture && convolved && irradiance && exportedRows;
            if (ok && !distantLut.IsNull()) {
                auto distant =
                    graph.ExportTexture(distantLut, graphics::ResourceAccess::SrvCompute);
                ok = distant.IsOk();
                distantHandle = distant ? distant.Value() : render::RenderHandle{};
            }

            captureHandle = capture ? capture.Value() : render::RenderHandle{};
            convolvedHandle = convolved ? convolved.Value() : render::RenderHandle{};
            irradianceHandle = irradiance ? irradiance.Value() : render::RenderHandle{};
            auto executed =
                ok ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
            SkyCheck(executed.IsOk(), "the sky light capture graph executes");
            if (!executed) {
                printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
                       graph.LastError().Data());
            }

            ok = executed.IsOk();
        } else {
            ok = false;
        }
    }

    SkyCheck(rig.device.WaitIdle().IsOk(), "the device finishes the sky light capture");
    if (ok) {
        ok = ReadCube(rig, captureHandle, desc.size, desc.readMips, out.capture) &&
             ReadCube(rig, convolvedHandle, desc.size, desc.readMips, out.convolved);
        float values[render::SkyIrradianceElementCount * 4];
        auto irradianceTexture = rig.handles.Texture(irradianceHandle);
        ok = ok && irradianceTexture &&
             rig.device
                 .ReadTexture(irradianceTexture.Value(), 0, 0,
                              Span<uint8>(reinterpret_cast<uint8*>(values), sizeof(values)))
                 .IsOk();
        float rowValues[render::SkyIrradianceElementCount * 4];
        auto irradianceRows = rig.handles.Buffer(irradianceRowsHandle);
        ok = ok && irradianceRows &&
             rig.device
                 .ReadBuffer(irradianceRows.Value(), 0,
                             Span<uint8>(reinterpret_cast<uint8*>(rowValues), sizeof(rowValues)))
                 .IsOk();
        SkyCheck(ok && platform::MemoryCompare(rowValues, values, sizeof(values)) == 0,
                 "the sky irradiance rows hold the bits of the irradiance texture");
        for (uint32 index = 0; ok && index < render::SkyIrradianceElementCount; ++index) {
            out.irradiance[index] = Vec4d(values[index * 4], values[index * 4 + 1],
                                          values[index * 4 + 2], values[index * 4 + 3]);
        }

        out.distantSkyLight = Vec3d();
        if (ok && !distantHandle.IsNull()) {
            uint16 halves[4] = {};
            auto distantTexture = rig.handles.Texture(distantHandle);
            ok = distantTexture &&
                 rig.device
                     .ReadTexture(distantTexture.Value(), 0, 0,
                                  Span<uint8>(reinterpret_cast<uint8*>(halves), sizeof(halves)))
                     .IsOk();
            out.distantSkyLight = Vec3d(platform::PlatformMath::HalfToFloat(halves[0]),
                                        platform::PlatformMath::HalfToFloat(halves[1]),
                                        platform::PlatformMath::HalfToFloat(halves[2]));
        }
    }

    SkyCheck(ok, "the sky light capture reads back");
    rig.Retire(captureHandle);
    rig.Retire(convolvedHandle);
    rig.Retire(irradianceHandle);
    rig.Retire(irradianceRowsHandle);
    rig.Retire(distantHandle);
    viewBlock.Release(rig.device);
    skyBlock.Release(rig.device);
    fogBlock.Release(rig.device);
    return ok;
}

// --- CPU 이식(SkyLightCapture.rsf — float 연산) ---

struct SkyVec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

SkyVec3 SkyCubemapVector(float u, float v, uint32 face) noexcept {
    switch (face) {
    case 0:
        return {1.0f, -v, -u};
    case 1:
        return {-1.0f, -v, u};
    case 2:
        return {u, 1.0f, v};
    case 3:
        return {u, -1.0f, -v};
    case 4:
        return {u, -v, 1.0f};
    default:
        return {-u, -v, -1.0f};
    }
}

float SkyLength(const SkyVec3& v) noexcept {
    return static_cast<float>(
        platform::PlatformMath::Sqrt(static_cast<double>(v.x * v.x + v.y * v.y + v.z * v.z)));
}

SkyVec3 SkyNormalize(const SkyVec3& v) noexcept {
    const float length = SkyLength(v);
    return {v.x / length, v.y / length, v.z / length};
}

SkyVec3 SkyCross(const SkyVec3& a, const SkyVec3& b) noexcept {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

double SkyAbs(double value) noexcept {
    return value < 0.0 ? -value : value;
}

// 면·mip 하나의 texel 후보(경계 동점이면 양쪽)를 읽어 최소·최대를 넓힌다.
void SkyGatherFace(const SkyCube& cube, uint32 mip, uint32 face, double u, double v,
                   float (&low)[4], float (&high)[4]) noexcept {
    const uint32 s = cube.MipSize(mip);
    const double coordinates[2] = {(u * 0.5 + 0.5) * s, (v * 0.5 + 0.5) * s};
    int32 candidates[2][2];
    uint32 counts[2];
    for (uint32 axis = 0; axis < 2; ++axis) {
        const double rounded = platform::PlatformMath::Floor(coordinates[axis] + 0.5);
        const int32 floor = static_cast<int32>(platform::PlatformMath::Floor(coordinates[axis]));
        if (SkyAbs(coordinates[axis] - rounded) < SkyTexelTieWidth) {
            candidates[axis][0] = static_cast<int32>(rounded) - 1;
            candidates[axis][1] = static_cast<int32>(rounded);
            counts[axis] = 2;
        } else {
            candidates[axis][0] = floor;
            counts[axis] = 1;
        }
    }

    for (uint32 ix = 0; ix < counts[0]; ++ix) {
        for (uint32 iy = 0; iy < counts[1]; ++iy) {
            int32 x = candidates[0][ix];
            int32 y = candidates[1][iy];
            x = x < 0 ? 0 : (x >= static_cast<int32>(s) ? static_cast<int32>(s) - 1 : x);
            y = y < 0 ? 0 : (y >= static_cast<int32>(s) ? static_cast<int32>(s) - 1 : y);
            for (uint32 channel = 0; channel < 4; ++channel) {
                const float value =
                    cube.At(mip, face, static_cast<uint32>(x), static_cast<uint32>(y), channel);
                low[channel] = value < low[channel] ? value : low[channel];
                high[channel] = value > high[channel] ? value : high[channel];
            }
        }
    }
}

// point cube 표본이다(면 선택·가까운 texel·가까운 mip — D3D 규칙). 경계(면·texel·mip) 동점에
// 가까우면 하드웨어가 어느 쪽을 골랐는지 알 수 없으므로 후보를 모두 읽어 중간값을 out에, 반폭 ×
// weight를 spread에 더한다(대조 허용에 들어간다).
void SkySamplePoint(const SkyCube& cube, const SkyVec3& direction, double lod, float weight,
                    float (&spread)[4], float (&out)[4]) noexcept {
    uint32 mips[2] = {0, 0};
    uint32 mipCount = 1;
    if (lod > 0.0) {
        const double fraction = lod - platform::PlatformMath::Floor(lod);
        mips[0] = static_cast<uint32>(platform::PlatformMath::Floor(lod + 0.5));
        if (SkyAbs(fraction - 0.5) < SkyMipTieWidth) {
            mips[0] = static_cast<uint32>(platform::PlatformMath::Floor(lod));
            mips[1] = mips[0] + 1;
            mipCount = 2;
        }
    }

    const double axes[3] = {SkyAbs(direction.x), SkyAbs(direction.y), SkyAbs(direction.z)};
    const double largest = axes[0] > axes[1] ? (axes[0] > axes[2] ? axes[0] : axes[2])
                                             : (axes[1] > axes[2] ? axes[1] : axes[2]);
    float low[4] = {3.0e38f, 3.0e38f, 3.0e38f, 3.0e38f};
    float high[4] = {-3.0e38f, -3.0e38f, -3.0e38f, -3.0e38f};
    for (uint32 m = 0; m < mipCount; ++m) {
        const uint32 mip = mips[m] >= cube.mipCount ? cube.mipCount - 1 : mips[m];
        for (uint32 axis = 0; axis < 3; ++axis) {
            if (largest - axes[axis] > SkyFaceTieWidth * largest) {
                continue;
            }

            const double a = axes[axis];
            const float sign = axis == 0 ? direction.x : (axis == 1 ? direction.y : direction.z);
            uint32 face = axis * 2 + (sign >= 0.0f ? 0u : 1u);
            double u = 0.0;
            double v = 0.0;
            if (axis == 0) {
                u = (face == 0 ? -direction.z : direction.z) / a;
                v = -direction.y / a;
            } else if (axis == 1) {
                u = direction.x / a;
                v = (face == 2 ? direction.z : -direction.z) / a;
            } else {
                u = (face == 4 ? direction.x : -direction.x) / a;
                v = -direction.y / a;
            }

            SkyGatherFace(cube, mip, face, u, v, low, high);
        }
    }

    for (uint32 channel = 0; channel < 4; ++channel) {
        out[channel] = 0.5f * (low[channel] + high[channel]);
        spread[channel] += 0.5f * (high[channel] - low[channel]) * weight;
    }
}

bool SkyNear(float actual, float expected, float spread = 0.0f) noexcept {
    const float difference = actual > expected ? actual - expected : expected - actual;
    const float magnitude = expected < 0.0f ? -expected : expected;
    return difference <= SkyAbsoluteTolerance + SkyRelativeTolerance * magnitude + spread;
}

// UE DownsampleCS의 CPU 이식(mip k texel 하나 — 원본은 mip k − 1)이다.
void SkyCpuDownsample(const SkyCube& cube, uint32 mip, uint32 face, uint32 x, uint32 y,
                      float (&spread)[4], float (&out)[4]) noexcept {
    const uint32 mipSize = cube.MipSize(mip);
    const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(mipSize) * 2.0f - 1.0f;
    const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(mipSize) * 2.0f - 1.0f;
    const SkyVec3 coordinates = SkyCubemapVector(u, v, face);
    const SkyVec3 tangentZ = SkyNormalize(coordinates);
    const SkyVec3 tangentX = SkyNormalize(SkyCross(SkyCubemapVector(u, v + 1.0f, face), tangentZ));
    const SkyVec3 tangentY = SkyCross(tangentZ, tangentX);
    const float offset = 2.0f * 2.0f / static_cast<float>(mipSize);
    const float diagonal = SkyDownsampleDiagonal;
    const float offsets[8][2] = {
        {-diagonal, -diagonal}, {diagonal, -diagonal}, {-diagonal, diagonal}, {diagonal, diagonal},
        {0.0f, -1.0f},          {-1.0f, 0.0f},         {1.0f, 0.0f},          {0.0f, 1.0f}};
    float sum[4];
    float sample[4];
    const auto sampleMip = [&](const SkyVec3& direction, float weight,
                               float (&result)[4]) noexcept {
        // lod는 원본 mip(mip − 1)에 고정한다.
        SkySamplePoint(cube, direction, static_cast<double>(mip - 1), weight, spread, result);
    };
    sampleMip(coordinates, 1.0f, sum);
    for (const auto& tap : offsets) {
        SkyVec3 direction = coordinates;
        direction.x += tangentX.x * (tap[0] * offset) + tangentY.x * (tap[1] * offset);
        direction.y += tangentX.y * (tap[0] * offset) + tangentY.y * (tap[1] * offset);
        direction.z += tangentX.z * (tap[0] * offset) + tangentY.z * (tap[1] * offset);
        sampleMip(direction, SkyDownsampleWeight, sample);
        for (uint32 channel = 0; channel < 4; ++channel) {
            sum[channel] += sample[channel] * SkyDownsampleWeight;
        }
    }

    for (uint32 channel = 0; channel < 4; ++channel) {
        out[channel] = sum[channel] * (1.0f / (1.0f + 1.0f + 2.0f));
        spread[channel] *= 1.0f / (1.0f + 1.0f + 2.0f);
    }
}

float SkyReverseBitsFloat(uint32 bits) noexcept {
    bits = (bits << 16) | (bits >> 16);
    bits = ((bits & 0x00ff00ffu) << 8) | ((bits & 0xff00ff00u) >> 8);
    bits = ((bits & 0x0f0f0f0fu) << 4) | ((bits & 0xf0f0f0f0u) >> 4);
    bits = ((bits & 0x33333333u) << 2) | ((bits & 0xccccccccu) >> 2);
    bits = ((bits & 0x55555555u) << 1) | ((bits & 0xaaaaaaaau) >> 1);
    return static_cast<float>(bits) * 2.3283064365386963e-10f;
}

// UE FilterCS의 CPU 이식(convolved mip texel 하나 — 원본은 capture cube 전체)이다.
void SkyCpuFilter(const SkyCube& capture, uint32 mip, uint32 face, uint32 x, uint32 y,
                  float (&spread)[4], float (&out)[4]) noexcept {
    const uint32 mipSize = capture.MipSize(mip);
    const float pi = math::Pi<float>;
    const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(mipSize) * 2.0f - 1.0f;
    const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(mipSize) * 2.0f - 1.0f;
    const SkyVec3 coordinates = SkyCubemapVector(u, v, face);
    const SkyVec3 normal = SkyNormalize(coordinates);
    const float side = normal.z >= 0.0f ? 1.0f : -1.0f;
    const float a = -1.0f / (side + normal.z);
    const float b = normal.x * normal.y * a;
    const SkyVec3 tangentX{1.0f + side * a * normal.x * normal.x, side * b, -side * normal.x};
    const SkyVec3 tangentY{b, side + a * normal.y * normal.y, -normal.y};
    const float roughness = static_cast<float>(render::ReflectionCaptureRoughnessFromMip(
        static_cast<double>(mip), static_cast<double>(capture.mipCount - 1)));
    const auto toWorld = [&](const SkyVec3& local) noexcept {
        return SkyVec3{local.x * tangentX.x + local.y * tangentY.x + local.z * normal.x,
                       local.x * tangentX.y + local.y * tangentY.y + local.z * normal.y,
                       local.x * tangentX.z + local.y * tangentY.z + local.z * normal.z};
    };
    for (float& channel : out) {
        channel = 0.0f;
    }

    if (roughness < SkyFilterCopyRoughness) {
        SkySamplePoint(capture, coordinates, 0.0, 1.0f, spread, out);
        return;
    }

    const uint32 cubeSize = 1u << (capture.mipCount - 1);
    const float solidAngleTexel = 4.0f * pi / static_cast<float>(6u * cubeSize * cubeSize) * 2.0f;
    const uint32 count = roughness < SkyFilterLowRoughness ? SkyFilterLowSamples : SkyFilterSamples;
    float sample[4];
    if (roughness > SkyFilterCosineRoughness) {
        for (uint32 index = 0; index < count; ++index) {
            const float e1 = static_cast<float>(index) / static_cast<float>(count);
            const float e2 = SkyReverseBitsFloat(index);
            const float phi = 2.0f * pi * e1;
            const float cosTheta = static_cast<float>(platform::PlatformMath::Sqrt(e2));
            const float sinTheta =
                static_cast<float>(platform::PlatformMath::Sqrt(1.0f - cosTheta * cosTheta));
            const SkyVec3 local{sinTheta * static_cast<float>(platform::PlatformMath::Cos(phi)),
                                sinTheta * static_cast<float>(platform::PlatformMath::Sin(phi)),
                                cosTheta};
            // 셰이더 SkyFilterMinPdf(첫 표본 PDF 0 → 최대 mip과 같은 결과)다.
            const float pdf = local.z / pi > SkyFilterMinPdf ? local.z / pi : SkyFilterMinPdf;
            const float solidAngleSample = 1.0f / (static_cast<float>(count) * pdf);
            const double lod =
                0.5 * platform::PlatformMath::Log2(solidAngleSample / solidAngleTexel);
            SkySamplePoint(capture, toWorld(local), lod, 1.0f, spread, sample);
            for (uint32 channel = 0; channel < 4; ++channel) {
                out[channel] += sample[channel];
            }
        }

        for (uint32 channel = 0; channel < 4; ++channel) {
            out[channel] /= static_cast<float>(count);
            spread[channel] /= static_cast<float>(count);
        }

        return;
    }

    const float a2 = roughness * roughness * roughness * roughness;
    float weight = 0.0f;
    for (uint32 index = 0; index < count; ++index) {
        const float e1 = static_cast<float>(index) / static_cast<float>(count);
        const float e2 = SkyReverseBitsFloat(index) * SkyFilterHammersleyClamp;
        const float phi = 2.0f * pi * e1;
        const float cosTheta = static_cast<float>(
            platform::PlatformMath::Sqrt((1.0f - e2) / (1.0f + (a2 - 1.0f) * e2)));
        const float sinTheta =
            static_cast<float>(platform::PlatformMath::Sqrt(1.0f - cosTheta * cosTheta));
        const SkyVec3 h{sinTheta * static_cast<float>(platform::PlatformMath::Cos(phi)),
                        sinTheta * static_cast<float>(platform::PlatformMath::Sin(phi)), cosTheta};
        const SkyVec3 local{2.0f * h.z * h.x, 2.0f * h.z * h.y, 2.0f * h.z * h.z - 1.0f};
        if (local.z > 0.0f) {
            const float d = (h.z * a2 - h.z) * h.z + 1.0f;
            const float pdf = a2 / (pi * d * d) * 0.25f;
            const float solidAngleSample = 1.0f / (static_cast<float>(count) * pdf);
            const double lod =
                0.5 * platform::PlatformMath::Log2(solidAngleSample / solidAngleTexel);
            SkySamplePoint(capture, toWorld(local), lod, local.z, spread, sample);
            for (uint32 channel = 0; channel < 4; ++channel) {
                out[channel] += sample[channel] * local.z;
            }

            weight += local.z;
        }
    }

    for (uint32 channel = 0; channel < 4; ++channel) {
        out[channel] /= weight;
        spread[channel] /= weight;
    }
}

// UE ComputeSkyEnvMapDiffuseIrradianceCS의 CPU 이식이다(convolved mip — 셰이더와 같은 반씩 합
// 순서).
void SkyCpuIrradiance(const SkyCube& convolved, Vec4d (&out)[render::SkyIrradianceElementCount],
                      Vec4d (&bound)[render::SkyIrradianceElementCount]) noexcept {
    constexpr uint32 Samples = 64;
    double shared[Samples][27];
    // 계수마다 동점 후보 반폭의 절대 합(|기저| × 가중 × 반폭)이다.
    double uncertainty[27] = {};
    const uint32 mip = convolved.mipCount - 1 - render::SkyIrradianceSourceSizeLog2;
    for (uint32 index = 0; index < Samples; ++index) {
        const uint32 x = index % 8;
        const uint32 y = index / 8;
        const float e1 = (static_cast<float>(x) + 0.5f) / 8.0f;
        const float e2 = (static_cast<float>(y) + 0.5f) / 8.0f;
        const float phi = 2.0f * math::Pi<float> * e1;
        const float cosTheta = 1.0f - 2.0f * e2;
        const float sinTheta =
            static_cast<float>(platform::PlatformMath::Sqrt(1.0f - cosTheta * cosTheta));
        const SkyVec3 direction{sinTheta * static_cast<float>(platform::PlatformMath::Cos(phi)),
                                sinTheta * static_cast<float>(platform::PlatformMath::Sin(phi)),
                                cosTheta};
        float sample[4];
        float spread[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        SkySamplePoint(convolved, direction, static_cast<double>(mip), 1.0f, spread, sample);
        double basis[render::SkyShCoefficientCount];
        render::SkyShBasis(Vec3d(direction.x, direction.y, direction.z), basis);
        const double weight = 4.0 * math::Pi<double> / Samples;
        for (uint32 coefficient = 0; coefficient < 9; ++coefficient) {
            shared[index][coefficient] = basis[coefficient] * sample[0] * weight;
            shared[index][9 + coefficient] = basis[coefficient] * sample[1] * weight;
            shared[index][18 + coefficient] = basis[coefficient] * sample[2] * weight;
            const double magnitude = SkyAbs(basis[coefficient]) * weight;
            uncertainty[coefficient] += magnitude * spread[0];
            uncertainty[9 + coefficient] += magnitude * spread[1];
            uncertainty[18 + coefficient] += magnitude * spread[2];
        }
    }

    for (uint32 stride = Samples / 2; stride > 0; stride >>= 1) {
        for (uint32 index = 0; index < stride; ++index) {
            for (uint32 value = 0; value < 27; ++value) {
                shared[index][value] += shared[index + stride][value];
            }
        }
    }

    double red[9];
    double green[9];
    double blue[9];
    for (uint32 index = 0; index < 9; ++index) {
        red[index] = shared[0][index];
        green[index] = shared[0][9 + index];
        blue[index] = shared[0][18 + index];
    }

    render::PackSkyIrradiance(red, green, blue, out);
    // 재배치 계수의 절댓값으로 반폭을 옮긴다(PackSkyIrradiance와 같은 식, 합은 절댓값 합).
    const double sqrtPi = platform::PlatformMath::Sqrt(math::Pi<double>);
    const double c0 = 1.0 / (2.0 * sqrtPi);
    const double c1 = platform::PlatformMath::Sqrt(3.0) / (3.0 * sqrtPi);
    const double c2 = platform::PlatformMath::Sqrt(15.0) / (8.0 * sqrtPi);
    const double c3 = platform::PlatformMath::Sqrt(5.0) / (16.0 * sqrtPi);
    const double c4 = 0.5 * c2;
    for (uint32 channel = 0; channel < 3; ++channel) {
        const double* u = uncertainty + channel * 9;
        bound[channel] = Vec4d(c1 * u[3], c1 * u[1], c1 * u[2], c0 * u[0] + c3 * u[6]);
        bound[3 + channel] = Vec4d(c2 * u[4], c2 * u[5], 3.0 * c3 * u[6], c2 * u[7]);
    }

    bound[6] = Vec4d(c4 * uncertainty[8], c4 * uncertainty[17], c4 * uncertainty[26], 0.0);
    const double average = (uncertainty[0] + uncertainty[9] + uncertainty[18]) /
                           (SkyShBand0Basis * 4.0 * math::Pi<double>)*SkyChannelAverage;
    bound[7] = Vec4d(average, average, average, average);
}

// 단계 대조: CPU 함수 결과(중간값과 동점 반폭)와 GPU cube mip을 texel마다 비교한다.
template <typename Cpu>
void CheckSkyStage(const SkyCube& gpu, uint32 mip, Cpu cpu, const char* what) noexcept {
    const uint32 s = gpu.MipSize(mip);
    uint32 mismatches = 0;
    for (uint32 face = 0; face < 6; ++face) {
        for (uint32 y = 0; y < s; ++y) {
            for (uint32 x = 0; x < s; ++x) {
                float spread[4] = {0.0f, 0.0f, 0.0f, 0.0f};
                float expected[4];
                cpu(face, x, y, spread, expected);
                bool same = true;
                for (uint32 channel = 0; channel < 3; ++channel) {
                    const float reference = platform::PlatformMath::HalfToFloat(
                        platform::PlatformMath::FloatToHalf(expected[channel]));
                    same = same &&
                           SkyNear(gpu.At(mip, face, x, y, channel), reference, spread[channel]);
                }

                if (!same) {
                    if (mismatches == 0) {
                        printf(
                            "    mip %u face %u (%u, %u) GPU (%.6f, %.6f, %.6f) CPU (%.6f, %.6f, "
                            "%.6f) spread %.6f\n",
                            mip, face, x, y, gpu.At(mip, face, x, y, 0), gpu.At(mip, face, x, y, 1),
                            gpu.At(mip, face, x, y, 2), expected[0], expected[1], expected[2],
                            spread[0]);
                    }

                    ++mismatches;
                }
            }
        }
    }

    if (mismatches != 0) {
        printf("    %s: %u of %u texels differ\n", what, mismatches, 6u * s * s);
    }

    SkyCheck(mismatches == 0, what);
}

float SkyLuminance(const SkyCube& cube, uint32 face, uint32 x, uint32 y) noexcept {
    return cube.At(0, face, x, y, 0) * 0.3f + cube.At(0, face, x, y, 1) * 0.59f +
           cube.At(0, face, x, y, 2) * 0.11f;
}

float SkyHalfRound(float value) noexcept {
    return platform::PlatformMath::HalfToFloat(platform::PlatformMath::FloatToHalf(value));
}

// RGBA16Float cube를 만들어 handle로 묶는다. pixels는 mip 0부터, mip 안은 face 순서다. 실패하면
// null handle이다(호출자가 실패로 센다).
render::RenderHandle CreateSkyCubeTexture(SkyRig& rig, uint32 size, uint32 mips,
                                          Span<const uint16> pixels) noexcept {
    graphics::TextureDesc desc;
    desc.dimension = graphics::TextureDimension::TextureCube;
    desc.width = size;
    desc.height = size;
    desc.format = graphics::PixelFormat::RGBA16Float;
    desc.mipLevels = mips;
    auto handle = rig.handles.Reserve(render::RenderResourceKind::Texture);
    if (!handle) {
        return {};
    }

    auto created = rig.device.CreateTexture(
        desc, Span<const uint8>(reinterpret_cast<const uint8*>(pixels.Data()),
                                pixels.Size() * sizeof(uint16)));
    if (!created || !rig.handles.BindTexture(handle.Value(), created.Value())) {
        if (created) {
            rig.device.Retire(created.Value());
        }

        if (rig.handles.BeginRetire(handle.Value())) {
            (void)rig.handles.Remove(handle.Value());
        }

        return {};
    }

    return handle.Value();
}

// 지정 cube 원본(face마다 한 색, mip 1은 SkySourceMipColor)을 만든다.
render::RenderHandle CreateSkySourceCube(SkyRig& rig) noexcept {
    Array<uint16> pixels(rig.allocator);
    // mip 0부터, mip 안은 face 순서다(Device::CreateTexture 배치).
    for (uint32 mip = 0; mip < SkySourceMips; ++mip) {
        const uint32 s = SkySourceSize >> mip;
        for (uint32 face = 0; face < 6; ++face) {
            for (uint32 texel = 0; texel < s * s; ++texel) {
                for (uint32 channel = 0; channel < 4; ++channel) {
                    const float value = channel == 3 ? 1.0f
                                        : mip == 0   ? SkySourceFaceColors[face][channel]
                                                     : SkySourceMipColor;
                    if (!pixels.TryPushBack(platform::PlatformMath::FloatToHalf(value))) {
                        return {};
                    }
                }
            }
        }
    }

    return CreateSkyCubeTexture(rig, SkySourceSize, SkySourceMips, pixels.View());
}

// cube texel 중심의 단위 방향이다.
Vec3d SkyTexelDirection(uint32 size, uint32 face, uint32 x, uint32 y) noexcept {
    const Vec3d direction = render::CubemapVector(
        Vec2d((x + 0.5) / size * 2.0 - 1.0, (y + 0.5) / size * 2.0 - 1.0), face);
    return direction / direction.Length();
}

double SkyGradientTerm(uint32 channel, const Vec3d& direction) noexcept {
    const double (&slope)[3] = SkyGradientSlope[channel];
    return slope[0] * direction.x + slope[1] * direction.y + slope[2] * direction.z;
}

// 색이 방향의 일차식인 cube(i)를 만든다.
render::RenderHandle CreateSkyGradientCube(SkyRig& rig) noexcept {
    Array<uint16> pixels(rig.allocator);
    for (uint32 face = 0; face < 6; ++face) {
        for (uint32 y = 0; y < SkyGradientSize; ++y) {
            for (uint32 x = 0; x < SkyGradientSize; ++x) {
                const Vec3d direction = SkyTexelDirection(SkyGradientSize, face, x, y);
                for (uint32 channel = 0; channel < 4; ++channel) {
                    const double value =
                        channel == 3 ? 1.0 : SkyGradientBase + SkyGradientTerm(channel, direction);
                    if (!pixels.TryPushBack(
                            platform::PlatformMath::FloatToHalf(static_cast<float>(value)))) {
                        return {};
                    }
                }
            }
        }
    }

    return CreateSkyCubeTexture(rig, SkyGradientSize, 1, pixels.View());
}

// 밉 하나를 a + k × b · 방향에 맞춘 결과다: 가장 잘 맞는 k와 남은 최대 차이다. 방향은 원본을
// Z축으로 angleDegrees 돌려 읽은 자리다.
struct SkyGradientFit {
    double scale = 0.0;
    double error = 0.0;
};

SkyGradientFit FitSkyGradient(const SkyCube& cube, uint32 mip, float angleDegrees) noexcept {
    const double radians = math::DegreesToRadians(static_cast<double>(angleDegrees));
    const double sine = math::Sin(radians);
    const double cosine = math::Cos(radians);
    const uint32 s = cube.MipSize(mip);
    double product = 0.0;
    double square = 0.0;
    SkyGradientFit fit;
    // 첫 바퀴는 k를, 둘째 바퀴는 그 k의 차이를 구한다.
    for (uint32 pass = 0; pass < 2; ++pass) {
        for (uint32 face = 0; face < 6; ++face) {
            for (uint32 texel = 0; texel < s * s; ++texel) {
                const uint32 x = texel % s;
                const uint32 y = texel / s;
                const Vec3d base = SkyTexelDirection(s, face, x, y);
                const Vec3d turned(base.x * cosine - base.y * sine, base.x * sine + base.y * cosine,
                                   base.z);
                for (uint32 channel = 0; channel < 3; ++channel) {
                    const double term = SkyGradientTerm(channel, turned);
                    const double value =
                        static_cast<double>(cube.At(mip, face, x, y, channel)) - SkyGradientBase;
                    if (pass == 0) {
                        product += value * term;
                        square += term * term;
                    } else {
                        fit.error = math::Max(fit.error, math::Abs(value - fit.scale * term));
                    }
                }
            }
        }

        fit.scale = pass == 0 ? product / square : fit.scale;
    }

    return fit;
}

// (i) 대조: 복사(축소 전 밉 0)는 k가 1이다. 축소·필터 밉은 모두 일차식에 가깝고, 필터 밉의 k는 밉이
// 오를수록 줄어든다(대칭인 필터는 일차 성분의 크기만 줄인다).
void CheckSkyGradient(const SkyRunResult& result, float angleDegrees) noexcept {
    const SkyGradientFit copy = FitSkyGradient(result.capture, 0, angleDegrees);
    printf("    (i) copy: scale %.5f, error %.5f\n", copy.scale, copy.error);
    SkyCheck(math::Abs(copy.scale - 1.0) <= SkyGradientCopyTolerance &&
                 copy.error <= SkyGradientCopyTolerance,
             "(i) the rotated copy keeps the direction inside every face");
    double worst = 0.0;
    double previous = 1.0;
    bool ordered = true;
    for (uint32 mip = 0;
         mip < result.convolved.mipCount && result.convolved.MipSize(mip) >= SkyGradientSmallestMip;
         ++mip) {
        const SkyGradientFit capture = FitSkyGradient(result.capture, mip, angleDegrees);
        const SkyGradientFit filtered = FitSkyGradient(result.convolved, mip, angleDegrees);
        printf("    (i) mip %u: capture scale %.5f error %.5f, filtered scale %.5f error %.5f\n",
               mip, capture.scale, capture.error, filtered.scale, filtered.error);
        worst = math::Max(worst, math::Max(capture.error, filtered.error));
        ordered = ordered && filtered.scale > 0.0 &&
                  filtered.scale <= previous + SkyGradientOrderTolerance;
        previous = filtered.scale;
    }

    SkyCheck(worst <= SkyGradientMipTolerance,
             "(i) hardware downsampling and filtering keep the direction of a gradient");
    SkyCheck(ordered, "(i) the filter narrows the gradient mip by mip");
}

// 지정 cube 반사 capture(g — 30.3절 RS7b5c)를 돌려 slot 0 mip 0을 읽는다. 필터 mip 0이 복사
// 경로가 되는 1024 cube(roughness < 0.01)로 원본 색을 그대로 본다. 공유 상수는 빈
// 묶음이다(복사·축소· 필터는 읽지 않는다 — RendererGpu와 같다).
bool RunCaptureCubemap(SkyRig& rig, render::ShaderSet& set, render::RenderHandle source,
                       float angleDegrees, SkyCube& out) noexcept {
    const render::SharedConstantBindings bindings(shaders::Host().SharedConstantSlots());
    (void)rig.arena.Reset();
    render::RenderGraphDesc graphDesc;
    graphDesc.device = &rig.device;
    graphDesc.handles = &rig.handles;
    graphDesc.pool = &rig.pool;
    graphDesc.arena = &rig.arena;
    graphDesc.frame = ++rig.frame;
    render::RenderHandle arrayHandle;
    bool ok = false;
    {
        render::RenderGraph graph(graphDesc);
        auto imported = render::ImportSkyLightSpecifiedCubemap(
            rig.device, rig.handles, graph, render::RenderTextureRef{source.slot}, SkySourceMips);
        auto array = graph.CreateTexture(render::ReflectionCaptureArrayDesc(SkyCopyTestSize, 1),
                                         "SkyTestCaptureArray");
        auto brightness = render::CreateReflectionBrightnessBuffer(graph, 1);
        ok = imported && array && brightness &&
             render::AddReflectionCaptureCubemapPasses(
                 graph, rig.cache, set, rig.sky, bindings, imported.Value(), angleDegrees,
                 SkyCopyTestSize, array.Value(), brightness.Value(), 0)
                 .IsOk();
        SkyCheck(ok, "(g) the specified reflection capture passes are added");
        if (ok) {
            auto exported =
                graph.ExportTexture(array.Value(), graphics::ResourceAccess::SrvCompute);
            ok = exported.IsOk();
            arrayHandle = exported ? exported.Value() : render::RenderHandle{};
            auto executed =
                ok ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
            SkyCheck(executed.IsOk(), "(g) the specified reflection capture graph executes");
            ok = executed.IsOk();
        }
    }

    SkyCheck(rig.device.WaitIdle().IsOk(), "the device finishes the specified reflection capture");
    ok = ok && ReadCube(rig, arrayHandle, SkyCopyTestSize, 1, out);
    SkyCheck(ok, "(g) the specified reflection capture reads back");
    rig.Retire(arrayHandle);
    return ok;
}

// 반사 capture 배열 mip 하나(cubes × 6면 × s² × RGBA float)를 읽는다.
bool ReadArrayMip(SkyRig& rig, render::RenderHandle handle, uint32 size, uint32 cubes, uint32 mip,
                  Array<float>& out) noexcept {
    auto texture = rig.handles.Texture(handle);
    const uint32 s = size >> mip;
    const usize count = usize{cubes} * 6 * s * s * 4;
    Array<uint16> halves(rig.allocator);
    if (!texture || !halves.TryResize(count) || !out.TryResize(count) ||
        !rig.device
             .ReadTexture(texture.Value(), mip, 0,
                          Span<uint8>(reinterpret_cast<uint8*>(halves.Data()),
                                      halves.Size() * sizeof(uint16)))
             .IsOk()) {
        return false;
    }

    for (usize index = 0; index < count; ++index) {
        out[index] = platform::PlatformMath::HalfToFloat(halves[index]);
    }

    return true;
}

// (h) 배열 slot 둘(30.3절 RS7b5c): 지정 cube를 slot 0·1에 쓰고 slot 0을 지운다. mip 0·1과
// slot마다의 평균 밝기(30.6.8절 RS7e3)를 읽는다.
bool RunCaptureSlots(SkyRig& rig, render::ShaderSet& set, render::RenderHandle source,
                     Array<float>& mip0, Array<float>& mip1,
                     float (&average)[SkySlotTestCubes]) noexcept {
    const render::SharedConstantBindings bindings(shaders::Host().SharedConstantSlots());
    (void)rig.arena.Reset();
    render::RenderGraphDesc graphDesc;
    graphDesc.device = &rig.device;
    graphDesc.handles = &rig.handles;
    graphDesc.pool = &rig.pool;
    graphDesc.arena = &rig.arena;
    graphDesc.frame = ++rig.frame;
    render::RenderHandle arrayHandle;
    render::RenderHandle brightnessHandle;
    bool ok = false;
    {
        render::RenderGraph graph(graphDesc);
        auto imported = render::ImportSkyLightSpecifiedCubemap(
            rig.device, rig.handles, graph, render::RenderTextureRef{source.slot}, SkySourceMips);
        auto array = graph.CreateTexture(
            render::ReflectionCaptureArrayDesc(SkySpecifiedSize, SkySlotTestCubes),
            "SkyTestCaptureSlots");
        auto brightness = render::CreateReflectionBrightnessBuffer(graph, SkySlotTestCubes);
        ok = imported && array && brightness;
        for (uint32 slot = 0; ok && slot < SkySlotTestCubes; ++slot) {
            ok = render::AddReflectionCaptureCubemapPasses(graph, rig.cache, set, rig.sky, bindings,
                                                           imported.Value(), 0.0f, SkySpecifiedSize,
                                                           array.Value(), brightness.Value(), slot)
                     .IsOk();
        }

        ok = ok &&
             render::AddReflectionCaptureClearPasses(graph, rig.cache, set, rig.sky, bindings,
                                                     SkySpecifiedSize, array.Value(), 0)
                 .IsOk() &&
             render::AddReflectionBrightnessClearPass(graph, brightness.Value(), 0).IsOk();
        SkyCheck(ok, "(h) the reflection capture slot passes are added");
        if (ok) {
            auto exported =
                graph.ExportTexture(array.Value(), graphics::ResourceAccess::SrvCompute);
            auto exportedBrightness =
                graph.ExportBuffer(brightness.Value(), graphics::ResourceAccess::CopySource);
            ok = exported.IsOk() && exportedBrightness.IsOk();
            arrayHandle = exported ? exported.Value() : render::RenderHandle{};
            brightnessHandle =
                exportedBrightness ? exportedBrightness.Value() : render::RenderHandle{};
            auto executed =
                ok ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
            SkyCheck(executed.IsOk(), "(h) the reflection capture slot graph executes");
            ok = executed.IsOk();
        }
    }

    SkyCheck(rig.device.WaitIdle().IsOk(), "the device finishes the reflection capture slots");
    ok = ok && ReadArrayMip(rig, arrayHandle, SkySpecifiedSize, SkySlotTestCubes, 0, mip0) &&
         ReadArrayMip(rig, arrayHandle, SkySpecifiedSize, SkySlotTestCubes, 1, mip1);
    if (ok) {
        auto buffer = rig.handles.Buffer(brightnessHandle);
        ok = buffer && rig.device
                           .ReadBuffer(buffer.Value(), 0,
                                       Span<uint8>(reinterpret_cast<uint8*>(average),
                                                   SkySlotTestCubes * sizeof(float)))
                           .IsOk();
    }

    SkyCheck(ok, "(h) the reflection capture slots read back");
    rig.Retire(arrayHandle);
    rig.Retire(brightnessHandle);
    return ok;
}

// (h) 대조: 지운 slot 0은 모든 값이 0이고, slot 1(첫 층 6 — slot 0이 아닌 층 쓰기)은 모든 texel이
// α 1·face 색 최댓값 이하이며 밝다(축소·필터가 빈 공유 상수 묶음으로 돌았다).
void CheckCaptureSlots(const Array<float>& texels, uint32 size, const char* what) noexcept {
    float largest = 0.0f;
    for (const auto& color : SkySourceFaceColors) {
        for (const float value : color) {
            largest = value > largest ? value : largest;
        }
    }

    const usize perCube = usize{6} * size * size * 4;
    bool cleared = true;
    bool written = true;
    float brightest = 0.0f;
    for (usize index = 0; index < perCube; ++index) {
        cleared = cleared && texels[index] == 0.0f;
        const float value = texels[perCube + index];
        // 필터 mip(≥ 1)의 α는 가중 평균이라 장치(WARP)에 따라 1에서 반올림만큼 벗어난다.
        written =
            written &&
            (index % 4 == 3 ? SkyNear(value, 1.0f)
                            : value >= 0.0f && value <= largest * (1.0f + SkyRelativeTolerance));
        brightest = index % 4 != 3 && value > brightest ? value : brightest;
    }

    if (!cleared || !written || brightest <= 0.0f) {
        printf("    %s: cleared %d written %d brightest %.6f\n", what, cleared ? 1 : 0,
               written ? 1 : 0, brightest);
    }

    SkyCheck(cleared && written && brightest > 0.0f, what);
}

// (h) 평균 밝기 대조(30.6.8절 RS7e3): 지운 slot 0은 내용이 없는 slot이고, slot 1은 여섯 면
// 색(복사가 음수를 0으로 막는다)의 평균 × 채널 합 × 0.3333이다.
void CheckCaptureBrightness(const float (&average)[SkySlotTestCubes]) noexcept {
    constexpr double ChannelAverage = 0.3333;
    constexpr double FaceCount = 6.0;
    // 원본을 줄이며 면 경계에서 이웃 면의 색이 섞인다.
    constexpr double Tolerance = 0.03;
    double expected = 0.0;
    for (const auto& color : SkySourceFaceColors) {
        for (const float value : color) {
            expected += static_cast<double>(value > 0.0f ? value : 0.0f);
        }
    }

    expected *= ChannelAverage / FaceCount;
    printf("    (h) average brightness: cleared %.4f, written %.4f, reference %.4f\n",
           static_cast<double>(average[0]), static_cast<double>(average[1]), expected);
    SkyCheck(average[0] == render::ReflectionCaptureEmptyBrightness,
             "(h) a cleared slot has no average brightness");
    SkyCheck(math::Abs(static_cast<double>(average[1]) / expected - 1.0) <= Tolerance,
             "(h) a captured slot stores the average brightness of its six faces");
}

// 지정 cube 복사 대조(f): face가 분명한 capture texel은 돌린 방향의 원본 face 색(아래 반구 lerp,
// 음수 0)이고, 모든 texel은 α 1이며 mip 1 색이 섞이지 않는다(face 색 최댓값 이하).
void CheckSpecifiedCopy(const SkyCube& capture, float angleDegrees, bool lower,
                        const char* what) noexcept {
    const double radians = math::DegreesToRadians(static_cast<double>(angleDegrees));
    const float sine = static_cast<float>(math::Sin(radians));
    const float cosine = static_cast<float>(math::Cos(radians));
    float largest = 0.0f;
    for (const auto& color : SkySourceFaceColors) {
        for (const float value : color) {
            largest = value > largest ? value : largest;
        }
    }

    const uint32 s = capture.MipSize(0);
    uint32 mismatches = 0;
    uint32 compared = 0;
    for (uint32 face = 0; face < 6; ++face) {
        for (uint32 y = 0; y < s; ++y) {
            for (uint32 x = 0; x < s; ++x) {
                bool same = capture.At(0, face, x, y, 3) == 1.0f;
                for (uint32 channel = 0; channel < 3; ++channel) {
                    same = same && capture.At(0, face, x, y, channel) <=
                                       largest * (1.0f + SkyRelativeTolerance);
                }

                const float u =
                    (static_cast<float>(x) + 0.5f) / static_cast<float>(s) * 2.0f - 1.0f;
                const float v =
                    (static_cast<float>(y) + 0.5f) / static_cast<float>(s) * 2.0f - 1.0f;
                const SkyVec3 base = SkyCubemapVector(u, v, face);
                const SkyVec3 turned{base.x * cosine - base.y * sine,
                                     base.x * sine + base.y * cosine, base.z};
                const float axes[3] = {turned.x < 0.0f ? -turned.x : turned.x,
                                       turned.y < 0.0f ? -turned.y : turned.y,
                                       turned.z < 0.0f ? -turned.z : turned.z};
                uint32 major = 0;
                for (uint32 axis = 1; axis < 3; ++axis) {
                    major = axes[axis] > axes[major] ? axis : major;
                }

                float second = 0.0f;
                for (uint32 axis = 0; axis < 3; ++axis) {
                    second = axis != major && axes[axis] > second ? axes[axis] : second;
                }

                if (axes[major] > second * SkyFaceMajorRatio) {
                    const float components[3] = {turned.x, turned.y, turned.z};
                    const uint32 source = major * 2 + (components[major] < 0.0f ? 1u : 0u);
                    ++compared;
                    for (uint32 channel = 0; channel < 3; ++channel) {
                        float expected = SkyHalfRound(SkySourceFaceColors[source][channel]);
                        if (lower && turned.z < 0.0f) {
                            expected +=
                                (SkySpecifiedLower[channel] - expected) * SkySpecifiedCoverage;
                        }

                        expected = expected > 0.0f ? expected : 0.0f;
                        same = same &&
                               SkyNear(capture.At(0, face, x, y, channel), SkyHalfRound(expected));
                    }
                }

                if (!same) {
                    if (mismatches == 0) {
                        printf("    face %u (%u, %u) GPU (%.6f, %.6f, %.6f, %.6f)\n", face, x, y,
                               capture.At(0, face, x, y, 0), capture.At(0, face, x, y, 1),
                               capture.At(0, face, x, y, 2), capture.At(0, face, x, y, 3));
                    }

                    ++mismatches;
                }
            }
        }
    }

    if (mismatches != 0) {
        printf("    %s: %u of %u texels differ\n", what, mismatches, 6u * s * s);
    }

    SkyCheck(mismatches == 0 && compared >= 6u * s * s / SkyFaceComparedDivisor, what);
}

} // namespace

// CPU capture ray march의 구름 그림자 표본 문맥이다(44.5d절 VC4b5b — 대기 광원 0만, translated는
// capture 위치 기준).
struct SkyCloudSampleContext {
    const SkyCloudMap* cloud = nullptr;
    Mat4d toClip;
    // 정확한 표본(false)인가, 하드웨어 정밀도 범위의 한 끝(bound)인가다.
    bool bounded = false;
    render::VolumetricCloudShadowBound bound = render::VolumetricCloudShadowBound::Lower;
};

double SkyCloudSample(uint32 light, const Vec3d& translatedCm, const void* context) noexcept {
    const SkyCloudSampleContext& sample = *static_cast<const SkyCloudSampleContext*>(context);
    if (light != 0) {
        return 1.0;
    }

    const Span<const render::VolumetricCloudShadowTexel> texels = sample.cloud->texels.View();
    const IntVec2 size(static_cast<int32>(SkyCloudMapSize), static_cast<int32>(SkyCloudMapSize));
    const double transmittance =
        sample.bounded ? render::SampleVolumetricCloudShadowBound(texels, size, sample.toClip,
                                                                  sample.cloud->space.farDepthKm,
                                                                  translatedCm, sample.bound)
                       : render::SampleVolumetricCloudShadow(texels, size, sample.toClip,
                                                             sample.cloud->space.farDepthKm,
                                                             translatedCm, nullptr);
    const double strength = sample.cloud->atmosphereStrength;
    return math::Clamp(1.0 + (transmittance - 1.0) * strength, 0.0, 1.0);
}

// capture mip 0 rgb(노출 전)가 CPU ray march(CPU LUT — 구름이 있으면 정확·하한·상한 셋의 범위)와
// 허용 안인지 본다(44.5d절 VC4b5b). 다른 texel 수를 돌려준다(처음 몇 개를 찍는다).
uint32 CheckSkyRayMarchCapture(const SkyCube& capture, const SkyRunDesc& desc,
                               const render::SkyAtmosphereLuts& luts, const char* what) noexcept {
    const render::RenderSkyAtmosphereDesc atmosphere = SkyTestAtmosphere();
    render::SkyAtmosphereLight lights[render::RenderAtmosphereLightCount];
    SkyTestAtmosphereLights(desc.lights, lights);
    const Vec3d capturePosition(0.0, 0.0, desc.altitude);
    const render::SkyAtmosphereViewData view = render::ComputeSkyAtmosphereViewData(
        atmosphere, capturePosition, Vec3d(1.0, 0.0, 0.0), 5.0);
    SkyCloudSampleContext contexts[3];
    render::SkyCloudShadowSampler samplers[3];
    uint32 samplerCount = 1;
    if (desc.cloud != nullptr) {
        samplerCount = 3;
        for (uint32 index = 0; index < samplerCount; ++index) {
            contexts[index].cloud = desc.cloud;
            contexts[index].toClip =
                render::VolumetricCloudShadowTranslatedToClip(desc.cloud->space, capturePosition);
            contexts[index].bounded = index > 0;
            contexts[index].bound = index == 1 ? render::VolumetricCloudShadowBound::Lower
                                               : render::VolumetricCloudShadowBound::Upper;
            samplers[index] = render::SkyCloudShadowSampler{&SkyCloudSample, &contexts[index]};
        }
    }

    uint32 mismatches = 0;
    const uint32 size = capture.size;
    for (uint32 face = 0; face < render::CubeFaceCount; ++face) {
        for (uint32 y = 0; y < size; ++y) {
            for (uint32 x = 0; x < size; ++x) {
                const Vec3d vector = render::CubemapVector(
                    Vec2d((x + 0.5) / size * 2.0 - 1.0, (y + 0.5) / size * 2.0 - 1.0), face);
                const Vec3d direction = vector * (1.0 / vector.Length());
                double low[3] = {1.0e300, 1.0e300, 1.0e300};
                double high[3] = {-1.0e300, -1.0e300, -1.0e300};
                for (uint32 index = 0; index < samplerCount; ++index) {
                    const render::SkyAtmospherePixel cpu = render::EvaluateSkyAtmosphereRayMarch(
                        atmosphere, view, lights, luts, direction,
                        desc.cloud != nullptr ? &samplers[index] : nullptr);
                    const double values[3] = {cpu.luminance.x, cpu.luminance.y, cpu.luminance.z};
                    for (uint32 channel = 0; channel < 3; ++channel) {
                        low[channel] = math::Min(low[channel], values[channel]);
                        high[channel] = math::Max(high[channel], values[channel]);
                    }
                }

                bool near = true;
                double gpu[3];
                for (uint32 channel = 0; channel < 3; ++channel) {
                    gpu[channel] = capture.At(0, face, x, y, channel) / desc.exposure;
                    const double tolerance =
                        high[channel] * SkyRayMarchRelativeTolerance + SkyRayMarchAbsoluteTolerance;
                    near = near && gpu[channel] >= low[channel] - tolerance &&
                           gpu[channel] <= high[channel] + tolerance;
                }

                if (!near) {
                    if (mismatches < SkyRayMarchReportLimit) {
                        printf("    %s face %u (%u, %u): GPU (%.6g, %.6g, %.6g) CPU [%.6g, %.6g] "
                               "[%.6g, %.6g] [%.6g, %.6g]\n",
                               what, face, x, y, gpu[0], gpu[1], gpu[2], low[0], high[0], low[1],
                               high[1], low[2], high[2]);
                    }

                    ++mismatches;
                }
            }
        }
    }

    return mismatches;
}

uint32 RunSkyLightChecks(const char* name, graphics::Device& device,
                         Allocator& allocator) noexcept {
    skyFailures = 0;
    skyBackendName = name;
    render::ShaderSet* set = shaders::ActiveSet();
    if (set == nullptr) {
        SkyCheck(false, "the active engine shader set is ready");
        return skyFailures;
    }

    const uint64 validationBefore = device.ValidationErrorCount();
    {
        SkyRig rig(device, allocator);
        const render::SharedConstantSlotTable& slots = shaders::Host().SharedConstantSlots();
        const bool opened =
            render::OpenSkyLight(allocator, *set, slots, rig.sky).IsOk() &&
            render::OpenSkyAtmosphere(allocator, *set, slots, rig.atmosphere).IsOk();
        SkyCheck(opened, "the sky light and sky atmosphere shaders open");
        if (opened) {
            SkyRunDesc base;
            SkyRunResult reference(allocator);
            const bool ran = RunSkyCapture(rig, *set, base, reference);
            if (ran) {
                // (a) 성질: 음수·비유한 없음, 하늘(+Z face 가운데)이 밝다, 태양 쪽 원반 없음.
                bool finite = true;
                for (usize index = 0; index < reference.capture.mips[0].Size(); ++index) {
                    const float value = reference.capture.mips[0][index];
                    finite = finite && value == value && value >= 0.0f && value <= SkyHalfMax;
                }

                SkyCheck(finite, "(a) the capture is finite and non-negative");
                SkyCheck(SkyLuminance(reference.capture, 4, SkyTestSize / 2, SkyTestSize / 2) >
                             0.0f,
                         "(a) the zenith of the capture is lit by the atmosphere");
                // 태양 texel(원반이 있으면 덮는다)이 이웃보다 크게 밝지 않다.
                const float sunTexel = SkyLuminance(reference.capture, 0, SkySunX, SkySunY);
                const float neighbour =
                    SkyLuminance(reference.capture, 0, SkySunX + SkySunNeighbourOffset, SkySunY);
                SkyCheck(sunTexel <= neighbour * SkyMaxSunSpike,
                         "(a) the capture has no light disk toward the sun");
                // 먼 하늘빛 LUT(28.8절 RS5g)가 CPU 참조(double LUT·적분)와 같다(fp16 LUT·float
                // 적분 — 상대 2%와 절대 1e-4).
                render::SkyAtmosphereLuts cpuLuts(allocator);
                const render::RenderSkyAtmosphereDesc skyDesc = SkyTestAtmosphere();
                const render::RenderLightDesc sunDesc = SkyTestSun();
                const bool built =
                    render::BuildSkyTransmittanceLut(skyDesc, cpuLuts.transmittance).IsOk() &&
                    render::BuildSkyMultiScatteringLut(skyDesc, cpuLuts.transmittance.View(),
                                                       cpuLuts.multiScattering)
                        .IsOk();
                const render::SkyAtmosphereLight cpuLights[render::RenderAtmosphereLightCount] = {
                    render::MakeSkyAtmosphereLight(&sunDesc),
                    render::MakeSkyAtmosphereLight(nullptr)};
                const Vec3d distantCpu =
                    built ? render::ComputeSkyDistantLight(skyDesc, cpuLights, cpuLuts) : Vec3d();
                const Vec3d& distantGpu = reference.distantSkyLight;
                const double gpuValues[3] = {distantGpu.x, distantGpu.y, distantGpu.z};
                const double cpuValues[3] = {distantCpu.x, distantCpu.y, distantCpu.z};
                bool distantNear = built && distantCpu.z > 0.0;
                for (uint32 channel = 0; channel < 3; ++channel) {
                    distantNear =
                        distantNear && math::Abs(gpuValues[channel] - cpuValues[channel]) <=
                                           cpuValues[channel] * SkyDistantLightRelativeTolerance +
                                               SkyDistantLightAbsoluteTolerance;
                }

                printf("    distant sky light GPU (%.5g, %.5g, %.5g) CPU (%.5g, %.5g, %.5g)\n",
                       gpuValues[0], gpuValues[1], gpuValues[2], cpuValues[0], cpuValues[1],
                       cpuValues[2]);
                SkyCheck(distantNear, "(a) the distant sky light LUT matches the CPU reference");

                // (b) view 상수(preExposure·카메라)를 바꿔도 cube·SH가 bit 같다.
                SkyRunDesc otherView = base;
                otherView.viewPreExposure = SkyOtherViewPreExposure;
                otherView.viewCamera = Vec3(100000.0f, -200000.0f, 300000.0f);
                SkyRunResult viewed(allocator);
                if (RunSkyCapture(rig, *set, otherView, viewed)) {
                    bool same = true;
                    for (uint32 mip = 0; mip < reference.capture.mipCount; ++mip) {
                        for (usize index = 0; index < reference.capture.mips[mip].Size(); ++index) {
                            same = same &&
                                   viewed.capture.mips[mip][index] ==
                                       reference.capture.mips[mip][index] &&
                                   viewed.convolved.mips[mip][index] ==
                                       reference.convolved.mips[mip][index];
                        }
                    }

                    for (uint32 index = 0; index < render::SkyIrradianceElementCount; ++index) {
                        same = same &&
                               viewed.irradiance[index].x == reference.irradiance[index].x &&
                               viewed.irradiance[index].y == reference.irradiance[index].y &&
                               viewed.irradiance[index].z == reference.irradiance[index].z &&
                               viewed.irradiance[index].w == reference.irradiance[index].w;
                    }

                    SkyCheck(same, "(b) the capture ignores the view pre-exposure and camera");
                }

                // (i) 대기 광원 1(28.9절 RS5g2): 달만 광원 1인 capture는 달만 광원 0인 capture와
                // 같고(셰이더 광원 1 갈래 = 광원 0 갈래), 태양 + 달은 태양 + 달만 광원 1의 합이다.
                // 비공허로 태양 + 달이 태양만과 허용치보다 다른 texel이 있어야 한다. 먼 하늘빛
                // LUT도 두 광원 CPU 값과 같고 태양만 CPU 값과 다르다.
                SkyRunDesc moonSecondDesc = base;
                moonSecondDesc.lights = SkyTestLights::MoonAsSecond;
                SkyRunDesc moonFirstDesc = base;
                moonFirstDesc.lights = SkyTestLights::MoonAsFirst;
                SkyRunDesc bothDesc = base;
                bothDesc.lights = SkyTestLights::SunAndMoon;
                SkyRunResult moonSecond(allocator);
                SkyRunResult moonFirst(allocator);
                SkyRunResult both(allocator);
                if (RunSkyCapture(rig, *set, moonSecondDesc, moonSecond) &&
                    RunSkyCapture(rig, *set, moonFirstDesc, moonFirst) &&
                    RunSkyCapture(rig, *set, bothDesc, both)) {
                    uint32 asymmetric = 0;
                    uint32 nonlinear = 0;
                    uint32 moonTexels = 0;
                    const Array<float>& sunOnly = reference.capture.mips[0];
                    for (usize index = 0; index < sunOnly.Size(); ++index) {
                        if (index % 4 == 3) {
                            continue;
                        }

                        const float second = moonSecond.capture.mips[0][index];
                        const float first = moonFirst.capture.mips[0][index];
                        const float sum = both.capture.mips[0][index];
                        const float expected = sunOnly[index] + second;
                        asymmetric +=
                            math::Abs(second - first) >
                                    first * SkySecondLightRelativeTolerance + SkyAbsoluteTolerance
                                ? 1u
                                : 0u;
                        nonlinear +=
                            math::Abs(sum - expected) > expected * SkySecondLightRelativeTolerance +
                                                            SkyAbsoluteTolerance
                                ? 1u
                                : 0u;
                        moonTexels +=
                            math::Abs(sum - sunOnly[index]) >
                                    sum * SkySecondLightRelativeTolerance + SkyAbsoluteTolerance
                                ? 1u
                                : 0u;
                    }

                    printf("    second atmosphere light: %u asymmetric, %u nonlinear, %u texels "
                           "changed by the moon\n",
                           asymmetric, nonlinear, moonTexels);
                    SkyCheck(asymmetric == 0,
                             "(i) the second atmosphere light scatters like the first");
                    SkyCheck(nonlinear == 0, "(i) two atmosphere lights add up in the capture");
                    SkyCheck(moonTexels > 0, "(i) the second atmosphere light changes the capture");

                    render::SkyAtmosphereLuts lightLuts(allocator);
                    const render::RenderSkyAtmosphereDesc lightAtmosphere = SkyTestAtmosphere();
                    render::SkyAtmosphereLight bothLights[render::RenderAtmosphereLightCount];
                    render::SkyAtmosphereLight sunLights[render::RenderAtmosphereLightCount];
                    SkyTestAtmosphereLights(SkyTestLights::SunAndMoon, bothLights);
                    SkyTestAtmosphereLights(SkyTestLights::Sun, sunLights);
                    const bool lutsBuilt =
                        render::BuildSkyTransmittanceLut(lightAtmosphere, lightLuts.transmittance)
                            .IsOk() &&
                        render::BuildSkyMultiScatteringLut(lightAtmosphere,
                                                           lightLuts.transmittance.View(),
                                                           lightLuts.multiScattering)
                            .IsOk();
                    const Vec3d bothCpu =
                        lutsBuilt
                            ? render::ComputeSkyDistantLight(lightAtmosphere, bothLights, lightLuts)
                            : Vec3d();
                    const Vec3d sunCpu =
                        lutsBuilt
                            ? render::ComputeSkyDistantLight(lightAtmosphere, sunLights, lightLuts)
                            : Vec3d();
                    const double gpu[3] = {both.distantSkyLight.x, both.distantSkyLight.y,
                                           both.distantSkyLight.z};
                    const double cpu[3] = {bothCpu.x, bothCpu.y, bothCpu.z};
                    const double cpuSun[3] = {sunCpu.x, sunCpu.y, sunCpu.z};
                    bool distantMatches = lutsBuilt;
                    bool distantChanged = false;
                    for (uint32 channel = 0; channel < 3; ++channel) {
                        const double tolerance = cpu[channel] * SkyDistantLightRelativeTolerance +
                                                 SkyDistantLightAbsoluteTolerance;
                        distantMatches =
                            distantMatches && math::Abs(gpu[channel] - cpu[channel]) <= tolerance;
                        distantChanged =
                            distantChanged || math::Abs(gpu[channel] - cpuSun[channel]) > tolerance;
                    }

                    printf("    distant sky light with the moon GPU (%.5g, %.5g, %.5g) CPU (%.5g, "
                           "%.5g, %.5g)\n",
                           gpu[0], gpu[1], gpu[2], cpu[0], cpu[1], cpu[2]);
                    SkyCheck(distantMatches,
                             "(i) the distant sky light LUT with two atmosphere lights matches the "
                             "CPU reference");
                    SkyCheck(distantChanged,
                             "(i) the second atmosphere light changes the distant sky light LUT");
                }

                // (j) 대기 capture mip 0이 CPU ray march(CPU LUT) × 노출과 같다(44.5d절 VC4b5b).
                if (built) {
                    const uint32 rayMarchMismatches =
                        CheckSkyRayMarchCapture(reference.capture, base, cpuLuts, "(j)");
                    SkyCheck(rayMarchMismatches == 0,
                             "(j) the atmosphere capture matches the CPU ray march");
                }

                // (k) 합성 구름 그림자 맵(44.5d절 VC4b5b): capture가 CPU 하드웨어 정밀도 범위와
                // 같고, 맵 없는 capture와 다르며, 대기 강도 0은 맵 없는 capture와 byte 같다.
                SkyCloudMap cloud(allocator);
                SkyCloudMap unshadowed(allocator);
                const Vec3d capturePosition(0.0, 0.0, base.altitude);
                const bool cloudBuilt = BuildSkyCloudMap(capturePosition, 1.0f, cloud) &&
                                        BuildSkyCloudMap(capturePosition, 0.0f, unshadowed);
                SkyCheck(cloudBuilt, "(k) the synthetic cloud shadow maps build");
                SkyRunDesc clouded = base;
                clouded.cloud = &cloud;
                SkyRunResult shadowed(allocator);
                if (built && cloudBuilt && RunSkyCapture(rig, *set, clouded, shadowed)) {
                    const uint32 cloudMismatches =
                        CheckSkyRayMarchCapture(shadowed.capture, clouded, cpuLuts, "(k)");
                    SkyCheck(cloudMismatches == 0,
                             "(k) the cloud shadowed capture matches the CPU ray march range");
                    usize darkened = 0;
                    for (usize index = 0; index < reference.capture.mips[0].Size(); ++index) {
                        if (index % 4 == 3) {
                            continue;
                        }

                        const double plain = reference.capture.mips[0][index] / base.exposure;
                        const double dark = shadowed.capture.mips[0][index] / base.exposure;
                        darkened += plain - dark > plain * SkyRayMarchRelativeTolerance +
                                                       SkyRayMarchAbsoluteTolerance
                                        ? 1u
                                        : 0u;
                    }

                    printf("    (k) cloud shadow darkens %zu capture channels\n",
                           static_cast<size_t>(darkened));
                    SkyCheck(darkened > 0, "(k) the cloud shadow map darkens the capture");
                }

                SkyRunDesc zeroStrength = base;
                zeroStrength.cloud = &unshadowed;
                SkyRunResult unchanged(allocator);
                if (cloudBuilt && RunSkyCapture(rig, *set, zeroStrength, unchanged)) {
                    bool same =
                        unchanged.capture.mips[0].Size() == reference.capture.mips[0].Size();
                    for (usize index = 0; same && index < reference.capture.mips[0].Size();
                         ++index) {
                        same = unchanged.capture.mips[0][index] == reference.capture.mips[0][index];
                    }

                    SkyCheck(same, "(k) an atmosphere strength of 0 leaves the capture unchanged");
                }

                // (b) 노출 2배 → cube 2배.
                SkyRunDesc doubled = base;
                doubled.exposure = base.exposure * 2.0f;
                SkyRunResult brighter(allocator);
                if (RunSkyCapture(rig, *set, doubled, brighter)) {
                    bool exact = true;
                    for (usize index = 0; index < reference.capture.mips[0].Size(); ++index) {
                        if (index % 4 == 3) {
                            continue;
                        }

                        const float base = reference.capture.mips[0][index];
                        const float twice = brighter.capture.mips[0][index];
                        // half 정규 범위면 정확히 2배, subnormal(2⁻¹⁴ 미만)은 반올림 한 칸(2⁻²⁴)
                        // 안이다.
                        exact = exact && (base >= SkyHalfMinNormal ? twice == base * 2.0f
                                                                   : SkyAbs(twice - base * 2.0f) <=
                                                                         SkyHalfSubnormalStep);
                    }

                    if (!exact) {
                        for (usize index = 0; index < reference.capture.mips[0].Size(); ++index) {
                            if (index % 4 == 3) {
                                continue;
                            }

                            const float base = reference.capture.mips[0][index];
                            const float twice = brighter.capture.mips[0][index];
                            if (base >= SkyHalfMinNormal
                                    ? twice != base * 2.0f
                                    : SkyAbs(twice - base * 2.0f) > SkyHalfSubnormalStep) {
                                printf("    value %zu: %.9g doubled %.9g\n",
                                       static_cast<size_t>(index), base, twice);
                                break;
                            }
                        }
                    }

                    SkyCheck(exact, "(b) doubling the capture exposure doubles the capture");
                }

                // (c) capture 위치 고도.
                SkyRunDesc high = base;
                high.altitude = SkyTestHighAltitude;
                SkyRunResult raised(allocator);
                if (RunSkyCapture(rig, *set, high, raised)) {
                    usize changed = 0;
                    for (usize index = 0; index < reference.capture.mips[0].Size(); index += 4) {
                        changed += raised.capture.mips[0][index] != reference.capture.mips[0][index]
                                       ? 1u
                                       : 0u;
                    }

                    SkyCheck(changed > reference.capture.mips[0].Size() / 8,
                             "(c) moving the capture position changes the capture");
                }

                // (d) 안개만(대기 없음): dst = 안개 rgb × 노출 + 0 × a다.
                SkyRunDesc foggy = base;
                foggy.fog = true;
                SkyRunResult fogged(allocator);
                // 대기 위 안개는 하늘 ambient(먼 하늘빛 readback)와 태양의 대기 몫(28.8절 RS5g)을
                // 받는다.
                const render::RenderLightDesc sun = SkyTestSun();
                const render::HeightFogConstants sunFog = render::ComputeHeightFogConstants(
                    SkyTestFog(), SkyTestLowAltitude, &sun, SkyTestFogAtmosphere(foggy.atmosphere));
                if (RunSkyCapture(rig, *set, foggy, fogged)) {
                    CheckSkyStage(
                        fogged.capture, 0,
                        [&](uint32 face, uint32 x, uint32 y, float (&spread)[4],
                            float (&expected)[4]) noexcept {
                            (void)spread;
                            const float u =
                                (static_cast<float>(x) + 0.5f) / SkyTestSize * 2.0f - 1.0f;
                            const float v =
                                (static_cast<float>(y) + 0.5f) / SkyTestSize * 2.0f - 1.0f;
                            const SkyVec3 direction = SkyNormalize(SkyCubemapVector(u, v, face));
                            const render::HeightFogSample fog = render::EvaluateHeightFog(
                                sunFog,
                                Vec3d(direction.x, direction.y, direction.z) *
                                    SkyCaptureFogDistance,
                                fogged.distantSkyLight);
                            // dst = 안개 rgb × 노출 + 하늘 × a(대기 위 — a 항까지 본다)다.
                            const double fogColor[3] = {fog.color.x, fog.color.y, fog.color.z};
                            for (uint32 channel = 0; channel < 3; ++channel) {
                                expected[channel] = static_cast<float>(
                                    fogColor[channel] * base.exposure +
                                    reference.capture.At(0, face, x, y, channel) *
                                        fog.transmittance);
                            }

                            expected[3] = 1.0f;
                        },
                        "(d) the capture blends the infinite height fog over the sky like the CPU");
                    // 비공허(28.8절 RS5g): 하늘 ambient 몫(색 배율 × 기여 × 먼 하늘빛 × (1 − a))이
                    // 대조 허용치를 넘는 texel이 있어야 한다. 몫을 빠뜨린 구현이 허용치 안에서
                    // 통과하지 못한다.
                    uint32 ambientTexels = 0;
                    for (uint32 face = 0; face < 6; ++face) {
                        for (uint32 y = 0; y < SkyTestSize; ++y) {
                            for (uint32 x = 0; x < SkyTestSize; ++x) {
                                const float u =
                                    (static_cast<float>(x) + 0.5f) / SkyTestSize * 2.0f - 1.0f;
                                const float v =
                                    (static_cast<float>(y) + 0.5f) / SkyTestSize * 2.0f - 1.0f;
                                const SkyVec3 direction =
                                    SkyNormalize(SkyCubemapVector(u, v, face));
                                const Vec3d receiver =
                                    Vec3d(direction.x, direction.y, direction.z) *
                                    SkyCaptureFogDistance;
                                const render::HeightFogSample with = render::EvaluateHeightFog(
                                    sunFog, receiver, fogged.distantSkyLight);
                                const render::HeightFogSample without =
                                    render::EvaluateHeightFog(sunFog, receiver, Vec3d());
                                const double ambient =
                                    (with.color.z - without.color.z) * base.exposure;
                                // 허용치는 대조 기대값(안개 + 하늘 × a, 파랑 채널) 기준이다.
                                const double expectedBlue =
                                    with.color.z * base.exposure +
                                    reference.capture.At(0, face, x, y, 2) * with.transmittance;
                                const double tolerance =
                                    expectedBlue * SkyRelativeTolerance + SkyAbsoluteTolerance;
                                ambientTexels += ambient > tolerance ? 1u : 0u;
                            }
                        }
                    }

                    printf("    fog sky ambient above tolerance on %u texels\n", ambientTexels);
                    SkyCheck(ambientTexels > 0,
                             "(d) the fog sky ambient adds more than the comparison tolerance");
                }

                // (d) 아래 반구 비율 0.5(대기 위): dst = 색 × 노출 × 0.5 + 하늘 × 0.5다.
                SkyRunDesc lower = base;
                lower.lowerHemisphere = Vec4(0.2f, 0.1f, 0.05f, SkyLowerCoverage);
                SkyRunResult covered(allocator);
                if (RunSkyCapture(rig, *set, lower, covered)) {
                    CheckSkyStage(
                        covered.capture, 0,
                        [&](uint32 face, uint32 x, uint32 y, float (&spread)[4],
                            float (&expected)[4]) noexcept {
                            (void)spread;
                            const float u =
                                (static_cast<float>(x) + 0.5f) / SkyTestSize * 2.0f - 1.0f;
                            const float v =
                                (static_cast<float>(y) + 0.5f) / SkyTestSize * 2.0f - 1.0f;
                            const SkyVec3 direction = SkyNormalize(SkyCubemapVector(u, v, face));
                            const float colors[3] = {0.2f, 0.1f, 0.05f};
                            for (uint32 channel = 0; channel < 3; ++channel) {
                                const float sky = reference.capture.At(0, face, x, y, channel);
                                expected[channel] =
                                    direction.z < 0.0f
                                        ? colors[channel] * base.exposure * SkyLowerCoverage +
                                              sky * (1.0f - SkyLowerCoverage)
                                        : sky;
                            }

                            expected[3] = 1.0f;
                        },
                        "(d) the capture covers the lower hemisphere by its coverage");
                }

                // (e) 필터 복사 경로: 1024 cube의 convolved mip 0(roughness < 0.01)은 capture mip
                // 0과 bit 같다(안개만 — 값이 방향마다 다르고 싸다).
                SkyRunDesc large = base;
                large.size = SkyCopyTestSize;
                large.atmosphere = false;
                large.fog = true;
                large.readMips = 1;
                SkyRunResult copied(allocator);
                if (RunSkyCapture(rig, *set, large, copied)) {
                    bool exact = copied.capture.mips[0].Size() == copied.convolved.mips[0].Size();
                    for (usize index = 0; exact && index < copied.capture.mips[0].Size(); ++index) {
                        exact = copied.convolved.mips[0][index] == copied.capture.mips[0][index];
                    }

                    SkyCheck(exact,
                             "(e) the roughest-free mip 0 of a 1024 cube copies the capture");
                }

                // (e) 축소·필터·SH 단계 대조.
                for (uint32 mip = 1; mip < reference.capture.mipCount; ++mip) {
                    CheckSkyStage(
                        reference.capture, mip,
                        [&](uint32 face, uint32 x, uint32 y, float (&spread)[4],
                            float (&expected)[4]) noexcept {
                            SkyCpuDownsample(reference.capture, mip, face, x, y, spread, expected);
                        },
                        "(e) the capture mip chain equals the CPU downsample");
                }

                for (uint32 mip = 0; mip < reference.convolved.mipCount; ++mip) {
                    CheckSkyStage(
                        reference.convolved, mip,
                        [&](uint32 face, uint32 x, uint32 y, float (&spread)[4],
                            float (&expected)[4]) noexcept {
                            SkyCpuFilter(reference.capture, mip, face, x, y, spread, expected);
                        },
                        "(e) the convolved cube equals the CPU GGX filter");
                }

                Vec4d expected[render::SkyIrradianceElementCount];
                Vec4d bound[render::SkyIrradianceElementCount];
                SkyCpuIrradiance(reference.convolved, expected, bound);
                bool same = true;
                for (uint32 index = 0; index < render::SkyIrradianceElementCount; ++index) {
                    const double values[4][3] = {
                        {reference.irradiance[index].x, expected[index].x, bound[index].x},
                        {reference.irradiance[index].y, expected[index].y, bound[index].y},
                        {reference.irradiance[index].z, expected[index].z, bound[index].z},
                        {reference.irradiance[index].w, expected[index].w, bound[index].w}};
                    for (const auto& triple : values) {
                        same = same &&
                               SkyNear(static_cast<float>(triple[0]), static_cast<float>(triple[1]),
                                       static_cast<float>(triple[2]));
                    }
                }

                if (!same) {
                    printf("    irradiance [0] GPU (%.6f, %.6f, %.6f, %.6f) CPU (%.6f, %.6f, %.6f, "
                           "%.6f)\n",
                           reference.irradiance[0].x, reference.irradiance[0].y,
                           reference.irradiance[0].z, reference.irradiance[0].w, expected[0].x,
                           expected[0].y, expected[0].z, expected[0].w);
                }

                SkyCheck(same, "(e) the sky irradiance equals the CPU SH projection");
            }

            // (f) 지정 cube(30.3절 RS7b5b): capture CS 대신 원본 mip 0을 Z축으로 돌려 복사하고 아래
            // 반구를 덮는다. 0°·90°·아래 반구 셋이다(노출·대기·안개 없음).
            const render::RenderHandle source = CreateSkySourceCube(rig);
            SkyCheck(!source.IsNull(), "(f) the specified source cubemap is created");
            if (!source.IsNull()) {
                SkyRunDesc specified;
                specified.size = SkySpecifiedSize;
                specified.exposure = 1.0f;
                specified.atmosphere = false;
                specified.readMips = 1;
                specified.specifiedCubemap = source;
                specified.specifiedMips = SkySourceMips;
                SkyRunResult straight(allocator);
                if (RunSkyCapture(rig, *set, specified, straight)) {
                    CheckSpecifiedCopy(straight.capture, 0.0f, false,
                                       "(f) the specified cubemap copies face colours unrotated");
                }

                SkyRunDesc rotated = specified;
                rotated.sourceCubemapAngle = SkySpecifiedAngle;
                SkyRunResult turned(allocator);
                if (RunSkyCapture(rig, *set, rotated, turned)) {
                    CheckSpecifiedCopy(turned.capture, SkySpecifiedAngle, false,
                                       "(f) the specified cubemap rotates about Z");
                }

                SkyRunDesc covered = specified;
                covered.lowerHemisphere = Vec4(SkySpecifiedLower[0], SkySpecifiedLower[1],
                                               SkySpecifiedLower[2], SkySpecifiedCoverage);
                SkyRunResult lowered(allocator);
                if (RunSkyCapture(rig, *set, covered, lowered)) {
                    CheckSpecifiedCopy(lowered.capture, 0.0f, true,
                                       "(f) the specified cubemap covers the lower hemisphere");
                }

                // (g) 지정 cube 반사 capture(30.3절 RS7b5c): 같은 원본을 90° 돌려 slot에
                // 복사·필터한다(아래 반구 없음).
                SkyCube slot(allocator);
                if (RunCaptureCubemap(rig, *set, source, SkySpecifiedAngle, slot)) {
                    CheckSpecifiedCopy(slot, SkySpecifiedAngle, false,
                                       "(g) the specified reflection capture slot holds the "
                                       "rotated face colours");
                }

                // (h) 배열 slot 둘(30.3절 RS7b5c): slot 1 쓰기(0이 아닌 층)·축소, slot 0 지우기.
                // 범위 view가 없는 장치(OpenGL ES 확장 없음)는 쓰기 view 기준 slice로 쓴다(30.3절
                // RS-T21 해결).
                Array<float> slotMip0(allocator);
                Array<float> slotMip1(allocator);
                float average[SkySlotTestCubes] = {};
                if (RunCaptureSlots(rig, *set, source, slotMip0, slotMip1, average)) {
                    CheckCaptureBrightness(average);
                    CheckCaptureSlots(slotMip0, SkySpecifiedSize,
                                      "(h) slot 0 is cleared and slot 1 holds the cube at mip 0");
                    CheckCaptureSlots(slotMip1, SkySpecifiedSize / 2,
                                      "(h) slot 0 is cleared and slot 1 holds the cube at mip 1");
                }

                rig.Retire(source);
            }

            // (i) face 안 방향과 축소·필터(53.12절)다.
            const render::RenderHandle gradient = CreateSkyGradientCube(rig);
            SkyCheck(!gradient.IsNull(), "(i) the gradient source cubemap is created");
            if (!gradient.IsNull()) {
                SkyRunDesc sloped;
                sloped.exposure = 1.0f;
                sloped.atmosphere = false;
                sloped.specifiedCubemap = gradient;
                sloped.specifiedMips = 1;
                sloped.sourceCubemapAngle = SkySpecifiedAngle;
                SkyRunResult slopes(allocator);
                if (RunSkyCapture(rig, *set, sloped, slopes)) {
                    CheckSkyGradient(slopes, SkySpecifiedAngle);
                }

                rig.Retire(gradient);
            }
        }

        SkyCheck(device.WaitIdle().IsOk(), "the device finishes the sky light cleanup");
        for (const render::RenderHandle handle : rig.removals) {
            SkyCheck(rig.handles.Remove(handle).IsOk(),
                     "retired sky light handles are removed after GPU completion");
        }

        SkyCheck(rig.handles.Count() == 0, "the handle table is empty after the sky light checks");
    }

    SkyCheck(device.ValidationErrorCount() == validationBefore,
             "the sky light checks add no validation errors");
    return skyFailures;
}

} // namespace sandbox
