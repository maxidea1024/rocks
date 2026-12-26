#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <RenderData/RenderLightDesc.h>
#include <Renderer/ShadowSetup.h>
#include <Renderer/TranslucentShadows.h>
#include <ShaderCore/ShaderParameterTypes.h>
#include <TestSupport/Test.h>

// TLV6c1 물체별 반투명 그림자 CPU 설정 시험이다(Docs/Design/Renderer 52.12절): 투영
// 맞춤(directional 직교·local 원근·가까운 광원 밀기 — 구가 안쪽 사각형 안), 해상도(UE 불투명 크기
// 2^(⌈log2⌉ − 1) ÷ 2· atlas 상한·fade 0), atlas 배치(겹침 없음·큰 타일 먼저·넘침), GPU 데이터 행과
// CPU 투영 일치, Fourier 계수 왕복(깊이 1의 투과 = 층 투과 곱, 층 사이 ringing 허용 안).
using namespace rocks;

namespace translucent_shadows_tests_file {

using render::RenderLightDesc;
using render::ShadowSettings;
using render::TranslucentShadowSetup;

namespace {

constexpr double Tolerance = 1e-9;

SystemAllocator& Allocator_() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

bool Near(double a, double b, double tolerance = Tolerance) noexcept {
    return math::Abs(a - b) <= tolerance;
}

RenderLightDesc Sun() noexcept {
    RenderLightDesc light;
    light.kind = render::RenderLightKind::Directional;
    light.direction = Vec3d(-0.4, 0.2, 0.8).TryNormalize().Value();
    light.color = Vec3d(3.0, 2.0, 1.0);
    light.castShadows = true;
    light.castTranslucentShadows = true;
    return light;
}

RenderLightDesc PointLight(const Vec3d& position) noexcept {
    RenderLightDesc light;
    light.kind = render::RenderLightKind::Point;
    light.position = position;
    light.attenuationRadius = 2000.0;
    light.castShadows = true;
    light.castTranslucentShadows = true;
    return light;
}

// 구 표면의 점들(축 여섯 + 대각 여덟 + 고른 위도·경도)이다.
template <typename Visit>
void ForSpherePoints(const Vec3d& center, double radius, Visit visit) {
    for (int latitude = 0; latitude <= 12; ++latitude) {
        const double theta = 3.14159265358979323846 * latitude / 12.0;
        for (int longitude = 0; longitude < 24; ++longitude) {
            const double phi = 2.0 * 3.14159265358979323846 * longitude / 24.0;
            visit(center + Vec3d(math::Sin(theta) * math::Cos(phi),
                                 math::Sin(theta) * math::Sin(phi), math::Cos(theta)) *
                               radius);
        }
    }
}

bool Orthonormal(const TranslucentShadowSetup& setup) noexcept {
    return Near(Dot(setup.axisX, setup.axisX), 1.0, 1e-12) &&
           Near(Dot(setup.axisY, setup.axisY), 1.0, 1e-12) &&
           Near(Dot(setup.axisZ, setup.axisZ), 1.0, 1e-12) &&
           Near(Dot(setup.axisX, setup.axisY), 0.0, 1e-12) &&
           Near(Dot(setup.axisX, setup.axisZ), 0.0, 1e-12) &&
           Near(Dot(setup.axisY, setup.axisZ), 0.0, 1e-12);
}

} // namespace

TEST(TranslucentShadows_DirectionalProjectionFitsSphere) {
    const RenderLightDesc sun = Sun();
    const Vec3d center(100.0, 200.0, 300.0);
    TranslucentShadowSetup setup;
    REQUIRE(render::MakeTranslucentShadowProjection(sun, center, 50.0, setup));
    CHECK(setup.orthographic && Orthonormal(setup));
    CHECK(Near(Dot(setup.axisZ, -sun.direction), 1.0, 1e-12));
    CHECK(Near(setup.minSubjectZ, -50.0) && Near(setup.maxSubjectZ, 50.0));
    const auto middle = render::TranslucentShadowProject(setup, center);
    CHECK(middle.valid && Near(middle.x, 0.0) && Near(middle.y, 0.0) && Near(middle.depth, 0.5));
    // 광원 쪽 끝은 깊이 0, 반대쪽은 1, 옆 끝은 안쪽 사각형 가장자리다.
    CHECK(Near(render::TranslucentShadowProject(setup, center + sun.direction * 50.0).depth, 0.0));
    CHECK(Near(render::TranslucentShadowProject(setup, center - sun.direction * 50.0).depth, 1.0));
    CHECK(Near(render::TranslucentShadowProject(setup, center + setup.axisX * 50.0).x, 1.0));
    bool inside = true;
    ForSpherePoints(center, 50.0, [&](const Vec3d& point) {
        const auto projected = render::TranslucentShadowProject(setup, point);
        inside = inside && math::Abs(projected.x) <= 1.0 + 1e-9 &&
                 math::Abs(projected.y) <= 1.0 + 1e-9 && projected.depth >= -1e-9 &&
                 projected.depth <= 1.0 + 1e-9;
    });
    CHECK(inside);
    TranslucentShadowSetup none;
    CHECK(!render::MakeTranslucentShadowProjection(sun, center, 0.0, none));
}

TEST(TranslucentShadows_LocalProjectionFitsSphere) {
    const RenderLightDesc light = PointLight(Vec3d(0.0, 0.0, 0.0));
    const Vec3d center(500.0, 0.0, 0.0);
    TranslucentShadowSetup setup;
    REQUIRE(render::MakeTranslucentShadowProjection(light, center, 100.0, setup));
    CHECK(!setup.orthographic && Orthonormal(setup));
    CHECK(Near(setup.axisZ.x, 1.0, 1e-12));
    // UE 실루엣 반지름 R ÷ √((d − R)(d + R)).
    CHECK(Near(setup.cotHalfFov, math::Sqrt(400.0 * 600.0) / 100.0));
    CHECK(Near(setup.minSubjectZ, 400.0) && Near(setup.maxSubjectZ, 600.0));
    CHECK(Near(render::TranslucentShadowProject(setup, center).depth, 0.5));
    bool inside = true;
    ForSpherePoints(center, 100.0, [&](const Vec3d& point) {
        const auto projected = render::TranslucentShadowProject(setup, point);
        inside = inside && projected.valid && math::Abs(projected.x) <= 1.0 + 1e-9 &&
                 math::Abs(projected.y) <= 1.0 + 1e-9;
    });
    CHECK(inside);

    // 광원이 1.1·R 안이면 광원을 중심에서 1.1·R 뒤로 밀고 실루엣 1이다.
    const RenderLightDesc close = PointLight(center + Vec3d(0.0, 50.0, 0.0));
    TranslucentShadowSetup pushed;
    REQUIRE(render::MakeTranslucentShadowProjection(close, center, 100.0, pushed));
    CHECK(Near((pushed.origin - center).Length(), 110.0, 1e-9));
    CHECK(Near(pushed.cotHalfFov, 1.0) && Near(pushed.minSubjectZ, 10.0) &&
          Near(pushed.maxSubjectZ, 210.0));
    CHECK(Near(Dot(pushed.axisZ, Vec3d(0.0, -1.0, 0.0)), 1.0, 1e-12));
}

TEST(TranslucentShadows_ResolutionMatchesUe) {
    const ShadowSettings settings;
    // 보정 300 → 2^(⌈log2 300⌉ − 1) = 256 → ÷ 2 = 128, fade 1.
    const auto medium = render::ComputeTranslucentShadowResolution(300.0 / settings.texelsPerPixel,
                                                                   1.0f, 1024, settings);
    CHECK(medium.innerResolution == 128 && medium.fadeAlpha == 1.0f);
    // 정확히 256이면 ⌈log2⌉ = 8 → 128 → 64(UE 1 << (CeilLogTwo − 1)).
    const auto exact = render::ComputeTranslucentShadowResolution(256.0 / settings.texelsPerPixel,
                                                                  1.0f, 1024, settings);
    CHECK(exact.innerResolution == 64);
    // 상한 2048 − 8 → 1024 → 512, atlas 256이면 256 − 8로 자른다.
    const auto large = render::ComputeTranslucentShadowResolution(1.0e6, 1.0f, 1024, settings);
    CHECK(large.innerResolution == 512);
    const auto clipped = render::ComputeTranslucentShadowResolution(1.0e6, 1.0f, 256, settings);
    CHECK(clipped.innerResolution == 248);
    // minResolution 이하는 fade 0 — 그림자 없음.
    const auto tiny = render::ComputeTranslucentShadowResolution(1.0, 1.0f, 1024, settings);
    CHECK(tiny.innerResolution == 0 && tiny.fadeAlpha == 0.0f);
    // 배율 0.5(상한 뒤): 300 × 0.5 = 150 → 128 → 64.
    const auto scaled = render::ComputeTranslucentShadowResolution(300.0 / settings.texelsPerPixel,
                                                                   0.5f, 1024, settings);
    CHECK(scaled.innerResolution == 64);
}

TEST(TranslucentShadows_AtlasPackingNoOverlapAndOverflow) {
    TranslucentShadowSetup shadows[18];
    for (uint32 index = 0; index < 18; ++index) {
        // 마지막 둘은 작은 타일(먼저 놓이는 큰 타일 뒤로 간다).
        shadows[index].innerResolution = index >= 16 ? 56u : 120u;
        shadows[index].instanceRow = index;
    }

    auto packed = render::PackTranslucentShadowAtlases(
        Allocator_(), Span<TranslucentShadowSetup>(shadows, 18), 256);
    REQUIRE(packed);
    CHECK(packed.Value() == render::TranslucentShadowMaxAtlases);
    uint32 placed = 0;
    for (uint32 a = 0; a < 18; ++a) {
        const TranslucentShadowSetup& first = shadows[a];
        CHECK(first.tileResolution == first.innerResolution + 2 * render::ShadowBorder);
        if (!first.placed) {
            continue;
        }

        ++placed;
        CHECK(first.atlas < render::TranslucentShadowMaxAtlases);
        CHECK(first.atlasX + first.tileResolution <= 256 &&
              first.atlasY + first.tileResolution <= 256);
        for (uint32 b = a + 1; b < 18; ++b) {
            const TranslucentShadowSetup& second = shadows[b];
            if (!second.placed || second.atlas != first.atlas) {
                continue;
            }

            const bool apart = first.atlasX + first.tileResolution <= second.atlasX ||
                               second.atlasX + second.tileResolution <= first.atlasX ||
                               first.atlasY + first.tileResolution <= second.atlasY ||
                               second.atlasY + second.tileResolution <= first.atlasY;
            CHECK(apart);
        }
    }

    // 큰 타일 열여섯은 atlas 넷에 넷씩(2 × 2) 들어가고 작은 둘은 남는 자리가 없다.
    CHECK(placed == 16);
    for (uint32 index = 0; index < 16; ++index) {
        CHECK(shadows[index].placed && shadows[index].atlas == index / 4);
    }

    CHECK(!shadows[16].placed && !shadows[17].placed);
    // 타일이 atlas보다 크면 놓지 않는다.
    TranslucentShadowSetup huge;
    huge.innerResolution = 300;
    auto single = render::PackTranslucentShadowAtlases(Allocator_(),
                                                       Span<TranslucentShadowSetup>(&huge, 1), 256);
    REQUIRE(single);
    CHECK(single.Value() == 0 && !huge.placed);
}

TEST(TranslucentShadows_PackedRowsMatchProjection) {
    const Vec3d camera(-300.0, 40.0, 120.0);
    for (const bool directional : {true, false}) {
        const RenderLightDesc light = directional ? Sun() : PointLight(Vec3d(0.0, 0.0, 0.0));
        const Vec3d center(500.0, 30.0, -20.0);
        TranslucentShadowSetup setup;
        REQUIRE(render::MakeTranslucentShadowProjection(light, center, 80.0, setup));
        setup.innerResolution = 120;
        setup.fadeAlpha = 0.5f;
        setup.gpuRow = directional ? 7u : render::NoGpuSceneRow;
        REQUIRE(render::PackTranslucentShadowAtlases(Allocator_(),
                                                     Span<TranslucentShadowSetup>(&setup, 1), 512));
        REQUIRE(setup.placed);
        shader::ShaderFloat4 rows[render::TranslucentShadowFloat4Count];
        render::PackTranslucentShadowData(setup, light, camera, 512, rows);
        const auto dot = [](const shader::ShaderFloat4& row, const Vec3d& p) {
            return row.x * p.x + row.y * p.y + row.z * p.z + row.w;
        };
        bool same = true;
        ForSpherePoints(center, 80.0, [&](const Vec3d& point) {
            const Vec3d translated = point - camera;
            const auto projected = render::TranslucentShadowProject(setup, point);
            const double w = dot(rows[2], translated);
            const double tile = static_cast<double>(setup.innerResolution) / setup.tileResolution;
            const double clipX = dot(rows[0], translated) / w;
            const double clipY = dot(rows[1], translated) / w;
            same = same && Near(clipX, projected.x * tile, 1e-4) &&
                   Near(clipY, projected.y * tile, 1e-4) &&
                   Near(dot(rows[3], translated), projected.depth, 1e-4);
            // uv는 안쪽 사각형 안이다.
            const double u = clipX * rows[4].x + rows[4].y;
            const double v = clipY * rows[4].z + rows[4].w;
            same = same && u >= rows[5].x - 1e-5 && u <= rows[5].z + 1e-5 &&
                   v >= rows[5].y - 1e-5 && v <= rows[5].w + 1e-5;
        });
        CHECK(same);
        CHECK(rows[6].w == (directional ? 1.0f : 0.0f));
        CHECK(Near(rows[6].x, -light.direction.x, 1e-6) &&
              Near(rows[6].y, -light.direction.y, 1e-6) &&
              Near(rows[6].z, -light.direction.z, 1e-6));
        CHECK(rows[8].w == (directional ? 7.0f : -1.0f));
        CHECK(Near(rows[7].w, 0.5) &&
              Near(rows[7].x, light.color.x * 0.5 / 3.14159265358979323846, 1e-6));
        // 마지막 행의 z는 드리우는 물체의 행이다(지형이면 지형 행). w는 어느 쪽이든 GPU Scene
        // 행이다.
        setup.instanceRow = 5;
        render::PackTranslucentShadowData(setup, light, camera, 512, rows);
        CHECK(rows[8].z == 5.0f && rows[8].w == (directional ? 7.0f : -1.0f));
        setup.terrainRow = 7;
        render::PackTranslucentShadowData(setup, light, camera, 512, rows);
        CHECK(rows[8].z == 7.0f && rows[8].w == (directional ? 7.0f : -1.0f));
    }
}

TEST(TranslucentShadows_StartOffsetScaleUsesMaxAxis) {
    // UE: StartOffset × LocalToWorld.GetScaleVector().GetMax() ÷ (MaxSubjectZ − MinSubjectZ).
    Mat4d localToWorld = Mat4d::Identity();
    localToWorld.m[0] = 2.0;
    localToWorld.m[5] = -5.0;
    localToWorld.m[10] = 0.5;
    const double largest = render::TranslucentShadowMaxAxisScale(localToWorld);
    CHECK(Near(largest, 5.0, 1e-12));
    CHECK(Near(render::TranslucentShadowMaxAxisScale(Mat4d::Identity()), 1.0, 1e-12));

    TranslucentShadowSetup setup;
    setup.minSubjectZ = -40.0;
    setup.maxSubjectZ = 60.0;
    setup.maxAxisScale = largest;
    CHECK(Near(render::TranslucentShadowStartOffsetScale(setup), 0.05, 1e-12));
}

TEST(TranslucentShadows_FourierRoundTrip) {
    // 깊이 1(subject 뒤 끝)에서는 sin·(1 − cos) 항이 0이라 밀도 = Σ I ÷ 2 = −Σ log(1 − α) —
    // 투과는 층 투과의 곱과 정확히 같다.
    render::TranslucentShadowCoefficients coefficients;
    render::AccumulateTranslucentShadowLayer(coefficients, 0.4, 0.3);
    render::AccumulateTranslucentShadowLayer(coefficients, 0.5, 0.7);
    CHECK(Near(render::TranslucentShadowTransmission(coefficients, 1.0), 0.6 * 0.5, 1e-9));
    // 층 앞은 거의 1, 두 층 사이는 앞 층 투과 근처, 뒤는 곱 근처다(Fourier 셋째 항까지 — ringing
    // 허용 0.15).
    CHECK(Near(render::TranslucentShadowTransmission(coefficients, 0.05), 1.0, 0.15));
    CHECK(Near(render::TranslucentShadowTransmission(coefficients, 0.5), 0.6, 0.15));
    CHECK(Near(render::TranslucentShadowTransmission(coefficients, 0.95), 0.3, 0.15));
    // 투과는 [0, 1]이다.
    render::TranslucentShadowCoefficients dense;
    render::AccumulateTranslucentShadowLayer(dense, 1.0, 0.5);
    for (const double depth : {0.0, 0.25, 0.5, 0.75, 1.0}) {
        const double transmission = render::TranslucentShadowTransmission(dense, depth);
        CHECK(transmission >= 0.0 && transmission <= 1.0);
    }
}

} // namespace translucent_shadows_tests_file
