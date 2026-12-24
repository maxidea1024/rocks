#include <Renderer/AtmosphereTransmittance.h>

#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <Renderer/SkyAtmosphere.h>
#include <TestSupport/Test.h>

// 화소별 대기 투과율 기록과 CPU 참조 시험이다(Docs/Design/Renderer 53.6절). 기록 적분은 투과율
// LUT와 같은 표본이라, LUT 표본 값과 맞아야 한다.
using namespace rocks;

namespace atmosphere_transmittance_tests_file {

namespace {

constexpr double CentimetersPerKilometer = 100000.0;

Allocator& TestAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

bool Near(double actual, double expected, double tolerance) noexcept {
    return math::Abs(actual - expected) <= tolerance;
}

// UE 기본 대기다(행성 꼭대기가 world 원점).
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
    atmosphere.planetCenterKm = Vec3d(0.0, 0.0, -6360.0);
    return atmosphere;
}

// world 위치(km — 행성 꼭대기 기준)의 기록 색이다. 카메라는 일부러 원점이 아니다.
Vec3d RecordColor(const render::RenderSkyAtmosphereDesc& atmosphere, const Vec3d& color,
                  const Vec3d& worldKm, const Vec3d& toLight) noexcept {
    const Vec3d camera(120000.0, -30000.0, 45000.0);
    shader::ShaderFloat4 record[render::AtmosphereTransmittanceRecordFloat4Count];
    render::PackAtmosphereTransmittanceRecord(atmosphere, color, camera, record);
    return render::EvaluateAtmosphereTransmittanceRecord(
        record, worldKm * CentimetersPerKilometer - camera, toLight);
}

} // namespace

// 기록 적분은 같은 위치·방향의 투과율 LUT 값과 맞고(LUT는 bilinear라 1% 안), 높은 표면이 지면보다
// 밝고 덜 붉다.
TEST(AtmosphereTransmittance_RecordMatchesLut) {
    const render::RenderSkyAtmosphereDesc atmosphere = EarthAtmosphere();
    Array<float> lut(TestAllocator());
    REQUIRE(render::BuildSkyTransmittanceLut(atmosphere, lut).IsOk());
    const double elevations[] = {90.0, 45.0, 20.0, 8.0};
    const double heights[] = {0.05, 2.0, 12.0};
    for (const double elevation : elevations) {
        const double angle = math::DegreesToRadians(elevation);
        const Vec3d toLight(math::Cos(angle), 0.0, math::Sin(angle));
        for (const double height : heights) {
            const Vec3d planet(0.0, 0.0, 6360.0 + height);
            const Vec3d expected =
                render::ComputeSkyAtmosphereTransmittance(atmosphere, lut.View(), planet, toLight);
            const Vec3d color =
                RecordColor(atmosphere, Vec3d(2.0, 1.0, 0.5), Vec3d(0.0, 0.0, height), toLight);
            CHECK(Near(color.x, 2.0 * expected.x, 0.02 * expected.x + 1.0e-4));
            CHECK(Near(color.y, expected.y, 0.01 * expected.y + 1.0e-4));
            CHECK(Near(color.z, 0.5 * expected.z, 0.005 * expected.z + 1.0e-4));
        }
    }

    const double low = math::DegreesToRadians(3.0);
    const Vec3d sunset(math::Cos(low), 0.0, math::Sin(low));
    const Vec3d white(1.0, 1.0, 1.0);
    const Vec3d ground = RecordColor(atmosphere, white, Vec3d(0.0, 0.0, 0.0), sunset);
    const Vec3d summit = RecordColor(atmosphere, white, Vec3d(0.0, 0.0, 8.0), sunset);
    CHECK(summit.x > ground.x && summit.z > ground.z);
    CHECK(summit.z / summit.x > 2.0 * ground.z / ground.x);
}

// 광원 쪽이 행성에 가리면 0, 지면 아래 표면은 지면 바로 위 값, 대기 밖에서 대기를 지나지 않으면
// 우주 색 그대로다.
TEST(AtmosphereTransmittance_RecordEdges) {
    const render::RenderSkyAtmosphereDesc atmosphere = EarthAtmosphere();
    const Vec3d color(3.0, 2.0, 1.0);
    const Vec3d up(0.0, 0.0, 1.0);
    const Vec3d blocked =
        RecordColor(atmosphere, color, Vec3d(0.0, 0.0, 1.0), Vec3d(0.0, 0.0, -1.0));
    CHECK(blocked == Vec3d());
    const Vec3d below = RecordColor(atmosphere, color, Vec3d(0.0, 0.0, -2.0), up);
    const Vec3d ground = RecordColor(atmosphere, color, Vec3d(0.0, 0.0, 0.001), up);
    CHECK(below.x > 0.0 && Near(below.x, ground.x, 1.0e-4) && Near(below.z, ground.z, 1.0e-4));
    const double top = atmosphere.topRadiusKm;
    const Vec3d space = RecordColor(atmosphere, color, Vec3d(0.0, 0.0, top - 6360.0 + 50.0), up);
    CHECK(Near(space.x, 3.0, 1.0e-6) && Near(space.y, 2.0, 1.0e-6) && Near(space.z, 1.0, 1.0e-6));
    // 대기 밖에서 대기를 비껴 지나면 어둡다(들어가는 점부터 적분).
    const Vec3d grazing =
        RecordColor(atmosphere, color, Vec3d(-2000.0, 0.0, 20.0), Vec3d(1.0, 0.0, 0.0));
    CHECK(grazing.x < 3.0);
}

} // namespace atmosphere_transmittance_tests_file
