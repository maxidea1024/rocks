// 볼륨 라이트맵 표본점의 추정식 시험(Docs/Design/Ignis 14.18.5·14.18.10절): 고른 환경과 directional
// 광원과 바닥과 닫힌 방의 해석 값, 하늘과 Stationary 광원의 자리, directional 가림, 흔든 자리,
// 묻힌 점, 버린 표본을 본다. 확률 값은 표준 오차의 네 배 안인지로 판정한다.
#include "BakeBruteForceQuery.h"
#include "BakeTraceTestScene.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <IgnisCore/Estimate/BakeSampling.h>
#include <IgnisCore/Estimate/DeterministicBody.h>
#include <IgnisCore/Volume/BakeVolumeSampler.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

namespace rocks::ignis::test::bake_volume_sampler_tests_file {

namespace {

constexpr uint32 SampleCount = 8192;
constexpr double ErrorsAllowed = 4.0;
constexpr double RelativeSlack = 1.0e-3;
// 고른 휘도 1의 계수 0이다: Y₀ × 4π = √(4π).
constexpr double UniformBand0 = 3.5449077;
constexpr float Band0 = 0.282095f;
constexpr float Band1 = 0.488603f;
constexpr float Band2Zonal = 0.315392f;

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

// 점 하나의 결과다. 계수는 R 성분이다.
struct Estimate {
    // 계수 index만 expected이고 나머지는 0인지다.
    bool IsOnly(uint32 index, double expected) const noexcept {
        bool isNear = true;
        for (uint32 other = 0; other < VolumeLightmapShCoefficientCount; ++other) {
            isNear = isNear && coefficients[other].IsNear(other == index ? expected : 0.0);
        }

        return isNear;
    }

    BakeVolumeAccumulator total;
    Mean coefficients[VolumeLightmapShCoefficientCount];
    Mean direct;
    Mean skyX;
    Mean skyZ;
    bool isReady = false;
};

BakeVolumePoint PointAt(const Vec3d& position, double spacing = 0.0) noexcept {
    return BakeVolumePoint{
        .gridPoint = {.x = 3, .y = -5, .z = 7}, .position = position, .spacing = spacing};
}

Estimate Run(BakeTraceTestScene& scene, const BakeVolumePoint& point,
             uint32 sampleCount = SampleCount) noexcept {
    SystemAllocator allocator;
    Estimate out;
    auto trace = BakeTraceScene::TryMake(scene.Scene(), allocator);
    auto lighting = BakeLighting::TryMake(scene.Scene(), allocator);
    if (!scene.IsReady() || !trace || !lighting) {
        return out;
    }

    const BakeBruteForceQuery query(trace.Value());
    const BakeVolumeSampler sampler(trace.Value(), lighting.Value(), query);
    RunDeterministicBody([&]() noexcept {
        for (uint32 index = 0; index < sampleCount; ++index) {
            sampler.Add(point, index, out.total);
            BakeVolumeAccumulator one;
            sampler.Add(point, index, one);
            const BakeVolumeHemisphere& up = one.hemispheres[0];
            const BakeVolumeHemisphere& down = one.hemispheres[1];
            for (uint32 band = 0; band < VolumeLightmapShCoefficientCount; ++band) {
                out.coefficients[band].Add(
                    double{up.direct.coefficients[band].x} + up.gathered.coefficients[band].x +
                    down.direct.coefficients[band].x + down.gathered.coefficients[band].x);
            }

            out.direct.Add(double{up.direct.coefficients[0].x} + down.direct.coefficients[0].x);
            out.skyX.Add(double{up.skyVisibility.x} + down.skyVisibility.x);
            out.skyZ.Add(double{up.skyVisibility.z} + down.skyVisibility.z);
        }
    });
    out.isReady = true;
    return out;
}

BakeTestMaterial Gray(float albedo, float emissive = 0.0f, bool isTwoSided = false) noexcept {
    BakeTestMaterial material;
    material.albedo = Vec3(albedo, albedo, albedo);
    material.emissive = Vec3(emissive, emissive, emissive);
    material.twoSided = isTwoSided;
    return material;
}

// 높이 z의 넓은 사각형이다. isUp이면 앞면이 위다.
void AddPlane(BakeTraceTestScene& scene, float z, uint32 material, bool isUp) noexcept {
    const Vec3 u = Vec3::UnitX() * 1000.0f;
    const Vec3 v = Vec3::UnitY() * 1000.0f;
    (void)scene.AddQuad(Vec3(0.0f, 0.0f, z), isUp ? u : v, isUp ? v : u, material);
}

// 표본점에서 보이지 않을 만큼 작고 먼 물체다. 장면에 물체가 하나는 있게 한다.
void AddSpeck(BakeTraceTestScene& scene) noexcept {
    (void)scene.AddQuad(Vec3(0.0f, 5000.0f, 0.0f), Vec3::UnitX() * 0.001f, Vec3::UnitY() * 0.001f,
                        scene.AddMaterial(Gray(0.0f)));
}

// 그림자 채널 channel을 쓰는 Stationary 태양이다. 바로 아래로 비춘다.
BakeLight& AddSun(BakeTraceTestScene& scene, int32 channel) noexcept {
    BakeLight& sun = scene.AddLight(BakeLightType::Directional);
    sun.direction = -Vec3::UnitZ();
    sun.mobility = BakeLightMobility::Stationary;
    scene.Scene().shadowChannels[scene.Scene().lights.Size() - 1] = channel;
    return sun;
}

// 구를 넓이가 같은 칸 rings × steps개로 나눈 칸의 가운데 방향이다.
Vec3 SphereDirection(uint32 ring, uint32 rings, uint32 step, uint32 steps) noexcept {
    const double z = (ring + 0.5) / rings * 2.0 - 1.0;
    const double radius = math::Sqrt(1.0 - z * z);
    const double angle = (step + 0.5) / steps * 2.0 * BakePi;
    return Vec3(static_cast<float>(radius * platform::PlatformMath::Cos(angle)),
                static_cast<float>(radius * platform::PlatformMath::Sin(angle)),
                static_cast<float>(z));
}

bool SameBits(const BakeVolumeSh& a, const BakeVolumeSh& b) noexcept {
    return platform::MemoryCompare(&a, &b, sizeof(BakeVolumeSh)) == 0;
}

bool IsDark(const BakeVolumeAccumulator& point) noexcept {
    bool isDark = true;
    for (const BakeVolumeHemisphere& hemisphere : point.hemispheres) {
        isDark = isDark && SameBits(hemisphere.direct, BakeVolumeSh{}) &&
                 SameBits(hemisphere.gathered, BakeVolumeSh{});
    }

    return isDark;
}

} // namespace

// 기저가 정규 직교다: 구 전체에서 고르게 뽑은 방향으로 Y_i를 다시 사영하면 계수 i만 1이다.
TEST(BakeVolumeSh_BasisIsOrthonormal) {
    constexpr uint32 Rings = 64;
    constexpr uint32 Steps = 64;
    constexpr double SphereArea = 4.0 * BakePi;
    BakeVolumeSh products[VolumeLightmapShCoefficientCount];
    for (uint32 ring = 0; ring < Rings; ++ring) {
        for (uint32 step = 0; step < Steps; ++step) {
            const Vec3 direction = SphereDirection(ring, Rings, step, Steps);
            BakeVolumeSh basis;
            basis.AddRadiance(direction, Vec3(1.0f, 1.0f, 1.0f));
            for (uint32 index = 0; index < VolumeLightmapShCoefficientCount; ++index) {
                const float weight =
                    basis.coefficients[index].x * static_cast<float>(SphereArea / (Rings * Steps));
                products[index].AddRadiance(direction, Vec3(weight, weight, weight));
            }
        }
    }

    for (uint32 row = 0; row < VolumeLightmapShCoefficientCount; ++row) {
        for (uint32 column = 0; column < VolumeLightmapShCoefficientCount; ++column) {
            const float expected = row == column ? 1.0f : 0.0f;
            CHECK(math::Abs(products[row].coefficients[column].x - expected) < 2.0e-3f);
        }
    }
}

// 사방에서 휘도 L이 오면 계수 0만 L × √(4π)이다. Stationary 하늘은 넣지 않고, 막힌 것이 없으면 하늘
// 가림이 (0, 0, 1)이다.
TEST(BakeVolumeSampler_UniformSkyIsConstant) {
    SystemAllocator allocator;
    constexpr float Radiance = 0.5f;
    const BakeLightMobility mobilities[] = {BakeLightMobility::Static,
                                            BakeLightMobility::Stationary};
    for (const BakeLightMobility mobility : mobilities) {
        BakeTraceTestScene scene(allocator);
        AddSpeck(scene);
        (void)scene.SetUniformSky(LinearColor(Radiance, Radiance, Radiance, 1.0f), mobility);
        const Estimate result = Run(scene, PointAt(Vec3d(), 50.0));
        REQUIRE(result.isReady);
        const bool isStationary = mobility == BakeLightMobility::Stationary;
        CHECK(result.IsOnly(0, isStationary ? 0.0 : Radiance * UniformBand0));
        CHECK(result.direct.sum == 0.0);
        CHECK(result.skyZ.IsNear(isStationary ? 1.0 : 0.0));
        CHECK(result.skyX.IsNear(0.0));
        CHECK(!result.total.IsInvalid());
        // 볼륨 전체의 값은 표본 평균이다.
        const VolumeLightmapSample sample = result.total.Resolve();
        CHECK(math::Abs(sample.shCoefficients[0].x - result.coefficients[0].Value()) < 1.0e-3);
        CHECK(math::Abs(sample.skyBentNormal.z - result.skyZ.Value()) < 1.0e-3);
    }
}

// directional 광원의 계수는 조도 × Y_i(광원 쪽)이다. 수평 광원은 위 반구에서 한 번만 센다.
TEST(BakeVolumeSampler_DirectionalLightProjectsOnce) {
    SystemAllocator allocator;
    constexpr float Irradiance = 3.0f;
    struct Case {
        Vec3 toLight;
        uint32 hemisphere;
    };

    const Case cases[] = {{Vec3::UnitZ(), 0},          {-Vec3::UnitZ(), 1},
                          {Vec3::UnitX(), 0},          {-Vec3::UnitY(), 0},
                          {Vec3(0.6f, 0.0f, 0.8f), 0}, {Vec3(0.0f, 0.6f, -0.8f), 1}};
    for (const Case& item : cases) {
        BakeTraceTestScene scene(allocator);
        AddSpeck(scene);
        BakeLight& sun = scene.AddLight(BakeLightType::Directional);
        sun.direction = -item.toLight;
        sun.brightness = Irradiance;
        const Estimate result = Run(scene, PointAt(Vec3d()), 64);
        REQUIRE(result.isReady);
        BakeVolumeSh expected;
        expected.AddRadiance(item.toLight, Vec3(Irradiance, Irradiance, Irradiance));
        for (uint32 index = 0; index < VolumeLightmapShCoefficientCount; ++index) {
            CHECK(result.coefficients[index].IsNear(expected.coefficients[index].x));
        }

        CHECK(result.direct.IsNear(Irradiance * Band0));
        CHECK(SameBits(result.total.hemispheres[1 - item.hemisphere].direct, BakeVolumeSh{}));
    }
}

// 점 광원의 계수는 세기 / 거리² × Y_i다.
TEST(BakeVolumeSampler_PointLightFallsOff) {
    SystemAllocator allocator;
    constexpr double Intensity = 20000.0;
    constexpr double Distance = 100.0;
    BakeTraceTestScene scene(allocator);
    AddSpeck(scene);
    BakeLight& bulb = scene.AddLight(BakeLightType::Point);
    bulb.position = Vec3(0.0f, 0.0f, static_cast<float>(-Distance));
    bulb.brightness = static_cast<float>(Intensity);
    bulb.attenuationRadius = 100000.0f;
    const Estimate result = Run(scene, PointAt(Vec3d()), 64);
    REQUIRE(result.isReady);
    constexpr double Irradiance = Intensity / (Distance * Distance);
    CHECK(result.coefficients[0].IsNear(Irradiance * Band0));
    CHECK(result.coefficients[2].IsNear(-Irradiance * Band1));
    CHECK(result.direct.IsNear(Irradiance * Band0));
}

// 수평선에 걸친 구 광원이다. 두 반구가 한 부분씩 세도 합은 광원 전체이고, 광원과 방향 표본을 섞어도
// 값이 같다.
TEST(BakeVolumeSampler_SphereLightAcrossTheHorizon) {
    SystemAllocator allocator;
    constexpr double Intensity = 20000.0;
    constexpr double Distance = 100.0;
    constexpr double Radius = 60.0;
    const float heights[] = {0.0f, 30.0f, -30.0f};
    for (const float height : heights) {
        BakeTraceTestScene scene(allocator);
        AddSpeck(scene);
        BakeLight& bulb = scene.AddLight(BakeLightType::Point);
        const auto along = static_cast<float>(math::Sqrt(Distance * Distance - height * height));
        bulb.position = Vec3(along, 0.0f, height);
        bulb.brightness = static_cast<float>(Intensity);
        bulb.sourceRadius = static_cast<float>(Radius);
        bulb.attenuationRadius = 100000.0f;
        const Estimate result = Run(scene, PointAt(Vec3d()));
        REQUIRE(result.isReady);
        // 휘도 I / (π r²)가 반각 asin(r / d)인 원뿔을 채운다. 띠 l의 계수는 축 방향 P_l의 적분이다.
        const double radiance = Intensity / (BakePi * Radius * Radius);
        const double edge = math::Sqrt(1.0 - Radius * Radius / (Distance * Distance));
        const double flux = radiance * 2.0 * BakePi;
        CHECK(result.coefficients[0].IsNear(flux * (1.0 - edge) * Band0));
        const double band1 = flux * (1.0 - edge * edge) * 0.5;
        CHECK(result.coefficients[2].IsNear(band1 * Band1 * height / Distance));
        CHECK(result.coefficients[3].IsNear(-band1 * Band1 * along / Distance));
        const bool isUpDark = SameBits(result.total.hemispheres[0].direct, BakeVolumeSh{});
        const bool isDownDark = SameBits(result.total.hemispheres[1].direct, BakeVolumeSh{});
        CHECK((!isUpDark && !isDownDark));
    }
}

// 방향마다 다른 하늘의 계수는 하늘 휘도와 Y_i를 구 전체에서 곱해 더한 값이다.
TEST(BakeVolumeSampler_UnevenSkyMatchesDirectIntegration) {
    SystemAllocator allocator;
    BakeTraceTestScene scene(allocator);
    AddSpeck(scene);
    BakeSky& sky = scene.SetUniformSky(LinearColor::White(), BakeLightMobility::Static);
    for (usize texel = 0; texel < sky.faces.Size(); ++texel) {
        const float value = 0.25f + static_cast<float>(texel * 7 % 16) * 0.25f;
        sky.faces[texel] = LinearColor(value, value, value, 1.0f);
    }

    const auto emitter = BakeSkyEmitter::TryMake(sky, {}, allocator);
    REQUIRE(emitter);
    constexpr uint32 Rings = 256;
    constexpr uint32 Steps = 512;
    BakeVolumeSh expected;
    for (uint32 ring = 0; ring < Rings; ++ring) {
        for (uint32 step = 0; step < Steps; ++step) {
            const Vec3 direction = SphereDirection(ring, Rings, step, Steps);
            const Vec3 radiance =
                emitter.Value().Evaluate(Vec3(), direction, BakeLightUse::Direct).radiance;
            expected.AddRadiance(direction,
                                 radiance * static_cast<float>(4.0 * BakePi / (Rings * Steps)));
        }
    }

    const Estimate result = Run(scene, PointAt(Vec3d()), 4 * SampleCount);
    REQUIRE(result.isReady);
    for (uint32 index = 0; index < VolumeLightmapShCoefficientCount; ++index) {
        // 적분의 격자 오차를 더 허락한다.
        constexpr double GridError = 5.0e-3;
        Mean mean = result.coefficients[index];
        const double exact = expected.coefficients[index].x;
        CHECK((mean.IsNear(exact) || math::Abs(mean.Value() - exact) < GridError));
    }

    CHECK(math::Abs(expected.coefficients[3].x) + math::Abs(expected.coefficients[1].x) > 0.01f);
}

// 표본점의 계수에서 구한 위쪽 면의 조도가 같은 자리 라이트맵 texel의 조도와 같다. 3 band에서 잘린
// 만큼은 어긋난다.
TEST(BakeVolumeSampler_IrradianceMatchesTheLightmap) {
    SystemAllocator allocator;
    BakeTraceTestScene scene(allocator);
    const uint32 dark = scene.AddMaterial(Gray(0.5f, 0.25f));
    scene.AddRoom(Vec3(), 100.0f, dark);
    // 천장 바로 아래의 밝은 판이다.
    (void)scene.AddQuad(Vec3(0.0f, 0.0f, 99.0f), Vec3::UnitY() * 100.0f, Vec3::UnitX() * 100.0f,
                        scene.AddMaterial(Gray(0.25f, 2.0f)));
    const Estimate volume = Run(scene, PointAt(Vec3d(10.0, 20.0, 0.0)));
    REQUIRE(volume.isReady);

    auto trace = BakeTraceScene::TryMake(scene.Scene(), allocator);
    auto lighting = BakeLighting::TryMake(scene.Scene(), allocator);
    REQUIRE((trace && lighting));
    const BakeBruteForceQuery query(trace.Value());
    const BakePathEstimator estimator(trace.Value(), lighting.Value(), query);
    const BakePathStart start{.position = Vec3(10.0f, 20.0f, 0.0f),
                              .geometricNormal = Vec3::UnitZ(),
                              .shadingNormal = Vec3::UnitZ(),
                              .component = BakeNoComponent};
    Mean texel;
    RunDeterministicBody([&]() noexcept {
        for (uint32 index = 0; index < SampleCount; ++index) {
            const BakePathSample sample = estimator.Estimate(start, BakeSequence(1, index));
            texel.Add(double{sample.direct.incidentLighting.x} +
                      sample.gathered.incidentLighting.x);
        }
    });

    // 위쪽 법선의 cos 로브다: π Y₀ c₀ + (2π / 3) Y₂ c₂ + (π / 4) Y₆ c₆.
    const double irradiance = BakePi * Band0 * volume.coefficients[0].Value() +
                              BakePi * 2.0 / 3.0 * Band1 * volume.coefficients[2].Value() +
                              BakePi / 4.0 * 2.0 * Band2Zonal * volume.coefficients[6].Value();
    constexpr double Tolerance = 0.03;
    CHECK(texel.Value() > 1.0);
    CHECK(math::Abs(irradiance / texel.Value() - 1.0) < Tolerance);
}

// 하늘의 반을 가린 벽 곁이다. 열린 쪽 사분구만 적분하면 (½, 0, ½)이다. 그림자를 끈 하늘에는
// 가림이 없다.
TEST(BakeVolumeSampler_HalfOpenSkyBendsTheNormal) {
    SystemAllocator allocator;
    const bool shadows[] = {true, false};
    for (const bool castShadow : shadows) {
        BakeTraceTestScene scene(allocator);
        // x = −1의 아주 넓은 양면 벽이다.
        (void)scene.AddQuad(Vec3(-1.0f, 0.0f, 0.0f), Vec3::UnitY() * 100000.0f,
                            Vec3::UnitZ() * 100000.0f, scene.AddMaterial(Gray(0.0f, 0.0f, true)));
        BakeSky& sky = scene.SetUniformSky(LinearColor::White(), BakeLightMobility::Stationary);
        sky.castShadow = castShadow;
        const Estimate result = Run(scene, PointAt(Vec3d()));
        REQUIRE(result.isReady);
        // ∫ ω / π dω의 x 성분은 사분구에서 1 / 2, z 성분은 1 / 2다.
        CHECK(result.skyX.IsNear(castShadow ? 0.5 : 0.0));
        CHECK(result.skyZ.IsNear(castShadow ? 0.5 : 0.0));
        CHECK(result.IsOnly(0, 0.0));
    }
}

// 태양의 반각만큼 그림자 가장자리가 흐려진다. 자리를 흔들지 않아도 반쯤 막힌다.
TEST(BakeVolumeSampler_ShadowingFollowsTheSourceAngle) {
    SystemAllocator allocator;
    constexpr float Height = 1000.0f;
    constexpr float Reach = 5000.0f;
    // 각지름 10도의 원반이 높이 1000에서 덮는 반지름은 87이다.
    constexpr float SourceAngle = 10.0f;
    constexpr float DiskRadius = 87.0f;
    struct Case {
        float edge;
        float low;
        float high;
    };

    const Case cases[] = {{-1.1f, 0.0f, 0.0f}, {0.0f, 0.3f, 0.7f}, {1.1f, 1.0f, 1.0f}};
    const Vec3 axes[] = {Vec3::UnitX(), Vec3::UnitY()};
    for (const Vec3& axis : axes) {
        for (const Case& item : cases) {
            BakeTraceTestScene scene(allocator);
            const Vec3 side = Cross(Vec3::UnitZ(), axis);
            (void)scene.AddQuad(axis * (item.edge * DiskRadius + Reach) + Vec3::UnitZ() * Height,
                                axis * Reach, side * Reach, scene.AddMaterial(Gray(0.0f)));
            AddSun(scene, 0).lightSourceAngle = SourceAngle;
            const Estimate result = Run(scene, PointAt(Vec3d()), BakeVolumeShadowSamples);
            REQUIRE(result.isReady);
            const float open = result.total.Resolve().directionalLightShadowing;
            CHECK((open >= item.low && open <= item.high));
        }
    }
}

// 흔든 자리가 간격 한 칸의 상자를 고르게 덮는다. 위에서 내려오는 빛의 절반을 가린 판의 가장자리를
// 축마다 옮겨 가며 열린 비율로 본다.
TEST(BakeVolumeSampler_JitterCoversTheCell) {
    SystemAllocator allocator;
    constexpr double Spacing = 40.0;
    constexpr float Reach = 500.0f;
    const Vec3 axes[] = {Vec3::UnitX(), Vec3::UnitY(), -Vec3::UnitX(), -Vec3::UnitY()};
    const float edges[] = {-10.0f, 0.0f, 10.0f};
    for (const Vec3& axis : axes) {
        for (const float edge : edges) {
            BakeTraceTestScene scene(allocator);
            const Vec3 side = Cross(Vec3::UnitZ(), axis);
            (void)scene.AddQuad(axis * (edge + Reach) + Vec3::UnitZ() * 60.0f, axis * Reach,
                                side * Reach, scene.AddMaterial(Gray(0.0f)));
            (void)AddSun(scene, 0);
            const Estimate result = Run(scene, PointAt(Vec3d(), Spacing), BakeVolumeShadowSamples);
            REQUIRE(result.isReady);
            const double open = 0.5 + edge / Spacing;
            CHECK(math::Abs(result.total.Resolve().directionalLightShadowing - open) < 0.15);
        }
    }

    // 높이는 옆에서 오는 빛으로 본다. 판이 height 아래를 가린다.
    for (const float height : edges) {
        BakeTraceTestScene scene(allocator);
        (void)scene.AddQuad(Vec3(60.0f, 0.0f, height - Reach), Vec3::UnitY() * Reach,
                            Vec3::UnitZ() * Reach, scene.AddMaterial(Gray(0.0f)));
        AddSun(scene, 0).direction = -Vec3::UnitX();
        const Estimate result = Run(scene, PointAt(Vec3d(), Spacing), BakeVolumeShadowSamples);
        REQUIRE(result.isReady);
        const double open = 0.5 - height / Spacing;
        CHECK(math::Abs(result.total.Resolve().directionalLightShadowing - open) < 0.15);
    }
}

// 넓은 바닥 바로 위의 점이다. 바닥이 되쏘는 휘도 E × 반사율 / π가 아래 반구를 채운다.
TEST(BakeVolumeSampler_FloorBounceMatchesAnalyticValue) {
    SystemAllocator allocator;
    constexpr double Albedo = 0.5;
    constexpr double Irradiance = 2.0;
    constexpr double Bounced = Irradiance * Albedo / BakePi;
    BakeTraceTestScene scene(allocator);
    AddPlane(scene, 0.0f, scene.AddMaterial(Gray(static_cast<float>(Albedo))), true);
    BakeLight& sun = scene.AddLight(BakeLightType::Directional);
    sun.direction = -Vec3::UnitZ();
    sun.brightness = static_cast<float>(Irradiance);
    const Estimate result = Run(scene, PointAt(Vec3d(0.0, 0.0, 0.5), 0.5));
    REQUIRE(result.isReady);
    // ∫ Y₀ dω = 2π Y₀이고 ∫ Y₂ dω = −π × 0.488603이다. 띠 2의 적분은 반구에서 0이다.
    CHECK(result.coefficients[0].IsNear(Irradiance * Band0 + Bounced * 2.0 * BakePi * Band0));
    CHECK(result.coefficients[2].IsNear(Irradiance * Band1 - Bounced * BakePi * Band1));
    CHECK(result.coefficients[6].IsNear(Irradiance * 2.0 * Band2Zonal));
    CHECK(result.coefficients[1].IsNear(0.0));
    CHECK(result.coefficients[3].IsNear(0.0));

    // Stationary 광원이면 직접 항만 빠지고 튄 빛은 bit까지 같다.
    scene.Scene().lights[0].mobility = BakeLightMobility::Stationary;
    const Estimate stationary = Run(scene, PointAt(Vec3d(0.0, 0.0, 0.5), 0.5));
    REQUIRE(stationary.isReady);
    CHECK(stationary.direct.sum == 0.0);
    CHECK(SameBits(stationary.total.hemispheres[1].gathered, result.total.hemispheres[1].gathered));
}

// 스스로 빛나는 닫힌 방의 휘도는 어디서나 e × (1 + a + a² + …)이다.
TEST(BakeVolumeSampler_FurnaceMatchesTruncatedSeries) {
    SystemAllocator allocator;
    constexpr double Emissive = 0.25;
    constexpr double Albedo = 0.5;
    const int32 bounces[] = {1, 32};
    for (const int32 maxBounces : bounces) {
        BakeTraceTestScene scene(allocator);
        scene.AddRoom(
            Vec3(), 100.0f,
            scene.AddMaterial(Gray(static_cast<float>(Albedo), static_cast<float>(Emissive))));
        scene.Scene().settings.maxBounces = maxBounces;
        const Estimate result = Run(scene, PointAt(Vec3d(10.0, -20.0, 30.0), 20.0), 4096);
        REQUIRE(result.isReady);
        double radiance = 0.0;
        double term = Emissive;
        for (int32 bounce = 0; bounce < maxBounces; ++bounce) {
            radiance += term;
            term *= Albedo;
        }

        CHECK(result.IsOnly(0, radiance * UniformBand0));
        CHECK(result.direct.sum == 0.0);
    }
}

// 그림자 채널 0인 Stationary directional 광원이 막히지 않은 비율이다. 빛 자체는 넣지 않는다.
TEST(BakeVolumeSampler_ShadowingIsTheOpenShare) {
    SystemAllocator allocator;
    BakeTraceTestScene open(allocator);
    AddPlane(open, -10.0f, open.AddMaterial(Gray(0.0f)), true);
    (void)AddSun(open, 0);
    const Estimate lit = Run(open, PointAt(Vec3d()));
    REQUIRE(lit.isReady);
    CHECK(lit.total.shadowSampleCount == BakeVolumeShadowSamples);
    CHECK(lit.total.shadowOpenCount == BakeVolumeShadowSamples);
    CHECK(lit.total.Resolve().directionalLightShadowing == 1.0f);
    CHECK(IsDark(lit.total));

    // 표본이 적으면 그만큼만 묻는다.
    CHECK(Run(open, PointAt(Vec3d()), 5).total.shadowSampleCount == 5);

    BakeTraceTestScene blocked(allocator);
    AddPlane(blocked, 50.0f, blocked.AddMaterial(Gray(0.0f)), true);
    (void)AddSun(blocked, 0);
    CHECK(Run(blocked, PointAt(Vec3d())).total.Resolve().directionalLightShadowing == 0.0f);

    // 가림 판의 가장자리 아래다. 자리를 흔들어 반쯤 막힌다.
    BakeTraceTestScene half(allocator);
    (void)half.AddQuad(Vec3(500.0f, 0.0f, 80.0f), Vec3::UnitX() * 500.0f, Vec3::UnitY() * 500.0f,
                       half.AddMaterial(Gray(0.0f)));
    (void)AddSun(half, 0);
    const float share = Run(half, PointAt(Vec3d(), 50.0)).total.Resolve().directionalLightShadowing;
    CHECK((share > 0.25f && share < 0.75f));
}

// 층에 담지 않는 광원에는 묻지 않고 1로 둔다.
TEST(BakeVolumeSampler_OtherLightsHaveNoShadowing) {
    SystemAllocator allocator;
    for (uint32 item = 0; item < 5; ++item) {
        BakeTraceTestScene scene(allocator);
        AddPlane(scene, 50.0f, scene.AddMaterial(Gray(0.0f)), true);
        if (item != 0) {
            BakeLight& light = AddSun(scene, item == 1 ? 1 : 0);
            light.castShadow = item != 2;
            light.mobility = item == 3 ? BakeLightMobility::Static : light.mobility;
            light.type = item == 4 ? BakeLightType::Point : light.type;
        }

        const Estimate result = Run(scene, PointAt(Vec3d()), 64);
        REQUIRE(result.isReady);
        CHECK(result.total.shadowSampleCount == 0);
        CHECK(result.total.Resolve().directionalLightShadowing == 1.0f);
    }
}

// 자리를 흔들어도 얇은 벽을 넘지 않는다. 밖은 밝고 안은 어둡다.
TEST(BakeVolumeSampler_JitterStaysBehindTheWall) {
    SystemAllocator allocator;
    BakeTraceTestScene scene(allocator);
    scene.AddRoom(Vec3(), 100.0f, scene.AddMaterial(Gray(0.5f, 0.0f, true)));
    (void)scene.SetUniformSky(LinearColor(1.0f, 1.0f, 1.0f, 1.0f), BakeLightMobility::Static);
    const Estimate inside = Run(scene, PointAt(Vec3d(99.0, 99.0, 99.0), 200.0), 2048);
    REQUIRE(inside.isReady);
    CHECK(IsDark(inside.total));
    CHECK(!inside.total.IsInvalid());
    const Estimate outside = Run(scene, PointAt(Vec3d(101.0, 101.0, 101.0), 200.0), 2048);
    REQUIRE(outside.isReady);
    CHECK(!IsDark(outside.total));
}

// 닫힌 물체 속과 한면 바닥 밑은 무효다. 열린 곳과 양면 바닥 밑은 아니다.
TEST(BakeVolumeSampler_BuriedPointsAreInvalid) {
    SystemAllocator allocator;
    BakeTraceTestScene solid(allocator);
    const uint32 material = solid.AddMaterial(Gray(0.5f));
    const Vec3 x = Vec3::UnitX() * 20.0f;
    const Vec3 y = Vec3::UnitY() * 20.0f;
    const Vec3 z = Vec3::UnitZ() * 20.0f;
    // 바깥이 앞면인 상자다.
    (void)solid.AddQuad(-x, z, y, material);
    (void)solid.AddQuad(x, y, z, material);
    (void)solid.AddQuad(-y, x, z, material);
    (void)solid.AddQuad(y, z, x, material);
    (void)solid.AddQuad(-z, y, x, material);
    (void)solid.AddQuad(z, x, y, material);
    // 자리를 상자보다 크게 흔들어도 벽 안에 남는다.
    CHECK(Run(solid, PointAt(Vec3d(), 200.0), 256).total.IsInvalid());
    CHECK(!Run(solid, PointAt(Vec3d(0.0, 0.0, 30.0), 5.0), 256).total.IsInvalid());

    const bool sides[] = {false, true};
    for (const bool isTwoSided : sides) {
        BakeTraceTestScene floor(allocator);
        AddPlane(floor, 0.0f, floor.AddMaterial(Gray(0.5f, 0.0f, isTwoSided)), true);
        const Estimate under = Run(floor, PointAt(Vec3d(0.0, 0.0, -0.5), 0.5), 256);
        REQUIRE(under.isReady);
        CHECK(under.total.IsInvalid() == !isTwoSided);
        CHECK(!Run(floor, PointAt(Vec3d(0.0, 0.0, 0.5), 0.5), 256).total.IsInvalid());
    }
}

// 무효의 경계와 나누는 수다.
TEST(BakeVolumeAccumulator_CountsAndDivides) {
    BakeVolumePathSample good;
    good.direct.coefficients[0] = Vec3(4.0f, 0.0f, 0.0f);
    good.gathered.coefficients[0] = Vec3(7.0f, 0.0f, 0.0f);
    good.skyVisibility = Vec3(0.0f, 0.0f, 1.0f);
    BakeVolumePathSample buried;
    buried.backface = BakeBackfaceHit::First;
    BakeVolumeAccumulator point;
    CHECK(point.IsInvalid());
    for (uint32 index = 0; index < 10; ++index) {
        point.hemispheres[0].Add(index < 6 ? buried : good);
        point.hemispheres[1].Add(BakeVolumePathSample{});
    }

    // 스무 표본에서 여섯이 뒷면이면 꼭 3 / 10이라 아직 유효하다.
    CHECK(!point.IsInvalid());
    const VolumeLightmapSample sample = point.Resolve();
    CHECK(sample.shCoefficients[0].x == 4.0f * 4.0f / 10.0f + 7.0f);
    CHECK(sample.skyBentNormal.z == 1.0f);
    CHECK(sample.directionalLightShadowing == 1.0f);
    point.hemispheres[1].backfaceCount = 1;
    CHECK(point.IsInvalid());

    // 쓸 수 없는 표본은 통째로 버리고 센다.
    BakeVolumeHemisphere hemisphere;
    hemisphere.Add(good);
    const BakeVolumeSh before = hemisphere.gathered;
    BakeVolumePathSample bad = good;
    bad.isValid = false;
    hemisphere.Add(bad);
    bad = good;
    bad.gathered.coefficients[8].y = platform::PlatformMath::Infinity<float>();
    hemisphere.Add(bad);
    // 표본은 유한해도 합이 넘친다.
    bad = good;
    bad.direct.coefficients[3].z = NumericLimits<float>::Max();
    hemisphere.Add(bad);
    hemisphere.Add(bad);
    CHECK(hemisphere.sampleCount == 2);
    CHECK(hemisphere.rejectedCount == 3);
    CHECK(hemisphere.FinishedSamples() == 5);
    CHECK(hemisphere.gathered.coefficients[0].x == before.coefficients[0].x * 2.0f);
}

} // namespace rocks::ignis::test::bake_volume_sampler_tests_file
