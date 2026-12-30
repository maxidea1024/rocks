// 하늘 광선 시험(Docs/Design/Ignis 14.12.5·14.12.8절): 근평면, 블렌드 모드마다의 합성, 겹친 층과
// 나누는 변, 보이는 표면의 배율·앞뒷면·그림자, 빛을 받는 벽의 반사광을 해석 값과 비교하고, 전수
// 교차와 CPU 백엔드(스레드 여럿·없음)의 결과가 bit까지 같은지 본다.
#include "../../IgnisCore/Tests/BakeTraceTestScene.h"
#include "BakePlueckerQuery.h"

#include <Base/InitializerList.h>
#include <Core/CancelToken.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <IgnisCore/Backend/BakeMemoryBudget.h>
#include <IgnisCore/Estimate/BakeLighting.h>
#include <IgnisCore/Estimate/DeterministicBody.h>
#include <IgnisCore/Sky/TraceBakeSky.h>
#include <IgnisCpu/MakeCpuBackend.h>
#include <Platform/Memory.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>
#include <math.h>
#include <stdio.h>

namespace rocks::ignis::test::sky_capture_backend_tests_file {

namespace {

constexpr float Pi = 3.14159265f;
constexpr uint32 WorkerCount = 3;
constexpr float WallDistance = 200.0f;
constexpr float WallHalfSize = 100.0f;
constexpr float RelativeTolerance = 1.0e-3f;
constexpr uint32 SkyFlags =
    BakeTraceTestScene::DefaultFlags | BakeInstanceFlagBit(BakeInstanceFlags::SkyCapture);

// 거리와 무관한 매질이다. 값을 견주기 쉽게 한다.
class ConstantMedium final : public BakeSkyMedium {
public:
    ConstantMedium() noexcept = default;

    ConstantMedium(const Vec3& scattering, float transmittance) noexcept {
        sample_.scattering = scattering;
        sample_.transmittance = Vec3(transmittance, transmittance, transmittance);
    }

    BakeMediumSample Evaluate(const Vec3&, float) const noexcept override {
        return sample_;
    }

private:
    BakeMediumSample sample_;
};

// 받은 인자를 그대로 값으로 돌려주는 매질이다(방향과 거리를 확인한다).
class EchoMedium final : public BakeSkyMedium {
public:
    BakeMediumSample Evaluate(const Vec3& direction, float distance) const noexcept override {
        BakeMediumSample out;
        out.scattering = Vec3(distance, direction.x, direction.y);
        return out;
    }
};

// 조합 하나를 하늘로 다루는 매질이다.
class BackdropMedium final : public BakeSkyMedium {
public:
    explicit BackdropMedium(uint32 combo) noexcept : combo_(combo) {
    }

    BakeMediumSample Evaluate(const Vec3&, float) const noexcept override {
        return {};
    }

    bool IsBackdrop(uint32 materialCombo) const noexcept override {
        return materialCombo == combo_;
    }

private:
    uint32 combo_;
};

bool NearColor(const Vec3& value, const Vec3& expected) noexcept {
    const auto near = [](float a, float b) noexcept {
        return math::Abs(a - b) <= RelativeTolerance * math::Max(1.0f, math::Abs(b));
    };
    const bool same =
        near(value.x, expected.x) && near(value.y, expected.y) && near(value.z, expected.z);
    if (!same) {
        printf("  value (%g, %g, %g), expected (%g, %g, %g)\n", static_cast<double>(value.x),
               static_cast<double>(value.y), static_cast<double>(value.z),
               static_cast<double>(expected.x), static_cast<double>(expected.y),
               static_cast<double>(expected.z));
    }

    return same;
}

bool SameSample(const BakeSkySample& a, const BakeSkySample& b) noexcept {
    return platform::MemoryCompare(&a.radiance, &b.radiance, sizeof(Vec3)) == 0 &&
           platform::MemoryCompare(&a.transmittance, &b.transmittance, sizeof(Vec3)) == 0 &&
           a.overflowRays == b.overflowRays && a.isValid == b.isValid &&
           a.backdrop.instance == b.backdrop.instance &&
           a.backdrop.triangle == b.backdrop.triangle &&
           a.backdrop.materialCombo == b.backdrop.materialCombo &&
           a.backdrop.weightB == b.backdrop.weightB && a.backdrop.weightC == b.backdrop.weightC &&
           a.backdrop.isFront == b.backdrop.isFront;
}

// 하늘 광선을 세 가지(Embree와 같은 식의 전수 교차, 스레드 없는 CPU 백엔드, 스레드 여럿인 CPU
// 백엔드)로 쏘고 결과의 bit가 같은지 본다.
class SkyRig {
public:
    SkyRig() noexcept : builder_(allocator_), scheduler_(allocator_), budget_(uint64{1} << 30) {
        WorkerSchedulerConfig config;
        config.workerCount = WorkerCount;
        CHECK(static_cast<bool>(scheduler_.Start(config)));
        builder_.Scene().settings.maxBounces = 2;
    }

    BakeTraceTestScene& Builder() noexcept {
        return builder_;
    }

    // +X 쪽 distance에서 원점을 보는 사각형이다.
    uint32 AddWall(const BakeTestMaterial& material, float distance = WallDistance,
                   uint32 flags = SkyFlags) noexcept {
        return builder_.AddQuad(Vec3(distance, 0.0f, 0.0f), Vec3::UnitZ() * WallHalfSize,
                                Vec3::UnitY() * WallHalfSize, builder_.AddMaterial(material),
                                flags);
    }

    // 원점에서 +X로 쏜다. y·z는 닿을 자리를 옮긴다.
    static BakeSkyRay Forward(float y = 0.125f, float z = 0.25f) noexcept {
        BakeSkyRay ray;
        ray.ray.origin = Vec3(0.0f, y, z);
        ray.ray.direction = Vec3::UnitX();
        ray.ray.maxDistance = BakeInfiniteDistance;
        ray.seed = 11;
        return ray;
    }

    BakeSkySample Trace(const BakeSkyRay& ray, const BakeSkyMedium& medium) noexcept {
        BakeSkySample out;
        CHECK(TraceAll(Span<const BakeSkyRay>(&ray, 1), medium, Span<BakeSkySample>(&out, 1)));
        return out;
    }

    BakeSkySample Trace(const BakeSkyRay& ray) noexcept {
        return Trace(ray, ConstantMedium());
    }

    bool TraceAll(Span<const BakeSkyRay> rays, const BakeSkyMedium& medium,
                  Span<BakeSkySample> samples) noexcept {
        if (!builder_.IsReady() || rays.Size() != samples.Size()) {
            return false;
        }

        auto trace = BakeTraceScene::TryMake(builder_.Scene(), allocator_);
        auto lighting = BakeLighting::TryMake(builder_.Scene(), allocator_);
        if (!trace || !lighting) {
            return false;
        }

        const BakePlueckerQuery query(trace.Value(), allocator_);
        if (!query.IsReady()) {
            return false;
        }

        RunDeterministicBody([&]() noexcept {
            for (usize index = 0; index < rays.Size(); ++index) {
                samples[index] =
                    TraceBakeSky(trace.Value(), lighting.Value(), query, medium, rays[index]);
            }
        });
        return MatchesCpu(rays, medium, samples, nullptr) &&
               MatchesCpu(rays, medium, samples, &scheduler_);
    }

    Result<UniquePtr<BakeBackend>> MakeCpu(WorkerScheduler* scheduler) noexcept {
        return MakeCpuBackend({.scheduler = scheduler, .budget = &budget_}, allocator_);
    }

private:
    bool MatchesCpu(Span<const BakeSkyRay> rays, const BakeSkyMedium& medium,
                    Span<const BakeSkySample> expected, WorkerScheduler* scheduler) noexcept {
        auto backend = MakeCpu(scheduler);
        Array<BakeSkySample> samples(allocator_);
        if (!backend || !samples.TryResize(rays.Size()) ||
            !backend.Value()->Prepare(builder_.Scene(), {}) ||
            !backend.Value()->CaptureSky(rays, medium, samples.View(), {})) {
            return false;
        }

        for (usize index = 0; index < rays.Size(); ++index) {
            if (!SameSample(samples[index], expected[index])) {
                printf("  ray %zu differs from the reference\n", index);
                return false;
            }
        }

        return true;
    }

    SystemAllocator allocator_;
    BakeTraceTestScene builder_;
    WorkerScheduler scheduler_;
    BakeMemoryBudget budget_;
};

BakeTestMaterial Glowing(const Vec3& emissive) noexcept {
    BakeTestMaterial material;
    material.emissive = emissive;
    return material;
}

} // namespace

// 근평면: 문턱보다 가까운 표면은 지나가고 그 뒤의 표면이 보인다. 남은 투과는 불투명이면 0이다.
TEST(BakeSkyCaptureBackend_NearPlane) {
    SkyRig rig;
    const Vec3 nearColor(1.0f, 2.0f, 3.0f);
    const Vec3 farColor(4.0f, 5.0f, 6.0f);
    (void)rig.AddWall(Glowing(nearColor), 100.0f);
    (void)rig.AddWall(Glowing(farColor), WallDistance);

    BakeSkyRay ray = SkyRig::Forward();
    ray.ray.minDistance = 99.0f;
    BakeSkySample sample = rig.Trace(ray);
    CHECK(NearColor(sample.radiance, nearColor));
    CHECK(NearColor(sample.transmittance, Vec3()));

    ray.ray.minDistance = 101.0f;
    CHECK(NearColor(rig.Trace(ray).radiance, farColor));

    ray.ray.minDistance = WallDistance + 1.0f;
    sample = rig.Trace(ray);
    CHECK(NearColor(sample.radiance, Vec3()));
    CHECK(NearColor(sample.transmittance, Vec3(1.0f, 1.0f, 1.0f)));
}

// 매질은 닿은 거리·방향을 받고, 표면 휘도는 (S + V × 휘도)로 덮인다.
TEST(BakeSkyCaptureBackend_Medium) {
    SkyRig rig;
    (void)rig.Builder().AddMaterial({});
    const Vec3 color(4.0f, 5.0f, 6.0f);
    (void)rig.AddWall(Glowing(color));
    const Vec3 scattering(0.5f, 0.25f, 0.125f);
    CHECK(NearColor(rig.Trace(SkyRig::Forward(), ConstantMedium(scattering, 0.5f)).radiance,
                    scattering + color * 0.5f));
    CHECK(NearColor(rig.Trace(SkyRig::Forward(), EchoMedium()).radiance,
                    color + Vec3(WallDistance, 1.0f, 0.0f)));
}

// 하늘로 다루는 조합에 닿으면 값 대신 자리를 알려 준다. 앞의 반투명 층은 그대로 쌓인다.
TEST(BakeSkyCaptureBackend_Backdrop) {
    constexpr float Opacity = 0.25f;
    const Vec3 color(4.0f, 5.0f, 6.0f);
    SkyRig rig;
    BakeTestMaterial glass = Glowing(color);
    glass.blendMode = BakeBlendMode::Translucent;
    glass.opacity = Opacity;
    const uint32 glassInstance = rig.AddWall(glass, WallDistance * 0.5f);
    const uint32 wall = rig.AddWall(Glowing(color));
    REQUIRE(glassInstance != wall);
    const BakeSkyRay ray = SkyRig::Forward();

    // 조합 번호는 재질을 더한 순서다.
    const BakeSkySample plain = rig.Trace(ray, BackdropMedium(2));
    CHECK((!plain.backdrop.IsHit() && NearColor(plain.transmittance, Vec3())));
    CHECK(NearColor(plain.radiance, color));

    const BakeSkySample sky = rig.Trace(ray, BackdropMedium(1));
    CHECK(NearColor(sky.radiance, color * Opacity));
    CHECK(NearColor(sky.transmittance, Vec3(1.0f, 1.0f, 1.0f) * (1.0f - Opacity)));
    REQUIRE(sky.backdrop.IsHit());
    CHECK((sky.backdrop.instance == wall && sky.backdrop.materialCombo == 1));
    CHECK(sky.backdrop.isFront);
    const float weightA = 1.0f - sky.backdrop.weightB - sky.backdrop.weightC;
    CHECK((weightA >= 0.0f && sky.backdrop.weightB >= 0.0f && sky.backdrop.weightC >= 0.0f));

    // 반투명 층은 하늘로 다루지 않는다.
    const BakeSkySample layer = rig.Trace(ray, BackdropMedium(0));
    CHECK((!layer.backdrop.IsHit() && NearColor(layer.radiance, color)));
}

// 14.12.5절 합성 테이블: 블렌드 모드마다 더하는 값과 배경 가중이다.
TEST(BakeSkyCaptureBackend_BlendModes) {
    constexpr float Opacity = 0.25f;
    constexpr float Through = 0.5f;
    const Vec3 emissive(1.0f, 2.0f, 4.0f);
    const Vec3 tint(0.5f, 0.75f, 1.0f);
    const Vec3 scattering(0.5f, 0.25f, 0.125f);
    const Vec3 white(1.0f, 1.0f, 1.0f);
    struct Case {
        BakeBlendMode mode;
        Vec3 radiance;
        Vec3 background;
    };

    const Case cases[] = {
        {BakeBlendMode::Translucent, (scattering + emissive * Through) * Opacity,
         white * (1.0f - Opacity)},
        {BakeBlendMode::TranslucentColoredTransmittance,
         (scattering + emissive * Through) * Opacity, white * (1.0f - Opacity)},
        {BakeBlendMode::AlphaComposite, scattering * Opacity + emissive * Through,
         white * (1.0f - Opacity)},
        {BakeBlendMode::Additive, emissive * (Opacity * Through), white},
        {BakeBlendMode::Modulate, Vec3(), tint},
        {BakeBlendMode::AlphaHoldout, Vec3(), white * (1.0f - Opacity)},
    };
    for (const Case& test : cases) {
        SkyRig rig;
        BakeTestMaterial glass = Glowing(emissive);
        glass.blendMode = test.mode;
        glass.opacity = Opacity;
        glass.transmission = tint;
        (void)rig.AddWall(glass);
        const BakeSkySample sample =
            rig.Trace(SkyRig::Forward(), ConstantMedium(scattering, Through));
        printf("  blend mode %u\n", static_cast<uint32>(test.mode));
        CHECK(NearColor(sample.radiance, test.radiance));
        CHECK(NearColor(sample.transmittance, test.background));
    }
}

// 층 열 장은 (1 − a)^10만 남기고, 층을 지난 벽은 남은 몫만큼 보인다.
TEST(BakeSkyCaptureBackend_ManyLayers) {
    constexpr uint32 LayerCount = 10;
    constexpr float Opacity = 0.25f;
    SkyRig rig;
    BakeTestMaterial glass = Glowing(Vec3(1.0f, 1.0f, 1.0f));
    glass.blendMode = BakeBlendMode::Translucent;
    glass.opacity = Opacity;
    float expected = 0.0f;
    float remaining = 1.0f;
    for (uint32 layer = 0; layer < LayerCount; ++layer) {
        (void)rig.AddWall(glass, 100.0f + static_cast<float>(layer));
        expected += remaining * Opacity;
        remaining *= 1.0f - Opacity;
    }

    BakeSkySample sample = rig.Trace(SkyRig::Forward());
    CHECK(NearColor(sample.radiance, Vec3(expected, expected, expected)));
    CHECK(NearColor(sample.transmittance, Vec3(remaining, remaining, remaining)));

    (void)rig.AddWall(Glowing(Vec3(8.0f, 0.0f, 0.0f)));
    sample = rig.Trace(SkyRig::Forward());
    CHECK(NearColor(sample.radiance, Vec3(expected + remaining * 8.0f, expected, expected)));
    CHECK(NearColor(sample.transmittance, Vec3()));
    CHECK(sample.overflowRays == 0);
}

// 층이 상한을 넘으면 뒤를 막고 센다.
TEST(BakeSkyCaptureBackend_LayerLimit) {
    SkyRig rig;
    BakeTestMaterial clear;
    clear.blendMode = BakeBlendMode::Additive;
    const uint32 material = rig.Builder().AddMaterial(clear);
    for (uint32 layer = 0; layer <= BakeMaxSkyLayers; ++layer) {
        (void)rig.Builder().AddQuad(Vec3(10.0f + static_cast<float>(layer), 0.0f, 0.0f),
                                    Vec3::UnitZ() * WallHalfSize, Vec3::UnitY() * WallHalfSize,
                                    material, SkyFlags);
    }

    BakeSkyRay ray = SkyRig::Forward();
    BakeSkySample sample = rig.Trace(ray);
    CHECK(sample.overflowRays == 1);
    CHECK(NearColor(sample.transmittance, Vec3()));

    // 첫 층을 근평면으로 자르면 꼭 상한이다.
    ray.ray.minDistance = 10.5f;
    sample = rig.Trace(ray);
    CHECK(sample.overflowRays == 0);
    CHECK(NearColor(sample.transmittance, Vec3(1.0f, 1.0f, 1.0f)));
}

// 벽과 같은 거리에 붙은 유리는 만든 순서와 관계없이 벽 앞에 보인다.
TEST(BakeSkyCaptureBackend_GlassOnWall) {
    constexpr float Opacity = 0.5f;
    BakeTestMaterial glass = Glowing(Vec3(0.0f, 2.0f, 0.0f));
    glass.blendMode = BakeBlendMode::Translucent;
    glass.opacity = Opacity;
    const BakeTestMaterial wall = Glowing(Vec3(4.0f, 0.0f, 0.0f));
    for (uint32 order = 0; order < 2; ++order) {
        SkyRig rig;
        (void)rig.AddWall(order == 0 ? glass : wall);
        (void)rig.AddWall(order == 0 ? wall : glass);
        CHECK(NearColor(rig.Trace(SkyRig::Forward()).radiance, Vec3(2.0f, 1.0f, 0.0f)));
    }
}

// 두 삼각형이 나누는 대각선을 지나도 한 층이다.
TEST(BakeSkyCaptureBackend_SharedEdge) {
    constexpr float Opacity = 0.5f;
    SkyRig rig;
    BakeTestMaterial glass = Glowing(Vec3(2.0f, 2.0f, 2.0f));
    glass.blendMode = BakeBlendMode::Translucent;
    glass.opacity = Opacity;
    (void)rig.AddWall(glass);
    const BakeSkySample sample = rig.Trace(SkyRig::Forward(16.0f, 16.0f));
    CHECK(NearColor(sample.radiance, Vec3(1.0f, 1.0f, 1.0f)));
    CHECK(NearColor(sample.transmittance, Vec3(Opacity, Opacity, Opacity)));
}

// 보이는 규칙: SkyCapture가 없으면 지나가고, 그림자를 끈 표면도 보이고, 한면의 뒷면은 지나가고,
// 마스크는 clip으로 정하고, LOD 0만 보인다.
TEST(BakeSkyCaptureBackend_Visibility) {
    constexpr uint32 SkyOnly = BakeInstanceFlagBit(BakeInstanceFlags::SkyCapture);
    const Vec3 color(1.0f, 2.0f, 3.0f);
    {
        SkyRig rig;
        (void)rig.AddWall(Glowing(color), WallDistance, BakeTraceTestScene::DefaultFlags);
        CHECK(NearColor(rig.Trace(SkyRig::Forward()).radiance, Vec3()));
    }

    {
        SkyRig rig;
        const uint32 wall = rig.AddWall(Glowing(color), WallDistance, SkyOnly);
        CHECK(NearColor(rig.Trace(SkyRig::Forward()).radiance, color));
        rig.Builder().Scene().instances[wall].lod = 1;
        CHECK(NearColor(rig.Trace(SkyRig::Forward()).radiance, Vec3()));
    }

    for (const bool isTwoSided : {false, true}) {
        SkyRig rig;
        BakeTestMaterial material = Glowing(color);
        material.twoSided = isTwoSided;
        (void)rig.Builder().AddQuad(Vec3(WallDistance, 0.0f, 0.0f), Vec3::UnitY() * WallHalfSize,
                                    Vec3::UnitZ() * WallHalfSize,
                                    rig.Builder().AddMaterial(material), SkyFlags);
        CHECK(NearColor(rig.Trace(SkyRig::Forward()).radiance, isTwoSided ? color : Vec3()));
    }

    for (const float opacity : {0.25f, 0.75f}) {
        SkyRig rig;
        BakeTestMaterial material = Glowing(color);
        material.blendMode = BakeBlendMode::Masked;
        material.opacity = opacity;
        (void)rig.AddWall(material);
        CHECK(NearColor(rig.Trace(SkyRig::Forward()).radiance, opacity > 0.5f ? color : Vec3()));
    }
}

// 굽기용 배율과 발광 스위치는 보이는 표면을 바꾸지 않는다. maxRayDistance도 첫 광선과 무관하다.
TEST(BakeSkyCaptureBackend_BakeOnlyValues) {
    const Vec3 color(1.0f, 2.0f, 3.0f);
    for (const BakeBlendMode mode : {BakeBlendMode::Opaque, BakeBlendMode::Additive}) {
        SkyRig rig;
        BakeTestMaterial material = Glowing(color);
        material.blendMode = mode;
        const uint32 wall = rig.AddWall(material);
        BakeScene& scene = rig.Builder().Scene();
        scene.instances[wall].diffuseBoost = 0.0f;
        scene.instances[wall].emissiveBoost = 0.0f;
        scene.instances[wall].flags &=
            ~BakeInstanceFlagBit(BakeInstanceFlags::UseEmissiveForStaticLighting);
        scene.materialSurfaces[0].diffuseBoost = 0.0f;
        scene.materialSurfaces[0].emissiveBoost = 0.0f;
        scene.settings.maxRayDistance = 1.0f;
        CHECK(NearColor(rig.Trace(SkyRig::Forward()).radiance, color));
    }
}

// 빛을 받는 벽: albedo × 조도 × cos / π. 간접 배율과 배율은 직접광을 바꾸지 않는다. 하늘에 보이지
// 않는 가림막도 그림자를 만든다. isEmissiveOnly면 반사가 없다.
TEST(BakeSkyCaptureBackend_LitWall) {
    constexpr float Brightness = 10.0f;
    const Vec3 albedo(0.75f, 0.5f, 0.25f);
    const Vec3 emissive(0.0f, 0.0f, 1.0f);
    SkyRig rig;
    BakeTestMaterial material = Glowing(emissive);
    material.albedo = albedo;
    const uint32 wall = rig.AddWall(material);
    BakeLight& sun = rig.Builder().AddLight(BakeLightType::Directional);
    sun.direction = Vec3(1.0f, 0.0f, -1.0f).NormalizedOr(Vec3::UnitX());
    sun.brightness = Brightness;
    sun.mobility = BakeLightMobility::Static;
    sun.indirectLightingIntensity = 7.0f;
    const float cosine = sun.direction.x;
    const Vec3 lit = albedo * (Brightness * cosine / Pi);
    CHECK(NearColor(rig.Trace(SkyRig::Forward()).radiance, emissive + lit));

    rig.Builder().Scene().instances[wall].diffuseBoost = 0.0f;
    rig.Builder().Scene().materialSurfaces[0].diffuseBoost = 0.5f;
    CHECK(NearColor(rig.Trace(SkyRig::Forward()).radiance, emissive + lit));

    BakeSkyRay ray = SkyRig::Forward();
    ray.isEmissiveOnly = true;
    CHECK(NearColor(rig.Trace(ray).radiance, emissive));

    // 벽에서 50 cm 앞, 햇빛 길의 가림막이다.
    BakeTestMaterial blocker = Glowing(Vec3(9.0f, 9.0f, 9.0f));
    blocker.twoSided = true;
    (void)rig.Builder().AddQuad(
        Vec3(WallDistance - 50.0f, 0.0f, 50.0f), Vec3::UnitZ() * 20.0f, Vec3::UnitY() * 20.0f,
        rig.Builder().AddMaterial(blocker),
        BakeTraceTestScene::DefaultFlags &
            ~BakeInstanceFlagBit(BakeInstanceFlags::UseEmissiveForStaticLighting));
    CHECK(NearColor(rig.Trace(SkyRig::Forward()).radiance, emissive));
}

// 방 안에서 여러 방향으로 쏘아 반사와 층이 섞인 값도 세 백엔드가 같다. 표본열이 다르면 값이 다르다.
TEST(BakeSkyCaptureBackend_ManyRaysMatch) {
    constexpr uint32 RayCount = 256;
    SkyRig rig;
    BakeTestMaterial wall;
    wall.albedo = Vec3(0.75f, 0.5f, 0.25f);
    wall.emissive = Vec3(0.125f, 0.0f, 0.25f);
    rig.Builder().AddRoom(Vec3(), WallDistance, rig.Builder().AddMaterial(wall), SkyFlags);
    BakeTestMaterial glass = Glowing(Vec3(0.5f, 0.5f, 0.0f));
    glass.blendMode = BakeBlendMode::Translucent;
    glass.opacity = 0.5f;
    glass.transmission = Vec3(0.5f, 0.75f, 1.0f);
    glass.twoSided = true;
    (void)rig.AddWall(glass, 100.0f);
    BakeLight& light = rig.Builder().AddLight(BakeLightType::Point);
    light.position = Vec3(20.0f, 10.0f, 60.0f);
    light.attenuationRadius = 1000.0f;
    light.brightness = 10000.0f;

    BakeSkyRay rays[RayCount];
    BakeSkySample samples[RayCount];
    for (uint32 index = 0; index < RayCount; ++index) {
        const float turn = static_cast<float>(index);
        BakeSkyRay& ray = rays[index];
        ray = SkyRig::Forward();
        ray.ray.direction =
            Vec3(cosf(turn), sinf(turn), cosf(turn * 0.37f)).NormalizedOr(Vec3::UnitX());
        ray.sampleIndex = index;
    }

    REQUIRE(rig.TraceAll(Span<const BakeSkyRay>(rays, RayCount),
                         ConstantMedium(Vec3(0.1f, 0.2f, 0.3f), 0.5f),
                         Span<BakeSkySample>(samples, RayCount)));
    for (const BakeSkySample& sample : samples) {
        CHECK(sample.isValid);
        CHECK(NearColor(sample.transmittance, Vec3()));
        CHECK(sample.radiance.x > 0.0f);
    }

    BakeSkyRay other = rays[0];
    ++other.sampleIndex;
    CHECK(!SameSample(rig.Trace(rays[0]), rig.Trace(other)));
}

// 계약: 길이가 다르거나 상한을 넘으면 InvalidArgument, 취소하면 Cancelled, 준비 전이면 실패다.
TEST(BakeSkyCaptureBackend_Contract) {
    SkyRig rig;
    (void)rig.AddWall(Glowing(Vec3(1.0f, 1.0f, 1.0f)));
    auto backend = rig.MakeCpu(nullptr);
    REQUIRE(static_cast<bool>(backend));
    const BakeSkyRay ray = SkyRig::Forward();
    BakeSkySample samples[2];
    const ConstantMedium medium;
    const Span<const BakeSkyRay> rays(&ray, 1);
    CHECK(!backend.Value()->CaptureSky(rays, medium, Span<BakeSkySample>(samples, 1), {}));
    REQUIRE(backend.Value()->Prepare(rig.Builder().Scene(), {}).IsOk());

    auto wrong = backend.Value()->CaptureSky(rays, medium, Span<BakeSkySample>(samples, 2), {});
    REQUIRE(!wrong);
    CHECK(wrong.Error() == ErrorCode::InvalidArgument);

    SystemAllocator allocator;
    auto source = CancelSource::Create(allocator);
    REQUIRE(static_cast<bool>(source));
    source.Value().Cancel();
    auto cancelled = backend.Value()->CaptureSky(rays, medium, Span<BakeSkySample>(samples, 1),
                                                 source.Value().Token());
    REQUIRE(!cancelled);
    CHECK(cancelled.Error() == ErrorCode::Cancelled);
    CHECK(backend.Value()->CaptureSky(rays, medium, Span<BakeSkySample>(samples, 1), {}).IsOk());
}

} // namespace rocks::ignis::test::sky_capture_backend_tests_file
