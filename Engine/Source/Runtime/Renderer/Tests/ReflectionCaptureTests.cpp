#include <Core/Containers/Array.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Fatal.h>
#include <Platform/PlatformMath.h>
#include <RenderBase/RenderLane.h>
#include <RenderData/RenderReflectionCaptureDesc.h>
#include <RenderData/RendererFramePacket.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/ReflectionCapture.h>
#include <Renderer/ReflectionCaptureTable.h>
#include <Renderer/Renderer.h>
#include <Renderer/SkyLight.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>
#include <string.h>

// RS7b1 시험이다(Docs/Design/Renderer 30.3절): 장면 capture 표(제거 → 추가 → 값 교체, 계약 위반
// 무시·계수, 내용 판), 셰이딩 순서(등록 순 상한 뒤 반경 오름차순), face 기저(UE
// CalcCubeFaceViewRotationMatrix와 GetCubemapVector가 같은 방향), 하늘 알파·fully-rough, sphere·box
// 투영(회전 + 비균일 scale 상자는 독립 계산과 대조 — 전치 오류를 잡는다), 합성(under — 먼저가 위,
// 반경 밖 건너뜀, 알파 하한 끝, sky 나머지).
using namespace rocks;

namespace reflection_capture_tests_file {

using render::ReflectionCaptureShading;
using render::ReflectionCaptureTable;
using render::RenderReflectionCaptureAdd;
using render::RenderReflectionCaptureDesc;
using render::RenderReflectionCaptureId;
using render::RenderReflectionCaptureShape;
using render::RenderReflectionCaptureUpdate;
using render::SceneChangeList;

namespace {

constexpr double Tolerance = 1e-9;

bool Near(double actual, double expected, double tolerance = Tolerance) noexcept {
    return math::Abs(actual - expected) <= tolerance;
}

bool NearVector(const Vec3d& actual, const Vec3d& expected, double tolerance = Tolerance) noexcept {
    return Near(actual.x, expected.x, tolerance) && Near(actual.y, expected.y, tolerance) &&
           Near(actual.z, expected.z, tolerance);
}

const char ViolationTemplate[] =
    "Render reflection capture {Command} ignored for capture {Index}:{Generation}: {Reason}";

// 로그 수준·템플릿을 세는 sink다(Manual 모드에서 Pump로 받는다).
class TemplateCapture final : public RuntimeLogSink {
public:
    static constexpr uint32 MaxRecords = 32;
    static constexpr usize TextBytes = 128;

    Result<void> Write(const LogEvent& event) noexcept override {
        if (count < MaxRecords) {
            levels[count] = event.level;
            const usize bytes = event.messageTemplate.ByteCount() < TextBytes - 1
                                    ? event.messageTemplate.ByteCount()
                                    : TextBytes - 1;
            memcpy(templates[count], event.messageTemplate.Data(), bytes);
            templates[count][bytes] = 0;
            ++count;
        }

        return Result<void>::Success();
    }

    uint32 Count(LogLevel level, const char* text) const noexcept {
        uint32 matches = 0;
        for (uint32 index = 0; index < count; ++index) {
            matches += levels[index] == level && strcmp(templates[index], text) == 0 ? 1u : 0u;
        }

        return matches;
    }

    LogLevel levels[MaxRecords]{};
    char templates[MaxRecords][TextBytes]{};
    uint32 count = 0;
};

struct CapturedLogs {
    CapturedLogs() noexcept : logs(allocator, MakeConfig()) {
        {
            LogSystem reset(allocator, LogSystemConfig::ForTool());
            (void)reset.Start();
            LogInstallScope drained(reset);
        }

        if (!logs.Start() || !logs.AddSink(capture)) {
            platform::Fatal("Manual log system did not start");
        }
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Count(LogLevel level, const char* text) noexcept {
        (void)logs.Pump();
        return capture.Count(level, text);
    }

    SystemAllocator allocator;
    TemplateCapture capture;
    LogSystem logs;
};

RenderReflectionCaptureId Capture(uint32 index, uint32 generation = 1) noexcept {
    return RenderReflectionCaptureId{SlotHandle{index, generation}};
}

RenderReflectionCaptureDesc Sphere(double radius) noexcept {
    RenderReflectionCaptureDesc desc;
    desc.shape = RenderReflectionCaptureShape::Sphere;
    desc.influenceRadius = radius;
    return desc;
}

render::ReflectionCapturePlanInputs PlanInputs(bool sky, double threshold, uint32 limit,
                                               uint32 perFrame, bool allow) noexcept {
    render::ReflectionCapturePlanInputs inputs;
    inputs.skyLightPresent = sky;
    inputs.skyDistanceThreshold = threshold;
    inputs.limit = limit;
    inputs.capturesPerFrame = perFrame;
    inputs.allowCapture = allow;
    return inputs;
}

// 실시간 view가 있는 프레임이다(예산 1, fade 1초, 섞기 2초).
render::ReflectionCapturePlanInputs AnimatedInputs(float deltaSeconds) noexcept {
    render::ReflectionCapturePlanInputs inputs;
    inputs.capturesPerFrame = 1;
    inputs.animate = true;
    inputs.deltaSeconds = deltaSeconds;
    inputs.fadeInSeconds = 1.0f;
    inputs.smoothBlendSeconds = 2.0f;
    return inputs;
}

RenderReflectionCaptureDesc SphereAt(double x) noexcept {
    RenderReflectionCaptureDesc desc;
    desc.influenceRadius = 100.0;
    desc.position = Vec3d(x, 0.0, 0.0);
    return desc;
}

void Apply(ReflectionCaptureTable& table, const SceneChangeList& changes) noexcept {
    CHECK(table.Reserve(changes).IsOk());
    table.Apply(changes);
}

// yaw(도, +Z 축 왼손 양의 각 — UE Rotator yaw)의 회전 행렬(행 벡터)이다.
Mat4d YawMatrix(double degrees) noexcept {
    const double radians = degrees * math::Pi<double> / 180.0;
    const double c = platform::PlatformMath::Cos(radians);
    const double s = platform::PlatformMath::Sin(radians);
    return Mat4d::FromRows(Vector4<double>(c, s, 0.0, 0.0), Vector4<double>(-s, c, 0.0, 0.0),
                           Vector4<double>(0.0, 0.0, 1.0, 0.0),
                           Vector4<double>(0.0, 0.0, 0.0, 1.0));
}

} // namespace

TEST(Renderer_ReflectionCaptureTableApplies) {
    CapturedLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    ReflectionCaptureTable table(allocator);
    const RenderReflectionCaptureAdd adds[] = {{Capture(0), Sphere(100.0)},
                                               {Capture(2), Sphere(50.0)}};
    SceneChangeList first;
    first.reflectionCaptureAdds = adds;
    Apply(table, first);
    CHECK(table.LiveCount() == 2 && table.IsRowAlive(0) && !table.IsRowAlive(1) &&
          table.IsRowAlive(2));
    CHECK(table.RegistrationOrder(0) < table.RegistrationOrder(2));
    const uint64 version = table.ContentVersion(0);

    // 셰이딩 값(반경)만 바뀌면 내용 판은 그대로고, 찍는 위치가 바뀌면 올라간다(53.9절).
    const RenderReflectionCaptureUpdate shading[] = {{Capture(0), Sphere(120.0)}};
    SceneChangeList second;
    second.reflectionCaptureUpdates = shading;
    Apply(table, second);
    CHECK(table.ContentVersion(0) == version && table.Desc(0).influenceRadius == 120.0);
    RenderReflectionCaptureDesc moved = Sphere(120.0);
    moved.captureOffset = Vec3d(0.0, 0.0, 10.0);
    const RenderReflectionCaptureUpdate updates[] = {{Capture(0), moved}};
    second.reflectionCaptureUpdates = updates;
    Apply(table, second);
    CHECK(table.ContentVersion(0) > version);

    // 실행 중 capture 값은 runtimeCapture를 켰을 때만 그림을 바꾼다.
    const uint64 movedVersion = table.ContentVersion(0);
    moved.maxViewDistance = 500.0;
    const RenderReflectionCaptureUpdate unused[] = {{Capture(0), moved}};
    second.reflectionCaptureUpdates = unused;
    Apply(table, second);
    CHECK(table.ContentVersion(0) == movedVersion);
    moved.runtimeCapture = true;
    const RenderReflectionCaptureUpdate used[] = {{Capture(0), moved}};
    second.reflectionCaptureUpdates = used;
    Apply(table, second);
    CHECK(table.ContentVersion(0) > movedVersion);

    // 지정 cube(render target)의 내용이 바뀌면 다시 찍는다. 장면 capture는 그 번호를 보지 않는다.
    const bool sources[] = {false, true};
    for (const bool specified : sources) {
        RenderReflectionCaptureDesc cube = Sphere(120.0);
        cube.source = specified ? render::RenderReflectionCaptureSource::SpecifiedCubemap
                                : render::RenderReflectionCaptureSource::CapturedScene;
        const RenderReflectionCaptureUpdate before[] = {{Capture(0), cube}};
        second.reflectionCaptureUpdates = before;
        Apply(table, second);
        const uint64 shown = table.ContentVersion(0);
        cube.cubemapContentRevision = 3;
        const RenderReflectionCaptureUpdate written[] = {{Capture(0), cube}};
        second.reflectionCaptureUpdates = written;
        Apply(table, second);
        CHECK((table.ContentVersion(0) > shown) == specified);
    }

    // 계약 위반: 이미 산 index, 오래된 generation, 0 반경, 음수 밝기, 죽은 id 갱신·제거·다시 찍기.
    RenderReflectionCaptureDesc negative = Sphere(10.0);
    negative.brightness = -1.0;
    const RenderReflectionCaptureAdd bad[] = {{Capture(0, 2), Sphere(10.0)},
                                              {Capture(1, 0), Sphere(10.0)},
                                              {Capture(3), Sphere(0.0)},
                                              {Capture(4), negative}};
    const RenderReflectionCaptureUpdate badUpdates[] = {{Capture(1), Sphere(10.0)}};
    const RenderReflectionCaptureId badRemoves[] = {Capture(5)};
    SceneChangeList third;
    third.reflectionCaptureAdds = bad;
    third.reflectionCaptureUpdates = badUpdates;
    third.reflectionCaptureRemoves = badRemoves;
    const render::RenderReflectionCaptureRefresh badRefreshes[] = {{Capture(6)}};
    third.reflectionCaptureRefreshes = badRefreshes;
    Apply(table, third);
    CHECK(table.ContractViolations() == 7 && table.LiveCount() == 2);
    CHECK(logs.Count(LogLevel::Error, ViolationTemplate) == 7);

    // 제거 뒤 같은 index는 새 generation으로만 다시 들어오고 등록 순서가 뒤로 간다.
    const RenderReflectionCaptureId removes[] = {Capture(0)};
    const RenderReflectionCaptureAdd readd[] = {{Capture(0, 2), Sphere(30.0)}};
    SceneChangeList fourth;
    fourth.reflectionCaptureRemoves = removes;
    fourth.reflectionCaptureAdds = readd;
    Apply(table, fourth);
    CHECK(table.LiveCount() == 2 && table.Find(Capture(0, 2)) != nullptr &&
          table.Find(Capture(0, 1)) == nullptr);
    CHECK(table.RegistrationOrder(0) > table.RegistrationOrder(2));
}

TEST(Renderer_ReflectionCaptureSortOrder) {
    SystemAllocator allocator;
    ReflectionCaptureTable table(allocator);
    // 등록 순: 행 3(반경 300), 행 0(100), 행 1(100), 행 2(50).
    const RenderReflectionCaptureAdd adds[] = {{Capture(3), Sphere(300.0)},
                                               {Capture(0), Sphere(100.0)},
                                               {Capture(1), Sphere(100.0)},
                                               {Capture(2), Sphere(50.0)}};
    SceneChangeList changes;
    changes.reflectionCaptureAdds = adds;
    Apply(table, changes);
    Array<uint32> rows(allocator);
    auto all = table.BuildSortedRows(render::DefaultMaxReflectionCaptures, rows);
    CHECK(all && all.Value() == 0 && rows.Size() == 4);
    // 반경 오름차순, 동점은 행 번호 순이다.
    CHECK(rows[0] == 2 && rows[1] == 0 && rows[2] == 1 && rows[3] == 3);

    // 상한 3이면 등록 순 앞 셋(행 3·0·1)만 남고 그 뒤 정렬한다 — 가장 작은 행 2가 빠진다(UE).
    auto limited = table.BuildSortedRows(3, rows);
    CHECK(limited && limited.Value() == 1 && rows.Size() == 3);
    CHECK(rows[0] == 0 && rows[1] == 1 && rows[2] == 3);
}

TEST(Renderer_ReflectionCaptureFaceBasis) {
    // UE 기저: dir → view z, up → view y, right = up × dir → view x. 화면 (sx, sy)(y 아래)의 방향
    // sx·right − sy·up + dir은 UE GetCubemapVector(sx, sy, face)와 같아야 한다(capture view 픽셀 =
    // cube texel).
    const double samples[][2] = {{0.25, -0.5}, {-0.75, 0.125}, {0.0, 0.0}, {0.9, 0.9}};
    for (uint32 face = 0; face < render::ReflectionCaptureFaceCount; ++face) {
        const Mat4d basis = render::ReflectionCaptureFaceRotation(face);
        const Vec3d right(basis.Row(0).x, basis.Row(1).x, basis.Row(2).x);
        const Vec3d up(basis.Row(0).y, basis.Row(1).y, basis.Row(2).y);
        const Vec3d direction(basis.Row(0).z, basis.Row(1).z, basis.Row(2).z);
        CHECK(NearVector(Cross(up, direction), right));
        for (const auto& sample : samples) {
            const Vec3d viewDirection = right * sample[0] - up * sample[1] + direction;
            const Vec3d expected = render::CubemapVector(Vec2d(sample[0], sample[1]), face);
            CHECK(NearVector(viewDirection, expected));
        }
    }

    CHECK(NearVector(render::ReflectionCaptureFaceRotation(6).Row(0).Xyz(), Vec3d(1.0, 0.0, 0.0)));
}

// 모두 구운 sky light(Static)의 하늘은 capture가 직접 찍는다.
TEST(Renderer_ReflectionCaptureExcludesSky) {
    render::RenderSkyLightDesc sky;
    CHECK(!render::ReflectionCaptureExcludesSky(sky));
    sky.present = true;
    CHECK(render::ReflectionCaptureExcludesSky(sky));
    sky.diffuse = render::RenderSkyLightDiffuse::OccludedInLightmap;
    CHECK(render::ReflectionCaptureExcludesSky(sky));
    sky.diffuse = render::RenderSkyLightDiffuse::Baked;
    CHECK(!render::ReflectionCaptureExcludesSky(sky));
}

TEST(Renderer_ReflectionCaptureSkyAlphaAndFullyRough) {
    constexpr double Threshold = 1000.0;
    CHECK(render::ReflectionCaptureSkyAlpha(5000.0, Threshold, false) == 1.0);
    CHECK(render::ReflectionCaptureSkyAlpha(700.0, Threshold, true) == 1.0);
    CHECK(render::ReflectionCaptureSkyAlpha(1200.0, Threshold, true) == 0.0);
    // 가운데(0.9 D)는 smoothstep 0.5 — 1 − 0.5.
    CHECK(Near(render::ReflectionCaptureSkyAlpha(900.0, Threshold, true), 0.5));
    CHECK(Near(render::ReflectionCaptureSkyAlpha(850.0, Threshold, true), 1.0 - 0.15625));
    const double infinite = 1.0 / math::Abs(0.0 * Threshold);
    CHECK(render::ReflectionCaptureSkyAlpha(infinite, Threshold, true) == 0.0);

    Vec3d diffuse(0.2, 0.3, 0.4);
    Vec3d specular(0.04, 0.5, 1.0);
    render::ReflectionCaptureFullyRough(diffuse, specular);
    CHECK(NearVector(diffuse, Vec3d(0.2 + 0.018, 0.3 + 0.225, 0.4 + 0.45)));
    CHECK(specular.x == 0.0 && specular.y == 0.0 && specular.z == 0.0);
}

TEST(Renderer_ReflectionCaptureSphereLookup) {
    ReflectionCaptureShading capture;
    capture.position = Vec3d(100.0, 0.0, 0.0);
    capture.radius = 200.0;
    const Vec3d ray(0.0, 1.0, 0.0);
    double alpha = -1.0;
    // 중심에서는 방향 그대로(길이 R), 알파 1이다.
    const Vec3d center =
        render::ReflectionCaptureSphereLookup(ray, capture.position, capture, 0.0, alpha);
    CHECK(NearVector(center, Vec3d(0.0, 200.0, 0.0)) && alpha == 1.0);
    // 0.6R 안은 알파 1, 0.8R은 0.5, R은 0이다.
    (void)render::ReflectionCaptureSphereLookup(ray, capture.position, capture, 0.6, alpha);
    CHECK(Near(alpha, 1.0));
    (void)render::ReflectionCaptureSphereLookup(ray, capture.position, capture, 0.8, alpha);
    CHECK(Near(alpha, 0.5));
    (void)render::ReflectionCaptureSphereLookup(ray, capture.position, capture, 1.0, alpha);
    CHECK(Near(alpha, 0.0));

    // 중심에서 (60, 0, 0) 떨어진 점, offset (0, 0, 10): 먼 교점 = local + t·ray, |local + t·ray| =
    // R.
    capture.captureOffset = Vec3d(0.0, 0.0, 10.0);
    const Vec3d position = capture.position + Vec3d(60.0, 0.0, 0.0);
    const Vec3d lookup = render::ReflectionCaptureSphereLookup(ray, position, capture, 0.3, alpha);
    const double t = math::Sqrt(200.0 * 200.0 - 60.0 * 60.0);
    CHECK(NearVector(lookup, Vec3d(60.0, t, -10.0), 1e-9));

    // 구를 벗어난 광선(교점 없음)은 ray 그대로, 알파는 바꾸지 않는다(0으로 시작한 호출자 값).
    alpha = 0.0;
    const Vec3d outside = capture.position + Vec3d(0.0, 0.0, 500.0);
    const Vec3d missed = render::ReflectionCaptureSphereLookup(ray, outside, capture, 1.0, alpha);
    CHECK(NearVector(missed, ray) && alpha == 0.0);
}

TEST(Renderer_ReflectionCaptureBoxLookup) {
    // 상자: scale (300, 100, 50), yaw 30°, 위치 (1000, −200, 50), offset (5, 0, 0), transition 40.
    const Vec3d scales(300.0, 100.0, 50.0);
    const Mat4d localToWorld = Mat4d::Scale(scales) * YawMatrix(30.0);
    auto inverse = localToWorld.TryInverse();
    CHECK(inverse.IsOk());
    ReflectionCaptureShading capture;
    capture.shape = RenderReflectionCaptureShape::Box;
    capture.position = Vec3d(1000.0, -200.0, 50.0);
    capture.radius = scales.Length();
    capture.worldToBox = inverse.Value();
    capture.boxScales = scales;
    capture.boxTransitionDistance = 40.0;
    capture.captureOffset = Vec3d(5.0, 0.0, 0.0);

    // 독립 계산: 상자 공간 = 회전의 전치 × 변위 ÷ scale(yaw 회전 R의 역은 −yaw).
    const auto toLocal = [&](const Vec3d& world) noexcept {
        const Vec3d d = world - capture.position;
        const Vec3d rotated = YawMatrix(-30.0).TransformVector(d);
        return Vec3d(rotated.x / scales.x, rotated.y / scales.y, rotated.z / scales.z);
    };

    const Vec3d position =
        capture.position + YawMatrix(30.0).TransformVector(Vec3d(120.0, 20.0, -10.0));
    const Vec3d ray = Vec3d(0.6, 0.7, 0.2).NormalizedOr(Vec3d());
    double alpha = -1.0;
    const Vec3d projected = render::ReflectionCaptureBoxLookup(ray, position, capture, alpha);
    // 교점 = position + t·ray가 상자 면(최대 |성분| = 1) 위에 있어야 한다.
    const Vec3d hit = projected + capture.position + capture.captureOffset;
    const Vec3d local = toLocal(hit);
    const double largest =
        math::Max(math::Abs(local.x), math::Max(math::Abs(local.y), math::Abs(local.z)));
    CHECK(Near(largest, 1.0, 1e-9));
    const Vec3d along = hit - position;
    CHECK(NearVector(along.NormalizedOr(Vec3d()), ray, 1e-9) && Dot(along, ray) > 0.0);
    // 이 점은 줄인 상자(scale − 20) 안이라 알파 1이다.
    CHECK(alpha == 1.0);

    // 상자 공간 x = 0.95(줄인 경계 280/300 밖 5 cm — 맨해튼 거리 5): 알파 = 1 − smoothstep(0, 28,
    // 5).
    const Vec3d edge = capture.position + YawMatrix(30.0).TransformVector(Vec3d(285.0, 0.0, 0.0));
    (void)render::ReflectionCaptureBoxLookup(ray, edge, capture, alpha);
    const double s = 5.0 / 28.0;
    CHECK(Near(alpha, 1.0 - s * s * (3.0 - 2.0 * s), 1e-9));
    // 줄인 경계 밖 28 cm 넘음(상자 공간 x = 1.03)이면 0이다.
    const Vec3d far = capture.position + YawMatrix(30.0).TransformVector(Vec3d(309.0, 0.0, 0.0));
    (void)render::ReflectionCaptureBoxLookup(ray, far, capture, alpha);
    CHECK(alpha == 0.0);
    CHECK(render::ReflectionCaptureBoxDistance(Vec3d(-1.0, -1.0, -1.0), Vec3d(1.0, 1.0, 1.0),
                                               Vec3d(2.0, -3.0, 0.5)) == 3.0);
}

// 첫 적재 뒤에 더한 capture는 예산만큼만 찍고 남은 수를 알린다. 바뀔 때만 그리는 화면은 이 수를
// 보고 다 찍을 때까지 더 그린다.
TEST(Renderer_ReflectionCapturePlanReportsCapturesLeft) {
    SystemAllocator allocator;
    ReflectionCaptureTable table(allocator);
    render::ReflectionCapturePlan plan(allocator);
    const RenderReflectionCaptureAdd first[] = {{Capture(0), Sphere(100.0)},
                                                {Capture(1), Sphere(100.0)}};
    SceneChangeList changes;
    changes.reflectionCaptureAdds = first;
    Apply(table, changes);
    // 첫 적재분은 예산과 상관없이 모두 찍는다.
    REQUIRE(table.PlanCaptures(PlanInputs(false, 0.0, 8, 1, true), plan));
    CHECK(plan.captures.Size() == 2 && table.CapturesLeft() == 0);
    REQUIRE(table.PlanCaptures(PlanInputs(false, 0.0, 8, 1, true), plan));

    const RenderReflectionCaptureAdd more[] = {
        {Capture(2), Sphere(100.0)}, {Capture(3), Sphere(100.0)}, {Capture(4), Sphere(100.0)}};
    changes.reflectionCaptureAdds = more;
    Apply(table, changes);
    REQUIRE(table.PlanCaptures(PlanInputs(false, 0.0, 8, 1, true), plan));
    CHECK(plan.captures.Size() == 1 && table.CapturesLeft() == 2);
    // 찍기를 미룬 프레임은 더 그려도 나아지지 않으므로 0이다.
    REQUIRE(table.PlanCaptures(PlanInputs(false, 0.0, 8, 1, false), plan));
    CHECK(plan.captures.IsEmpty() && table.CapturesLeft() == 0);
    REQUIRE(table.PlanCaptures(PlanInputs(false, 0.0, 8, 1, true), plan));
    CHECK(plan.captures.Size() == 1 && table.CapturesLeft() == 1);
    REQUIRE(table.PlanCaptures(PlanInputs(false, 0.0, 8, 1, true), plan));
    CHECK(plan.captures.Size() == 1 && table.CapturesLeft() == 0);
    REQUIRE(table.PlanCaptures(PlanInputs(false, 0.0, 8, 1, true), plan));
    CHECK(plan.captures.IsEmpty() && table.CapturesLeft() == 0);
}

TEST(Renderer_ReflectionCaptureComposite) {
    // 같은 점을 덮는 sphere 둘(작은 것 먼저 — 정렬 순서)과 반경 밖 하나.
    ReflectionCaptureShading captures[3];
    captures[0].position = Vec3d(0.0, 0.0, 0.0);
    captures[0].radius = 100.0;
    captures[0].brightness = 2.0;
    captures[0].arraySlot = 0;
    captures[1].position = Vec3d(10.0, 0.0, 0.0);
    captures[1].radius = 400.0;
    captures[1].arraySlot = 1;
    captures[2].position = Vec3d(5000.0, 0.0, 0.0);
    captures[2].radius = 100.0;
    captures[2].arraySlot = 2;
    const Vector4<double> colors[3] = {Vector4<double>(0.5, 0.25, 0.125, 0.5),
                                       Vector4<double>(1.0, 2.0, 3.0, 1.0),
                                       Vector4<double>(100.0, 100.0, 100.0, 1.0)};
    const auto sample = [&](const render::ReflectionCaptureSampleRequest& request) noexcept {
        return colors[request.arraySlot];
    };

    const Vec3d position(20.0, 0.0, 0.0);
    const Vec3d ray(0.0, 0.0, 1.0);
    const Vec3d sky(10.0, 20.0, 30.0);
    const double start = 0.8;
    const Vec3d result = render::CompositeReflectionCaptures(
        Span<const ReflectionCaptureShading>(captures, 3), position, ray, start, sky, sample);
    // 0번: d 20/100 → 알파 1, 기여 c0 × 2 × 0.8, 남은 0.8 × (1 − 0.5) = 0.4. 1번: d 10/400 → 1,
    // 기여 c1 × 0.4, 남은 0. 2번은 반경 밖. sky 기여 0.
    const Vec3d expected = Vec3d(0.5, 0.25, 0.125) * 1.6 + Vec3d(1.0, 2.0, 3.0) * 0.4;
    CHECK(NearVector(result, expected));

    // 1번 알파를 0.5로 바꾸면 sky가 남은 알파 0.4 × 0.5 = 0.2만큼 채운다.
    const Vector4<double> halfColors[3] = {colors[0], Vector4<double>(1.0, 2.0, 3.0, 0.5),
                                           colors[2]};
    const auto halfSample = [&](const render::ReflectionCaptureSampleRequest& request) noexcept {
        return halfColors[request.arraySlot];
    };
    const Vec3d withSky = render::CompositeReflectionCaptures(
        Span<const ReflectionCaptureShading>(captures, 3), position, ray, start, sky, halfSample);
    CHECK(NearVector(withSky, expected + sky * 0.2));

    // fade 0.5와 옛 slot 2(반경 밖 capture의 색)를 0.25로 섞은 capture 하나(53.9절): 색 = 0.75 × c2
    // + 0.25 × c0, 알파 = 0.75 + 0.125 = 0.875다.
    ReflectionCaptureShading fading = captures[0];
    fading.fade = 0.5;
    fading.blendSlot = 2;
    fading.blend = 0.25;
    const Vec3d faded = render::CompositeReflectionCaptures(
        Span<const ReflectionCaptureShading>(&fading, 1), position, ray, start, sky, sample);
    const Vec3d mixed = Vec3d(100.0, 100.0, 100.0) * 0.75 + Vec3d(0.5, 0.25, 0.125) * 0.25;
    CHECK(NearVector(faded, mixed * (0.5 * 2.0 * start) + sky * (start * (1.0 - 0.5 * 0.875))));

    // 시작 알파가 하한 아래면 capture를 보지 않고 sky × 시작 알파다.
    const Vec3d tiny = render::CompositeReflectionCaptures(
        Span<const ReflectionCaptureShading>(captures, 3), position, ray, 0.0005, sky, sample);
    CHECK(NearVector(tiny, sky * 0.0005));
}

// 구운 조명이 있는 view의 합성(30.6.8절 RS7e3): 평균 밝기는 capture의 밝기 설정과 알파를 곱하지
// 않고 거리 알파로만 모은다. 구울 수 있는 sky light의 반사는 배율을 함께 받고, Dynamic이면 배율
// 뒤에 더한다.
TEST(Renderer_ReflectionCaptureCompositeMixed) {
    ReflectionCaptureShading captures[2];
    captures[0].radius = 100.0;
    captures[0].brightness = 3.0;
    captures[0].fade = 0.5;
    captures[0].arraySlot = 0;
    captures[1].radius = 400.0;
    captures[1].fade = 0.5;
    captures[1].arraySlot = 1;
    const Vector4<double> colors[2] = {Vector4<double>(0.5, 0.25, 0.125, 0.5),
                                       Vector4<double>(1.0, 2.0, 3.0, 1.0)};
    const auto sample = [&](const render::ReflectionCaptureSampleRequest& request) noexcept {
        return colors[request.arraySlot];
    };
    const Vec3d position(0.0, 0.0, 0.0);
    const Vec3d ray(0.0, 0.0, 1.0);
    const Vec3d sky(10.0, 20.0, 30.0);
    const auto composite = [&](const render::ReflectionCaptureMixInputs& mix) noexcept {
        return render::CompositeReflectionCaptures(
            Span<const ReflectionCaptureShading>(captures, 2), position, ray, 1.0, sky, sample,
            &mix);
    };

    // 색: 0번 c0 × 3 × 0.5, 남은 알파 1 − 0.5 × 0.5 = 0.75. 1번 c1 × 0.5 × 0.75, 남은 0.375.
    const Vec3d captured = Vec3d(0.5, 0.25, 0.125) * 1.5 + Vec3d(1.0, 2.0, 3.0) * 0.375;
    const float averages[2] = {0.8f, 1.6f};
    render::ReflectionCaptureMixInputs mix;
    mix.mixing = render::ReflectionMixing{0.0f, 1.0f, 10000.0f};
    mix.indirectIrradiance = 0.6;
    mix.slotBrightness = Span<const float>(averages, 2);
    // 평균: 0.8 × 0.5 + 1.6 × 0.5 × 0.5 = 0.8, 남은 비율 0.25.
    CHECK(NearVector(composite(mix), captured * (0.6 / 0.8) + sky * 0.375, 1e-5));

    // 구울 수 있는 하늘: 평균 0.8 + 0.25 × 2 = 1.3이고 하늘 반사도 배율을 받는다.
    mix.bakedSky = true;
    mix.skyBrightness = 2.0;
    CHECK(NearVector(composite(mix), (captured + sky * 0.375) * (0.6 / 1.3), 1e-5));

    // 간접 반사광 배율은 capture 색과 그 평균에만 곱한다.
    mix.indirectSpecularScale = Vec3d(0.5, 0.5, 0.5);
    mix.indirectSpecularScaleLuminance = 0.5;
    CHECK(NearVector(composite(mix), (captured * 0.5 + sky * 0.375) * (0.6 / 0.9), 1e-5));

    // 섞는 정도 0(매끈한 표면)이면 구운 조명이 없는 view와 같다.
    mix.indirectSpecularScale = Vec3d(1.0, 1.0, 1.0);
    mix.indirectSpecularScaleLuminance = 1.0;
    mix.mixing = render::ReflectionMixing{5.0f, -0.5f, 10000.0f};
    CHECK(NearVector(composite(mix), render::CompositeReflectionCaptures(
                                         Span<const ReflectionCaptureShading>(captures, 2),
                                         position, ray, 1.0, sky, sample)));
}

// 내용이 없는 slot(음수 평균)은 평균에도 남은 비율에도 넣지 않는다. 넣으면 투명한 slot 위의 하늘
// 반사가 상한까지 밝아진다. 섞는 중인 두 slot은 있는 쪽의 값을 쓴다.
TEST(Renderer_ReflectionCaptureEmptySlotBrightness) {
    ReflectionCaptureShading capture;
    capture.radius = 100.0;
    capture.arraySlot = 0;
    const float averages[3] = {render::ReflectionCaptureEmptyBrightness, 0.5f, 1.5f};
    const Span<const float> view(averages, 3);
    CHECK(render::ReflectionCaptureBlendedBrightness(capture, view) < 0.0);
    capture.blendSlot = 1;
    capture.blend = 0.25;
    CHECK(render::ReflectionCaptureBlendedBrightness(capture, view) == 0.5);
    capture.arraySlot = 2;
    CHECK(render::ReflectionCaptureBlendedBrightness(capture, view) == 0.75);
    capture.blendSlot = 0;
    CHECK(render::ReflectionCaptureBlendedBrightness(capture, view) == 1.5);

    capture.arraySlot = 0;
    capture.blendSlot = render::ReflectionCaptureNoSlot;
    render::ReflectionCaptureMixInputs mix;
    mix.mixing = render::ReflectionMixing{0.0f, 1.0f, 10000.0f};
    mix.indirectIrradiance = 0.5;
    mix.slotBrightness = view;
    mix.bakedSky = true;
    mix.skyBrightness = 2.0;
    const Vec3d sky(10.0, 20.0, 30.0);
    const Vec3d result = render::CompositeReflectionCaptures(
        Span<const ReflectionCaptureShading>(&capture, 1), Vec3d(), Vec3d(0.0, 0.0, 1.0), 1.0, sky,
        [](const render::ReflectionCaptureSampleRequest&) noexcept {
            return Vector4<double>(0.0, 0.0, 0.0, 0.0);
        },
        &mix);
    CHECK(NearVector(result, sky * 0.25, 1e-5));
}

// capture 계획(30.3절 찍는 시점·예산): 첫 적재분은 예산 1이어도 내용 판 순서로 모두 찍고(개정 628),
// 그 뒤에 들어온 것은 예산만큼 하나씩 찍는다(찍힌 것만 셰이딩). slot은 가장 낮은 빈 번호, 값 교체는
// 다시 찍기 대기(옛 cube로 셰이딩 유지), sky light 있음·문턱이 바뀌면 모두 다시 찍기, 제거는 slot을
// 놓아 다음 capture가 다시 쓴다, 한도 밖으로 밀리면 slot을 놓는다.
TEST(Renderer_ReflectionCapturePlan) {
    SystemAllocator allocator;
    ReflectionCaptureTable table(allocator);
    render::ReflectionCapturePlan plan(allocator);
    const RenderReflectionCaptureAdd adds[] = {
        {Capture(0), Sphere(300.0)}, {Capture(1), Sphere(100.0)}, {Capture(2), Sphere(200.0)}};
    SceneChangeList first;
    first.reflectionCaptureAdds = adds;
    Apply(table, first);

    // 장면이 준비되기 전에는 찍지 않고, 첫 적재도 끝난 것이 아니다.
    REQUIRE(table.PlanCaptures(
        PlanInputs(false, 0.0, render::DefaultMaxReflectionCaptures, 1, false), plan));
    CHECK(plan.captures.IsEmpty() && plan.shadingRows.IsEmpty());
    // 준비된 첫 프레임: 예산 1이어도 셋 모두(slot 0·1·2) 찍고 셰이딩은 반경 순(1, 2, 0)이다.
    REQUIRE(table.PlanCaptures(
        PlanInputs(false, 0.0, render::DefaultMaxReflectionCaptures, 1, true), plan));
    REQUIRE(plan.captures.Size() == 3);
    CHECK(plan.captures[0].row == 0 && plan.captures[0].slot == 0);
    CHECK(plan.captures[1].row == 1 && plan.captures[1].slot == 1);
    CHECK(plan.captures[2].row == 2 && plan.captures[2].slot == 2);
    REQUIRE(plan.shadingRows.Size() == 3);
    CHECK(plan.shadingRows[0] == 1 && plan.shadingRows[1] == 2 && plan.shadingRows[2] == 0);
    CHECK(plan.slotCount == 3);
    // 다 찍으면 대기가 없다.
    REQUIRE(table.PlanCaptures(
        PlanInputs(false, 0.0, render::DefaultMaxReflectionCaptures, 1, true), plan));
    CHECK(plan.captures.IsEmpty() && plan.shadingRows.Size() == 3 && !plan.recaptureAll);

    // 찍는 위치가 바뀌면 다시 찍기 대기지만 옛 cube로 셰이딩한다(같은 slot).
    RenderReflectionCaptureDesc movedDesc = Sphere(200.0);
    movedDesc.captureOffset = Vec3d(0.0, 0.0, 5.0);
    const RenderReflectionCaptureUpdate updates[] = {{Capture(2), movedDesc}};
    SceneChangeList second;
    second.reflectionCaptureUpdates = updates;
    Apply(table, second);
    REQUIRE(table.PlanCaptures(
        PlanInputs(false, 0.0, render::DefaultMaxReflectionCaptures, 0, true), plan));
    CHECK(plan.captures.Size() == 1 && plan.captures[0].row == 2 && plan.captures[0].slot == 2);

    // sky light가 생기면 모두 다시 찍는다(예산 0 = 대기 전부), 문턱이 같으면 다시 찍지 않는다.
    REQUIRE(table.PlanCaptures(
        PlanInputs(true, 1000.0, render::DefaultMaxReflectionCaptures, 0, true), plan));
    CHECK(plan.recaptureAll && plan.captures.Size() == 3 && plan.shadingRows.Size() == 3);
    REQUIRE(table.PlanCaptures(
        PlanInputs(true, 1000.0, render::DefaultMaxReflectionCaptures, 0, true), plan));
    CHECK(!plan.recaptureAll && plan.captures.IsEmpty());
    REQUIRE(table.PlanCaptures(
        PlanInputs(true, 2000.0, render::DefaultMaxReflectionCaptures, 0, true), plan));
    CHECK(plan.recaptureAll && plan.captures.Size() == 3);

    // 제거한 행의 slot(0)은 다음 capture가 다시 쓴다.
    const RenderReflectionCaptureId removes[] = {Capture(0)};
    const RenderReflectionCaptureAdd more[] = {{Capture(3), Sphere(50.0)}};
    SceneChangeList third;
    third.reflectionCaptureRemoves = removes;
    third.reflectionCaptureAdds = more;
    Apply(table, third);
    REQUIRE(table.PlanCaptures(
        PlanInputs(true, 2000.0, render::DefaultMaxReflectionCaptures, 0, true), plan));
    REQUIRE(plan.captures.Size() == 1);
    CHECK(plan.captures[0].row == 3 && plan.captures[0].slot == 0);
    CHECK(plan.shadingRows.Size() == 3 && plan.shadingRows[0] == 3);

    // 한도 2: 등록 순 앞 둘(행 1·2)만 남고 행 3은 밀려 slot을 놓는다(Warning은 Renderer가 낸다).
    REQUIRE(table.PlanCaptures(PlanInputs(true, 2000.0, 2, 0, true), plan));
    CHECK(plan.dropped == 1 && plan.shadingRows.Size() == 2);
    CHECK(table.Slot(3) == render::ReflectionCaptureNoSlot);
    // 한도가 풀리면 행 3은 다시 찍는다.
    REQUIRE(table.PlanCaptures(
        PlanInputs(true, 2000.0, render::DefaultMaxReflectionCaptures, 0, true), plan));
    CHECK(plan.captures.Size() == 1 && plan.captures[0].row == 3);

    // 찍기를 미루면(장면 준비 전) 대기를 고르지 않고 셰이딩 목록만 만든다.
    table.MarkNotCaptured(3);
    REQUIRE(table.PlanCaptures(
        PlanInputs(true, 2000.0, render::DefaultMaxReflectionCaptures, 0, false), plan));
    CHECK(plan.captures.IsEmpty() && plan.shadingRows.Size() == 2);
    // 미루기가 끝나면 다시 찍는다(slot은 그대로).
    REQUIRE(table.PlanCaptures(
        PlanInputs(true, 2000.0, render::DefaultMaxReflectionCaptures, 0, true), plan));
    CHECK(plan.captures.Size() == 1 && plan.captures[0].row == 3 &&
          plan.captures[0].slot == table.Slot(3) && plan.shadingRows.Size() == 3);
}

// 첫 적재가 끝난 뒤의 예산(30.3절, 개정 628): 나중에 들어온 capture 둘은 예산 1이면 두 프레임에
// 나눠 찍고, 찍히지 않은 것은 셰이딩에서 빠진다.
TEST(Renderer_ReflectionCapturePlanBudgetAfterFirstLoad) {
    SystemAllocator allocator;
    ReflectionCaptureTable table(allocator);
    render::ReflectionCapturePlan plan(allocator);
    const RenderReflectionCaptureAdd adds[] = {{Capture(0), Sphere(300.0)}};
    SceneChangeList first;
    first.reflectionCaptureAdds = adds;
    Apply(table, first);
    REQUIRE(table.PlanCaptures(
        PlanInputs(false, 0.0, render::DefaultMaxReflectionCaptures, 1, true), plan));
    CHECK(plan.captures.Size() == 1);
    // 대기가 비어 첫 적재가 끝난다.
    REQUIRE(table.PlanCaptures(
        PlanInputs(false, 0.0, render::DefaultMaxReflectionCaptures, 1, true), plan));
    CHECK(plan.captures.IsEmpty());

    const RenderReflectionCaptureAdd more[] = {{Capture(1), Sphere(100.0)},
                                               {Capture(2), Sphere(200.0)}};
    SceneChangeList second;
    second.reflectionCaptureAdds = more;
    Apply(table, second);
    REQUIRE(table.PlanCaptures(
        PlanInputs(false, 0.0, render::DefaultMaxReflectionCaptures, 1, true), plan));
    CHECK(plan.captures.Size() == 1 && plan.captures[0].row == 1);
    CHECK(plan.shadingRows.Size() == 2 && plan.slotCount == 2);
    REQUIRE(table.PlanCaptures(
        PlanInputs(false, 0.0, render::DefaultMaxReflectionCaptures, 1, true), plan));
    CHECK(plan.captures.Size() == 1 && plan.captures[0].row == 2);
    CHECK(plan.shadingRows.Size() == 3 && plan.slotCount == 3);
}

// 첫 적재를 끝낸 표를 만든다(행 0–2, 위치 x = 0·1000·2000, 모두 찍힘).
namespace {

void FillCapturedTable(ReflectionCaptureTable& table, render::ReflectionCapturePlan& plan,
                       bool runtime) noexcept {
    RenderReflectionCaptureAdd adds[3];
    for (uint32 index = 0; index < 3; ++index) {
        adds[index].id = Capture(index);
        adds[index].desc = SphereAt(1000.0 * index);
        adds[index].desc.runtimeCapture = runtime;
    }

    SceneChangeList changes;
    changes.reflectionCaptureAdds = adds;
    Apply(table, changes);
    CHECK(table.PlanCaptures(AnimatedInputs(0.0f), plan).IsOk());
    CHECK(plan.captures.Size() == 3);
    CHECK(table.PlanCaptures(AnimatedInputs(0.0f), plan).IsOk());
    CHECK(plan.captures.IsEmpty() && plan.shadingRows.Size() == 3);
}

void RefreshCaptures(ReflectionCaptureTable& table,
                     Span<const render::RenderReflectionCaptureRefresh> refreshes) noexcept {
    SceneChangeList changes;
    changes.reflectionCaptureRefreshes = refreshes;
    Apply(table, changes);
}

} // namespace

// 다시 찍는 순서(53.9절): immediate는 예산 밖, 그 뒤 요청 → 가까운 것 → 먼저 바뀐 것이다.
TEST(Renderer_ReflectionCaptureRefreshOrder) {
    SystemAllocator allocator;
    ReflectionCaptureTable table(allocator);
    render::ReflectionCapturePlan plan(allocator);
    FillCapturedTable(table, plan, false);

    // 셋 모두 옮긴다(행 0이 먼저 바뀜). view는 행 2 가까이다.
    RenderReflectionCaptureUpdate updates[3];
    for (uint32 index = 0; index < 3; ++index) {
        updates[index].id = Capture(index);
        updates[index].desc = SphereAt(1000.0 * index + 1.0);
    }

    SceneChangeList moved;
    moved.reflectionCaptureUpdates = updates;
    Apply(table, moved);
    render::ReflectionCapturePlanInputs inputs = AnimatedInputs(0.0f);
    inputs.hasViewOrigin = true;
    inputs.viewOrigin = Vec3d(1900.0, 0.0, 0.0);
    REQUIRE(table.PlanCaptures(inputs, plan));
    CHECK(plan.captures.Size() == 1 && plan.captures[0].row == 2);

    // 요청한 행 0이 가까운 행 1보다 먼저다. immediate인 행 2는 예산에 들지 않는다.
    const render::RenderReflectionCaptureRefresh requests[] = {{Capture(0)},
                                                               {Capture(2), true, false}};
    RefreshCaptures(table, requests);
    REQUIRE(table.PlanCaptures(inputs, plan));
    REQUIRE(plan.captures.Size() == 2);
    CHECK(plan.captures[0].row == 2 && plan.captures[1].row == 0);
    REQUIRE(table.PlanCaptures(inputs, plan));
    CHECK(plan.captures.Size() == 1 && plan.captures[0].row == 1);
    REQUIRE(table.PlanCaptures(inputs, plan));
    CHECK(plan.captures.IsEmpty());
}

// fade-in(53.9절): 첫 적재분은 바로 1, 나중에 찍힌 것은 0에서 시간만큼 올라오고, 실시간 view가
// 없으면 바로 끝난다. immediate는 fade가 없다.
TEST(Renderer_ReflectionCaptureFadeIn) {
    SystemAllocator allocator;
    ReflectionCaptureTable table(allocator);
    render::ReflectionCapturePlan plan(allocator);
    FillCapturedTable(table, plan, false);
    CHECK(table.SlotUse(0).fade == 1.0f);

    const RenderReflectionCaptureAdd adds[] = {{Capture(3), SphereAt(3000.0)}};
    SceneChangeList added;
    added.reflectionCaptureAdds = adds;
    Apply(table, added);
    REQUIRE(table.PlanCaptures(AnimatedInputs(0.25f), plan));
    CHECK(plan.captures.Size() == 1 && plan.captures[0].row == 3);
    CHECK(plan.shadingRows.Size() == 4 && table.SlotUse(3).fade == 0.0f);
    REQUIRE(table.PlanCaptures(AnimatedInputs(0.25f), plan));
    CHECK(table.SlotUse(3).fade == 0.25f);
    REQUIRE(table.PlanCaptures(AnimatedInputs(0.5f), plan));
    CHECK(table.SlotUse(3).fade == 0.75f);
    render::ReflectionCapturePlanInputs still = AnimatedInputs(0.0f);
    still.animate = false;
    REQUIRE(table.PlanCaptures(still, plan));
    CHECK(table.SlotUse(3).fade == 1.0f);

    // 아직 찍지 않은 capture의 immediate 요청은 fade 없이 나온다.
    const RenderReflectionCaptureAdd later[] = {{Capture(4), SphereAt(4000.0)}};
    const render::RenderReflectionCaptureRefresh requests[] = {{Capture(4), true, false}};
    SceneChangeList immediate;
    immediate.reflectionCaptureAdds = later;
    immediate.reflectionCaptureRefreshes = requests;
    Apply(table, immediate);
    REQUIRE(table.PlanCaptures(AnimatedInputs(0.25f), plan));
    CHECK(plan.captures.Size() == 1 && table.SlotUse(4).fade == 1.0f);
}

// 부드러운 다시 찍기(53.9절): 새 slot에 찍고 옛 slot을 섞는 동안 잡는다. 섞는 중의 부드러운 요청은
// 끝날 때까지 기다리고, 한도가 차면 그 자리에 찍으며, 새 그림이 모자라면 옛 slot으로 돌아간다.
TEST(Renderer_ReflectionCaptureSmoothRefresh) {
    SystemAllocator allocator;
    ReflectionCaptureTable table(allocator);
    render::ReflectionCapturePlan plan(allocator);
    FillCapturedTable(table, plan, false);
    const uint32 oldSlot = table.Slot(1);
    const render::RenderReflectionCaptureRefresh smooth[] = {{Capture(1), false, true}};
    RefreshCaptures(table, smooth);
    REQUIRE(table.PlanCaptures(AnimatedInputs(0.5f), plan));
    REQUIRE(plan.captures.Size() == 1);
    CHECK(plan.captures[0].row == 1 && plan.captures[0].slot == 3 && plan.slotCount == 4);
    render::ReflectionCaptureSlotUse use = table.SlotUse(1);
    CHECK(use.slot == 3 && use.blendSlot == oldSlot && use.blend == 0.0f && use.fade == 1.0f);

    // 섞는 동안 온 부드러운 요청은 기다린다.
    REQUIRE(table.PlanCaptures(AnimatedInputs(0.5f), plan));
    CHECK(table.SlotUse(1).blend == 0.25f);
    RefreshCaptures(table, smooth);
    REQUIRE(table.PlanCaptures(AnimatedInputs(1.0f), plan));
    CHECK(plan.captures.IsEmpty() && table.SlotUse(1).blend == 0.75f);
    // 섞기가 끝난 프레임에 옛 slot을 놓고, 기다리던 요청이 그 slot에 찍는다.
    REQUIRE(table.PlanCaptures(AnimatedInputs(0.5f), plan));
    REQUIRE(plan.captures.Size() == 1);
    CHECK(plan.captures[0].slot == oldSlot && table.SlotUse(1).blendSlot == 3);

    // 새 그림이 모자랐다: 옛 slot(3)으로 셰이딩하면서 다시 찍는다.
    table.MarkNotCaptured(1);
    CHECK(table.Slot(1) == 3 && table.SlotUse(1).blendSlot == render::ReflectionCaptureNoSlot);
    render::ReflectionCapturePlanInputs wait = AnimatedInputs(0.5f);
    wait.allowCapture = false;
    REQUIRE(table.PlanCaptures(wait, plan));
    CHECK(plan.captures.IsEmpty() && plan.shadingRows.Size() == 3);
    REQUIRE(table.PlanCaptures(AnimatedInputs(0.5f), plan));
    CHECK(plan.captures.Size() == 1 && plan.captures[0].slot == oldSlot &&
          table.SlotUse(1).blendSlot == 3);

    // 섞는 중에 빼면 두 slot을 모두 놓는다.
    const RenderReflectionCaptureId removes[] = {Capture(1)};
    SceneChangeList removed;
    removed.reflectionCaptureRemoves = removes;
    Apply(table, removed);
    REQUIRE(table.PlanCaptures(AnimatedInputs(0.5f), plan));
    CHECK(plan.shadingRows.Size() == 2 && plan.slotCount == 3);

    // slot 한도(2)가 차 있으면 같은 slot에 바로 찍는다.
    const render::RenderReflectionCaptureRefresh full[] = {{Capture(0), false, true}};
    RefreshCaptures(table, full);
    render::ReflectionCapturePlanInputs limited = AnimatedInputs(0.5f);
    limited.limit = 2;
    const uint32 slot = table.Slot(0);
    REQUIRE(table.PlanCaptures(limited, plan));
    CHECK(plan.captures.Size() == 1 && plan.captures[0].slot == slot &&
          table.SlotUse(0).blendSlot == render::ReflectionCaptureNoSlot);
}

// 계속 찍기(53.9절): 대기가 없으면 runtimeCapture 행을 가장 오래된 것부터 하나씩 돈다. 대기가
// 있으면 그것이 먼저이고, 실시간 view가 없거나 꺼진 capture는 돌지 않는다.
TEST(Renderer_ReflectionCaptureContinuous) {
    SystemAllocator allocator;
    ReflectionCaptureTable table(allocator);
    render::ReflectionCapturePlan plan(allocator);
    FillCapturedTable(table, plan, true);
    render::ReflectionCapturePlanInputs inputs = AnimatedInputs(0.1f);
    inputs.continuous = true;
    for (uint32 frame = 0; frame < 6; ++frame) {
        REQUIRE(table.PlanCaptures(inputs, plan));
        REQUIRE(plan.captures.Size() == 1);
        CHECK(plan.captures[0].row == frame % 3);
        CHECK(plan.captures[0].slot == table.Slot(frame % 3) && table.SlotUse(0).fade == 1.0f);
    }

    const render::RenderReflectionCaptureRefresh requests[] = {{Capture(2)}};
    RefreshCaptures(table, requests);
    REQUIRE(table.PlanCaptures(inputs, plan));
    CHECK(plan.captures.Size() == 1 && plan.captures[0].row == 2);
    inputs.animate = false;
    REQUIRE(table.PlanCaptures(inputs, plan));
    CHECK(plan.captures.IsEmpty());

    ReflectionCaptureTable fixedTable(allocator);
    FillCapturedTable(fixedTable, plan, false);
    inputs.animate = true;
    REQUIRE(fixedTable.PlanCaptures(inputs, plan));
    CHECK(plan.captures.IsEmpty());
}

// 텍스처의 큰 mip을 기다리기(Docs/Design/TextureStreaming 5.7.7절): 한 번도 찍지 않은 장면
// capture만 미룬다. 기다리는 동안 첫 적재는 끝난 것이 아니므로, 끝난 프레임에 예산과 상관없이 모두
// 찍는다.
TEST(Renderer_ReflectionCaptureWaitsForTextures) {
    SystemAllocator allocator;
    ReflectionCaptureTable table(allocator);
    render::ReflectionCapturePlan plan(allocator);
    RenderReflectionCaptureDesc specified = Sphere(100.0);
    specified.source = render::RenderReflectionCaptureSource::SpecifiedCubemap;
    specified.cubemap = render::RenderTextureRef{SlotHandle{7, 1}};
    specified.cubemapMips = 3;
    const RenderReflectionCaptureAdd adds[] = {
        {Capture(0), SphereAt(0.0)}, {Capture(1), specified}, {Capture(2), SphereAt(2000.0)}};
    SceneChangeList first;
    first.reflectionCaptureAdds = adds;
    Apply(table, first);
    render::ReflectionCapturePlanInputs inputs = AnimatedInputs(0.1f);
    inputs.texturesSettling = true;
    // 적재 중에는 텍스처를 기다린다고 하지 않는다.
    inputs.allowCapture = false;
    REQUIRE(table.PlanCaptures(inputs, plan));
    CHECK(plan.waitingForTextures == 0 && !plan.textureWaitStarted);
    inputs.allowCapture = true;
    // 지정 cube는 텍스처와 상관없이 찍는다.
    REQUIRE(table.PlanCaptures(inputs, plan));
    REQUIRE(plan.captures.Size() == 1);
    CHECK(plan.captures[0].row == 1 && plan.shadingRows.Size() == 1);
    CHECK(plan.waitingForTextures == 2 && plan.textureWaitStarted);
    REQUIRE(table.PlanCaptures(inputs, plan));
    CHECK(plan.captures.IsEmpty() && plan.waitingForTextures == 2 && !plan.textureWaitStarted);
    inputs.texturesSettling = false;
    REQUIRE(table.PlanCaptures(inputs, plan));
    CHECK(plan.captures.Size() == 2 && plan.shadingRows.Size() == 3);
    CHECK(plan.waitingForTextures == 0);
    REQUIRE(table.PlanCaptures(inputs, plan));
    CHECK(plan.captures.IsEmpty());

    // 이미 찍은 것의 다시 찍기와 바뀐 sky는 기다리지 않는다.
    inputs.texturesSettling = true;
    const render::RenderReflectionCaptureRefresh requests[] = {{Capture(2)}};
    RefreshCaptures(table, requests);
    REQUIRE(table.PlanCaptures(inputs, plan));
    CHECK(plan.captures.Size() == 1 && plan.captures[0].row == 2);
    inputs.capturesPerFrame = 0;
    inputs.skyLightPresent = true;
    inputs.skyDistanceThreshold = 1000.0;
    REQUIRE(table.PlanCaptures(inputs, plan));
    CHECK(plan.recaptureAll && plan.captures.Size() == 3 && plan.waitingForTextures == 0);
}

// 다시 찍은 그림이 모자라 되돌린 capture(MarkNotCaptured)도 보이던 것이면 텍스처를 기다리지 않는다.
// 기다리면 그동안 반사가 사라진다. 처음 찍은 그림이 바로 모자랐던 것은 보인 적이 없으므로 기다린다.
TEST(Renderer_ReflectionCaptureRetriesWhileTexturesSettle) {
    SystemAllocator allocator;
    ReflectionCaptureTable table(allocator);
    render::ReflectionCapturePlan plan(allocator);
    const RenderReflectionCaptureAdd adds[] = {{Capture(0), SphereAt(0.0)}};
    SceneChangeList first;
    first.reflectionCaptureAdds = adds;
    Apply(table, first);
    render::ReflectionCapturePlanInputs inputs = AnimatedInputs(0.1f);
    REQUIRE(table.PlanCaptures(inputs, plan));
    REQUIRE(plan.captures.Size() == 1);
    table.MarkNotCaptured(0);
    inputs.texturesSettling = true;
    REQUIRE(table.PlanCaptures(inputs, plan));
    CHECK(plan.captures.IsEmpty() && plan.shadingRows.IsEmpty() && plan.waitingForTextures == 1);
    inputs.texturesSettling = false;
    REQUIRE(table.PlanCaptures(inputs, plan));
    REQUIRE(plan.captures.Size() == 1);

    // 다음 계획까지 남았으므로 보였다. 두 번 이어서 모자라도 바로 다시 찍는다.
    inputs.texturesSettling = true;
    const render::RenderReflectionCaptureRefresh requests[] = {{Capture(0)}};
    RefreshCaptures(table, requests);
    for (uint32 attempt = 0; attempt < 3; ++attempt) {
        REQUIRE(table.PlanCaptures(inputs, plan));
        CHECK(plan.captures.Size() == 1 && plan.shadingRows.Size() == 1);
        CHECK(plan.waitingForTextures == 0);
        table.MarkNotCaptured(0);
    }

    // 지우고 같은 자리에 넣은 것은 새것이다.
    const render::RenderReflectionCaptureId removes[] = {Capture(0)};
    RenderReflectionCaptureAdd again{Capture(0), SphereAt(0.0)};
    again.id.slot.generation = 2;
    SceneChangeList changes;
    changes.reflectionCaptureRemoves = removes;
    changes.reflectionCaptureAdds = Span<const RenderReflectionCaptureAdd>(&again, 1);
    Apply(table, changes);
    REQUIRE(table.PlanCaptures(inputs, plan));
    CHECK(plan.captures.IsEmpty() && plan.waitingForTextures == 1);
}

// 한도 밖으로 밀려 slot을 놓은 capture는 보여 줄 그림이 없다. 돌아오면 새것처럼 텍스처를 기다린다.
TEST(Renderer_ReflectionCaptureWaitsAgainAfterLosingItsSlot) {
    SystemAllocator allocator;
    ReflectionCaptureTable table(allocator);
    render::ReflectionCapturePlan plan(allocator);
    FillCapturedTable(table, plan, false);
    render::ReflectionCapturePlanInputs inputs = AnimatedInputs(0.1f);
    REQUIRE(table.PlanCaptures(inputs, plan));
    REQUIRE(plan.captures.IsEmpty() && plan.shadingRows.Size() == 3);
    const uint32 limit = inputs.limit;
    inputs.limit = 2;
    REQUIRE(table.PlanCaptures(inputs, plan));
    REQUIRE(plan.shadingRows.Size() == 2 && plan.dropped == 1);
    inputs.limit = limit;
    inputs.texturesSettling = true;
    REQUIRE(table.PlanCaptures(inputs, plan));
    CHECK(plan.captures.IsEmpty() && plan.waitingForTextures == 1);
    CHECK(plan.shadingRows.Size() == 2);
    inputs.texturesSettling = false;
    REQUIRE(table.PlanCaptures(inputs, plan));
    CHECK(plan.captures.Size() == 1 && plan.shadingRows.Size() == 3);
}

// 새 capture가 텍스처를 기다리는 동안에도 계속 찍기는 이미 찍은 것끼리 돈다.
TEST(Renderer_ReflectionCaptureContinuesWhileTexturesSettle) {
    SystemAllocator allocator;
    ReflectionCaptureTable table(allocator);
    render::ReflectionCapturePlan plan(allocator);
    FillCapturedTable(table, plan, true);
    RenderReflectionCaptureAdd late{Capture(3), SphereAt(3000.0)};
    late.desc.runtimeCapture = true;
    SceneChangeList changes;
    changes.reflectionCaptureAdds = Span<const RenderReflectionCaptureAdd>(&late, 1);
    Apply(table, changes);
    render::ReflectionCapturePlanInputs inputs = AnimatedInputs(0.1f);
    inputs.continuous = true;
    inputs.texturesSettling = true;
    for (uint32 frame = 0; frame < 6; ++frame) {
        REQUIRE(table.PlanCaptures(inputs, plan));
        REQUIRE(plan.captures.Size() == 1);
        CHECK(plan.captures[0].row == frame % 3 && plan.waitingForTextures == 1);
        CHECK(plan.textureWaitStarted == (frame == 0));
    }

    inputs.texturesSettling = false;
    REQUIRE(table.PlanCaptures(inputs, plan));
    CHECK(plan.captures.Size() == 1 && plan.captures[0].row == 3);
}

// 실행 중 capture 값(53.9절): 켠 capture의 face view만 먼 거리와 sky light 배율을 받는다.
TEST(Renderer_ReflectionCaptureRuntimeViews) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    render::RendererDesc desc{&scheduler, render::DefaultFrameSlots};
    render::Renderer renderer(allocator, desc);
    RenderReflectionCaptureDesc runtime = Sphere(300.0);
    runtime.maxViewDistance = 800.0;
    runtime.finiteFarPlane = true;
    runtime.runtimeSkyLightScale = Vec3(0.5f, 0.25f, 0.0f);
    RenderReflectionCaptureDesc ignored = runtime;
    runtime.runtimeCapture = true;
    const RenderReflectionCaptureAdd adds[] = {{Capture(0), runtime}, {Capture(1), ignored}};
    render::RendererFramePacket packet;
    packet.scene = render::RenderSceneId{12, 1, 0};
    packet.changes.reflectionCaptureAdds = adds;
    REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
    const render::ReflectionCaptureFrame& frame = renderer.ReflectionCaptures();
    REQUIRE(frame.jobs.Size() == 2);
    CHECK(frame.jobs[0].skyLightScale == Vec3(0.5f, 0.25f, 0.0f) &&
          frame.jobs[0].maxViewDistance == 800.0 && frame.jobs[0].finiteFarPlane);
    CHECK(frame.jobs[1].skyLightScale == Vec3(1.0f, 1.0f, 1.0f) &&
          frame.jobs[1].maxViewDistance == 0.0 && !frame.jobs[1].finiteFarPlane);
    for (const render::RenderViewResult& view : renderer.Views()) {
        REQUIRE(view.reflectionCapture);
        const uint32 planes = view.view.frustum.planeCount;
        CHECK(planes == (view.captureJob == 0 ? render::OrthographicFrustumPlanes
                                              : render::PerspectiveFrustumPlanes));
    }
}

// RS7b5c: 지정 cube capture는 cube가 있으면 찍기·셰이딩에 들고(job에 원본·mip 수·각도를 싣고 face
// view는 없다), null cube면 빠진다. 장면 capture는 face view 6개다.
TEST(Renderer_ReflectionCaptureSpecifiedJobs) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    render::RendererDesc desc{&scheduler, render::DefaultFrameSlots};
    desc.reflectionCapturesPerFrame = 0;
    render::Renderer renderer(allocator, desc);
    RenderReflectionCaptureDesc specified = Sphere(300.0);
    specified.source = render::RenderReflectionCaptureSource::SpecifiedCubemap;
    specified.cubemap = render::RenderTextureRef{SlotHandle{7, 1}};
    specified.cubemapMips = 3;
    specified.sourceCubemapAngle = 45.0;
    RenderReflectionCaptureDesc empty = specified;
    empty.cubemap = render::RenderTextureRef{};
    empty.cubemapMips = 0;
    const RenderReflectionCaptureAdd adds[] = {
        {Capture(0), specified}, {Capture(1), empty}, {Capture(2), Sphere(100.0)}};
    render::RendererFramePacket packet;
    packet.scene = render::RenderSceneId{12, 1, 0};
    packet.changes.reflectionCaptureAdds = adds;
    REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
    const render::ReflectionCaptureFrame& frame = renderer.ReflectionCaptures();
    REQUIRE(frame.jobs.Size() == 2);
    CHECK(frame.jobs[0].row == 0 && frame.jobs[0].specified);
    CHECK(frame.jobs[0].cubemap.slot == (SlotHandle{7, 1}) && frame.jobs[0].cubemapMips == 3);
    CHECK(frame.jobs[0].sourceCubemapAngle == 45.0);
    CHECK(frame.jobs[1].row == 2 && !frame.jobs[1].specified);
    CHECK(frame.shadingDescs.Size() == 2 && frame.slotCount == 2);
    uint32 captureViews = 0;
    for (const render::RenderViewResult& view : renderer.Views()) {
        captureViews += view.reflectionCapture ? 1u : 0u;
        CHECK(!view.reflectionCapture || view.captureJob == 1);
    }

    CHECK(captureViews == render::ReflectionCaptureFaceCount);
}

// 반사 capture face view의 fog pass(44.5f절 개정 451 — UE ShouldRenderFogForView): 안개가 반사
// capture에 보이지 않으면 fog pass를 돌지 않고(안개 상수는 있다), 보이면 돈다.
TEST(Renderer_ReflectionCaptureFogPass) {
    const bool visibilities[] = {false, true};
    for (const bool visible : visibilities) {
        SystemAllocator allocator;
        WorkerScheduler scheduler(allocator);
        render::RendererDesc desc{&scheduler, render::DefaultFrameSlots};
        desc.reflectionCapturesPerFrame = 0;
        render::Renderer renderer(allocator, desc);
        const RenderReflectionCaptureAdd adds[] = {{Capture(0), Sphere(100.0)}};
        render::RendererFramePacket packet;
        packet.scene = render::RenderSceneId{14, 1, 0};
        packet.changes.reflectionCaptureAdds = adds;
        packet.changes.fogChanged = true;
        packet.changes.fog.present = true;
        packet.changes.fog.visibleInReflectionCaptures = visible;
        REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
        uint32 captureViews = 0;
        for (const render::RenderViewResult& view : renderer.Views()) {
            if (!view.reflectionCapture) {
                continue;
            }

            ++captureViews;
            CHECK(view.fog && view.heightFog);
            CHECK(view.fogPass == visible);
        }

        CHECK(captureViews == render::ReflectionCaptureFaceCount);
    }
}

// 장면 capture sky light 계획(30.3절 RS7b5c2)의 시험 값이다: 작은 cube, 문턱 거리 둘, 근평면보다
// 작은 문턱.
constexpr uint32 SkyCaptureTestResolution = 32;
constexpr double SkyCaptureTestThreshold = 1000.0;
constexpr double SkyCaptureTestMovedThreshold = 2000.0;
constexpr double SkyCaptureTestNearPlane = 5.0;

render::RenderSkyLightDesc SceneCaptureSky() noexcept {
    render::RenderSkyLightDesc sky;
    sky.present = true;
    sky.source = render::RenderSkyLightSource::CapturedScene;
    sky.realTimeCapture = false;
    sky.cubemapResolution = SkyCaptureTestResolution;
    sky.capturePosition = Vec3d(10.0, 20.0, 30.0);
    sky.skyDistanceThreshold = SkyCaptureTestThreshold;
    return sky;
}

// 마지막 프레임의 sky face view 수다(반사 capture face view 앞에 와야 한다 — 어기면 큰 수).
uint32 SkyCaptureViews(const render::Renderer& renderer) noexcept {
    uint32 sky = 0;
    bool reflectionSeen = false;
    for (const render::RenderViewResult& view : renderer.Views()) {
        if (view.skyLightCapture) {
            sky += reflectionSeen || !view.reflectionCapture ? 100u : 1u;
        } else if (view.reflectionCapture) {
            reflectionSeen = true;
        }
    }

    return sky;
}

TEST(Renderer_SkyLightSceneCaptureViews) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    render::RendererDesc desc{&scheduler, render::DefaultFrameSlots};
    desc.reflectionCapturesPerFrame = 0;
    render::Renderer renderer(allocator, desc);
    const render::RenderSceneId scene{13, 1, 0};
    const auto apply = [&](const render::SceneChangeList& changes) {
        render::RendererFramePacket packet;
        packet.scene = scene;
        packet.changes = changes;
        return renderer.ApplyFrame(packet, renderer.FrameNumber() + 1).IsOk();
    };
    const auto withSky = [](const render::RenderSkyLightDesc& sky) {
        render::SceneChangeList changes;
        changes.skyLightChanged = true;
        changes.skyLight = sky;
        return changes;
    };

    // 첫 프레임: face view 6개(문턱이 near, 노출 1, capture 표지)가 반사 capture view 앞이다.
    const RenderReflectionCaptureAdd adds[] = {{Capture(0), Sphere(100.0)}};
    render::SceneChangeList first = withSky(SceneCaptureSky());
    first.reflectionCaptureAdds = adds;
    REQUIRE(apply(first));
    const render::SkyLightFrame& frame = renderer.SkyLight();
    CHECK(frame.present && frame.sceneCapture && frame.captureViews);
    CHECK(!frame.atmosphere && !frame.fog && frame.exposure == 1.0f);
    CHECK(frame.firstCaptureView == 0);
    CHECK(SkyCaptureViews(renderer) == render::ReflectionCaptureFaceCount);
    REQUIRE(renderer.Views().Size() == 2 * render::ReflectionCaptureFaceCount);
    for (uint32 face = 0; face < render::ReflectionCaptureFaceCount; ++face) {
        const render::RenderViewResult& view = renderer.Views()[face];
        CHECK(view.skyLightCapture && view.reflectionCapture && view.captureFace == face);
        CHECK(view.view.nearPlane == SkyCaptureTestThreshold);
        const int32 side = static_cast<int32>(SkyCaptureTestResolution);
        CHECK(view.view.renderSize == IntVec2(side, side));
        CHECK(view.view.preExposure == 1.0f);
        CHECK(view.constants.reflectionCaptureParameters.x == 1u);
        CHECK(view.view.cameraLocation == Vec3d(10.0, 20.0, 30.0));
    }

    // 바뀜 없음·색만 바뀜은 다시 찍지 않는다.
    REQUIRE(apply(render::SceneChangeList{}));
    CHECK(renderer.SkyLight().sceneCapture && !renderer.SkyLight().captureViews);
    CHECK(SkyCaptureViews(renderer) == 0);
    render::RenderSkyLightDesc brighter = SceneCaptureSky();
    brighter.color = Vec3d(4.0, 4.0, 4.0);
    REQUIRE(apply(withSky(brighter)));
    CHECK(!renderer.SkyLight().captureViews);

    // 문턱이 바뀌면 다시 찍는다(near가 따라간다).
    render::RenderSkyLightDesc moved = brighter;
    moved.skyDistanceThreshold = SkyCaptureTestMovedThreshold;
    REQUIRE(apply(withSky(moved)));
    CHECK(renderer.SkyLight().captureViews);
    REQUIRE(SkyCaptureViews(renderer) == render::ReflectionCaptureFaceCount);
    CHECK(renderer.Views()[renderer.SkyLight().firstCaptureView].view.nearPlane ==
          SkyCaptureTestMovedThreshold);

    // GPU가 청하면 다음 프레임에 찍는다.
    REQUIRE(apply(render::SceneChangeList{}));
    CHECK(!renderer.SkyLight().captureViews);
    renderer.RetrySkyLightCapture(scene, render::SkyLightCaptureRetry::CubeMissing);
    REQUIRE(apply(render::SceneChangeList{}));
    CHECK(renderer.SkyLight().captureViews);

    // 장면 적재 중이면 미루고, 끝나면 찍는다.
    renderer.RetrySkyLightCapture(scene, render::SkyLightCaptureRetry::SkippedMeshes);
    render::SceneChangeList loading;
    loading.pendingLoads = 1;
    REQUIRE(apply(loading));
    CHECK(renderer.SkyLight().sceneCapture && !renderer.SkyLight().captureViews);
    CHECK(SkyCaptureViews(renderer) == 0);
    REQUIRE(apply(render::SceneChangeList{}));
    CHECK(renderer.SkyLight().captureViews);

    // 텍스처의 큰 mip이 올라오는 중이어도 보이던 sky는 바로 찍는다: 바뀌었을 때와, 찍은 것이 모자라
    // 다시 찍을 때다(TextureStreaming 5.7.7절).
    render::SceneChangeList sharpening = withSky(brighter);
    sharpening.texturesSettling = true;
    REQUIRE(apply(sharpening));
    CHECK(renderer.SkyLight().captureViews);
    renderer.RetrySkyLightCapture(scene, render::SkyLightCaptureRetry::SkippedMeshes);
    sharpening = render::SceneChangeList{};
    sharpening.texturesSettling = true;
    REQUIRE(apply(sharpening));
    CHECK(renderer.SkyLight().captureViews);
    renderer.RetrySkyLightCapture(scene, render::SkyLightCaptureRetry::CubeMissing);
    REQUIRE(apply(sharpening));
    CHECK(renderer.SkyLight().captureViews);

    // 새 sky는 기다린다. 처음 찍은 것이 바로 모자랐으면 보인 적이 없으므로 또 기다린다.
    REQUIRE(apply(withSky(render::RenderSkyLightDesc{})));
    CHECK(!renderer.SkyLight().present);
    sharpening = withSky(moved);
    sharpening.texturesSettling = true;
    REQUIRE(apply(sharpening));
    CHECK(renderer.SkyLight().sceneCapture && !renderer.SkyLight().captureViews);
    REQUIRE(apply(render::SceneChangeList{}));
    CHECK(renderer.SkyLight().captureViews);
    renderer.RetrySkyLightCapture(scene, render::SkyLightCaptureRetry::SkippedMeshes);
    sharpening = render::SceneChangeList{};
    sharpening.texturesSettling = true;
    REQUIRE(apply(sharpening));
    CHECK(!renderer.SkyLight().captureViews);
    REQUIRE(apply(render::SceneChangeList{}));
    CHECK(renderer.SkyLight().captureViews);

    // 실시간·지정 cube는 view로 찍지 않고, 다시 장면 capture가 되면 찍는다.
    render::RenderSkyLightDesc realTime = moved;
    realTime.realTimeCapture = true;
    REQUIRE(apply(withSky(realTime)));
    CHECK(!renderer.SkyLight().sceneCapture && !renderer.SkyLight().captureViews);
    CHECK(SkyCaptureViews(renderer) == 0);
    REQUIRE(apply(withSky(moved)));
    CHECK(renderer.SkyLight().captureViews);
    render::RenderSkyLightDesc specified = moved;
    specified.source = render::RenderSkyLightSource::SpecifiedCubemap;
    specified.cubemap = render::RenderTextureRef{SlotHandle{7, 1}};
    specified.cubemapMips = 3;
    REQUIRE(apply(withSky(specified)));
    CHECK(!renderer.SkyLight().sceneCapture && SkyCaptureViews(renderer) == 0);

    // 근평면보다 작은 문턱은 근평면으로 찍는다(Warning).
    render::RenderSkyLightDesc touching = moved;
    touching.skyDistanceThreshold = 0.0;
    REQUIRE(apply(withSky(touching)));
    REQUIRE(SkyCaptureViews(renderer) == render::ReflectionCaptureFaceCount);
    CHECK(renderer.Views()[renderer.SkyLight().firstCaptureView].view.nearPlane ==
          SkyCaptureTestNearPlane);

    // sky light를 지우면 view가 없다.
    render::SceneChangeList off;
    off.skyLightChanged = true;
    REQUIRE(apply(off));
    CHECK(!renderer.SkyLight().present && SkyCaptureViews(renderer) == 0);
}

} // namespace reflection_capture_tests_file
