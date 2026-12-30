#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <Renderer/SkyAtmosphere.h>
#include <TestSupport/Test.h>

#include <stdio.h>

// RS5d sky atmosphere CPU 참조 시험이다(Docs/Design/Renderer 28.5절 — UE SkyAtmosphere.usf). 손
// 계산이 되도록 밀도가 높이에 상관없는 대기(지수 0, Mie·오존 없음)를 주로 쓴다: 그러면 광학 깊이 =
// 산란 계수 × 경로 길이이고 구간 표본 위치에 상관없이 정확하다.
using namespace rocks;

namespace sky_atmosphere_tests_file {

namespace {

Allocator& TestAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

constexpr double Tolerance = 1.0e-6;
constexpr double LutTolerance = 1.0e-5;
// 균일 대기의 Rayleigh 산란 계수(1/km)다.
constexpr double UniformScattering = 0.01;

bool Near(double actual, double expected, double tolerance = Tolerance) noexcept {
    return math::Abs(actual - expected) <= tolerance;
}

// 밀도가 높이에 상관없는 Rayleigh만 있는 대기다.
render::RenderSkyAtmosphereDesc UniformAtmosphere() noexcept {
    render::RenderSkyAtmosphereDesc atmosphere;
    atmosphere.present = true;
    atmosphere.bottomRadiusKm = 6360.0f;
    atmosphere.topRadiusKm = 6420.0f;
    atmosphere.rayleighScattering = Vec3d(UniformScattering, UniformScattering, UniformScattering);
    atmosphere.rayleighDensityExpScale = 0.0f;
    atmosphere.mieDensityExpScale = 0.0f;
    atmosphere.planetCenterKm = Vec3d(0.0, 0.0, -6360.0);
    return atmosphere;
}

// UE 기본 대기(SkyAtmosphereSettings 기본을 InternalInit로 바꾼 값)다.
render::RenderSkyAtmosphereDesc EarthAtmosphere() noexcept {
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
    atmosphere.planetCenterKm = Vec3d(0.0, 0.0, -6360.0);
    return atmosphere;
}

// 높이 height(km)에서 천정 cos zenithCos로 대기 꼭대기까지 거리다.
double DistanceToTop(double height, double zenithCos, double top) noexcept {
    const double discriminant = height * height * (zenithCos * zenithCos - 1.0) + top * top;
    return -height * zenithCos + math::Sqrt(discriminant);
}

// UE FromSubUvsToUnit 뒤 FromUnitToSubUvs다.
double SubThenUnit(double u, double size) noexcept {
    const double unit = (u - 0.5 / size) * (size / (size - 1.0));
    return (unit + 0.5 / size) * (size / (size + 1.0));
}

render::RenderLightDesc Sun(double intensity, int32 index) noexcept {
    render::RenderLightDesc light;
    light.kind = render::RenderLightKind::Directional;
    light.color = Vec3d(intensity, intensity, intensity);
    light.atmosphereSunLightIndex = index;
    return light;
}

// 단위 길이로 줄인 방향이다.
Vec3d UnitDirection(const Vec3d& value) noexcept {
    return value / value.Length();
}

// 대기 광원 둘(light0, light1)의 먼 하늘빛이다.
Vec3d DistantOf(const render::RenderSkyAtmosphereDesc& atmosphere,
                const render::SkyAtmosphereLight& light0, const render::SkyAtmosphereLight& light1,
                const render::SkyAtmosphereLuts& luts) noexcept {
    const render::SkyAtmosphereLight lights[render::RenderAtmosphereLightCount] = {light0, light1};
    return render::ComputeSkyDistantLight(atmosphere, lights, luts);
}

// 대기 광원 둘의 sky view LUT를 out에 만든다(cloudShadow는 선택 구름 그림자 표본).
bool SkyViewOf(const render::RenderSkyAtmosphereDesc& atmosphere,
               const render::SkyAtmosphereViewData& view, const render::SkyAtmosphereLight& light0,
               const render::SkyAtmosphereLight& light1, const render::SkyAtmosphereLuts& luts,
               Array<float>& out,
               const render::SkyCloudShadowSampler* cloudShadow = nullptr) noexcept {
    const render::SkyAtmosphereLight lights[render::RenderAtmosphereLightCount] = {light0, light1};
    return render::BuildSkyViewLut(atmosphere, view, lights, luts, out, cloudShadow).IsOk();
}

// 구름 그림자 콜백 시험 값이다(44.5d절 VC4b5): world 고정 배율의 폭(cm — translated x가 ±폭이면
// 최소·1), 최소 배율, 역회전 대조 시선의 고도(°)·경도 간격(°)·허용(상대)과 world 쪽 두 방향의 배율
// 비 차이 하한이다.
constexpr double CloudFieldWidthCm = 2.0e6;
constexpr double CloudFieldMin = 0.1;
constexpr double CloudFieldElevationDegrees = 20.0;
constexpr double CloudFieldLongitudeStepDegrees = 30.0;
constexpr double CloudRotationTolerance = 0.02;
constexpr double CloudFieldMinimumContrast = 0.2;

// 문맥(double)의 상수 배율이다.
double ConstantCloudShadow(uint32, const Vec3d&, const void* context) noexcept {
    return *static_cast<const double*>(context);
}

// translated x(카메라가 world 원점 위라 world x와 같은 축)에 따라 CloudFieldMin–1로 바뀌는 world
// 고정 배율이다(+X 쪽이 밝다).
double WorldFieldCloudShadow(uint32, const Vec3d& translatedCm, const void*) noexcept {
    return math::Clamp(0.55 + 0.45 * translatedCm.x / CloudFieldWidthCm, CloudFieldMin, 1.0);
}

// 문맥(double)의 상수 sky AO다(44.5e절 VC5b).
double ConstantCloudSkyAo(const Vec3d&, const void* context) noexcept {
    return *static_cast<const double*>(context);
}

// sky AO 선형성 허용(상대 — LUT는 float로 담긴다)이다.
constexpr double CloudSkyAoLinearTolerance = 1.0e-5;

// 고도 CloudFieldElevationDegrees·경도 longitude(°)의 world 시선이다.
Vec3d CloudFieldDirection(double longitudeDegrees) noexcept {
    const double elevation = math::DegreesToRadians(CloudFieldElevationDegrees);
    const double longitude = math::DegreesToRadians(longitudeDegrees);
    const double horizontal = platform::PlatformMath::Cos(elevation);
    return Vec3d(horizontal * platform::PlatformMath::Cos(longitude),
                 horizontal * platform::PlatformMath::Sin(longitude),
                 platform::PlatformMath::Sin(elevation));
}

} // namespace

TEST(SkyAtmosphere_MediumDensity) {
    const render::RenderSkyAtmosphereDesc earth = EarthAtmosphere();
    // 지면: Rayleigh·Mie 밀도 1, 오존 텐트는 0 아래로 잘린다.
    const render::SkyMediumSample ground =
        render::SampleSkyAtmosphereMedium(earth, Vec3d(0.0, 0.0, 6360.0));
    CHECK(Near(ground.scatteringRay.z, 0.0331));
    CHECK(Near(ground.scatteringMie.x, 0.003996));
    CHECK(Near(ground.extinction.x, 0.005802 + 0.003996 + 0.000444));
    // 25 km: 오존 꼭대기(밀도 1), Rayleigh exp(−25/8), Mie exp(−25/1.2).
    const render::SkyMediumSample tip =
        render::SampleSkyAtmosphereMedium(earth, Vec3d(0.0, 6385.0, 0.0));
    const double rayleigh = platform::PlatformMath::Exp(-25.0 / 8.0);
    const double mie = platform::PlatformMath::Exp(-25.0 / 1.2);
    CHECK(Near(tip.extinction.y, 0.013558 * rayleigh + 0.0044 * mie + 0.001881, 1.0e-7));
    // 땅속은 지면 값이다(높이 0으로 자른다).
    const render::SkyMediumSample below =
        render::SampleSkyAtmosphereMedium(earth, Vec3d(0.0, 0.0, 6000.0));
    CHECK(Near(below.scatteringRay.z, 0.0331));
}

TEST(SkyAtmosphere_TransmittanceLutUniform) {
    const render::RenderSkyAtmosphereDesc atmosphere = UniformAtmosphere();
    Array<float> lut(TestAllocator());
    REQUIRE(render::BuildSkyTransmittanceLut(atmosphere, lut).IsOk());
    REQUIRE(lut.Size() == static_cast<usize>(render::SkyTransmittanceLutWidth) *
                              render::SkyTransmittanceLutHeight * render::SkyLutChannels);
    // UE fromTransmittanceLutUVs로 텍셀 중심의 (높이, cos)를 손으로 풀고 exp(−σL)의 √와 비교한다.
    const double bottom = atmosphere.bottomRadiusKm;
    const double top = atmosphere.topRadiusKm;
    const double h = math::Sqrt(top * top - bottom * bottom);
    const uint32 texels[][2] = {{0, 0}, {37, 5}, {128, 32}, {255, 63}, {200, 10}};
    for (const auto& texel : texels) {
        const double u = (texel[0] + 0.5) / render::SkyTransmittanceLutWidth;
        const double v = (texel[1] + 0.5) / render::SkyTransmittanceLutHeight;
        const double rho = h * v;
        const double height = math::Sqrt(rho * rho + bottom * bottom);
        const double d = (top - height) + u * ((rho + h) - (top - height));
        const double zenithCos =
            math::Clamp((h * h - rho * rho - d * d) / (2.0 * height * d), -1.0, 1.0);
        // 지면에 닿는 방향은 지면까지만 적분한다.
        const double ground = height * height * (zenithCos * zenithCos - 1.0) + bottom * bottom;
        double length = DistanceToTop(height, zenithCos, top);
        if (ground >= 0.0 && zenithCos < 0.0) {
            length = -height * zenithCos - math::Sqrt(ground);
        }

        const double expected =
            math::Sqrt(platform::PlatformMath::Exp(-UniformScattering * length));
        const usize index =
            (static_cast<usize>(texel[1]) * render::SkyTransmittanceLutWidth + texel[0]) *
            render::SkyLutChannels;
        CHECK(Near(lut[index], expected, LutTolerance));
        CHECK(lut[index] == lut[index + 1]);
    }
}

TEST(SkyAtmosphere_MultiScatteringLut) {
    const render::RenderSkyAtmosphereDesc earth = EarthAtmosphere();
    Array<float> transmittance(TestAllocator());
    Array<float> multi(TestAllocator());
    REQUIRE(render::BuildSkyTransmittanceLut(earth, transmittance).IsOk());
    REQUIRE(render::BuildSkyMultiScatteringLut(earth, transmittance.View(), multi).IsOk());
    // 값은 음이 아니고 유한하며, 지면 줄에서 해가 천정(마지막 열)이면 지평선 아래(첫 열)보다 밝다.
    bool valid = true;
    for (const float value : multi) {
        valid = valid && value >= 0.0f && value < 1.0e6f;
    }

    CHECK(valid);
    const usize last = (render::SkyMultiScatteringLutSize - 1) * render::SkyLutChannels;
    CHECK(multi[last + 2] > multi[2]);
    CHECK(multi[last + 2] > 0.0f);
    // 배율 0이면 모두 0이다.
    render::RenderSkyAtmosphereDesc off = earth;
    off.multiScatteringFactor = 0.0f;
    REQUIRE(render::BuildSkyMultiScatteringLut(off, transmittance.View(), multi).IsOk());
    bool zero = true;
    for (const float value : multi) {
        zero = zero && value == 0.0f;
    }

    CHECK(zero);
}

TEST(SkyAtmosphere_SkyViewParameterization) {
    // 텍셀 중심 UV → 방향 → UV는 UE 식대로 FromSubUvsToUnit 뒤 FromUnitToSubUvs를 거친 값이다(UE의
    // 두 변환은 서로 역이 아니다 — (u + 0.5/s)·s/(s + 1)과 (u − 0.5/s)·s/(s − 1)). 지평선 위·아래
    // 모두.
    const double height = 6360.5;
    const double bottom = 6360.0;
    // 첫 열(음수 경도 — atan2가 한 바퀴 돌린다)과 마지막 행(정확한 천저 — 경도 없음)은 뺀다.
    const uint32 texels[][2] = {{1, 3}, {50, 20}, {95, 51}, {120, 52}, {190, 80}, {10, 100}};
    for (const auto& texel : texels) {
        const double u = (texel[0] + 0.5) / render::SkyViewLutWidth;
        const double v = (texel[1] + 0.5) / render::SkyViewLutHeight;
        const Vec3d direction = render::ComputeSkyViewLutDirection(u, v, height, bottom);
        CHECK(Near(direction.Length(), 1.0, 1.0e-9));
        const Vec2d uv = render::ComputeSkyViewLutUv(direction, height, bottom);
        CHECK(Near(uv.x, SubThenUnit(u, render::SkyViewLutWidth), 1.0e-9));
        CHECK(Near(uv.y, SubThenUnit(v, render::SkyViewLutHeight), 1.0e-9));
    }
}

TEST(SkyAtmosphere_GroundTransmittanceUniform) {
    // 균일 대기에서 지면 + 0.5 km 천정 transmittance = exp(−σ × 59.5)다(왼쪽 끝 표본 합도 정확).
    const render::RenderSkyAtmosphereDesc atmosphere = UniformAtmosphere();
    const Vec3d zenith = render::ComputeSkyTransmittanceAtGround(atmosphere, Vec3d(0.0, 0.0, 1.0));
    CHECK(Near(zenith.x, platform::PlatformMath::Exp(-UniformScattering * 59.5), 1.0e-9));
    // 낮은 해는 더 어둡고, 최소 고도각보다 낮으면 그 고도각으로 잘린다.
    const Vec3d low = render::ComputeSkyTransmittanceAtGround(atmosphere, Vec3d(1.0, 0.0, 0.1));
    CHECK(low.x < zenith.x);
    render::RenderSkyAtmosphereDesc clamped = atmosphere;
    clamped.transmittanceMinLightElevationAngle = 90.0f;
    const Vec3d forced = render::ComputeSkyTransmittanceAtGround(clamped, Vec3d(1.0, 0.0, 0.0));
    CHECK(Near(forced.x, zenith.x, 1.0e-9));
}

TEST(SkyAtmosphere_LightSelection) {
    const render::RenderLightDesc dim = Sun(2.0, 0);
    const render::RenderLightDesc bright = Sun(5.0, 0);
    const render::RenderLightDesc tie = Sun(5.0, 0);
    const render::RenderLightDesc second = Sun(1.0, 1);
    render::RenderLightDesc none = Sun(9.0, render::RenderNoAtmosphereSunLight);
    render::RenderLightDesc point = Sun(9.0, 0);
    point.kind = render::RenderLightKind::Point;
    const render::RenderLightDesc* lights[] = {&none, &dim, &point, &bright, &tie, &second};
    const render::RenderLightDesc* selected[render::RenderAtmosphereLightCount] = {};
    render::SelectSkyAtmosphereLights(Span<const render::RenderLightDesc* const>(lights, 6),
                                      selected);
    CHECK(selected[0] == &bright);
    CHECK(selected[1] == &second);
    // 원반 휘도 = 색 / (2π(1 − cos 반각))다.
    render::RenderLightDesc disk = Sun(3.0, 0);
    disk.sourceRadius = 0.5f;
    const render::SkyAtmosphereLight light = render::MakeSkyAtmosphereLight(&disk);
    const double cosHalf = math::Sqrt(1.0 - 0.25);
    CHECK(Near(light.cosHalfApex, cosHalf, 1.0e-7));
    CHECK(Near(light.diskLuminance.x, 3.0 / (2.0 * math::Pi<double> * (1.0 - cosHalf)), 1.0e-5));
    CHECK(!render::MakeSkyAtmosphereLight(nullptr).present);
}

TEST(SkyAtmosphere_PixelDiskAndAerialPerspective) {
    // 균일 대기, 카메라 원점(지면), 해는 천정 근처. 하늘 픽셀의 해 방향 = 원반 × transmittance +
    // LUT.
    const render::RenderSkyAtmosphereDesc atmosphere = UniformAtmosphere();
    render::SkyAtmosphereLuts luts(TestAllocator());
    REQUIRE(render::BuildSkyTransmittanceLut(atmosphere, luts.transmittance).IsOk());
    REQUIRE(render::BuildSkyMultiScatteringLut(atmosphere, luts.transmittance.View(),
                                               luts.multiScattering)
                .IsOk());
    const render::SkyAtmosphereViewData view =
        render::ComputeSkyAtmosphereViewData(atmosphere, Vec3d(), Vec3d(1.0, 0.0, 0.0), 10.0);
    // 지면 카메라는 지면 + 5 m로 올라간다.
    CHECK(Near(view.viewHeightCm, (6360.0 + render::SkyCameraAboveGroundKm) * 1.0e5, 1.0e-3));
    CHECK(Near(view.aerialPerspectiveStartDepthKm, 0.1, 1.0e-7));
    render::RenderLightDesc sunDesc = Sun(10.0, 0);
    sunDesc.direction = Vec3d(0.0, 0.0, 1.0);
    sunDesc.sourceRadius = 0.01f;
    render::SkyAtmosphereLight lights[render::RenderAtmosphereLightCount] = {
        render::MakeSkyAtmosphereLight(&sunDesc), render::SkyAtmosphereLight{}};
    REQUIRE(render::BuildSkyViewLut(atmosphere, view, lights, luts, luts.skyView).IsOk());
    const render::SkyAtmospherePixel withDisk = render::EvaluateSkyAtmospherePixel(
        atmosphere, view, lights, luts, Vec3d(0.0, 0.0, 1.0), 0.0, Vec3d(), 0.0, 0.0);
    render::SkyAtmosphereLight noDisk[render::RenderAtmosphereLightCount] = {
        lights[0], render::SkyAtmosphereLight{}};
    noDisk[0].present = false;
    const render::SkyAtmospherePixel sky = render::EvaluateSkyAtmospherePixel(
        atmosphere, view, noDisk, luts, Vec3d(0.0, 0.0, 1.0), 0.0, Vec3d(), 0.0, 0.0);
    CHECK(withDisk.transmittance == 1.0);
    const double diskExpected =
        math::Min(lights[0].diskLuminance.x *
                      platform::PlatformMath::Exp(-UniformScattering * (60.0 - 0.005)),
                  render::SkyMaxLightDiskLuminance);
    // LUT 첫 텍셀 중심은 정확한 천정이 아니다(u = 0.5/256 — 경로가 ~1.6 km 길다): 3%까지 허용한다.
    CHECK(Near(withDisk.luminance.x - sky.luminance.x, diskExpected, diskExpected * 0.03));
    // AP: 시작 깊이 안쪽은 기여 없음(가중 0).
    luts.aerialPerspective.Clear();
    REQUIRE(luts.aerialPerspective.TryResize(
        static_cast<usize>(render::SkyAerialPerspectiveLutSize) *
        render::SkyAerialPerspectiveLutSize * render::SkyAerialPerspectiveLutDepth *
        render::SkyLutChannels));
    for (float& value : luts.aerialPerspective) {
        value = 0.5f;
    }

    const render::SkyAtmospherePixel nearPixel =
        render::EvaluateSkyAtmospherePixel(atmosphere, view, lights, luts, Vec3d(1.0, 0.0, 0.0),
                                           0.5, Vec3d(5000.0, 0.0, 0.0), 0.0, 0.0);
    CHECK(nearPixel.luminance.x == 0.0);
    CHECK(nearPixel.transmittance == 1.0);
    // 충분히 멀면 가중 1: LUT 값 그대로다.
    const render::SkyAtmospherePixel farPixel =
        render::EvaluateSkyAtmospherePixel(atmosphere, view, lights, luts, Vec3d(1.0, 0.0, 0.0),
                                           0.5, Vec3d(5.0e6, 0.0, 0.0), 0.0, 0.0);
    CHECK(Near(farPixel.luminance.x, 0.5, 1.0e-6));
    CHECK(Near(farPixel.transmittance, 0.5, 1.0e-6));
}

// 시험: 직교 view(53.6절)는 광선이 근평면의 화소 점에서 시작하고 방향이 모두 같다. 공중 원근의
// 거리는 근평면부터 그 방향으로 재며, 상수가 표지·방향·근평면 거리를 싣는다. 지면보다 낮은 시작점은
// 지면 + 5 m로 올린다. 원근 view의 시작점은 하늘 카메라 그대로다.
TEST(SkyAtmosphere_OrthographicViewRays) {
    const render::RenderSkyAtmosphereDesc atmosphere = UniformAtmosphere();
    const Vec3d forward(1.0, 0.0, 0.0);
    const Vec3d camera(0.0, 0.0, 200000.0);
    render::SkyAtmosphereViewData view =
        render::ComputeSkyAtmosphereViewData(atmosphere, camera, forward, 0.0);
    const Vec3d eye = render::SkyAtmosphereRayStartKm(atmosphere, view, 0.7, -0.3);
    CHECK(Near(eye.x, 0.0, 1.0e-9) && Near(eye.z, view.viewHeightCm * 1.0e-5, 1.0e-6));

    // 폭 10 km·높이 8 km, 근평면은 카메라 앞 1 km·먼 평면은 101 km다(clip x = world y, y = world z,
    // reversed-Z).
    const double halfWidth = 500000.0;
    const double halfHeight = 400000.0;
    const double nearPlane = 100000.0;
    const double farPlane = 10100000.0;
    Mat4d clipToTranslated;
    clipToTranslated.At(0, 0) = 0.0;
    clipToTranslated.At(0, 1) = halfWidth;
    clipToTranslated.At(1, 1) = 0.0;
    clipToTranslated.At(1, 2) = halfHeight;
    clipToTranslated.At(2, 0) = nearPlane - farPlane;
    clipToTranslated.At(2, 2) = 0.0;
    clipToTranslated.At(3, 0) = farPlane;
    render::SetSkyAtmosphereOrthographicView(clipToTranslated, view);
    REQUIRE(view.orthographic);
    CHECK((view.orthographicDirection - forward).Length() < 1.0e-9);
    CHECK(Near(view.orthographicNearOffsetKm, 1.0, 1.0e-6));
    const Vec3d upper = render::SkyAtmosphereRayStartKm(atmosphere, view, 0.5, 0.5);
    CHECK(Near(upper.x, 1.0, 1.0e-6) && Near(upper.y, 2.5, 1.0e-6));
    CHECK(Near(upper.z, eye.z + 2.0, 1.0e-6));
    // 카메라 높이 2 km에서 4 km 아래는 지면 밑이다.
    const Vec3d lower = render::SkyAtmosphereRayStartKm(atmosphere, view, 0.0, -1.0);
    CHECK(Near(lower.Length(), atmosphere.bottomRadiusKm + render::SkyCameraAboveGroundKm, 1.0e-6));

    const render::SkyAtmosphereLight absent[render::RenderAtmosphereLightCount] = {};
    const render::SkyAtmosphereConstants constants =
        render::ComputeSkyAtmosphereConstants(atmosphere, view, absent);
    CHECK((constants.atmosphereFlags.x & render::SkyAtmosphereFlagOrthographic) != 0u);
    CHECK(Near(constants.atmosphereReferentialForward.w, 1.0, 1.0e-6));
    CHECK(Near(constants.atmosphereReferentialLeft.w, 0.0, 1.0e-6));
    CHECK(Near(constants.atmosphereReferentialUp.w, 0.0, 1.0e-6));
    CHECK(Near(constants.atmosphereSkyCameraTranslated.w, 1.0, 1.0e-6));

    // 공중 원근: 근평면의 점은 화면 어디든 기여가 없고, 같은 깊이면 화면 위치와 무관하게 같은
    // 값이다.
    Array<float> volume(TestAllocator());
    REQUIRE(volume.TryResize(static_cast<usize>(render::SkyAerialPerspectiveLutSize) *
                             render::SkyAerialPerspectiveLutSize *
                             render::SkyAerialPerspectiveLutDepth * render::SkyLutChannels));
    const usize sliceValues = static_cast<usize>(render::SkyAerialPerspectiveLutSize) *
                              render::SkyAerialPerspectiveLutSize * render::SkyLutChannels;
    for (usize index = 0; index < volume.Size(); ++index) {
        volume[index] = static_cast<float>(index / sliceValues);
    }

    const auto sample = [&](double x, double ndcX) noexcept {
        return render::SampleSkyAerialPerspective(
            view, volume.View(), Vec3d(x, ndcX * halfWidth, 0.0), ndcX, 0.0,
            view.aerialPerspectiveStartDepthKm, render::SkyAerialPerspectiveNearFadeInvKm);
    };
    const double start = view.aerialPerspectiveStartDepthKm * 1.0e5;
    CHECK(sample(nearPlane + start, 0.9).x == 0.0);
    const Vec4d center = sample(nearPlane + start + 2400000.0, 0.0);
    const Vec4d side = sample(nearPlane + start + 2400000.0, 0.9);
    // 24 km = 96 km의 1/4이라 비선형 깊이 0.5다(slice 중심 기준 7.5).
    CHECK(Near(center.x, 7.5, 1.0e-5));
    CHECK(Near(side.x, center.x, 1.0e-9));
}

// 시험: 먼 하늘빛 LUT 표본 방향(28.8절 RS5g)은 UE FUniformSphereSamplesBuffer와 같다. 기대값은
// seed 0xDE4DC0DE의 LCG 분수(첫 쌍 0.7221493721008301·0.3354811668395996, 여덟 번째 쌍
// 0.8202524185180664·0.857546329498291)를 따로 계산한 것이다. 칸 0은 (i, j) = (0, 0), 칸 1은
// (1, 0)이다. 방향은 단위 벡터이고 a = z는 i 띠 [1 − 2(i + 1)/8, 1 − 2i/8] 안이다.
TEST(SkyAtmosphere_DistantLightDirections) {
    const Vec3d first = render::ComputeSkyDistantLightDirection(0);
    CHECK(Near(first.x, 0.5533525415738983) && Near(first.y, 0.14927129180629675) &&
          Near(first.z, 0.8194626569747925));
    const Vec3d second = render::ComputeSkyDistantLightDirection(1);
    CHECK(Near(second.x, 0.6553820673880392) && Near(second.y, 0.5229896039216826) &&
          Near(second.z, 0.5449368953704834));
    bool unit = true;
    bool banded = true;
    for (uint32 index = 0; index < render::SkyDistantLightDirectionCount; ++index) {
        const Vec3d direction = render::ComputeSkyDistantLightDirection(index);
        const double i = index % render::SkyDistantLightGroupSide;
        unit = unit && Near(direction.Length(), 1.0);
        banded = banded && direction.z <= 1.0 - 2.0 * i / 8.0 + Tolerance &&
                 direction.z >= 1.0 - 2.0 * (i + 1.0) / 8.0 - Tolerance;
    }

    CHECK(unit);
    CHECK(banded);
    const Vec3d outside =
        render::ComputeSkyDistantLightDirection(render::SkyDistantLightDirectionCount);
    CHECK(outside.x == 0.0 && outside.y == 0.0 && outside.z == 1.0);
}

// 시험: 먼 하늘빛 값(28.8절 RS5g)은 광원이 없으면 0이고, 광원 조도·skyAndAerialPerspective 배율·
// skyLuminanceFactor에 선형이며 음이 아니다. 해가 지평선 아래로 가면 어두워진다.
TEST(SkyAtmosphere_DistantSkyLight) {
    const render::RenderSkyAtmosphereDesc earth = EarthAtmosphere();
    render::SkyAtmosphereLuts luts(TestAllocator());
    REQUIRE(render::BuildSkyTransmittanceLut(earth, luts.transmittance).IsOk());
    REQUIRE(
        render::BuildSkyMultiScatteringLut(earth, luts.transmittance.View(), luts.multiScattering)
            .IsOk());
    render::RenderLightDesc sunDesc = Sun(1.0, 0);
    sunDesc.direction = Vec3d(0.0, 0.6, 0.8);
    const render::SkyAtmosphereLight sun = render::MakeSkyAtmosphereLight(&sunDesc);
    const render::SkyAtmosphereLight absent{};
    const Vec3d none = DistantOf(earth, absent, absent, luts);
    CHECK(none.x == 0.0 && none.y == 0.0 && none.z == 0.0);
    const Vec3d lit = DistantOf(earth, sun, absent, luts);
    CHECK(lit.x > 0.0 && lit.y > 0.0 && lit.z > 0.0);
    // Rayleigh가 파랑을 더 흩뜨린다.
    CHECK(lit.z > lit.x);
    render::SkyAtmosphereLight brighter = sun;
    brighter.illuminance = sun.illuminance * 3.0;
    const Vec3d tripled = DistantOf(earth, brighter, absent, luts);
    CHECK(Near(tripled.z, lit.z * 3.0, lit.z * 1.0e-9));
    render::RenderSkyAtmosphereDesc scaled = earth;
    scaled.skyLuminanceFactor = Vec3d(2.0, 2.0, 2.0);
    scaled.skyAndAerialPerspectiveLuminanceFactor = Vec3d(0.5, 0.5, 0.5);
    const Vec3d same = DistantOf(scaled, sun, absent, luts);
    CHECK(Near(same.z, lit.z, lit.z * 1.0e-9));
    render::RenderLightDesc lowDesc = sunDesc;
    lowDesc.direction = Vec3d(0.0, 0.99498743710662, -0.1);
    const Vec3d low = DistantOf(earth, render::MakeSkyAtmosphereLight(&lowDesc), absent, luts);
    CHECK(low.z >= 0.0 && low.z < lit.z);
}

// 시험: 대기 광원 1 산란(28.9절 RS5g2). 광원 1만 있으면 같은 광원을 광원 0에 둔 값과 같고(대칭),
// 둘이면 각각의 합이다(선형 — transmittance a는 광원과 무관). 광원 1이 없으면 광원 0만이다. 상수
// 조도 w는 광원 있음 1·없음 0이다.
TEST(SkyAtmosphere_SecondLight) {
    const render::RenderSkyAtmosphereDesc earth = EarthAtmosphere();
    render::SkyAtmosphereLuts luts(TestAllocator());
    REQUIRE(render::BuildSkyTransmittanceLut(earth, luts.transmittance).IsOk());
    REQUIRE(
        render::BuildSkyMultiScatteringLut(earth, luts.transmittance.View(), luts.multiScattering)
            .IsOk());
    render::RenderLightDesc sunDesc = Sun(10.0, 0);
    sunDesc.direction = Vec3d(0.0, 0.6, 0.8);
    render::RenderLightDesc moonDesc = Sun(2.0, 1);
    moonDesc.direction = Vec3d(-0.8, 0.0, 0.6);
    const render::SkyAtmosphereLight sun = render::MakeSkyAtmosphereLight(&sunDesc);
    const render::SkyAtmosphereLight moon = render::MakeSkyAtmosphereLight(&moonDesc);
    const render::SkyAtmosphereLight absent{};

    // 먼 하늘빛.
    const Vec3d sunOnly = DistantOf(earth, sun, absent, luts);
    const Vec3d moonOnly = DistantOf(earth, absent, moon, luts);
    const Vec3d moonAsFirst = DistantOf(earth, moon, absent, luts);
    const Vec3d both = DistantOf(earth, sun, moon, luts);
    CHECK(moonOnly.z > 0.0);
    CHECK(Near(moonOnly.z, moonAsFirst.z, moonAsFirst.z * 1.0e-12));
    CHECK(Near(both.z, sunOnly.z + moonOnly.z, both.z * 1.0e-12));
    CHECK(Near(both.x, sunOnly.x + moonOnly.x, both.x * 1.0e-12));

    // sky view LUT(기준 축으로 두 광원을 함께 돌린다).
    const render::SkyAtmosphereViewData view = render::ComputeSkyAtmosphereViewData(
        earth, Vec3d(0.0, 0.0, 20000.0), Vec3d(0.6, 0.8, 0.0), 10.0);
    Array<float> sunLut(TestAllocator());
    Array<float> moonLut(TestAllocator());
    Array<float> moonFirstLut(TestAllocator());
    Array<float> bothLut(TestAllocator());
    REQUIRE(SkyViewOf(earth, view, sun, absent, luts, sunLut));
    REQUIRE(SkyViewOf(earth, view, absent, moon, luts, moonLut));
    REQUIRE(SkyViewOf(earth, view, moon, absent, luts, moonFirstLut));
    REQUIRE(SkyViewOf(earth, view, sun, moon, luts, bothLut));
    bool symmetric = true;
    bool linear = true;
    bool alphaSame = true;
    double moonMax = 0.0;
    for (usize texel = 0; texel < bothLut.Size() / render::SkyLutChannels; ++texel) {
        const usize base = texel * render::SkyLutChannels;
        for (usize channel = 0; channel < 3; ++channel) {
            const double moonValue = moonLut[base + channel];
            const double sum = static_cast<double>(sunLut[base + channel]) + moonValue;
            symmetric = symmetric &&
                        Near(moonValue, moonFirstLut[base + channel], 1.0e-6 * (1.0 + moonValue));
            linear = linear && Near(bothLut[base + channel], sum, 1.0e-5 * (1.0 + sum));
            moonMax = math::Max(moonMax, moonValue);
        }

        alphaSame = alphaSame && bothLut[base + 3] == sunLut[base + 3] &&
                    moonLut[base + 3] == sunLut[base + 3];
    }

    CHECK(symmetric);
    CHECK(linear);
    CHECK(alphaSame);
    CHECK(moonMax > 0.0);

    // AP 볼륨이다. 행렬은 clip (x, y, z, 1)을 (x, y, 1, z)로 보내 texel 방향이 (x, y, 1)(위로 향한
    // 원뿔)이다(대칭 순열이라 행·열 규약에 상관없다).
    const Mat4d clipToTranslatedWorld =
        Mat4d::FromRows(Vec4d(1.0, 0.0, 0.0, 0.0), Vec4d(0.0, 1.0, 0.0, 0.0),
                        Vec4d(0.0, 0.0, 0.0, 1.0), Vec4d(0.0, 0.0, 1.0, 0.0));
    const auto apOf = [&](const render::SkyAtmosphereLight& light0,
                          const render::SkyAtmosphereLight& light1, Array<float>& out) noexcept {
        const render::SkyAtmosphereLight pair[render::RenderAtmosphereLightCount] = {light0,
                                                                                     light1};
        return render::BuildSkyAerialPerspectiveVolume(earth, view, pair, clipToTranslatedWorld,
                                                       luts, out)
            .IsOk();
    };
    Array<float> sunAp(TestAllocator());
    Array<float> moonAp(TestAllocator());
    Array<float> moonFirstAp(TestAllocator());
    Array<float> bothAp(TestAllocator());
    REQUIRE(apOf(sun, absent, sunAp));
    REQUIRE(apOf(absent, moon, moonAp));
    REQUIRE(apOf(moon, absent, moonFirstAp));
    REQUIRE(apOf(sun, moon, bothAp));
    bool apSymmetric = true;
    bool apLinear = true;
    bool apAlphaSame = true;
    double moonApMax = 0.0;
    for (usize texel = 0; texel < bothAp.Size() / render::SkyLutChannels; ++texel) {
        const usize base = texel * render::SkyLutChannels;
        for (usize channel = 0; channel < 3; ++channel) {
            const double moonValue = moonAp[base + channel];
            const double sum = static_cast<double>(sunAp[base + channel]) + moonValue;
            apSymmetric = apSymmetric &&
                          Near(moonValue, moonFirstAp[base + channel], 1.0e-6 * (1.0 + moonValue));
            apLinear = apLinear && Near(bothAp[base + channel], sum, 1.0e-5 * (1.0 + sum));
            moonApMax = math::Max(moonApMax, moonValue);
        }

        apAlphaSame = apAlphaSame && bothAp[base + 3] == sunAp[base + 3] &&
                      moonAp[base + 3] == sunAp[base + 3];
    }

    CHECK(apSymmetric);
    CHECK(apLinear);
    CHECK(apAlphaSame);
    CHECK(moonApMax > 0.0);

    // 대기 밖 카메라(지면 + 100 km)의 하늘 픽셀 ray march다(sky view LUT를 쓰지 않는 경로). 시선은
    // 대기 윗면을 스치는 방향 셋(지면에 닿지 않음 — 아래로 약 8°)과 지면에 닿는 바로 아래다.
    const render::SkyAtmosphereViewData outside = render::ComputeSkyAtmosphereViewData(
        earth, Vec3d(0.0, 0.0, 1.0e7), Vec3d(1.0, 0.0, 0.0), 10.0);
    const Vec3d outsideDirections[] = {
        UnitDirection(Vec3d(0.99, 0.0, -0.14)), UnitDirection(Vec3d(0.0, 0.99, -0.15)),
        UnitDirection(Vec3d(-0.7, 0.7, -0.16)), Vec3d(0.0, 0.0, -1.0)};
    const auto pixelOf = [&](const render::SkyAtmosphereLight& light0,
                             const render::SkyAtmosphereLight& light1,
                             const Vec3d& direction) noexcept {
        const render::SkyAtmosphereLight pair[render::RenderAtmosphereLightCount] = {light0,
                                                                                     light1};
        return render::EvaluateSkyAtmospherePixel(earth, outside, pair, luts, direction, 0.0,
                                                  Vec3d(), 0.0, 0.0);
    };
    for (const Vec3d& direction : outsideDirections) {
        const render::SkyAtmospherePixel sunPixel = pixelOf(sun, absent, direction);
        const render::SkyAtmospherePixel moonPixel = pixelOf(absent, moon, direction);
        const render::SkyAtmospherePixel moonFirstPixel = pixelOf(moon, absent, direction);
        const render::SkyAtmospherePixel bothPixel = pixelOf(sun, moon, direction);
        CHECK(moonPixel.luminance.z > 0.0);
        CHECK(Near(moonPixel.luminance.z, moonFirstPixel.luminance.z,
                   moonFirstPixel.luminance.z * 1.0e-12));
        CHECK(Near(bothPixel.luminance.x, sunPixel.luminance.x + moonPixel.luminance.x,
                   bothPixel.luminance.x * 1.0e-12));
        CHECK(Near(bothPixel.luminance.z, sunPixel.luminance.z + moonPixel.luminance.z,
                   bothPixel.luminance.z * 1.0e-12));
        CHECK(bothPixel.transmittance == sunPixel.transmittance);
        CHECK(moonPixel.transmittance == sunPixel.transmittance);
    }

    // 상수 w(셰이더 광원 1 켬).
    const render::SkyAtmosphereLight lights[render::RenderAtmosphereLightCount] = {sun, moon};
    const render::SkyAtmosphereConstants constants =
        render::ComputeSkyAtmosphereConstants(earth, view, lights);
    CHECK(constants.atmosphereLight0Illuminance.w == 1.0f);
    CHECK(constants.atmosphereLight1Illuminance.w == 1.0f);
    const render::SkyAtmosphereLight sunAlone[render::RenderAtmosphereLightCount] = {sun, absent};
    const render::SkyAtmosphereConstants alone =
        render::ComputeSkyAtmosphereConstants(earth, view, sunAlone);
    CHECK(alone.atmosphereLight1Illuminance.w == 0.0f);
    // 표지(44.5f절): 주 pass에 그리는 대기만 표면 AP 켬, 분리 표지는 Renderer가 켠다(여기서는 끔).
    CHECK(constants.atmosphereFlags.x == render::SkyAtmosphereFlagAerialPerspectiveOnSurfaces);
    render::RenderSkyAtmosphereDesc hidden = earth;
    hidden.renderInMainPass = false;
    CHECK(render::ComputeSkyAtmosphereConstants(hidden, view, lights).atmosphereFlags.x == 0u);
}

// 시험: 구름 그림자 표본(44.5d절 VC4b5). null과 상수 1 표본은 sky view LUT·AP 볼륨이 byte 같고,
// 상수 0 표본은 행성 그림자 항만 지워 휘도가 줄지만 다중 산란 항이 남아 0보다 크다(transmittance
// a는 그대로다).
TEST(SkyAtmosphere_CloudShadowSamplerScalesSingleScattering) {
    const render::RenderSkyAtmosphereDesc earth = EarthAtmosphere();
    render::SkyAtmosphereLuts luts(TestAllocator());
    REQUIRE(render::BuildSkyTransmittanceLut(earth, luts.transmittance).IsOk());
    REQUIRE(
        render::BuildSkyMultiScatteringLut(earth, luts.transmittance.View(), luts.multiScattering)
            .IsOk());
    render::RenderLightDesc sunDesc = Sun(10.0, 0);
    sunDesc.direction = Vec3d(0.0, 0.6, 0.8);
    const render::SkyAtmosphereLight sun = render::MakeSkyAtmosphereLight(&sunDesc);
    const render::SkyAtmosphereLight absent{};
    const render::SkyAtmosphereViewData view = render::ComputeSkyAtmosphereViewData(
        earth, Vec3d(0.0, 0.0, 20000.0), Vec3d(0.6, 0.8, 0.0), 10.0);
    const double one = 1.0;
    const double zero = 0.0;
    const render::SkyCloudShadowSampler unit{&ConstantCloudShadow, &one};
    const render::SkyCloudShadowSampler dark{&ConstantCloudShadow, &zero};
    Array<float> plain(TestAllocator());
    Array<float> unitLut(TestAllocator());
    Array<float> darkLut(TestAllocator());
    REQUIRE(SkyViewOf(earth, view, sun, absent, luts, plain));
    REQUIRE(SkyViewOf(earth, view, sun, absent, luts, unitLut, &unit));
    REQUIRE(SkyViewOf(earth, view, sun, absent, luts, darkLut, &dark));
    REQUIRE(unitLut.Size() == plain.Size() && darkLut.Size() == plain.Size());
    bool same = true;
    bool darker = true;
    bool alphaSame = true;
    double darkMax = 0.0;
    double plainMax = 0.0;
    for (usize texel = 0; texel < plain.Size() / render::SkyLutChannels; ++texel) {
        const usize base = texel * render::SkyLutChannels;
        for (usize channel = 0; channel < render::SkyLutChannels; ++channel) {
            same = same && unitLut[base + channel] == plain[base + channel];
        }

        for (usize channel = 0; channel < 3; ++channel) {
            darker = darker && darkLut[base + channel] <= plain[base + channel];
            darkMax = math::Max(darkMax, static_cast<double>(darkLut[base + channel]));
            plainMax = math::Max(plainMax, static_cast<double>(plain[base + channel]));
        }

        alphaSame = alphaSame && darkLut[base + 3] == plain[base + 3];
    }

    CHECK(same);
    CHECK(darker);
    CHECK(alphaSame);
    CHECK(darkMax > 0.0 && darkMax < plainMax);

    const Mat4d clipToTranslatedWorld =
        Mat4d::FromRows(Vec4d(1.0, 0.0, 0.0, 0.0), Vec4d(0.0, 1.0, 0.0, 0.0),
                        Vec4d(0.0, 0.0, 0.0, 1.0), Vec4d(0.0, 0.0, 1.0, 0.0));
    const render::SkyAtmosphereLight pair[render::RenderAtmosphereLightCount] = {sun, absent};
    Array<float> plainAp(TestAllocator());
    Array<float> unitAp(TestAllocator());
    Array<float> darkAp(TestAllocator());
    REQUIRE(render::BuildSkyAerialPerspectiveVolume(earth, view, pair, clipToTranslatedWorld, luts,
                                                    plainAp)
                .IsOk());
    REQUIRE(render::BuildSkyAerialPerspectiveVolume(earth, view, pair, clipToTranslatedWorld, luts,
                                                    unitAp, &unit)
                .IsOk());
    REQUIRE(render::BuildSkyAerialPerspectiveVolume(earth, view, pair, clipToTranslatedWorld, luts,
                                                    darkAp, &dark)
                .IsOk());
    bool apSame = unitAp.Size() == plainAp.Size() && darkAp.Size() == plainAp.Size();
    bool apDarker = apSame;
    for (usize index = 0; apSame && index < plainAp.Size(); ++index) {
        apSame = unitAp[index] == plainAp[index];
        apDarker = apDarker && darkAp[index] <= plainAp[index];
    }

    CHECK(apSame);
    CHECK(apDarker);
}

// 시험: 구름 sky AO 표본(44.5e절 VC5b — UE SAMPLE_CLOUD_SKYAO)은 대기 광원 0의 다중 산란 항에만
// 곱한다. sky AO 1은 null과 byte 같고, sky AO 0은 휘도를 줄이되 0보다 크며(단일 산란이 남는다),
// 휘도는 sky AO에 선형이다(0.5가 0과 1의 평균). 구름 그림자 0과 sky AO 0을 함께 쓰면 광원 0의 두
// 항이 모두 지워져 휘도가 0이다. 광원 1만 있으면 sky AO는 결과를 바꾸지 않는다. AP 볼륨도 1은 같고
// 0은 어둡다.
TEST(SkyAtmosphere_CloudSkyAoScalesLightZeroMultiScattering) {
    const render::RenderSkyAtmosphereDesc earth = EarthAtmosphere();
    render::SkyAtmosphereLuts luts(TestAllocator());
    REQUIRE(render::BuildSkyTransmittanceLut(earth, luts.transmittance).IsOk());
    REQUIRE(
        render::BuildSkyMultiScatteringLut(earth, luts.transmittance.View(), luts.multiScattering)
            .IsOk());
    render::RenderLightDesc sunDesc = Sun(10.0, 0);
    sunDesc.direction = Vec3d(0.0, 0.6, 0.8);
    const render::SkyAtmosphereLight sun = render::MakeSkyAtmosphereLight(&sunDesc);
    render::RenderLightDesc moonDesc = Sun(10.0, 1);
    moonDesc.direction = sunDesc.direction;
    const render::SkyAtmosphereLight moon = render::MakeSkyAtmosphereLight(&moonDesc);
    const render::SkyAtmosphereLight absent{};
    const render::SkyAtmosphereViewData view = render::ComputeSkyAtmosphereViewData(
        earth, Vec3d(0.0, 0.0, 20000.0), Vec3d(0.6, 0.8, 0.0), 10.0);
    const double one = 1.0;
    const double half = 0.5;
    const double zero = 0.0;
    const render::SkyCloudShadowSampler unitAo{nullptr, &one, &ConstantCloudSkyAo};
    const render::SkyCloudShadowSampler halfAo{nullptr, &half, &ConstantCloudSkyAo};
    const render::SkyCloudShadowSampler darkAo{nullptr, &zero, &ConstantCloudSkyAo};
    const render::SkyCloudShadowSampler darkBoth{&ConstantCloudShadow, &zero, &ConstantCloudSkyAo};
    Array<float> plain(TestAllocator());
    Array<float> unitLut(TestAllocator());
    Array<float> halfLut(TestAllocator());
    Array<float> darkLut(TestAllocator());
    Array<float> bothLut(TestAllocator());
    REQUIRE(SkyViewOf(earth, view, sun, absent, luts, plain));
    REQUIRE(SkyViewOf(earth, view, sun, absent, luts, unitLut, &unitAo));
    REQUIRE(SkyViewOf(earth, view, sun, absent, luts, halfLut, &halfAo));
    REQUIRE(SkyViewOf(earth, view, sun, absent, luts, darkLut, &darkAo));
    REQUIRE(SkyViewOf(earth, view, sun, absent, luts, bothLut, &darkBoth));
    REQUIRE(unitLut.Size() == plain.Size() && halfLut.Size() == plain.Size() &&
            darkLut.Size() == plain.Size() && bothLut.Size() == plain.Size());
    bool same = true;
    bool darker = true;
    bool linear = true;
    bool bothZero = true;
    double darkMax = 0.0;
    double plainMax = 0.0;
    for (usize texel = 0; texel < plain.Size() / render::SkyLutChannels; ++texel) {
        const usize base = texel * render::SkyLutChannels;
        for (usize channel = 0; channel < render::SkyLutChannels; ++channel) {
            same = same && unitLut[base + channel] == plain[base + channel];
        }

        for (usize channel = 0; channel < 3; ++channel) {
            const double full = plain[base + channel];
            const double none = darkLut[base + channel];
            darker = darker && none <= full;
            linear = linear && Near(halfLut[base + channel], 0.5 * (full + none),
                                    CloudSkyAoLinearTolerance * full + 1.0e-12);
            bothZero = bothZero && bothLut[base + channel] == 0.0f;
            darkMax = math::Max(darkMax, none);
            plainMax = math::Max(plainMax, full);
        }
    }

    CHECK(same);
    CHECK(darker);
    CHECK(linear);
    CHECK(bothZero);
    CHECK(darkMax > 0.0 && darkMax < plainMax);

    // 광원 1만: sky AO 0도 결과가 byte 같다.
    Array<float> moonPlain(TestAllocator());
    Array<float> moonDark(TestAllocator());
    REQUIRE(SkyViewOf(earth, view, absent, moon, luts, moonPlain));
    REQUIRE(SkyViewOf(earth, view, absent, moon, luts, moonDark, &darkAo));
    REQUIRE(moonPlain.Size() == moonDark.Size());
    bool moonSame = true;
    bool moonLit = false;
    for (usize index = 0; index < moonPlain.Size(); ++index) {
        moonSame = moonSame && moonPlain[index] == moonDark[index];
        moonLit = moonLit || moonPlain[index] > 0.0f;
    }

    CHECK(moonSame);
    CHECK(moonLit);

    const Mat4d clipToTranslatedWorld =
        Mat4d::FromRows(Vec4d(1.0, 0.0, 0.0, 0.0), Vec4d(0.0, 1.0, 0.0, 0.0),
                        Vec4d(0.0, 0.0, 0.0, 1.0), Vec4d(0.0, 0.0, 1.0, 0.0));
    const render::SkyAtmosphereLight pair[render::RenderAtmosphereLightCount] = {sun, absent};
    Array<float> plainAp(TestAllocator());
    Array<float> unitAp(TestAllocator());
    Array<float> darkAp(TestAllocator());
    REQUIRE(render::BuildSkyAerialPerspectiveVolume(earth, view, pair, clipToTranslatedWorld, luts,
                                                    plainAp)
                .IsOk());
    REQUIRE(render::BuildSkyAerialPerspectiveVolume(earth, view, pair, clipToTranslatedWorld, luts,
                                                    unitAp, &unitAo)
                .IsOk());
    REQUIRE(render::BuildSkyAerialPerspectiveVolume(earth, view, pair, clipToTranslatedWorld, luts,
                                                    darkAp, &darkAo)
                .IsOk());
    bool apSame = unitAp.Size() == plainAp.Size() && darkAp.Size() == plainAp.Size();
    bool apDarker = apSame;
    bool apStrictlyDarker = false;
    for (usize index = 0; apSame && index < plainAp.Size(); ++index) {
        apSame = unitAp[index] == plainAp[index];
        apDarker = apDarker && darkAp[index] <= plainAp[index];
        apStrictlyDarker = apStrictlyDarker || darkAp[index] < plainAp[index];
    }

    CHECK(apSame);
    CHECK(apDarker);
    CHECK(apStrictlyDarker);
}

// 시험: sky view LUT의 구름 그림자는 world에 고정된다(44.5d절 VC4b5 — 기준 축 local 표본 위치를
// world로 돌린다). world x에 따라 바뀌는 표본으로 view 앞 방향만 +X·+Y로 바꾼 두 LUT의 하늘 값이
// 같은 world 시선마다 허용 안에서 같고(LUT 격자만 돈다), +X 시선과 −X 시선의 배율 비가 크게
// 다르다(표본이 실제로 world 위치를 받는다). 광원 0만·광원 1만 두 갈래다(Rocks는 광원 1도 돌린다 —
// UE는 불투명 그림자를 끄면 광원 1을 local로 읽는다).
TEST(SkyAtmosphere_CloudShadowSkyViewIsWorldAnchored) {
    const render::RenderSkyAtmosphereDesc earth = EarthAtmosphere();
    render::SkyAtmosphereLuts luts(TestAllocator());
    REQUIRE(render::BuildSkyTransmittanceLut(earth, luts.transmittance).IsOk());
    REQUIRE(
        render::BuildSkyMultiScatteringLut(earth, luts.transmittance.View(), luts.multiScattering)
            .IsOk());
    render::RenderLightDesc sunDesc = Sun(10.0, 0);
    sunDesc.direction = Vec3d(0.0, 0.6, 0.8);
    const render::SkyAtmosphereLight sun = render::MakeSkyAtmosphereLight(&sunDesc);
    render::RenderLightDesc moonDesc = Sun(10.0, 1);
    moonDesc.direction = sunDesc.direction;
    const render::SkyAtmosphereLight moon = render::MakeSkyAtmosphereLight(&moonDesc);
    const render::SkyAtmosphereLight absent{};
    const render::SkyAtmosphereViewData towardX = render::ComputeSkyAtmosphereViewData(
        earth, Vec3d(0.0, 0.0, 20000.0), Vec3d(1.0, 0.0, 0.0), 10.0);
    const render::SkyAtmosphereViewData towardY = render::ComputeSkyAtmosphereViewData(
        earth, Vec3d(0.0, 0.0, 20000.0), Vec3d(0.0, 1.0, 0.0), 10.0);
    const render::SkyCloudShadowSampler field{&WorldFieldCloudShadow, nullptr};
    const render::SkyAtmosphereLight pairs[2][render::RenderAtmosphereLightCount] = {
        {sun, absent}, {absent, moon}};
    // 경우마다(+X 앞 표본, +Y 앞 표본, +X 앞 표본 없음) LUT를 다시 만들어 world 시선의 파랑 휘도를
    // 모은다.
    constexpr usize directionCount = 12;
    static_assert(directionCount * CloudFieldLongitudeStepDegrees == 360.0);
    const render::SkyAtmosphereViewData* views[3] = {&towardX, &towardY, &towardX};
    const render::SkyCloudShadowSampler* samplers[3] = {&field, &field, nullptr};
    for (const auto& pair : pairs) {
        double blue[3][directionCount] = {};
        for (usize kind = 0; kind < 3; ++kind) {
            REQUIRE(SkyViewOf(earth, *views[kind], pair[0], pair[1], luts, luts.skyView,
                              samplers[kind]));
            for (usize index = 0; index < directionCount; ++index) {
                const Vec3d direction = CloudFieldDirection(static_cast<double>(index) *
                                                            CloudFieldLongitudeStepDegrees);
                blue[kind][index] =
                    render::EvaluateSkyAtmospherePixel(earth, *views[kind], pair, luts, direction,
                                                       0.0, Vec3d(), 0.0, 0.0)
                        .luminance.z;
            }
        }

        bool rotated = true;
        bool lit = true;
        for (usize index = 0; index < directionCount; ++index) {
            rotated = rotated &&
                      Near(blue[0][index], blue[1][index], CloudRotationTolerance * blue[0][index]);
            lit = lit && blue[2][index] > 0.0;
        }

        CHECK(rotated);
        REQUIRE(lit);
        // 경도 0°(+X — 배율 1 쪽)와 180°(−X — 최소 쪽)의 배율 비다.
        const double brightRatio = blue[0][0] / blue[2][0];
        const double darkRatio = blue[0][directionCount / 2] / blue[2][directionCount / 2];
        CHECK(brightRatio - darkRatio > CloudFieldMinimumContrast);
    }
}

// 대기 밖 ray march 시험(44.5d절 VC4b5b)의 카메라 고도(cm — 대기 꼭대기 60 km 밖), 아래쪽 시선
// 고도(° — 대기를 스치는 쪽과 지면에 닿는 쪽), 경도 수·간격(°)이다.
constexpr double RayMarchCameraAltitudeCm = 2.0e7;
constexpr double RayMarchElevationsDegrees[] = {-13.0, -30.0};
constexpr uint32 RayMarchLongitudeCount = 8;
constexpr double RayMarchLongitudeStepDegrees = 45.0;

// 시험: 대기 밖 view의 하늘 픽셀은 원반 + 직접 ray march다(44.5d절 VC4b5b — sky light capture CS와
// 같은 함수 EvaluateSkyAtmosphereRayMarch). 원반이 없는 아래쪽 시선(대기를 스치는 −13°, 지면에 닿는
// −30°)에서 픽셀과 ray march가 byte 같고, 구름 그림자 상수 1은 null과 byte 같으며, 상수 0은 휘도를
// 줄이되 0보다 크다(다중 산란 항은 곱하지 않는다). 대기를 지나지 않는 위쪽 시선은 휘도 0·
// transmittance 1이다.
TEST(SkyAtmosphere_RayMarchMatchesSpacePixel) {
    const render::RenderSkyAtmosphereDesc earth = EarthAtmosphere();
    render::SkyAtmosphereLuts luts(TestAllocator());
    REQUIRE(render::BuildSkyTransmittanceLut(earth, luts.transmittance).IsOk());
    REQUIRE(
        render::BuildSkyMultiScatteringLut(earth, luts.transmittance.View(), luts.multiScattering)
            .IsOk());
    render::RenderLightDesc sunDesc = Sun(10.0, 0);
    sunDesc.direction = Vec3d(0.0, 0.6, 0.8);
    const render::SkyAtmosphereLight lights[render::RenderAtmosphereLightCount] = {
        render::MakeSkyAtmosphereLight(&sunDesc), render::SkyAtmosphereLight{}};
    const render::SkyAtmosphereViewData view = render::ComputeSkyAtmosphereViewData(
        earth, Vec3d(0.0, 0.0, RayMarchCameraAltitudeCm), Vec3d(1.0, 0.0, 0.0), 10.0);
    const double one = 1.0;
    const double zero = 0.0;
    const render::SkyCloudShadowSampler unit{&ConstantCloudShadow, &one};
    const render::SkyCloudShadowSampler dark{&ConstantCloudShadow, &zero};
    bool samePixel = true;
    bool sameUnit = true;
    bool darker = true;
    bool lit = true;
    for (const double elevationDegrees : RayMarchElevationsDegrees) {
        for (uint32 step = 0; step < RayMarchLongitudeCount; ++step) {
            const double elevation = math::DegreesToRadians(elevationDegrees);
            const double longitude = math::DegreesToRadians(RayMarchLongitudeStepDegrees * step);
            const double horizontal = platform::PlatformMath::Cos(elevation);
            const Vec3d direction(horizontal * platform::PlatformMath::Cos(longitude),
                                  horizontal * platform::PlatformMath::Sin(longitude),
                                  platform::PlatformMath::Sin(elevation));
            const render::SkyAtmospherePixel pixel = render::EvaluateSkyAtmospherePixel(
                earth, view, lights, luts, direction, 0.0, Vec3d(), 0.0, 0.0);
            const render::SkyAtmospherePixel marched =
                render::EvaluateSkyAtmosphereRayMarch(earth, view, lights, luts, direction);
            const render::SkyAtmospherePixel unitMarched =
                render::EvaluateSkyAtmosphereRayMarch(earth, view, lights, luts, direction, &unit);
            const render::SkyAtmospherePixel darkMarched =
                render::EvaluateSkyAtmosphereRayMarch(earth, view, lights, luts, direction, &dark);
            samePixel = samePixel && pixel.luminance.x == marched.luminance.x &&
                        pixel.luminance.y == marched.luminance.y &&
                        pixel.luminance.z == marched.luminance.z &&
                        pixel.transmittance == marched.transmittance;
            sameUnit = sameUnit && unitMarched.luminance.x == marched.luminance.x &&
                       unitMarched.luminance.y == marched.luminance.y &&
                       unitMarched.luminance.z == marched.luminance.z &&
                       unitMarched.transmittance == marched.transmittance;
            const double plainSum = marched.luminance.x + marched.luminance.y + marched.luminance.z;
            const double darkSum =
                darkMarched.luminance.x + darkMarched.luminance.y + darkMarched.luminance.z;
            lit = lit && plainSum > 0.0;
            darker = darker && darkSum > 0.0 && darkSum < plainSum &&
                     darkMarched.transmittance == marched.transmittance;
        }
    }

    CHECK(samePixel);
    CHECK(sameUnit);
    CHECK(lit);
    CHECK(darker);
    const render::SkyAtmospherePixel up =
        render::EvaluateSkyAtmosphereRayMarch(earth, view, lights, luts, Vec3d(0.0, 0.0, 1.0));
    CHECK(up.luminance.x == 0.0 && up.luminance.y == 0.0 && up.luminance.z == 0.0);
    CHECK(up.transmittance == 1.0);
}

// 시험: 직접 ray march 선택 인자(44.5f절 VC6h1 — 구름 위 고품질 공중 원근). 기본 인자는 인자 없는
// 호출과 byte 같고, 최대 거리가 짧으면 휘도가 작고 투과율이 크며, 휘도 배율을 곱하지 않으면 배율로
// 나눈 값이고, 거리 배율 2면 투과율이 작으며, 시작 거리를 늘리면 같은 길이의 더 높은(옅은) 구간을
// 적분해 투과율이 크다.
TEST(SkyAtmosphere_RayMarchOptions) {
    render::RenderSkyAtmosphereDesc earth = EarthAtmosphere();
    earth.skyLuminanceFactor = Vec3d(2.0, 2.0, 2.0);
    render::SkyAtmosphereLuts luts(TestAllocator());
    REQUIRE(render::BuildSkyTransmittanceLut(earth, luts.transmittance).IsOk());
    REQUIRE(
        render::BuildSkyMultiScatteringLut(earth, luts.transmittance.View(), luts.multiScattering)
            .IsOk());
    render::RenderLightDesc sunDesc = Sun(10.0, 0);
    sunDesc.direction = Vec3d(0.0, 0.6, 0.8);
    const render::SkyAtmosphereLight lights[render::RenderAtmosphereLightCount] = {
        render::MakeSkyAtmosphereLight(&sunDesc), render::SkyAtmosphereLight{}};
    // 지면 가까운 카메라(대기 안 — 꼭대기로 옮기지 않는다)가 수평에 가깝게 본다.
    const render::SkyAtmosphereViewData view = render::ComputeSkyAtmosphereViewData(
        earth, Vec3d(0.0, 0.0, 50000.0), Vec3d(1.0, 0.0, 0.0), 10.0);
    const Vec3d direction = Vec3d(1.0, 0.0, 0.05).NormalizedOr(Vec3d(1.0, 0.0, 0.0));
    const render::SkyAtmospherePixel plain =
        render::EvaluateSkyAtmosphereRayMarch(earth, view, lights, luts, direction);
    const render::SkyAtmospherePixel defaulted = render::EvaluateSkyAtmosphereRayMarch(
        earth, view, lights, luts, direction, nullptr, render::SkyAtmosphereRayMarchOptions{});
    CHECK(defaulted.luminance.x == plain.luminance.x &&
          defaulted.luminance.y == plain.luminance.y &&
          defaulted.luminance.z == plain.luminance.z &&
          defaulted.transmittance == plain.transmittance);

    render::SkyAtmosphereRayMarchOptions shortRay;
    shortRay.maxDistanceKm = 20.0;
    const render::SkyAtmospherePixel near = render::EvaluateSkyAtmosphereRayMarch(
        earth, view, lights, luts, direction, nullptr, shortRay);
    CHECK(near.luminance.x > 0.0 && near.luminance.x < plain.luminance.x);
    CHECK(near.transmittance > plain.transmittance);

    render::SkyAtmosphereRayMarchOptions unscaled = shortRay;
    unscaled.applyLuminanceFactor = false;
    const render::SkyAtmospherePixel raw = render::EvaluateSkyAtmosphereRayMarch(
        earth, view, lights, luts, direction, nullptr, unscaled);
    CHECK(math::Abs(raw.luminance.x * 2.0 - near.luminance.x) <= 1.0e-12 * near.luminance.x);
    CHECK(raw.transmittance == near.transmittance);

    // 거리 배율 2는 같은 구간의 광학 깊이를 두 배로 한다(투과율이 작다).
    render::SkyAtmosphereRayMarchOptions denser = unscaled;
    denser.viewDistanceScale = 2.0;
    const render::SkyAtmospherePixel dense = render::EvaluateSkyAtmosphereRayMarch(
        earth, view, lights, luts, direction, nullptr, denser);
    CHECK(dense.transmittance < raw.transmittance);

    // 시작 5 km는 위로 기운 광선의 5–25 km 구간이다(같은 길이, 더 높아 옅다).
    render::SkyAtmosphereRayMarchOptions started = unscaled;
    started.startKm = 5.0;
    const render::SkyAtmospherePixel later = render::EvaluateSkyAtmosphereRayMarch(
        earth, view, lights, luts, direction, nullptr, started);
    CHECK(later.luminance.x > 0.0);
    CHECK(later.transmittance > raw.transmittance);
}

// 임의 거리의 공중 원근(EvaluateSkyAerialPerspective): (1) 지평선 위에서는 시작 거리와 거리 배율을
// 준 직접 ray march와 같다, (2) 지면이 보이는 가까운 아래쪽은 AP 볼륨과 허용 오차 안이고, 아래로
// 기울수록 지면까지가 짧아 끊김 없이 맑아진다(지면에 접하는 구간을 자르지 않는다), (3) 시작
// 거리 안의 표면은 (0, 1)이다, (4) 대기 밖 카메라는 대기에 닿기 전 표면이 (0, 1)이고 그 뒤는 매질이
// 있다.
TEST(SkyAtmosphere_AerialPerspectiveAtDistance) {
    render::RenderSkyAtmosphereDesc earth = EarthAtmosphere();
    earth.aerialPerspectiveViewDistanceScale = 2.0f;
    render::SkyAtmosphereLuts luts(TestAllocator());
    REQUIRE(render::BuildSkyTransmittanceLut(earth, luts.transmittance).IsOk());
    REQUIRE(
        render::BuildSkyMultiScatteringLut(earth, luts.transmittance.View(), luts.multiScattering)
            .IsOk());
    render::RenderLightDesc sunDesc = Sun(10.0, 0);
    sunDesc.direction = Vec3d(0.0, 0.6, 0.8);
    const render::SkyAtmosphereLight lights[render::RenderAtmosphereLightCount] = {
        render::MakeSkyAtmosphereLight(&sunDesc), render::SkyAtmosphereLight{}};
    // 근평면 1.5 km가 시작 거리가 된다.
    const render::SkyAtmosphereViewData view = render::ComputeSkyAtmosphereViewData(
        earth, Vec3d(0.0, 0.0, 200.0), Vec3d(1.0, 0.0, 0.0), 150000.0);
    const double startKm = view.aerialPerspectiveStartDepthKm;
    CHECK(startKm >= 1.5 - 1.0e-9);
    const Vec3d above = Vec3d(1.0, 0.0, 0.05).NormalizedOr(Vec3d(1.0, 0.0, 0.0));
    const double distanceKm = 20.0;
    const render::SkyAtmospherePixel air =
        render::EvaluateSkyAerialPerspective(earth, view, lights, luts, above, distanceKm);
    const render::SkyAtmosphereRayMarchOptions options{.startKm = startKm,
                                                       .maxDistanceKm = distanceKm - startKm,
                                                       .viewDistanceScale = 2.0,
                                                       .applyLuminanceFactor = false};
    const render::SkyAtmospherePixel marched =
        render::EvaluateSkyAtmosphereRayMarch(earth, view, lights, luts, above, nullptr, options);
    CHECK(air.luminance.x > 0.0 && air.transmittance < 1.0);
    CHECK(Near(air.luminance.x, marched.luminance.x, 1.0e-9 * marched.luminance.x));
    CHECK(Near(air.transmittance, marched.transmittance, 1.0e-9));

    Array<float> volume(TestAllocator());
    REQUIRE(render::BuildSkyAerialPerspectiveVolume360(earth, view, lights, luts, volume));
    double shallower = 0.0;
    for (const double slope : {-0.05, -0.1, -0.2, -0.3, -0.5, -1.0, -2.0}) {
        const Vec3d below = Vec3d(1.0, 0.0, slope).NormalizedOr(Vec3d(1.0, 0.0, 0.0));
        const render::SkyAtmospherePixel ground =
            render::EvaluateSkyAerialPerspective(earth, view, lights, luts, below, distanceKm);
        const Vec4d sampled = render::SampleSkyAerialPerspective360(
            view, volume.View(), view.skyCameraTranslated + below * (distanceKm * 1.0e5), startKm,
            render::SkyAerialPerspectiveNearFadeInvKm);
        printf("  slope %.1f: luminance %.5f (volume %.5f), transmittance %.4f (volume %.4f)\n",
               slope, ground.luminance.x, sampled.x, ground.transmittance, sampled.w);
        CHECK(ground.luminance.x > 0.0);
        CHECK(ground.transmittance > shallower);
        shallower = ground.transmittance;
        // 더 완만하면 볼륨의 구간이 지면에 접한다. 볼륨은 그 구간을 반올림에 따라 자르므로(UE와
        // 같다) 견주지 않는다.
        if (slope <= -1.0) {
            CHECK(Near(ground.luminance.x, sampled.x, 0.15 * sampled.x));
            CHECK(Near(ground.transmittance, sampled.w, 0.05));
        }
    }

    const render::SkyAtmospherePixel close =
        render::EvaluateSkyAerialPerspective(earth, view, lights, luts, above, startKm * 0.5);
    CHECK(close.luminance == Vec3d() && close.transmittance == 1.0);

    // 꼭대기에서 100 km 위에서 내려다본다.
    const double heightKm = earth.topRadiusKm - earth.bottomRadiusKm + 100.0;
    const render::SkyAtmosphereViewData outside = render::ComputeSkyAtmosphereViewData(
        earth, Vec3d(0.0, 0.0, heightKm * 1.0e5), Vec3d(1.0, 0.0, 0.0), 10.0);
    const Vec3d down(0.0, 0.0, -1.0);
    const render::SkyAtmospherePixel before =
        render::EvaluateSkyAerialPerspective(earth, outside, lights, luts, down, 90.0);
    CHECK(before.luminance == Vec3d() && before.transmittance == 1.0);
    const render::SkyAtmospherePixel inside =
        render::EvaluateSkyAerialPerspective(earth, outside, lights, luts, down, heightKm - 1.0);
    CHECK(inside.luminance.x > 0.0 && inside.transmittance < 1.0);
}

// Mie와 Rayleigh가 따로 시작하는 공중 원근(EvaluateSkySeparatedAerialPerspective): (1) 둘 다 바로
// 시작하고 오존이 없으면 합친 값과 같다, (2) 시작을 s km 미루면 s km 가까운 표면의 값이다(깊이를
// 옮겨 읽는다), (3) fade가 덜 찬 만큼 옅다, (4) 시작보다 가까운 성분은 없다.
TEST(SkyAtmosphere_SeparatedAerialPerspectiveAtDistance) {
    render::RenderSkyAtmosphereDesc atmosphere = UniformAtmosphere();
    atmosphere.mieScattering = Vec3d(0.004, 0.004, 0.004);
    atmosphere.mieExtinction = Vec3d(0.0044, 0.0044, 0.0044);
    render::SkyAtmosphereLuts luts(TestAllocator());
    REQUIRE(render::BuildSkyTransmittanceLut(atmosphere, luts.transmittance));
    REQUIRE(render::BuildSkyMultiScatteringLut(atmosphere, luts.transmittance.View(),
                                               luts.multiScattering));
    const render::SkyAtmosphereViewData view = render::ComputeSkyAtmosphereViewData(
        atmosphere, Vec3d(0.0, 0.0, 50000.0), Vec3d(1.0, 0.0, 0.0), 10.0);
    render::RenderLightDesc sun = Sun(3.0, 0);
    sun.direction = Vec3d(0.3, 0.0, 0.95).NormalizedOr(Vec3d());
    const render::SkyAtmosphereLight lights[render::RenderAtmosphereLightCount] = {
        render::MakeSkyAtmosphereLight(&sun), render::SkyAtmosphereLight{}};
    const Vec3d ray = Vec3d(1.0, 0.2, 0.3).NormalizedOr(Vec3d());
    const auto separated = [&](double distanceKm, const render::SkyAerialComponentStart& rayleigh,
                               const render::SkyAerialComponentStart& mie) noexcept {
        return render::EvaluateSkySeparatedAerialPerspective(atmosphere, view, lights, luts, ray,
                                                             distanceKm, rayleigh, mie);
    };
    const render::SkyAerialComponentStart now;
    const render::SkyAtmospherePixel joined =
        render::EvaluateSkyAerialPerspective(atmosphere, view, lights, luts, ray, 20.0);
    const render::SkyAtmospherePixel both = separated(20.0, now, now);
    CHECK(both.luminance.x > 0.0 && both.transmittance < 1.0);
    CHECK(Near(both.luminance.x, joined.luminance.x, 1.0e-6 * joined.luminance.x));
    // 회색 매질이라 성분의 곱이 합친 투과율이다.
    CHECK(Near(both.transmittance, joined.transmittance, 1.0e-6));

    // 시작보다 가까우면 그 성분은 없다.
    const double viewStartKm = view.aerialPerspectiveStartDepthKm;
    const render::SkyAerialComponentStart never{1000.0, now.fadeInvKm};
    const render::SkyAerialComponentStart late{5.0, now.fadeInvKm};
    const render::SkyAtmospherePixel none = separated(20.0, never, never);
    CHECK(none.luminance == Vec3d() && none.transmittance == 1.0);
    const render::SkyAtmospherePixel mie = separated(15.0 + viewStartKm, never, now);
    const render::SkyAtmospherePixel lateMie = separated(20.0, never, late);
    CHECK(mie.luminance.x > 0.0);
    CHECK(Near(lateMie.luminance.x, mie.luminance.x, 1.0e-9 * mie.luminance.x));
    CHECK(Near(lateMie.transmittance, mie.transmittance, 1.0e-12));
    const render::SkyAtmospherePixel rayleigh = separated(20.0, now, never);
    CHECK(Near(rayleigh.luminance.x + separated(20.0, never, now).luminance.x, both.luminance.x,
               1.0e-9 * both.luminance.x));

    // 깊이 15 km에서 30 km fade는 절반이다.
    const render::SkyAtmospherePixel faded = separated(20.0, never, {5.0, 1.0 / 30.0});
    CHECK(Near(faded.luminance.x, 0.5 * lateMie.luminance.x, 1.0e-9 * lateMie.luminance.x));
    CHECK(Near(1.0 - faded.transmittance, 0.5 * (1.0 - lateMie.transmittance), 1.0e-9));
}

// AP 볼륨 조회(44.5f절 VC6a — SampleSkyAerialPerspective): (1) view 시작 거리·1 cm fade면 하늘 pass
// AP 경로(EvaluateSkyAtmospherePixel 깊이 있는 픽셀)와 같다, (2) 시작 거리를 Δ 늘리면 같은 방향의
// Δ 가까운 점과 같다(깊이 slice를 그 시작에서 잰다 — UE 그대로), (3) 시작 거리보다 가까우면 (0,
// 1)이고 fade가 느리면 같은 점이 더 옅다.
TEST(SkyAtmosphere_AerialPerspectiveSample) {
    const render::RenderSkyAtmosphereDesc atmosphere = UniformAtmosphere();
    render::SkyAtmosphereViewData view;
    view.aerialPerspectiveStartDepthKm = 0.1;
    render::SkyAtmosphereLuts luts(TestAllocator());
    const usize texels = static_cast<usize>(render::SkyAerialPerspectiveLutSize) *
                         render::SkyAerialPerspectiveLutSize * render::SkyAerialPerspectiveLutDepth;
    REQUIRE(luts.aerialPerspective.TryResize(texels * render::SkyLutChannels));
    for (usize texel = 0; texel < texels; ++texel) {
        const double slice =
            static_cast<double>(texel / (static_cast<usize>(render::SkyAerialPerspectiveLutSize) *
                                         render::SkyAerialPerspectiveLutSize));
        const double column = static_cast<double>(texel % render::SkyAerialPerspectiveLutSize);
        luts.aerialPerspective[texel * 4] = static_cast<float>(0.01 * (slice + 1.0));
        luts.aerialPerspective[texel * 4 + 1] = static_cast<float>(0.001 * (column + 1.0));
        luts.aerialPerspective[texel * 4 + 2] = 0.05f;
        luts.aerialPerspective[texel * 4 + 3] = static_cast<float>(1.0 - 0.02 * slice);
    }

    const Vec3d direction = Vec3d(0.3, 0.8, 0.2).TryNormalize().Value();
    const double ndcX = 0.25;
    const double ndcY = -0.4;
    const render::SkyAtmosphereLight lights[render::RenderAtmosphereLightCount] = {};
    const double distancesKm[] = {0.5, 7.25, 31.0, 80.0};
    for (const double distanceKm : distancesKm) {
        const Vec3d position = direction * (distanceKm * 1.0e5);
        const Vec4d sampled = render::SampleSkyAerialPerspective(
            view, luts.aerialPerspective.View(), position, ndcX, ndcY, 0.1,
            render::SkyAerialPerspectiveNearFadeInvKm);
        const render::SkyAtmospherePixel pixel = render::EvaluateSkyAtmospherePixel(
            atmosphere, view, lights, luts, direction, 0.5, position, ndcX, ndcY);
        CHECK(Near(sampled.x, pixel.luminance.x, 1.0e-12) &&
              Near(sampled.y, pixel.luminance.y, 1.0e-12) &&
              Near(sampled.w, pixel.transmittance, 1.0e-12));
        const double deltaKm = 0.3;
        const Vec4d later = render::SampleSkyAerialPerspective(
            view, luts.aerialPerspective.View(), position, ndcX, ndcY, 0.1 + deltaKm,
            render::SkyAerialPerspectiveNearFadeInvKm);
        const Vec4d closer = render::SampleSkyAerialPerspective(
            view, luts.aerialPerspective.View(), direction * ((distanceKm - deltaKm) * 1.0e5), ndcX,
            ndcY, 0.1, render::SkyAerialPerspectiveNearFadeInvKm);
        CHECK(Near(later.x, closer.x, 1.0e-9) && Near(later.w, closer.w, 1.0e-9));
    }

    const Vec4d before = render::SampleSkyAerialPerspective(
        view, luts.aerialPerspective.View(), direction * 0.05e5, ndcX, ndcY, 0.1,
        render::SkyAerialPerspectiveNearFadeInvKm);
    CHECK(before.x == 0.0 && before.y == 0.0 && before.z == 0.0 && before.w == 1.0);
    const Vec3d nearPoint = direction * (20.0 * 1.0e5);
    const Vec4d sharp = render::SampleSkyAerialPerspective(view, luts.aerialPerspective.View(),
                                                           nearPoint, ndcX, ndcY, 19.0, 100000.0);
    const Vec4d soft = render::SampleSkyAerialPerspective(view, luts.aerialPerspective.View(),
                                                          nearPoint, ndcX, ndcY, 19.0, 0.5);
    CHECK(soft.x < sharp.x && soft.w > sharp.w);
}

// Mie·Rayleigh 분리 AP 볼륨(44.5f절 VC6a2 — UE SEPARATE_MIE_RAYLEIGH_SCATTERING): (1) 합친 볼륨은
// 분리하지 않을 때와 byte 같다, (2) Mie만 + Rayleigh만 휘도 = 합친 휘도(상대 1e-9 — 산란 항을 나눌
// 뿐), (3) 투과율은 각자 소멸 + 오존이라 Mie가 0이면 Rayleigh 투과율 = 합친 투과율이고 Mie 투과율은
// 오존만 남는다(오존 0이면 1), (4) 오존이 있으면 두 투과율의 곱은 합친 투과율보다 작다(오존을
// 양쪽에 넣는다).
TEST(SkyAtmosphere_AerialPerspectiveSeparated) {
    render::RenderSkyAtmosphereDesc atmosphere = UniformAtmosphere();
    atmosphere.mieScattering = Vec3d(0.004, 0.004, 0.004);
    atmosphere.mieExtinction = Vec3d(0.0044, 0.0044, 0.0044);
    render::SkyAtmosphereLuts luts(TestAllocator());
    REQUIRE(render::BuildSkyTransmittanceLut(atmosphere, luts.transmittance));
    REQUIRE(render::BuildSkyMultiScatteringLut(atmosphere, luts.transmittance.View(),
                                               luts.multiScattering));
    const render::SkyAtmosphereViewData view = render::ComputeSkyAtmosphereViewData(
        atmosphere, Vec3d(0.0, 0.0, 50000.0), Vec3d(1.0, 0.0, 0.0), 10.0);
    render::RenderLightDesc sun;
    sun.kind = render::RenderLightKind::Directional;
    sun.direction = Vec3d(0.3, 0.0, 0.95).TryNormalize().Value();
    sun.color = Vec3d(3.0, 3.0, 3.0);
    render::SkyAtmosphereLight lights[render::RenderAtmosphereLightCount];
    lights[0] = render::MakeSkyAtmosphereLight(&sun);
    const Mat4d clipToTranslated = Mat4d::Identity();
    Array<float> plain(TestAllocator());
    Array<float> combined(TestAllocator());
    Array<float> mie(TestAllocator());
    Array<float> ray(TestAllocator());
    REQUIRE(render::BuildSkyAerialPerspectiveVolume(atmosphere, view, lights, clipToTranslated,
                                                    luts, plain));
    REQUIRE(render::BuildSkyAerialPerspectiveVolume(atmosphere, view, lights, clipToTranslated,
                                                    luts, combined, nullptr, &mie, &ray));
    REQUIRE(plain.Size() == combined.Size() && mie.Size() == plain.Size() &&
            ray.Size() == plain.Size());
    bool same = true;
    bool summed = true;
    double brightest = 0.0;
    for (usize index = 0; index < plain.Size(); ++index) {
        same = same && plain[index] == combined[index];
        if (index % render::SkyLutChannels != 3) {
            const double total = static_cast<double>(mie[index]) + ray[index];
            summed = summed && Near(total, combined[index], 1.0e-9 + 1.0e-6 * math::Abs(total));
            brightest = math::Max(brightest, static_cast<double>(combined[index]));
        }
    }

    CHECK(same && summed && brightest > 0.0);

    // Mie 0·오존 0: Rayleigh 투과율 = 합친 투과율, Mie 투과율 1.
    render::RenderSkyAtmosphereDesc rayleighOnly = UniformAtmosphere();
    REQUIRE(render::BuildSkyTransmittanceLut(rayleighOnly, luts.transmittance));
    REQUIRE(render::BuildSkyMultiScatteringLut(rayleighOnly, luts.transmittance.View(),
                                               luts.multiScattering));
    REQUIRE(render::BuildSkyAerialPerspectiveVolume(rayleighOnly, view, lights, clipToTranslated,
                                                    luts, combined, nullptr, &mie, &ray));
    bool rayMatches = true;
    bool mieClear = true;
    for (usize texel = 0; texel < combined.Size() / 4; ++texel) {
        rayMatches = rayMatches && Near(ray[texel * 4 + 3], combined[texel * 4 + 3], 1.0e-6);
        mieClear = mieClear && mie[texel * 4 + 3] == 1.0f && mie[texel * 4] == 0.0f;
    }

    CHECK(rayMatches && mieClear);

    // 오존: 두 투과율 곱 < 합친 투과율(먼 slice의 가운데 texel).
    render::RenderSkyAtmosphereDesc ozone = atmosphere;
    ozone.absorptionExtinction = Vec3d(0.002, 0.002, 0.002);
    ozone.absorptionDensity0LayerWidth = 1000.0f;
    ozone.absorptionDensity0ConstantTerm = 1.0f;
    ozone.absorptionDensity0LinearTerm = 0.0f;
    ozone.absorptionDensity1ConstantTerm = 1.0f;
    ozone.absorptionDensity1LinearTerm = 0.0f;
    REQUIRE(render::BuildSkyTransmittanceLut(ozone, luts.transmittance));
    REQUIRE(
        render::BuildSkyMultiScatteringLut(ozone, luts.transmittance.View(), luts.multiScattering));
    REQUIRE(render::BuildSkyAerialPerspectiveVolume(ozone, view, lights, clipToTranslated, luts,
                                                    combined, nullptr, &mie, &ray));
    const usize far = (static_cast<usize>(render::SkyAerialPerspectiveLutDepth - 1) *
                           render::SkyAerialPerspectiveLutSize +
                       render::SkyAerialPerspectiveLutSize / 2) *
                          render::SkyAerialPerspectiveLutSize +
                      render::SkyAerialPerspectiveLutSize / 2;
    const double product = static_cast<double>(mie[far * 4 + 3]) * ray[far * 4 + 3];
    CHECK(product < combined[far * 4 + 3] - 1.0e-4);
}

// 360 방식 AP 볼륨(44.5f절 VC6d2 — UE RealTimeReflection360Mode): (1) 셀 중심 방향의 역사상 uv는
// 같은 셀이다(극 행과 θ = 2π 끝 열 제외 — 끝 열은 θ 0 방향과 같아 반올림에 따라 첫 열이나 끝
// 열이다), (2) v가 크면 위(sin φ = 2v − 1), u 1/4 단위는 +Y다, (3) 해가 행성 축 위에 있으면 볼륨이
// 방위각에 대칭이다(같은 v·slice의 열이 같다), 수평 행과 위 행은 다르다, (4)
// SampleSkyAerialPerspective360은 셀 중심 방향·slice 중심 깊이에서 역사상 uv의 trilinear 표본이고
// 그 texel에 가깝다(UE 역사상은 셀 중심을 정확히 돌려주지 않는다 — 이웃 셀이 1% 안쪽으로 섞인다).
TEST(SkyAtmosphere_AerialPerspective360) {
    const uint32 size = render::SkyAerialPerspectiveLutSize;
    bool sameCell = true;
    for (uint32 y = 1; y + 1 < size; ++y) {
        for (uint32 x = 0; x + 1 < size; ++x) {
            const Vec3d direction =
                render::SkyAerialPerspective360Direction((x + 0.5) / size, (y + 0.5) / size);
            const Vec2d uv = render::SkyAerialPerspective360Uv(direction);
            sameCell = sameCell && static_cast<uint32>(uv.x * size) == x &&
                       static_cast<uint32>(uv.y * size) == y;
        }
    }

    CHECK(sameCell);
    const Vec3d up = render::SkyAerialPerspective360Direction(0.5, (size - 0.5) / size);
    const Vec3d down = render::SkyAerialPerspective360Direction(0.5, 0.5 / size);
    CHECK(Near(up.z, 1.0, 1.0e-12) && Near(down.z, -1.0, 1.0e-12));
    // u 단위 1/4(θ = π/2)는 셀 중심 uv로 (1/4 × (n − 1) + 0.5) ÷ n이다.
    const Vec3d side =
        render::SkyAerialPerspective360Direction((0.25 * (size - 1) + 0.5) / size, 0.5);
    CHECK(Near(side.x, 0.0, 1.0e-9) && Near(side.y, 1.0, 1.0e-9) && Near(side.z, 0.0, 1.0e-9));

    const render::RenderSkyAtmosphereDesc atmosphere = UniformAtmosphere();
    render::SkyAtmosphereLuts luts(TestAllocator());
    REQUIRE(render::BuildSkyTransmittanceLut(atmosphere, luts.transmittance));
    REQUIRE(render::BuildSkyMultiScatteringLut(atmosphere, luts.transmittance.View(),
                                               luts.multiScattering));
    const render::SkyAtmosphereViewData view = render::ComputeSkyAtmosphereViewData(
        atmosphere, Vec3d(0.0, 0.0, 50000.0), Vec3d(1.0, 0.0, 0.0), 10.0);
    render::RenderLightDesc sun;
    sun.kind = render::RenderLightKind::Directional;
    sun.direction = Vec3d(0.0, 0.0, 1.0);
    sun.color = Vec3d(3.0, 3.0, 3.0);
    render::SkyAtmosphereLight lights[render::RenderAtmosphereLightCount];
    lights[0] = render::MakeSkyAtmosphereLight(&sun);
    Array<float> volume(TestAllocator());
    REQUIRE(render::BuildSkyAerialPerspectiveVolume360(atmosphere, view, lights, luts, volume));
    REQUIRE(volume.Size() == static_cast<usize>(size) * size *
                                 render::SkyAerialPerspectiveLutDepth * render::SkyLutChannels);
    const auto at = [&](uint32 x, uint32 y, uint32 z, uint32 channel) noexcept {
        return static_cast<double>(
            volume[((static_cast<usize>(z) * size + y) * size + x) * render::SkyLutChannels +
                   channel]);
    };
    bool symmetric = true;
    for (uint32 z = 0; z < render::SkyAerialPerspectiveLutDepth; z += 5) {
        for (uint32 y = 1; y + 1 < size; y += 3) {
            for (uint32 x = 1; x < size; ++x) {
                for (uint32 channel = 0; channel < render::SkyLutChannels; ++channel) {
                    const double first = at(0, y, z, channel);
                    symmetric =
                        symmetric && Near(at(x, y, z, channel), first, 1.0e-5 * (1.0 + first));
                }
            }
        }
    }

    CHECK(symmetric);
    const uint32 farSlice = render::SkyAerialPerspectiveLutDepth - 1;
    CHECK(at(0, size / 2, farSlice, 0) != at(0, size - 2, farSlice, 0));

    const uint32 cellX = 5;
    const uint32 cellY = 20;
    const uint32 cellZ = 6;
    const Vec3d direction =
        render::SkyAerialPerspective360Direction((cellX + 0.5) / size, (cellY + 0.5) / size);
    const double depthResolution = render::SkyAerialPerspectiveLutDepth;
    const double w = (cellZ + 0.5) / depthResolution;
    const double tKm = w * w * render::SkyAerialPerspectiveDepthKm;
    const double startKm = view.aerialPerspectiveStartDepthKm;
    const Vec3d position = view.skyCameraTranslated + direction * ((startKm + tKm) * 1.0e5);
    const Vec4d sampled = render::SampleSkyAerialPerspective360(
        view, volume.View(), position, startKm, render::SkyAerialPerspectiveNearFadeInvKm);
    const Vec2d uv = render::SkyAerialPerspective360Uv(direction);
    const Vec4d direct = render::SampleSkyLut3D(
        volume.View(), size, size, render::SkyAerialPerspectiveLutDepth, uv.x, uv.y, w);
    CHECK(Near(sampled.x, direct.x, 1.0e-12) && Near(sampled.w, direct.w, 1.0e-12));
    const double texel = at(cellX, cellY, cellZ, 0);
    CHECK(texel > 0.0);
    CHECK(Near(sampled.x, texel, 0.02 * texel));
    CHECK(Near(sampled.w, at(cellX, cellY, cellZ, 3), 0.02));
}

// 행성 기준 위치의 대기 투과율(44.5f절 VC6f — UE GetAtmosphereTransmittance): 균일 대기에서 곧장
// 위는 exp(−σ × 경로)이고, 행성 구와 만나는 방향은 0이다. 투과율 LUT는 UE처럼 sub-UV가 없어 천정(u
// 0)이 첫 텍셀 중심(u 0.5 ÷ 폭)으로 잘린다 — 경로는 꼭대기까지 거리가 아니라 그 텍셀의 거리다.
TEST(SkyAtmosphere_AtmosphereTransmittanceAtPosition) {
    const render::RenderSkyAtmosphereDesc atmosphere = UniformAtmosphere();
    Array<float> lut(TestAllocator());
    REQUIRE(render::BuildSkyTransmittanceLut(atmosphere, lut).IsOk());
    const double height = atmosphere.bottomRadiusKm + 30.0;
    const Vec3d up = render::ComputeSkyAtmosphereTransmittance(
        atmosphere, lut.View(), Vec3d(0.0, 0.0, height), Vec3d(0.0, 0.0, 1.0));
    const double bottom = atmosphere.bottomRadiusKm;
    const double top = atmosphere.topRadiusKm;
    const double h = math::Sqrt(top * top - bottom * bottom);
    const double rho = math::Sqrt(height * height - bottom * bottom);
    const double nearest = top - height;
    const double firstTexel =
        nearest + 0.5 / render::SkyTransmittanceLutWidth * (rho + h - nearest);
    const double expected = platform::PlatformMath::Exp(-UniformScattering * firstTexel);
    CHECK(Near(up.x, expected, 0.01 * expected) && up.x == up.z);
    const Vec3d down = render::ComputeSkyAtmosphereTransmittance(
        atmosphere, lut.View(), Vec3d(0.0, 0.0, height), Vec3d(0.0, 0.0, -1.0));
    CHECK(down.x == 0.0 && down.y == 0.0 && down.z == 0.0);
    // 행성 반대편(위치 뒤에 행성이 있어도 앞으로 나가면 막히지 않는다).
    const Vec3d away = render::ComputeSkyAtmosphereTransmittance(
        atmosphere, lut.View(), Vec3d(0.0, 0.0, -height), Vec3d(0.0, 0.0, -1.0));
    CHECK(Near(away.x, up.x, 1.0e-12));
}

} // namespace sky_atmosphere_tests_file
