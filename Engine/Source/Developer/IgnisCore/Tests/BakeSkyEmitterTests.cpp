// 굽기 하늘 표본 시험(Docs/Design/Ignis 14.10.7·14.10.13절): 등면적 대응의 왕복, 균일하지 않은
// 하늘에서 두 추정을 MIS로 합친 조도 = 직접 적분(평균보다 어두운 쪽이 빠지지 않음), pdf 적분 1,
// portal 있음·없음·겹침의 기댓값, 균일 하늘, 환경색을 본다.
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <IgnisCore/Estimate/BakeSampling.h>
#include <IgnisCore/Estimate/BakeSequence.h>
#include <IgnisCore/Estimate/BakeSkyEmitter.h>
#include <IgnisCore/Estimate/BakeSkyMapping.h>
#include <IgnisCore/Texture/BakeCube.h>
#include <TestSupport/Test.h>

namespace rocks::ignis::test::bake_sky_emitter_tests_file {

namespace {

constexpr uint32 SampleCount = 16384;
constexpr uint32 DirectionGrid = 512;
constexpr uint32 SkyResolution = 8;
constexpr uint32 TestSeed = 0x5c1eu;

bool NearRelative(double actual, double expected, double tolerance) noexcept {
    return math::Abs(actual - expected) <= math::Abs(expected) * tolerance;
}

// 텍셀 방향마다 색을 정해 하늘을 만든다.
template <class Color>
bool FillSky(BakeSky& sky, Color&& colorOf) noexcept {
    sky.resolution = SkyResolution;
    for (uint32 face = 0; face < bake_texture::BakeCubeFaces; ++face) {
        for (uint32 y = 0; y < SkyResolution; ++y) {
            for (uint32 x = 0; x < SkyResolution; ++x) {
                const double u = (x + 0.5) * 2.0 / SkyResolution - 1.0;
                const double v = (y + 0.5) * 2.0 / SkyResolution - 1.0;
                const Vec3d direction =
                    bake_texture::BakeCubeDirection(face, u, v).NormalizedOr(Vec3d::UnitZ());
                if (!sky.faces.TryPushBack(colorOf(direction))) {
                    return false;
                }
            }
        }
    }

    return true;
}

// 위가 밝고 한쪽에 해가 있는 하늘이다. 아래와 반대쪽은 평균보다 어둡지만 검지 않다.
LinearColor SunnyColor(const Vec3d& direction) noexcept {
    const double sun = math::Max(Dot(direction, Vec3d(0.6, 0.0, 0.8)), 0.0);
    const float glow = static_cast<float>(sun * sun * sun * sun * 20.0);
    const float base = static_cast<float>(1.0 + 0.8 * direction.z);
    return LinearColor(base + glow, base + glow * 0.8f, base * 1.5f + glow * 0.5f, 1.0f);
}

BakePortal MakePortal(const Vec3& center, float halfWidth, float halfHeight) noexcept {
    BakePortal portal;
    portal.transform.axisX = Vec3(0.0f, 0.0f, 10.0f);
    portal.transform.axisY = Vec3(halfWidth, 0.0f, 0.0f);
    portal.transform.axisZ = Vec3(0.0f, halfHeight, 0.0f);
    portal.transform.translation = center;
    return portal;
}

double PowerWeight(double pdf, double other) noexcept {
    return pdf * pdf / (pdf * pdf + other * other);
}

// 광원 표본과 cosine 방향 표본을 MIS로 합친 +Z 면의 조도(R)다. 적분기(14.10.9절)와 같은 규칙이다.
double IrradianceByMis(const BakeSkyEmitter& sky, const Vec3& point) noexcept {
    double sum = 0.0;
    for (uint32 index = 0; index < SampleCount; ++index) {
        BakeSequence sequence(TestSeed, index);
        const BakeSample4 random = sequence.Next4D();
        const BakeLightSample sample = sky.Sample(point, random.y, random.z, BakeLightUse::Direct);
        if (sample.pdf > 0.0f && sample.direction.z > 0.0f) {
            const double cosinePdf = sample.direction.z / BakePi;
            sum += static_cast<double>(sample.radianceOverPdf.x) * sample.direction.z *
                   PowerWeight(sample.pdf, cosinePdf);
        }

        const BakeDirectionSample cosine =
            SampleBakeCosineHemisphere(random.x, random.y, Vec3::UnitZ());
        const BakeLightHit hit = sky.Evaluate(point, cosine.direction, BakeLightUse::Direct);
        const double weight = hit.pdf > 0.0f ? PowerWeight(cosine.pdf, hit.pdf) : 1.0;
        // 휘도 × cos / pdf = 휘도 × π다.
        sum += static_cast<double>(hit.radiance.x) * BakePi * weight;
    }

    return sum / SampleCount;
}

struct DirectionIntegral {
    double irradiance = 0.0;
    double pdf = 0.0;
};

DirectionIntegral IntegrateDirections(const BakeSkyEmitter& sky, const Vec3& point) noexcept {
    DirectionIntegral out;
    for (uint32 y = 0; y < DirectionGrid; ++y) {
        for (uint32 x = 0; x < DirectionGrid; ++x) {
            const Vec3 direction(
                BakeSkyDirection(Vec2d((x + 0.5) / DirectionGrid, (y + 0.5) / DirectionGrid)));
            const BakeLightHit hit = sky.Evaluate(point, direction, BakeLightUse::Direct);
            out.irradiance += static_cast<double>(hit.radiance.x) * math::Max(direction.z, 0.0f);
            out.pdf += hit.pdf;
        }
    }

    const double solidAngle = 4.0 * BakePi / (static_cast<double>(DirectionGrid) * DirectionGrid);
    out.irradiance *= solidAngle;
    out.pdf *= solidAngle;
    return out;
}

} // namespace

TEST(BakeSkyMapping_RoundTrips) {
    constexpr uint32 Grid = 33;
    for (uint32 y = 0; y < Grid; ++y) {
        for (uint32 x = 0; x < Grid; ++x) {
            const Vec2d uv((x + 0.37) / Grid, (y + 0.61) / Grid);
            const Vec3d direction = BakeSkyDirection(uv);
            const Vec2d back = BakeSkyUv(direction);
            CHECK(math::Abs(direction.Length() - 1.0) < 1.0e-12);
            CHECK(math::Abs(back.x - uv.x) < 1.0e-9);
            CHECK(math::Abs(back.y - uv.y) < 1.0e-9);
        }
    }

    CHECK((BakeSkyDirection(Vec2d(0.5, 0.5)) == Vec3d(1.0, 0.0, 0.0)));
}

TEST(BakeSkyEmitter_DarkSideIsNotLost) {
    SystemAllocator allocator;
    BakeSky sky(allocator);
    REQUIRE(FillSky(sky, SunnyColor));
    auto made = BakeSkyEmitter::TryMake(sky, Span<const BakePortal>(), allocator);
    REQUIRE(made);
    const BakeSkyEmitter& emitter = made.Value();
    const DirectionIntegral integral = IntegrateDirections(emitter, Vec3());
    CHECK(NearRelative(integral.pdf, 1.0, 1.0e-3));
    CHECK(NearRelative(IrradianceByMis(emitter, Vec3()), integral.irradiance, 5.0e-3));
    CHECK(emitter.Estimate(Vec3(), BakeLightUse::Direct) > 0.0f);

    // 평균보다 어두운 쪽은 pdf가 0이어도 휘도가 있다.
    const BakeLightHit dark =
        emitter.Evaluate(Vec3(), Vec3(0.0f, 0.0f, -1.0f), BakeLightUse::Direct);
    CHECK(dark.isHit && dark.pdf == 0.0f && dark.radiance.x > 0.0f);
}

TEST(BakeSkyEmitter_SamplesMatchEvaluation) {
    SystemAllocator allocator;
    BakeSky sky(allocator);
    REQUIRE(FillSky(sky, SunnyColor));
    sky.color = LinearColor(0.5f, 1.0f, 2.0f, 1.0f);
    sky.intensity = 3.0f;
    sky.indirectLightingIntensity = 2.0f;
    auto made = BakeSkyEmitter::TryMake(sky, Span<const BakePortal>(), allocator);
    REQUIRE(made);
    uint32 misses = 0;
    for (uint32 index = 0; index < SampleCount; ++index) {
        BakeSequence sequence(TestSeed, index);
        const BakeSample4 random = sequence.Next4D();
        const BakeLightSample sample =
            made.Value().Sample(Vec3(), random.y, random.z, BakeLightUse::Indirect);
        const BakeLightHit hit =
            made.Value().Evaluate(Vec3(), sample.direction, BakeLightUse::Indirect);
        // 텍셀 경계에서는 float 방향이 옆 텍셀로 넘어갈 수 있다.
        const bool matches = NearRelative(hit.pdf, sample.pdf, 1.0e-4) &&
                             NearRelative(static_cast<double>(hit.radiance.z) / hit.pdf,
                                          sample.radianceOverPdf.z, 1.0e-4);
        misses += matches ? 0 : 1;
    }

    CHECK(misses <= SampleCount / 1000);
    const BakeLightHit direct = made.Value().Evaluate(Vec3(), Vec3::UnitZ(), BakeLightUse::Direct);
    const BakeLightHit indirect =
        made.Value().Evaluate(Vec3(), Vec3::UnitZ(), BakeLightUse::Indirect);
    CHECK(NearRelative(indirect.radiance.y, direct.radiance.y * 2.0, 1.0e-6));
}

TEST(BakeSkyEmitter_SingleBrightTexel) {
    SystemAllocator allocator;
    BakeSky sky(allocator);
    uint32 count = 0;
    REQUIRE(FillSky(sky, [&](const Vec3d&) noexcept {
        constexpr uint32 BrightTexel = 300;
        ++count;
        return count == BrightTexel ? LinearColor(1000.0f, 1000.0f, 1000.0f, 1.0f)
                                    : LinearColor::Black();
    }));
    auto made = BakeSkyEmitter::TryMake(sky, Span<const BakePortal>(), allocator);
    REQUIRE(made);
    CHECK(NearRelative(IntegrateDirections(made.Value(), Vec3()).pdf, 1.0, 1.0e-3));
}

TEST(BakeSkyEmitter_UniformSky) {
    SystemAllocator allocator;
    BakeSky sky(allocator);
    REQUIRE(
        FillSky(sky, [](const Vec3d&) noexcept { return LinearColor(2.0f, 2.0f, 2.0f, 1.0f); }));
    auto made = BakeSkyEmitter::TryMake(sky, Span<const BakePortal>(), allocator);
    REQUIRE(made);
    CHECK(made.Value().Estimate(Vec3(), BakeLightUse::Direct) == 0.0f);
    CHECK(made.Value().Sample(Vec3(), 0.5f, 0.5f, BakeLightUse::Direct).pdf == 0.0f);
    // 조도 = πL이다. 방향 표본만으로도 정확하다.
    CHECK(NearRelative(IrradianceByMis(made.Value(), Vec3()), 2.0 * BakePi, 1.0e-6));
}

TEST(BakeSkyEmitter_PortalsKeepExpectedValue) {
    SystemAllocator allocator;
    BakeSky sunny(allocator);
    BakeSky uniform(allocator);
    REQUIRE(FillSky(sunny, SunnyColor));
    REQUIRE(FillSky(uniform,
                    [](const Vec3d&) noexcept { return LinearColor(2.0f, 2.0f, 2.0f, 1.0f); }));
    // 겹친 둘과 떨어진 하나다. 넓이 0인 portal은 무시한다.
    const BakePortal portals[] = {MakePortal(Vec3(0.0f, 0.0f, 100.0f), 50.0f, 40.0f),
                                  MakePortal(Vec3(20.0f, 0.0f, 100.0f), 50.0f, 40.0f),
                                  MakePortal(Vec3(200.0f, 50.0f, 80.0f), 30.0f, 90.0f),
                                  MakePortal(Vec3(0.0f, 0.0f, 50.0f), 0.0f, 10.0f)};
    const Span<const BakePortal> portalView(portals, 4);
    for (const BakeSky* sky : {&sunny, &uniform}) {
        auto open = BakeSkyEmitter::TryMake(*sky, Span<const BakePortal>(), allocator);
        auto guided = BakeSkyEmitter::TryMake(*sky, portalView, allocator);
        REQUIRE(open);
        REQUIRE(guided);
        const double expected = IntegrateDirections(open.Value(), Vec3()).irradiance;
        const DirectionIntegral integral = IntegrateDirections(guided.Value(), Vec3());
        CHECK(NearRelative(integral.pdf, 1.0, 5.0e-3));
        CHECK(NearRelative(IrradianceByMis(guided.Value(), Vec3()), expected, 1.0e-2));
        CHECK(guided.Value().Estimate(Vec3(), BakeLightUse::Direct) > 0.0f);
    }
}

TEST(BakeSkyEmitter_PortalPlaneYieldsNoSample) {
    // 점이 문의 평면 위(문 안쪽)에 있다. 문이 고르는 방향은 평면 안이라 pdf가 없다.
    SystemAllocator allocator;
    BakeSky uniform(allocator);
    REQUIRE(FillSky(uniform,
                    [](const Vec3d&) noexcept { return LinearColor(2.0f, 2.0f, 2.0f, 1.0f); }));
    const BakePortal portal = MakePortal(Vec3(), 50.0f, 40.0f);
    auto made = BakeSkyEmitter::TryMake(uniform, Span<const BakePortal>(&portal, 1), allocator);
    REQUIRE(made);
    constexpr uint32 Steps = 16;
    for (uint32 step = 0; step < Steps; ++step) {
        const float u = (static_cast<float>(step) + 0.5f) / static_cast<float>(Steps);
        const BakeLightSample sample = made.Value().Sample(Vec3(), u, 0.5f, BakeLightUse::Direct);
        CHECK(math::IsFinite(sample.pdf));
        CHECK((sample.pdf == 0.0f || math::Abs(sample.direction.z) > 0.0f));
    }

    CHECK(NearRelative(IrradianceByMis(made.Value(), Vec3()), 2.0 * BakePi, 1.0e-2));
}

TEST(BakeSkyEmitter_RejectsBadFaces) {
    SystemAllocator allocator;
    BakeSky sky(allocator);
    CHECK(BakeSkyEmitter::TryMake(sky, Span<const BakePortal>(), allocator).Error() ==
          ErrorCode::InvalidArgument);
    REQUIRE(FillSky(sky, SunnyColor));
    sky.resolution = SkyResolution + 1;
    CHECK(BakeSkyEmitter::TryMake(sky, Span<const BakePortal>(), allocator).Error() ==
          ErrorCode::InvalidArgument);
}

TEST(BakeEnvironmentRadiance_OnlyFromAbove) {
    BakeSceneSettings settings;
    settings.environmentColor = LinearColor(1.0f, 2.0f, 3.0f, 1.0f);
    settings.environmentIntensity = 2.0f;
    const Vec3 up = BakeEnvironmentRadiance(settings, Vec3(0.6f, 0.0f, 0.8f));
    CHECK(NearRelative(up.y, 4.0 / BakePi, 1.0e-6));
    CHECK((BakeEnvironmentRadiance(settings, Vec3(0.6f, 0.0f, -0.8f)) == Vec3()));
}

} // namespace rocks::ignis::test::bake_sky_emitter_tests_file
