// 굽기 광원 표본 시험(Docs/Design/Ignis 14.10.7·14.10.13절): 광원마다 고른 점의 휘도 / pdf가 같은
// 방향의 평가 값과 같고, 두 추정의 조도가 같으며, 점·directional·rect의 조도가 해석 값과 같다. 크기
// 없는 광원, 각이 같은 spot, IES, source texture, barn door, 간접 색을 함께 본다.
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <IgnisCore/Estimate/BakeLightEmitter.h>
#include <IgnisCore/Estimate/BakeSampling.h>
#include <IgnisCore/Estimate/BakeSequence.h>
#include <IgnisCore/Estimate/BakeSkyMapping.h>
#include <TestSupport/Test.h>

namespace rocks::ignis::test::bake_light_emitter_tests_file {

namespace {

constexpr uint32 SampleCount = 4096;
// 전체 구를 넓이가 같은 칸으로 나눈 한 변이다.
constexpr uint32 DirectionGrid = 384;
constexpr float RelativeSlack = 2.0e-3f;
constexpr uint32 TestSeed = 0x51a7u;

bool NearRelative(double actual, double expected, double tolerance) noexcept {
    return math::Abs(actual - expected) <= math::Abs(expected) * tolerance;
}

BakeLight MakeLight(BakeLightType type) noexcept {
    BakeLight light;
    light.type = type;
    light.position = Vec3(0.0f, 0.0f, 100.0f);
    light.direction = Vec3(0.0f, 0.0f, -1.0f);
    light.tangent = Vec3(1.0f, 0.0f, 0.0f);
    light.brightness = 1000.0f;
    light.attenuationRadius = 100000.0f;
    return light;
}

// 광원 표본으로 얻은 +Z 면의 조도(R)다.
double IrradianceBySamples(const BakeLightEmitter& emitter, const Vec3& point) noexcept {
    double sum = 0.0;
    for (uint32 index = 0; index < SampleCount; ++index) {
        BakeSequence sequence(TestSeed, index);
        const BakeSample4 random = sequence.Next4D();
        const BakeLightSample sample =
            SampleBakeLight(emitter, point, random.y, random.z, BakeLightUse::Direct);
        sum += static_cast<double>(sample.radianceOverPdf.x) * math::Max(sample.direction.z, 0.0f);
    }

    return sum / SampleCount;
}

struct DirectionIntegral {
    double irradiance = 0.0;
    double pdf = 0.0;
};

// 모든 방향의 평가 값을 더한 조도와 pdf 적분이다.
DirectionIntegral IntegrateDirections(const BakeLightEmitter& emitter, const Vec3& point) noexcept {
    DirectionIntegral out;
    for (uint32 y = 0; y < DirectionGrid; ++y) {
        for (uint32 x = 0; x < DirectionGrid; ++x) {
            const Vec3 direction(
                BakeSkyDirection(Vec2d((x + 0.5) / DirectionGrid, (y + 0.5) / DirectionGrid)));
            const BakeLightHit hit =
                EvaluateBakeLight(emitter, point, direction, BakeLightUse::Direct);
            if (hit.isHit) {
                out.irradiance +=
                    static_cast<double>(hit.radiance.x) * math::Max(direction.z, 0.0f);
                out.pdf += hit.pdf;
            }
        }
    }

    const double solidAngle = 4.0 * BakePi / (static_cast<double>(DirectionGrid) * DirectionGrid);
    out.irradiance *= solidAngle;
    out.pdf *= solidAngle;
    return out;
}

// 고른 방향마다 평가 값이 같은지 본다. 모양의 가장자리에서는 float 방향의 반올림으로 빗나갈 수 있어
// 드문 어긋남만 허용한다.
bool SamplesMatchEvaluation(const BakeLightEmitter& emitter, const Vec3& point) noexcept {
    constexpr uint32 AllowedMisses = SampleCount / 100;
    uint32 misses = 0;
    for (uint32 index = 0; index < SampleCount; ++index) {
        BakeSequence sequence(TestSeed, index);
        const BakeSample4 random = sequence.Next4D();
        const BakeLightSample sample =
            SampleBakeLight(emitter, point, random.y, random.z, BakeLightUse::Direct);
        if (sample.radianceOverPdf.x == 0.0f) {
            continue;
        }

        const BakeLightHit hit =
            EvaluateBakeLight(emitter, point, sample.direction, BakeLightUse::Direct);
        const bool matches = hit.isHit && NearRelative(hit.pdf, sample.pdf, RelativeSlack) &&
                             NearRelative(static_cast<double>(hit.radiance.x) / hit.pdf,
                                          sample.radianceOverPdf.x, RelativeSlack) &&
                             (sample.distance == BakeInfiniteDistance ||
                              NearRelative(hit.distance, sample.distance, 1.0e-2));
        misses += matches ? 0 : 1;
    }

    return misses <= AllowedMisses;
}

// 두 추정의 조도가 같은지다.
bool EstimatesAgree(const BakeLight& light, const Vec3& point, double tolerance) noexcept {
    const BakeLightEmitter emitter = MakeBakeLightEmitter(light);
    const double samples = IrradianceBySamples(emitter, point);
    const DirectionIntegral directions = IntegrateDirections(emitter, point);
    return samples > 0.0 && NearRelative(directions.irradiance, samples, tolerance) &&
           SamplesMatchEvaluation(emitter, point) &&
           EstimateBakeLight(emitter, point, BakeLightUse::Direct) > 0.0f;
}

// 중심이 바로 위에 있는 나란한 사각형(반 크기 a·b, 높이 h)의 모양 계수다.
double RectFormFactor(double a, double b, double h) noexcept {
    const double x = a / h;
    const double y = b / h;
    const double rx = math::Sqrt(1.0 + x * x);
    const double ry = math::Sqrt(1.0 + y * y);
    const double quarter =
        (x / rx * math::Atan(y / rx) + y / ry * math::Atan(x / ry)) / (2.0 * BakePi);
    return 4.0 * quarter;
}

} // namespace

TEST(BakeLightEmitter_DeltaLightsMatchAnalyticValue) {
    const Vec3 origin;
    const BakeLight pointLight = MakeLight(BakeLightType::Point);
    const BakeLightEmitter emitter = MakeBakeLightEmitter(pointLight);
    const BakeLightSample sample =
        SampleBakeLight(emitter, origin, 0.3f, 0.7f, BakeLightUse::Direct);
    CHECK(sample.isDelta);
    CHECK(NearRelative(sample.radianceOverPdf.x, 1000.0 / (100.0 * 100.0), 1.0e-5));
    CHECK(NearRelative(sample.distance, 100.0, 1.0e-6));
    CHECK(!EvaluateBakeLight(emitter, origin, Vec3::UnitZ(), BakeLightUse::Direct).isHit);

    const BakeLight sun = MakeLight(BakeLightType::Directional);
    const BakeLightEmitter sunEmitter = MakeBakeLightEmitter(sun);
    const BakeLightSample sunSample =
        SampleBakeLight(sunEmitter, origin, 0.3f, 0.7f, BakeLightUse::Direct);
    CHECK(sunSample.isDelta);
    CHECK(sunSample.radianceOverPdf.x == 1000.0f);
    CHECK((sunSample.direction == Vec3(0.0f, 0.0f, 1.0f)));
    CHECK(sunSample.distance == BakeInfiniteDistance);
}

TEST(BakeLightEmitter_DirectionalConeKeepsIrradiance) {
    BakeLight light = MakeLight(BakeLightType::Directional);
    light.lightSourceAngle = 40.0f;
    const BakeLightEmitter emitter = MakeBakeLightEmitter(light);
    CHECK(EstimatesAgree(light, Vec3(), 0.01));
    CHECK(NearRelative(IntegrateDirections(emitter, Vec3()).pdf, 1.0, 0.01));
    // 태양 크기에서는 방향 반올림이 원뿔 판정을 흔들지 않아야 한다.
    light.lightSourceAngle = 0.5357f;
    CHECK(SamplesMatchEvaluation(MakeBakeLightEmitter(light), Vec3()));
}

TEST(BakeLightEmitter_SphereEstimatesAgree) {
    BakeLight light = MakeLight(BakeLightType::Point);
    light.sourceRadius = 50.0f;
    CHECK(EstimatesAgree(light, Vec3(), 0.01));
    CHECK(NearRelative(IntegrateDirections(MakeBakeLightEmitter(light), Vec3()).pdf, 1.0, 0.01));
    // 구 안의 점은 반지름을 잘라 늘 밖에서 본다.
    CHECK(EstimatesAgree(light, Vec3(0.0f, 0.0f, 70.0f), 0.02));
    // 구의 휘도 1/(πr²)에서 바로 아래 면의 조도는 색 / d²이다.
    CHECK(NearRelative(IrradianceBySamples(MakeBakeLightEmitter(light), Vec3()),
                       1000.0 / (100.0 * 100.0), 5.0e-3));
}

TEST(BakeLightEmitter_CapsuleEstimatesAgree) {
    BakeLight light = MakeLight(BakeLightType::Point);
    light.sourceRadius = 20.0f;
    light.sourceLength = 120.0f;
    const Vec3 points[] = {Vec3(), Vec3(30.0f, 10.0f, 60.0f), Vec3(0.0f, 0.0f, 85.0f),
                           Vec3(150.0f, 5.0f, 80.0f)};
    for (const Vec3& point : points) {
        CHECK(EstimatesAgree(light, point, 0.03));
    }

    // 축과 나란한 곳에서는 한쪽 끝의 구만 보인다.
    light.tangent = Vec3(0.0f, 0.0f, 1.0f);
    light.direction = Vec3(1.0f, 0.0f, 0.0f);
    CHECK(EstimatesAgree(light, Vec3(1.0f, 2.0f, 0.0f), 0.03));
}

TEST(BakeLightEmitter_RectMatchesFormFactor) {
    BakeLight light = MakeLight(BakeLightType::Rect);
    light.sourceWidth = 120.0f;
    light.sourceHeight = 60.0f;
    const double radiance = 1000.0 / (0.5 * 120.0 * 60.0);
    const double expected = BakePi * radiance * RectFormFactor(60.0, 30.0, 100.0);
    const BakeLightEmitter emitter = MakeBakeLightEmitter(light);
    CHECK(NearRelative(IrradianceBySamples(emitter, Vec3()), expected, 5.0e-3));
    CHECK(NearRelative(IntegrateDirections(emitter, Vec3()).pdf, 1.0, 0.01));
    CHECK(EstimatesAgree(light, Vec3(40.0f, 90.0f, 20.0f), 0.02));
    // 뒤쪽은 어둡고 고르기 가중도 0이다.
    const Vec3 behind(0.0f, 0.0f, 150.0f);
    CHECK(EstimateBakeLight(emitter, behind, BakeLightUse::Direct) == 0.0f);
    CHECK(SampleBakeLight(emitter, behind, 0.5f, 0.5f, BakeLightUse::Direct).radianceOverPdf.x ==
          0.0f);
    CHECK(!EvaluateBakeLight(emitter, behind, Vec3(0.0f, 0.0f, -1.0f), BakeLightUse::Direct).isHit);

    // 입체각이 작으면 면을 균일하게 고른다.
    light.sourceWidth = 1.0f;
    light.sourceHeight = 1.0f;
    const BakeLightEmitter small = MakeBakeLightEmitter(light);
    CHECK(SamplesMatchEvaluation(small, Vec3(10.0f, 5.0f, 0.0f)));
    CHECK(NearRelative(IrradianceBySamples(small, Vec3()), 1000.0 / 0.5 / (100.0 * 100.0), 1e-3));
}

TEST(BakeLightEmitter_RectBarnDoorHidesFarSide) {
    BakeLight light = MakeLight(BakeLightType::Rect);
    light.sourceWidth = 100.0f;
    light.sourceHeight = 100.0f;
    const Vec3 side(150.0f, 0.0f, 0.0f);
    light.barnDoorAngle = 90.0f;
    light.barnDoorLength = 50.0f;
    const double open = IrradianceBySamples(MakeBakeLightEmitter(light), side);
    light.barnDoorAngle = 10.0f;
    const double closed = IrradianceBySamples(MakeBakeLightEmitter(light), side);
    CHECK(closed > 0.0);
    CHECK(closed < open * 0.9);
    CHECK(EstimatesAgree(light, side, 0.03));
    // 바로 아래에서는 문이 가리지 않는다.
    const double below = IrradianceBySamples(MakeBakeLightEmitter(light), Vec3());
    light.barnDoorAngle = 90.0f;
    CHECK(below == IrradianceBySamples(MakeBakeLightEmitter(light), Vec3()));
}

TEST(BakeLightEmitter_RectSourceTextureOrientation) {
    SystemAllocator allocator;
    BakeLight light = MakeLight(BakeLightType::Rect);
    light.sourceWidth = 100.0f;
    light.sourceHeight = 100.0f;
    BakeLightImage& image = light.sourceTexture.Emplace(allocator);
    image.width = 1;
    image.height = 2;
    // 첫 행은 검고 둘째 행은 희다. 세로를 뒤집으므로 광원 +Z 쪽 끝이 첫 행이다.
    REQUIRE(image.texels.TryPushBack(Vec3()));
    REQUIRE(image.texels.TryPushBack(Vec3::One()));
    const BakeLightEmitter emitter = MakeBakeLightEmitter(light);
    const Vec3 origin;
    const Vec3 towardTangent = Vec3(45.0f, 0.0f, 100.0f) / Vec3(45.0f, 0.0f, 100.0f).Length();
    const Vec3 awayTangent = Vec3(-45.0f, 0.0f, 100.0f) / Vec3(45.0f, 0.0f, 100.0f).Length();
    const BakeLightHit dark =
        EvaluateBakeLight(emitter, origin, towardTangent, BakeLightUse::Direct);
    const BakeLightHit bright =
        EvaluateBakeLight(emitter, origin, awayTangent, BakeLightUse::Direct);
    CHECK(dark.isHit && dark.radiance.x == 0.0f);
    CHECK(bright.isHit && bright.radiance.x > 0.0f);
    CHECK(EstimatesAgree(light, origin, 0.02));
}

TEST(BakeLightEmitter_SpotCone) {
    BakeLight light = MakeLight(BakeLightType::Spot);
    light.innerConeAngle = 0.0f;
    light.outerConeAngle = 45.0f;
    const BakeLightEmitter soft = MakeBakeLightEmitter(light);
    const float center =
        SampleBakeLight(soft, Vec3(), 0.5f, 0.5f, BakeLightUse::Direct).radianceOverPdf.x;
    CHECK(NearRelative(center, 0.1, 1.0e-5));
    CHECK(EstimateBakeLight(soft, Vec3(101.0f, 0.0f, 0.0f), BakeLightUse::Direct) == 0.0f);
    CHECK(EstimateBakeLight(soft, Vec3(99.0f, 0.0f, 0.0f), BakeLightUse::Direct) > 0.0f);

    // 두 각이 같으면 안쪽 1, 바깥쪽 0이다.
    light.innerConeAngle = 45.0f;
    const BakeLightEmitter hard = MakeBakeLightEmitter(light);
    const Vec3 inside(90.0f, 0.0f, 0.0f);
    const double distanceSquared = 90.0 * 90.0 + 100.0 * 100.0;
    CHECK(NearRelative(
        SampleBakeLight(hard, inside, 0.5f, 0.5f, BakeLightUse::Direct).radianceOverPdf.x,
        1000.0 / distanceSquared, 1.0e-5));
    CHECK(EstimateBakeLight(hard, Vec3(110.0f, 0.0f, 0.0f), BakeLightUse::Direct) == 0.0f);
}

TEST(BakeLightEmitter_FalloffWindowAndExponent) {
    BakeLight light = MakeLight(BakeLightType::Point);
    light.attenuationRadius = 200.0f;
    const float windowed =
        SampleBakeLight(MakeBakeLightEmitter(light), Vec3(), 0.5f, 0.5f, BakeLightUse::Direct)
            .radianceOverPdf.x;
    // (1 − (100 / 200)⁴)² = 0.87890625
    CHECK(NearRelative(windowed, 0.1 * 0.87890625, 1.0e-5));

    light.useInverseSquaredFalloff = false;
    light.lightFalloffExponent = 2.0f;
    const float exponent =
        SampleBakeLight(MakeBakeLightEmitter(light), Vec3(), 0.5f, 0.5f, BakeLightUse::Direct)
            .radianceOverPdf.x;
    // 거리 제곱 감쇠 없이 (1 − (100 / 200)²)²이다.
    CHECK(NearRelative(exponent, 1000.0 * 0.5625, 1.0e-5));

    const Vec3 outside(0.0f, 0.0f, -101.0f);
    CHECK(EstimateBakeLight(MakeBakeLightEmitter(light), outside, BakeLightUse::Direct) == 0.0f);
    // 광원과 겹친 점은 빛을 받지 않는다.
    CHECK(EstimateBakeLight(MakeBakeLightEmitter(light), light.position, BakeLightUse::Direct) ==
          0.0f);
}

TEST(BakeLightEmitter_IesProfileFollowsVerticalAngle) {
    SystemAllocator allocator;
    BakeLight light = MakeLight(BakeLightType::Point);
    BakeIesProfile& profile = light.iesProfile.Emplace(allocator);
    profile.width = 3;
    profile.height = 1;
    const float values[] = {2.0f, 5.0f, 9.0f};
    for (const float value : values) {
        REQUIRE(profile.values.TryPushBack(value));
    }

    const BakeLightEmitter emitter = MakeBakeLightEmitter(light);
    const auto scaleAt = [&](const Vec3& point) noexcept {
        const float distanceSquared = (light.position - point).LengthSquared();
        return SampleBakeLight(emitter, point, 0.5f, 0.5f, BakeLightUse::Direct).radianceOverPdf.x *
               distanceSquared / 1000.0f;
    };
    // 빛이 나가는 쪽이 첫 칸, 옆이 가운데, 뒤쪽이 마지막 칸이다.
    CHECK(NearRelative(scaleAt(Vec3(0.0f, 0.0f, 0.0f)), 2.0, 1.0e-4));
    CHECK(NearRelative(scaleAt(Vec3(100.0f, 0.0f, 100.0f)), 5.0, 1.0e-4));
    CHECK(NearRelative(scaleAt(Vec3(0.0f, 0.0f, 200.0f)), 9.0, 1.0e-4));
}

TEST(BakeLightEmitter_IndirectColorUsesSaturationAndScale) {
    BakeLight light = MakeLight(BakeLightType::Point);
    light.color = LinearColor(1.0f, 0.5f, 0.25f, 1.0f);
    light.brightness = 1.0f;
    light.indirectLightingIntensity = 2.0f;
    light.indirectLightingSaturation = 0.0f;
    const Vec3 gray = MakeBakeLightEmitter(light).colors[1];
    CHECK((gray == Vec3(2.0f, 2.0f, 2.0f)));

    light.indirectLightingSaturation = 1.0f;
    const Vec3 same = MakeBakeLightEmitter(light).colors[1];
    CHECK((same == Vec3(2.0f, 1.0f, 0.5f)));

    // 채도 2는 가장 작은 성분이 0이고 색상은 그대로다(1, 1/3, 0).
    light.indirectLightingSaturation = 2.0f;
    const Vec3 full = MakeBakeLightEmitter(light).colors[1];
    CHECK(NearRelative(full.x, 2.0, 1.0e-6));
    CHECK(NearRelative(full.y, 2.0 / 3.0, 1.0e-5));
    CHECK(math::Abs(full.z) < 1.0e-6f);
    // 직접광에는 두 값을 쓰지 않는다.
    CHECK((MakeBakeLightEmitter(light).colors[0] == Vec3(1.0f, 0.5f, 0.25f)));

    // 반올림이 가장 작은 성분을 음수로 만들던 색이다. 음수 빛은 표본을 통째로 버리게 한다.
    light.color = LinearColor(0.94864947f, 0.31183144f, 0.42332646f, 1.0f);
    const Vec3 rounded = MakeBakeLightEmitter(light).colors[1];
    CHECK((rounded.x >= 0.0f && rounded.y >= 0.0f && rounded.z >= 0.0f));
}

} // namespace rocks::ignis::test::bake_light_emitter_tests_file
