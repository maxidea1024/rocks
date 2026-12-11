#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <Renderer/SkyAtmosphere.h>
#include <TestSupport/Test.h>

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

// 대기 광원 둘의 sky view LUT를 out에 만든다.
bool SkyViewOf(const render::RenderSkyAtmosphereDesc& atmosphere,
               const render::SkyAtmosphereViewData& view, const render::SkyAtmosphereLight& light0,
               const render::SkyAtmosphereLight& light1, const render::SkyAtmosphereLuts& luts,
               Array<float>& out) noexcept {
    const render::SkyAtmosphereLight lights[render::RenderAtmosphereLightCount] = {light0, light1};
    return render::BuildSkyViewLut(atmosphere, view, lights, luts, out).IsOk();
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
}

} // namespace sky_atmosphere_tests_file
