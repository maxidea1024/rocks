#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/RenderLightTable.h>
#include <Renderer/StationaryLightOverlap.h>
#include <TestSupport/Test.h>

// 보기 모드 Stationary Light Overlap의 시험이다(Docs/Design/Ignis 14.19.4절): 세는 범위, ramp 색,
// 셰이더 버퍼 배치, 장면이 목록을 받는 규칙. 그리는 묶음은 LightmapDensityViewTests가 본다.
using namespace rocks;

namespace stationary_light_overlap_tests_file {

namespace {

constexpr float Tolerance = 1.0e-5f;

render::RenderOverlapLight PointAt(const Vec3d& position, double radius, int32 channel) noexcept {
    render::RenderOverlapLight light;
    light.position = position;
    light.attenuationRadius = radius;
    light.shadowMapChannel = channel;
    return light;
}

render::RenderOverlapLight SpotDown(const Vec3d& position, double radius,
                                    double coneDegrees) noexcept {
    render::RenderOverlapLight light = PointAt(position, radius, 0);
    light.kind = render::RenderLightKind::Spot;
    light.cosOuterConeAngle = static_cast<float>(math::Cos(math::DegreesToRadians(coneDegrees)));
    return light;
}

bool ColorIsNear(uint32 withChannel, uint32 withoutChannel, const Vec3& expected) noexcept {
    const Vec3 color = render::ReferenceStationaryLightOverlapColor({withChannel, withoutChannel});
    return (color - expected).Length() <= Tolerance;
}

bool RowIs(const shader::ShaderFloat4& row, float x, float y, float z, float w) noexcept {
    return math::Abs(row.x - x) <= Tolerance && math::Abs(row.y - y) <= Tolerance &&
           math::Abs(row.z - z) <= Tolerance && math::Abs(row.w - w) <= Tolerance;
}

} // namespace

// point는 반지름 안(경계는 밖), spot은 바깥 원뿔 안에서만 센다. 원점에서 멀어도 같다.
TEST(StationaryLightOverlap_CountsLightsThatReachThePoint) {
    for (const double origin : {0.0, 1.0e8}) {
        const Vec3d base(origin, origin, 0.0);
        render::RenderOverlapLight sun;
        sun.kind = render::RenderLightKind::Directional;
        sun.shadowMapChannel = 3;
        render::RenderOverlapLight rect = PointAt(base, 50.0, -1);
        rect.kind = render::RenderLightKind::Rect;
        const render::RenderOverlapLight lights[] = {
            PointAt(base, 100.0, 1), PointAt(base, 100.0, -1),
            SpotDown(base + Vec3d(0.0, 0.0, 200.0), 300.0, 45.0), rect, sun};
        const auto count = [&](const Vec3d& offset) noexcept {
            return render::CountStationaryLightOverlap(lights, base + offset);
        };
        // 원점에서는 모두 닿는다.
        CHECK((count(Vec3d()).withChannel == 3 && count(Vec3d()).withoutChannel == 2));
        // x = 99: rect 밖, spot 원뿔 안(반각 26°).
        CHECK((count(Vec3d(99.0, 0.0, 0.0)).withChannel == 3 &&
               count(Vec3d(99.0, 0.0, 0.0)).withoutChannel == 1));
        CHECK((count(Vec3d(100.0, 0.0, 0.0)).withChannel == 2 &&
               count(Vec3d(100.0, 0.0, 0.0)).withoutChannel == 0));
        // x = 199, 201: 200 cm 아래의 45° 원뿔 안과 밖이다.
        CHECK(count(Vec3d(199.0, 0.0, 0.0)).withChannel == 2);
        CHECK(count(Vec3d(201.0, 0.0, 0.0)).withChannel == 1);
        // spot의 뒤쪽이다.
        CHECK(count(Vec3d(0.0, 0.0, 250.0)).withChannel == 1);
    }
}

// UE ColorizeComplexity의 색이다. 채널이 있는 광원은 0.04 × 18 = 0.72칸, 없는 광원은 0.4라 여섯째
// 칸을 넘는다. 1을 넘으면 마지막 색에 머문다.
TEST(StationaryLightOverlap_ColorFollowsTheComplexityRamp) {
    CHECK(ColorIsNear(0, 0, Vec3(0.0f, 1.0f, 0.127f)));
    CHECK(ColorIsNear(1, 0, Vec3(0.0f, 1.0f, 0.127f * 0.28f)));
    // 0.16 × 18 = 2.88칸이다.
    CHECK(ColorIsNear(4, 0,
                      Vec3(0.046f * 0.12f + 0.215f * 0.88f, 0.52f * 0.12f + 0.215f * 0.88f, 0.0f)));
    // (0.4 − 1/3) × 3 = 0.2칸이다.
    CHECK(ColorIsNear(0, 1, Vec3(1.0f, 0.0f, 0.1f)));
    // (0.8 − 1/3) × 3 = 1.4칸이다.
    CHECK(ColorIsNear(0, 2, Vec3(1.0f, 0.36f, 0.5f + 0.4f * 0.4f)));
    CHECK(ColorIsNear(0, 3, Vec3(1.0f, 0.9f * 0.997f, 0.5f + 0.4f * 0.997f)));
    CHECK(ColorIsNear(100, 100, Vec3(1.0f, 0.9f * 0.997f, 0.5f + 0.4f * 0.997f)));
}

// 채널을 받은 광원이 앞에 오고 위치는 카메라 기준이다. directional은 반지름의 역수가 0, spot이 아닌
// 광원은 cos이 −2다.
TEST(StationaryLightOverlap_PacksChannelledLightsFirst) {
    render::RenderOverlapLight sun;
    sun.kind = render::RenderLightKind::Directional;
    sun.position = Vec3d(7.0, 7.0, 7.0);
    const render::RenderOverlapLight lights[] = {PointAt(Vec3d(1.0e7 + 10.0, 0.0, 0.0), 200.0, -1),
                                                 SpotDown(Vec3d(1.0e7, 20.0, 0.0), 400.0, 60.0),
                                                 sun};
    shader::ShaderFloat4 rows[6];
    const uint32 channelled = render::PackStationaryLightOverlap(
        lights, Vec3d(1.0e7, 0.0, 0.0), Span<shader::ShaderFloat4>(rows, 6));
    CHECK(channelled == 1u);
    CHECK((RowIs(rows[0], 0.0f, 20.0f, 0.0f, 1.0f / 400.0f) &&
           RowIs(rows[1], 0.0f, 0.0f, -1.0f, 0.5f)));
    CHECK((RowIs(rows[2], 10.0f, 0.0f, 0.0f, 1.0f / 200.0f) &&
           RowIs(rows[3], 0.0f, 0.0f, 0.0f, -2.0f)));
    CHECK((RowIs(rows[4], 0.0f, 0.0f, 0.0f, 0.0f) && RowIs(rows[5], 0.0f, 0.0f, 0.0f, -2.0f)));
}

// 장면은 목록을 통째로 바꾼다. 처음에는 "없음"이고 빈 목록과 다르다. 틀린 항목이 하나라도 있으면 앞
// 목록이 남는다.
TEST(StationaryLightOverlap_SceneKeepsTheLastValidList) {
    SystemAllocator allocator;
    render::RenderLightTable table(allocator);
    const auto apply = [&table](Span<const render::RenderOverlapLight> lights,
                                bool present) noexcept {
        render::SceneChangeList changes;
        changes.stationaryLightOverlapChanged = true;
        changes.hasStationaryLightOverlap = present;
        changes.stationaryLightOverlap = lights;
        CHECK(render::HasSceneChanges(changes));
        CHECK(table.Reserve(changes));
        table.Apply(changes);
    };
    CHECK((!table.HasStationaryLightOverlap() && table.StationaryLightOverlap().IsEmpty()));

    const render::RenderOverlapLight valid[] = {PointAt(Vec3d(1.0, 2.0, 3.0), 100.0, 3),
                                                SpotDown(Vec3d(), 10.0, 30.0)};
    apply(valid, true);
    CHECK((table.HasStationaryLightOverlap() && table.StationaryLightOverlap().Size() == 2 &&
           table.StationaryLightOverlap()[1] == valid[1]));

    render::RenderOverlapLight channel = valid[0];
    channel.shadowMapChannel = 4;
    render::RenderOverlapLight radius = valid[0];
    radius.attenuationRadius = 0.0;
    render::RenderOverlapLight position = valid[0];
    position.position.x = platform::PlatformMath::Infinity<double>();
    render::RenderOverlapLight direction = valid[1];
    direction.direction = Vec3d(0.0, 0.0, -2.0);
    render::RenderOverlapLight cone = valid[1];
    cone.cosOuterConeAngle = -0.5f;
    uint64 violations = 0;
    for (const render::RenderOverlapLight* const wrong :
         {&channel, &radius, &position, &direction, &cone}) {
        const render::RenderOverlapLight lights[] = {valid[0], *wrong, valid[1]};
        apply(lights, true);
        CHECK(table.ContractViolations() == ++violations);
        CHECK(table.StationaryLightOverlap().Size() == 2);
    }

    // 바뀐 표시가 없으면 그대로다.
    table.Apply(render::SceneChangeList{});
    CHECK(table.StationaryLightOverlap().Size() == 2);
    apply({}, true);
    CHECK((table.HasStationaryLightOverlap() && table.StationaryLightOverlap().IsEmpty()));
    apply({}, false);
    CHECK(!table.HasStationaryLightOverlap());
    CHECK(table.ContractViolations() == violations);
}

} // namespace stationary_light_overlap_tests_file
