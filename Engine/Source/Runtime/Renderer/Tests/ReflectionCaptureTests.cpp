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

    // 값 교체는 내용 판을 올린다(다시 찍기 판정).
    const RenderReflectionCaptureUpdate updates[] = {{Capture(0), Sphere(120.0)}};
    SceneChangeList second;
    second.reflectionCaptureUpdates = updates;
    Apply(table, second);
    CHECK(table.ContentVersion(0) > version && table.Desc(0).influenceRadius == 120.0);

    // 계약 위반: 이미 산 index, 오래된 generation, 0 반경, 음수 밝기, 죽은 id 갱신·제거.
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
    Apply(table, third);
    CHECK(table.ContractViolations() == 6 && table.LiveCount() == 2);
    CHECK(logs.Count(LogLevel::Error, ViolationTemplate) == 6);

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

    // 시작 알파가 하한 아래면 capture를 보지 않고 sky × 시작 알파다.
    const Vec3d tiny = render::CompositeReflectionCaptures(
        Span<const ReflectionCaptureShading>(captures, 3), position, ray, 0.0005, sky, sample);
    CHECK(NearVector(tiny, sky * 0.0005));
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
    REQUIRE(table.PlanCaptures(false, 0.0, render::DefaultMaxReflectionCaptures, 1, false, plan));
    CHECK(plan.captures.IsEmpty() && plan.shadingRows.IsEmpty());
    // 준비된 첫 프레임: 예산 1이어도 셋 모두(slot 0·1·2) 찍고 셰이딩은 반경 순(1, 2, 0)이다.
    REQUIRE(table.PlanCaptures(false, 0.0, render::DefaultMaxReflectionCaptures, 1, true, plan));
    REQUIRE(plan.captures.Size() == 3);
    CHECK(plan.captures[0].row == 0 && plan.captures[0].slot == 0);
    CHECK(plan.captures[1].row == 1 && plan.captures[1].slot == 1);
    CHECK(plan.captures[2].row == 2 && plan.captures[2].slot == 2);
    REQUIRE(plan.shadingRows.Size() == 3);
    CHECK(plan.shadingRows[0] == 1 && plan.shadingRows[1] == 2 && plan.shadingRows[2] == 0);
    CHECK(plan.slotCount == 3);
    // 다 찍으면 대기가 없다.
    REQUIRE(table.PlanCaptures(false, 0.0, render::DefaultMaxReflectionCaptures, 1, true, plan));
    CHECK(plan.captures.IsEmpty() && plan.shadingRows.Size() == 3 && !plan.recaptureAll);

    // 값 교체는 다시 찍기 대기지만 옛 cube로 셰이딩한다(같은 slot).
    const RenderReflectionCaptureUpdate updates[] = {{Capture(2), Sphere(250.0)}};
    SceneChangeList second;
    second.reflectionCaptureUpdates = updates;
    Apply(table, second);
    REQUIRE(table.PlanCaptures(false, 0.0, render::DefaultMaxReflectionCaptures, 0, true, plan));
    CHECK(plan.captures.Size() == 1 && plan.captures[0].row == 2 && plan.captures[0].slot == 2);

    // sky light가 생기면 모두 다시 찍는다(예산 0 = 대기 전부), 문턱이 같으면 다시 찍지 않는다.
    REQUIRE(table.PlanCaptures(true, 1000.0, render::DefaultMaxReflectionCaptures, 0, true, plan));
    CHECK(plan.recaptureAll && plan.captures.Size() == 3 && plan.shadingRows.Size() == 3);
    REQUIRE(table.PlanCaptures(true, 1000.0, render::DefaultMaxReflectionCaptures, 0, true, plan));
    CHECK(!plan.recaptureAll && plan.captures.IsEmpty());
    REQUIRE(table.PlanCaptures(true, 2000.0, render::DefaultMaxReflectionCaptures, 0, true, plan));
    CHECK(plan.recaptureAll && plan.captures.Size() == 3);

    // 제거한 행의 slot(0)은 다음 capture가 다시 쓴다.
    const RenderReflectionCaptureId removes[] = {Capture(0)};
    const RenderReflectionCaptureAdd more[] = {{Capture(3), Sphere(50.0)}};
    SceneChangeList third;
    third.reflectionCaptureRemoves = removes;
    third.reflectionCaptureAdds = more;
    Apply(table, third);
    REQUIRE(table.PlanCaptures(true, 2000.0, render::DefaultMaxReflectionCaptures, 0, true, plan));
    REQUIRE(plan.captures.Size() == 1);
    CHECK(plan.captures[0].row == 3 && plan.captures[0].slot == 0);
    CHECK(plan.shadingRows.Size() == 3 && plan.shadingRows[0] == 3);

    // 한도 2: 등록 순 앞 둘(행 1·2)만 남고 행 3은 밀려 slot을 놓는다(Warning은 Renderer가 낸다).
    REQUIRE(table.PlanCaptures(true, 2000.0, 2, 0, true, plan));
    CHECK(plan.dropped == 1 && plan.shadingRows.Size() == 2);
    CHECK(table.Slot(3) == render::ReflectionCaptureNoSlot);
    // 한도가 풀리면 행 3은 다시 찍는다.
    REQUIRE(table.PlanCaptures(true, 2000.0, render::DefaultMaxReflectionCaptures, 0, true, plan));
    CHECK(plan.captures.Size() == 1 && plan.captures[0].row == 3);

    // 찍기를 미루면(장면 준비 전) 대기를 고르지 않고 셰이딩 목록만 만든다.
    table.MarkNotCaptured(3);
    REQUIRE(table.PlanCaptures(true, 2000.0, render::DefaultMaxReflectionCaptures, 0, false, plan));
    CHECK(plan.captures.IsEmpty() && plan.shadingRows.Size() == 2);
    // 미루기가 끝나면 다시 찍는다(slot은 그대로).
    REQUIRE(table.PlanCaptures(true, 2000.0, render::DefaultMaxReflectionCaptures, 0, true, plan));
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
    REQUIRE(table.PlanCaptures(false, 0.0, render::DefaultMaxReflectionCaptures, 1, true, plan));
    CHECK(plan.captures.Size() == 1);
    // 대기가 비어 첫 적재가 끝난다.
    REQUIRE(table.PlanCaptures(false, 0.0, render::DefaultMaxReflectionCaptures, 1, true, plan));
    CHECK(plan.captures.IsEmpty());

    const RenderReflectionCaptureAdd more[] = {{Capture(1), Sphere(100.0)},
                                               {Capture(2), Sphere(200.0)}};
    SceneChangeList second;
    second.reflectionCaptureAdds = more;
    Apply(table, second);
    REQUIRE(table.PlanCaptures(false, 0.0, render::DefaultMaxReflectionCaptures, 1, true, plan));
    CHECK(plan.captures.Size() == 1 && plan.captures[0].row == 1);
    CHECK(plan.shadingRows.Size() == 2 && plan.slotCount == 2);
    REQUIRE(table.PlanCaptures(false, 0.0, render::DefaultMaxReflectionCaptures, 1, true, plan));
    CHECK(plan.captures.Size() == 1 && plan.captures[0].row == 2);
    CHECK(plan.shadingRows.Size() == 3 && plan.slotCount == 3);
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
