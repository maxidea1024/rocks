// 경로 추정식 시험(Docs/Design/Ignis 7.4–7.6·14.10.9·14.10.10·14.10.13절): 닫힌 방의 잘린 급수,
// 해석 조도, Stationary 광원과 하늘의 자리, 가림과 투과, 묻힌 texel, 양면 texel, 기운 법선, 반사율
// 상한, 쓸 수 없는 표본을 본다. 확률 값은 표준 오차의 네 배 안인지로 판정한다.
#include "BakeBruteForceQuery.h"
#include "BakeTraceTestScene.h"

#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <IgnisCore/Estimate/BakePathEstimator.h>
#include <IgnisCore/Estimate/BakeSampling.h>
#include <IgnisCore/Estimate/BakeTexelAccumulator.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

namespace rocks::ignis::test::bake_path_estimator_tests_file {

namespace {

constexpr uint32 SampleCount = 4096;
constexpr uint32 TestSeed = 0x7a31u;
constexpr double ErrorsAllowed = 4.0;
constexpr double RelativeSlack = 1.0e-3;
constexpr float RoomHalfSize = 100.0f;

// 표본 평균과 그 표준 오차다.
struct Mean {
    void Add(double value) noexcept {
        sum += value;
        squares += value * value;
        ++count;
    }

    double Value() const noexcept {
        return sum / count;
    }

    bool IsNear(double expected) const noexcept {
        const double variance = math::Max(squares / count - Value() * Value(), 0.0);
        const double error = math::Sqrt(variance / count);
        return math::Abs(Value() - expected) <=
               ErrorsAllowed * error + RelativeSlack * (math::Abs(expected) + 1.0e-3);
    }

    double sum = 0.0;
    double squares = 0.0;
    uint32 count = 0;
};

// 한 점의 결과다. 조도는 R 성분이다.
struct Estimate {
    BakeTexelAccumulator texel;
    Mean direct;
    Mean gathered;
    Mean stationarySky;
    Mean skyUp;
    uint32 overflowRays = 0;
    bool isReady = false;
};

Estimate Run(BakeTraceTestScene& scene, const BakePathStart& start,
             bool isReversed = false) noexcept {
    SystemAllocator allocator;
    Estimate out;
    auto trace = BakeTraceScene::TryMake(scene.Scene(), allocator);
    auto lighting = BakeLighting::TryMake(scene.Scene(), allocator);
    if (!scene.IsReady() || !trace || !lighting) {
        return out;
    }

    const BakeBruteForceQuery query(trace.Value(), isReversed);
    const BakePathEstimator estimator(trace.Value(), lighting.Value(), query);
    for (uint32 index = 0; index < SampleCount; ++index) {
        const BakePathSample sample = estimator.Estimate(start, BakeSequence(TestSeed, index));
        out.texel.Add(sample);
        out.direct.Add(sample.direct.incidentLighting.x);
        out.gathered.Add(sample.gathered.incidentLighting.x);
        out.stationarySky.Add(sample.stationarySky.incidentLighting.x);
        out.skyUp.Add(sample.skyVisibility.z);
        out.overflowRays += sample.overflowRays;
    }

    out.isReady = true;
    return out;
}

BakePathStart UpStart(const Vec3& position) noexcept {
    return BakePathStart{.position = position,
                         .geometricNormal = Vec3::UnitZ(),
                         .shadingNormal = Vec3::UnitZ(),
                         .component = BakeNoComponent};
}

// 방 바닥 위의 점이다.
BakePathStart RoomStart() noexcept {
    return UpStart(Vec3(10.0f, -20.0f, -RoomHalfSize));
}

BakeTestMaterial Gray(float albedo, float emissive = 0.0f) noexcept {
    BakeTestMaterial material;
    material.albedo = Vec3(albedo, albedo, albedo);
    material.emissive = Vec3(emissive, emissive, emissive);
    return material;
}

BakeLight& AddDownLight(BakeTraceTestScene& scene) noexcept {
    BakeLight& light = scene.AddLight(BakeLightType::Directional);
    light.direction = -Vec3::UnitZ();
    return light;
}

// 높이 z의 넓은 사각형이다. isUp이면 앞면이 위다.
uint32 AddPlane(BakeTraceTestScene& scene, float z, uint32 material, bool isUp) noexcept {
    const Vec3 u = Vec3::UnitX() * 1000.0f;
    const Vec3 v = Vec3::UnitY() * 1000.0f;
    return scene.AddQuad(Vec3(0.0f, 0.0f, z), isUp ? u : v, isUp ? v : u, material);
}

bool SameSample(const GatheredLightmapSample& a, const GatheredLightmapSample& b) noexcept {
    bool isSame = a.shCorrection == b.shCorrection && a.incidentLighting == b.incidentLighting;
    for (uint32 index = 0; index < GatheredLightmapShCoefficientCount; ++index) {
        isSame = isSame && a.sh[index] == b.sh[index];
    }

    return isSame;
}

} // namespace

TEST(BakePathEstimator_FurnaceMatchesTruncatedSeries) {
    SystemAllocator allocator;
    constexpr float Emissive = 0.25f;
    const float albedos[] = {0.0f, 0.5f, 0.75f};
    const int32 bounces[] = {1, 2, 32};
    for (const float albedo : albedos) {
        for (const int32 maxBounces : bounces) {
            BakeTraceTestScene scene(allocator);
            scene.AddRoom(Vec3(), RoomHalfSize, scene.AddMaterial(Gray(albedo, Emissive)));
            scene.Scene().settings.maxBounces = maxBounces;
            const Estimate result = Run(scene, RoomStart());
            REQUIRE(result.isReady);
            double series = 0.0;
            double term = BakePi * Emissive;
            for (int32 bounce = 0; bounce < maxBounces; ++bounce) {
                series += term;
                term *= albedo;
            }

            CHECK(result.gathered.IsNear(series));
            CHECK(result.direct.sum == 0.0);
            CHECK(result.texel.sampleCount == SampleCount);
            CHECK(result.texel.backfaceCount == 0 && result.texel.laterBackfaceCount == 0);
        }
    }
}

TEST(BakePathEstimator_DirectLightMatchesAnalyticValue) {
    SystemAllocator allocator;
    BakeTraceTestScene scene(allocator);
    (void)AddPlane(scene, 0.0f, scene.AddMaterial(Gray(0.0f)), true);
    // 60도로 기운 태양이다. cos = 0.5.
    BakeLight& sun = scene.AddLight(BakeLightType::Directional);
    sun.direction = Vec3(math::Sqrt(0.75f), 0.0f, -0.5f);
    sun.brightness = 3.0f;
    BakeLight& bulb = scene.AddLight(BakeLightType::Point);
    bulb.position = Vec3(0.0f, 0.0f, 100.0f);
    bulb.brightness = 20000.0f;
    bulb.attenuationRadius = 100000.0f;
    const Estimate result = Run(scene, UpStart(Vec3()));
    REQUIRE(result.isReady);
    CHECK(result.direct.IsNear(3.0 * 0.5 + 20000.0 / (100.0 * 100.0)));
    CHECK(result.gathered.sum == 0.0);
}

TEST(BakePathEstimator_StationaryLightOnlyAddsIndirect) {
    SystemAllocator allocator;
    BakeTraceTestScene scene(allocator);
    scene.AddRoom(Vec3(), RoomHalfSize, scene.AddMaterial(Gray(0.5f)));
    BakeLight& bulb = scene.AddLight(BakeLightType::Point);
    bulb.brightness = 10000.0f;
    bulb.attenuationRadius = 10000.0f;
    const Estimate fixed = Run(scene, RoomStart());
    scene.Scene().lights[0].mobility = BakeLightMobility::Stationary;
    const Estimate stationary = Run(scene, RoomStart());
    REQUIRE((fixed.isReady && stationary.isReady));
    CHECK(fixed.direct.sum > 0.0);
    CHECK(stationary.direct.sum == 0.0);
    CHECK(stationary.gathered.sum > 0.0);
    // 간접 항은 광원의 직접광이 어디 들어가는지와 관계없다.
    CHECK(SameSample(fixed.texel.gathered, stationary.texel.gathered));
}

TEST(BakePathEstimator_OccluderAndGlassShadeTheLight) {
    SystemAllocator allocator;
    BakeTestMaterial glass;
    glass.blendMode = BakeBlendMode::Translucent;
    glass.transmission = Vec3(0.25f, 0.5f, 1.0f);
    struct Case {
        BakeTestMaterial material;
        bool castsShadow;
        double expected;
    };
    const Case cases[] = {{Gray(0.0f), true, 0.0}, {Gray(0.0f), false, 1.0}, {glass, true, 0.25}};
    for (const Case& item : cases) {
        BakeTraceTestScene scene(allocator);
        (void)AddPlane(scene, 0.0f, scene.AddMaterial(Gray(0.0f)), true);
        // 빛 쪽(위)이 앞면인 가림 물체다.
        (void)AddPlane(scene, 50.0f, scene.AddMaterial(item.material), true);
        AddDownLight(scene).castShadow = item.castsShadow;
        scene.Scene().settings.maxRayDistance = 5000.0f;
        const Estimate result = Run(scene, UpStart(Vec3()));
        REQUIRE(result.isReady);
        CHECK(result.direct.IsNear(item.expected));
    }
}

TEST(BakePathEstimator_OneSidedOccluderBlocksOnlyFacingLight) {
    SystemAllocator allocator;
    const bool facings[] = {true, false};
    for (const bool isFacingLight : facings) {
        BakeTraceTestScene scene(allocator);
        const uint32 material = scene.AddMaterial(Gray(0.0f));
        (void)AddPlane(scene, 0.0f, material, true);
        (void)AddPlane(scene, 50.0f, material, isFacingLight);
        (void)AddDownLight(scene);
        const Estimate result = Run(scene, UpStart(Vec3()));
        REQUIRE(result.isReady);
        CHECK(result.direct.IsNear(isFacingLight ? 0.0 : 1.0));
    }
}

TEST(BakePathEstimator_LightBelowTheSurfaceAddsNothing) {
    // 셰이딩 법선 쪽이지만 표면 아래에서 오는 빛이다. 가릴 것이 없어도 받지 않는다.
    SystemAllocator allocator;
    BakeTraceTestScene scene(allocator);
    BakeLight& sun = scene.AddLight(BakeLightType::Directional);
    sun.direction = Vec3(-0.8f, 0.0f, 0.6f);
    BakePathStart start = UpStart(Vec3());
    start.shadingNormal = Vec3(0.8f, 0.0f, 0.6f);
    const Estimate result = Run(scene, start);
    REQUIRE(result.isReady);
    CHECK(result.direct.sum == 0.0);
}

TEST(BakePathEstimator_LayerOrderDoesNotChangeBits) {
    SystemAllocator allocator;
    BakeTraceTestScene scene(allocator);
    BakeTestMaterial glass;
    glass.blendMode = BakeBlendMode::Translucent;
    glass.transmission = Vec3(0.75f, 0.625f, 0.3f);
    glass.emissive = Vec3(0.1f, 0.2f, 0.3f);
    const uint32 glassMaterial = scene.AddMaterial(glass);
    scene.AddRoom(Vec3(), RoomHalfSize, scene.AddMaterial(Gray(0.5f, 0.25f)));
    for (uint32 layer = 0; layer < 4; ++layer) {
        (void)scene.AddQuad(Vec3(0.0f, 0.0f, 10.0f * static_cast<float>(layer)),
                            Vec3::UnitX() * 60.0f, Vec3::UnitY() * 60.0f, glassMaterial);
    }

    BakeLight& bulb = scene.AddLight(BakeLightType::Point);
    bulb.position = Vec3(0.0f, 0.0f, 80.0f);
    bulb.brightness = 10000.0f;
    bulb.attenuationRadius = 10000.0f;
    const Estimate forward = Run(scene, RoomStart());
    const Estimate backward = Run(scene, RoomStart(), true);
    REQUIRE((forward.isReady && backward.isReady));
    CHECK(SameSample(forward.texel.direct, backward.texel.direct));
    CHECK(SameSample(forward.texel.gathered, backward.texel.gathered));
    CHECK(forward.overflowRays == 0);
    // 직접광은 유리 넷을 지난다.
    const double distanceSquared = 10.0 * 10.0 + 20.0 * 20.0 + 180.0 * 180.0;
    const double open = 10000.0 / distanceSquared * 180.0 / math::Sqrt(distanceSquared);
    CHECK(forward.direct.IsNear(open * 0.75 * 0.75 * 0.75 * 0.75));
}

TEST(BakePathEstimator_BuriedTexelGetsNoLight) {
    // 바닥 아래에 조금 묻힌 점이다. 첫 광선은 모두 한면 표면의 뒷면에 닿고, 빛 쪽을 보는 그 면이
    // 직접광도 막는다.
    SystemAllocator allocator;
    BakeTraceTestScene scene(allocator);
    (void)AddPlane(scene, 0.0f, scene.AddMaterial(Gray(0.5f, 1.0f)), true);
    (void)AddDownLight(scene);
    const Estimate result = Run(scene, UpStart(Vec3(0.0f, 0.0f, -0.5f)));
    REQUIRE(result.isReady);
    CHECK(result.direct.sum == 0.0);
    CHECK(result.gathered.sum == 0.0);
    CHECK(result.texel.IsInvalid());
    CHECK(result.texel.backfaceCount > SampleCount * 9 / 10);
}

TEST(BakePathEstimator_FlippedSideStoresLightAsFront) {
    SystemAllocator allocator;
    BakeTraceTestScene scene(allocator);
    BakeTestMaterial sheet = Gray(0.0f);
    sheet.twoSided = true;
    (void)AddPlane(scene, 0.0f, scene.AddMaterial(sheet), true);
    // 아래에서 위로 비추는 태양이다. 뒷면만 받는다.
    BakeLight& sun = scene.AddLight(BakeLightType::Directional);
    sun.direction = Vec3::UnitZ();
    const Estimate front = Run(scene, UpStart(Vec3()));
    const Estimate back = Run(scene, FlippedBakePathStart(UpStart(Vec3())));
    REQUIRE((front.isReady && back.isReady));
    CHECK(front.direct.sum == 0.0);
    CHECK(back.direct.IsNear(1.0));
    // SH의 z 계수가 앞쪽(+Z)에서 온 빛과 같은 부호다.
    CHECK(back.texel.direct.sh[2].x > 0.0f);
    CHECK(math::Abs(back.texel.direct.sh[1].x) + math::Abs(back.texel.direct.sh[3].x) <
          back.texel.direct.sh[2].x * 1.0e-3f);
}

TEST(BakePathEstimator_ShadingNormalSetsTheHemisphere) {
    SystemAllocator allocator;
    BakeTraceTestScene scene(allocator);
    // 점 바로 아래의 작은 판이다. 기운 반구의 일부가 판 아래로 가지만 점 표본은 가리지 않는다.
    (void)AddDownLight(scene);
    BakePathStart start = UpStart(Vec3());
    start.shadingNormal = Vec3(0.6f, 0.0f, 0.8f);
    const Estimate result = Run(scene, start);
    REQUIRE(result.isReady);
    CHECK(result.direct.IsNear(0.8));

    // 기운 법선 맵은 방의 빛을 늘리지 않는다: 표면 아래로 간 방향만 잃는다.
    BakeTraceTestScene room(allocator);
    BakeTestMaterial tilted = Gray(0.5f, 0.25f);
    tilted.normal = Vec3(0.6f, 0.0f, 0.8f);
    room.AddRoom(Vec3(), RoomHalfSize, room.AddMaterial(tilted));
    const Estimate bumpy = Run(room, RoomStart());
    REQUIRE(bumpy.isReady);
    const double first = BakePi * 0.25;
    CHECK(bumpy.gathered.Value() > first * 1.5);
    CHECK(bumpy.gathered.Value() < first * 2.0);
}

TEST(BakePathEstimator_AlbedoNeverExceedsOne) {
    SystemAllocator allocator;
    BakeTraceTestScene scene(allocator);
    scene.AddRoom(Vec3(), RoomHalfSize, scene.AddMaterial(Gray(0.75f, 0.25f)));
    for (BakeInstance& instance : scene.Scene().instances) {
        instance.diffuseBoost = 4.0f;
    }

    scene.Scene().settings.maxBounces = 4;
    const Estimate result = Run(scene, RoomStart());
    REQUIRE(result.isReady);
    CHECK(result.gathered.IsNear(BakePi * 0.25 * 4.0));
}

TEST(BakePathEstimator_UnusableSamplesAreRejectedWhole) {
    SystemAllocator allocator;
    const float boosts[] = {platform::PlatformMath::Infinity<float>(),
                            platform::PlatformMath::QuietNaN<float>()};
    for (const float boost : boosts) {
        BakeTraceTestScene scene(allocator);
        scene.AddRoom(Vec3(), RoomHalfSize, scene.AddMaterial(Gray(0.5f, 0.25f)));
        // 천장만 망가졌다. 닿지 않은 표본은 쓴다.
        scene.Scene().instances[5].emissiveBoost = boost;
        scene.Scene().settings.maxBounces = 1;
        const Estimate result = Run(scene, RoomStart());
        REQUIRE(result.isReady);
        CHECK((result.texel.rejectedCount > 0 && result.texel.sampleCount > 0));
        CHECK(result.texel.FinishedSamples() == SampleCount);
        CHECK(math::IsFinite(result.texel.gathered.incidentLighting.x));
    }
}

TEST(BakePathEstimator_SkyGoesWhereItsMobilitySays) {
    SystemAllocator allocator;
    constexpr double Expected = BakePi * 0.5;
    const BakeLightMobility mobilities[] = {BakeLightMobility::Static,
                                            BakeLightMobility::Stationary};
    for (const BakeLightMobility mobility : mobilities) {
        BakeTraceTestScene scene(allocator);
        (void)AddPlane(scene, 0.0f, scene.AddMaterial(Gray(0.5f)), true);
        (void)scene.SetUniformSky(LinearColor(0.5f, 0.5f, 0.5f, 1.0f), mobility);
        const Estimate result = Run(scene, UpStart(Vec3()));
        REQUIRE(result.isReady);
        const bool isStationary = mobility == BakeLightMobility::Stationary;
        CHECK(result.gathered.IsNear(isStationary ? 0.0 : Expected));
        CHECK(result.stationarySky.IsNear(isStationary ? Expected : 0.0));
        CHECK(result.skyUp.IsNear(isStationary ? 1.0 : 0.0));
        CHECK(result.direct.sum == 0.0);
    }

    // 하늘 광원이 없으면 환경색이다. 환경색은 조도라 그대로 나온다. 반쪽 가림막 아래에서는 보이는
    // 만큼만 받는다.
    BakeTraceTestScene scene(allocator);
    const uint32 material = scene.AddMaterial(Gray(0.0f));
    (void)AddPlane(scene, 0.0f, material, true);
    scene.Scene().settings.environmentColor = LinearColor(0.5f, 0.5f, 0.5f, 1.0f);
    const Estimate open = Run(scene, UpStart(Vec3()));
    (void)scene.AddQuad(Vec3(1000.0f, 0.0f, 500.0f), Vec3::UnitY() * 2000.0f,
                        Vec3::UnitZ() * -1000.0f, material);
    REQUIRE(open.isReady);
    CHECK(open.gathered.IsNear(0.5));
    const Estimate half = Run(scene, UpStart(Vec3()));
    REQUIRE(half.isReady);
    CHECK(half.gathered.sum < open.gathered.sum);
    CHECK(half.gathered.sum > open.gathered.sum * 0.5);
}

TEST(BakePathEstimator_SkyOcclusionPointsAwayFromTheWall) {
    // 점 바로 옆 +X 쪽 끝없는 벽은 하늘의 반을 가린다. 가림 벡터는 −X로 기운다.
    SystemAllocator allocator;
    BakeTraceTestScene scene(allocator);
    const uint32 material = scene.AddMaterial(Gray(0.0f));
    (void)AddPlane(scene, 0.0f, material, true);
    (void)scene.AddQuad(Vec3(0.1f, 0.0f, 0.0f), Vec3::UnitZ() * 1000.0f, Vec3::UnitY() * 1000.0f,
                        material);
    (void)scene.SetUniformSky(LinearColor(0.5f, 0.5f, 0.5f, 1.0f), BakeLightMobility::Stationary);
    const Estimate result = Run(scene, UpStart(Vec3()));
    REQUIRE(result.isReady);
    CHECK(result.skyUp.IsNear(0.5));
    CHECK(result.stationarySky.IsNear(BakePi * 0.25));
    CHECK(result.texel.skyVisibility.x < 0.0f);
}

} // namespace rocks::ignis::test::bake_path_estimator_tests_file
