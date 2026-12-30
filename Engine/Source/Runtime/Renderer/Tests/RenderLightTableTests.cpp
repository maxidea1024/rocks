#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Fatal.h>
#include <RenderBase/RenderLane.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/RendererFramePacket.h>
#include <Renderer/RenderLightTable.h>
#include <Renderer/RenderScene.h>
#include <Renderer/RenderView.h>
#include <Renderer/Renderer.h>
#include <Renderer/SkyAtmosphere.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <string.h>

// RS1a 시험이다(Docs/Design/Renderer 24.2절): 장면 광원 표의 적용 순서(제거 → 추가 → 값 교체 →
// 변환 → sky light), 계약 위반의 무시·계수, 기술 검사, view 가시 광원(directional 결정적 순서·상한,
// local 감쇠 구 frustum 판정 — 원점에서 먼 카메라 포함), 렌더러 연결과 상한 Warning 한 번.
using namespace rocks;

namespace render_light_table_tests_file {

using render::Renderer;
using render::RendererFramePacket;
using render::RenderLightAdd;
using render::RenderLightDesc;
using render::RenderLightId;
using render::RenderLightKind;
using render::RenderLightTable;
using render::RenderLightTransform;
using render::RenderLightUpdate;
using render::RenderSceneId;
using render::RenderView;
using render::SceneChangeList;
using render::ViewDesc;
using render::ViewId;
using render::ViewLights;

constexpr RenderSceneId Scene{11, 1, 0};
constexpr const char* DirectionalCapTemplate =
    "Render view {Index}:{Generation} has {Count} directional lights over the limit of {Limit}; "
    "the lowest priority ones are ignored";

// 로그 수준·템플릿을 세는 sink다(Manual 모드에서 Pump로 받는다).
class TemplateCapture final : public RuntimeLogSink {
public:
    static constexpr uint32 MaxRecords = 64;
    static constexpr usize TextBytes = 192;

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
            if (levels[index] == level && strcmp(templates[index], text) == 0) {
                ++matches;
            }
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

RenderLightId Light(uint32 index, uint32 generation = 1) noexcept {
    return RenderLightId{SlotHandle{index, generation}};
}

RenderLightDesc PointLight(const Vec3d& position, double radius) noexcept {
    RenderLightDesc desc;
    desc.kind = RenderLightKind::Point;
    desc.position = position;
    desc.color = Vec3d(1.0, 1.0, 1.0);
    desc.attenuationRadius = radius;
    return desc;
}

RenderLightDesc DirectionalLight(int32 priority) noexcept {
    RenderLightDesc desc;
    desc.kind = RenderLightKind::Directional;
    desc.color = Vec3d(1.0, 1.0, 1.0);
    desc.forwardShadingPriority = priority;
    return desc;
}

// 적용 한 번이다(Reserve가 성공해야 한다).
void Apply(RenderLightTable& table, const SceneChangeList& changes) noexcept {
    REQUIRE(table.Reserve(changes));
    table.Apply(changes);
}

// 원점에서 +X를 보는 직교 view다(near 0, far 5000, 폭 1000).
RenderView MakeOrthographicView() noexcept {
    ViewDesc desc;
    desc.id = ViewId{SlotHandle{1, 1}};
    desc.projection = render::ViewProjection::Orthographic;
    desc.orthoWidth = 1000.0;
    desc.orthoNearPlane = 0.0;
    desc.orthoFarPlane = 5000.0;
    desc.renderSize = IntVec2(100, 100);
    desc.bufferSize = IntVec2(100, 100);
    return render::MakeRenderView(desc).Value();
}

// 원점에서 +X(UE 전방)를 보는 90° 원근 view다.
RenderView MakeView(const Vec3d& location = Vec3d()) noexcept {
    ViewDesc desc;
    desc.id = ViewId{SlotHandle{0, 1}};
    desc.horizontalFov = math::HalfPi<double>;
    desc.nearPlane = 10.0;
    desc.renderSize = IntVec2(1920, 1080);
    desc.bufferSize = IntVec2(1920, 1080);
    desc.cameraLocation = location;
    return render::MakeRenderView(desc).Value();
}

bool Contains(Span<const uint32> rows, uint32 row) noexcept {
    for (const uint32 value : rows) {
        if (value == row) {
            return true;
        }
    }

    return false;
}

// 시험 1: 같은 packet 안에서 제거가 추가보다 먼저라 같은 index의 새 generation 추가가 되고, 값
// 교체는 id를 유지하며, 변환은 위치·방향만 바꾼다. sky light는 바뀐 packet에서만 덮는다.
TEST(RenderLightTable_ApplyOrderWithinPacket) {
    SystemAllocator allocator;
    RenderLightTable table(allocator);
    {
        const RenderLightAdd adds[] = {{Light(0), PointLight(Vec3d(100.0, 0.0, 0.0), 500.0)},
                                       {Light(2), DirectionalLight(0)}};
        SceneChangeList changes;
        changes.lightAdds = adds;
        changes.skyLightChanged = true;
        changes.skyLight.present = true;
        changes.skyLight.color = Vec3d(0.5, 0.25, 0.125);
        Apply(table, changes);
    }

    CHECK(table.LiveCount() == 2);
    CHECK(table.RowCount() == 3);
    CHECK(!table.IsRowAlive(1));
    CHECK(table.SkyLight().present);
    CHECK(table.SkyLight().color.y == 0.25);
    {
        // 제거 → 같은 index 새 generation 추가 → 값 교체 → 변환(같은 packet)이다.
        const RenderLightId removes[] = {Light(0)};
        const RenderLightAdd adds[] = {{Light(0, 2), PointLight(Vec3d(0.0, 0.0, 0.0), 200.0)}};
        RenderLightDesc brighter = PointLight(Vec3d(0.0, 0.0, 0.0), 300.0);
        brighter.color = Vec3d(4.0, 4.0, 4.0);
        const RenderLightUpdate updates[] = {{Light(0, 2), brighter}};
        const RenderLightTransform transforms[] = {
            {Light(0, 2), Vec3d(10.0, 20.0, 30.0), Vec3d(0.0, 1.0, 0.0), Vec3d(1.0, 0.0, 0.0)}};
        SceneChangeList changes;
        changes.lightRemoves = removes;
        changes.lightAdds = adds;
        changes.lightUpdates = updates;
        changes.lightTransforms = transforms;
        Apply(table, changes);
    }

    CHECK(table.ContractViolations() == 0);
    CHECK(table.Find(Light(0)) == nullptr);
    const RenderLightDesc* moved = table.Find(Light(0, 2));
    REQUIRE(moved != nullptr);
    CHECK(moved->attenuationRadius == 300.0);
    CHECK(moved->color.x == 4.0);
    CHECK(moved->position.z == 30.0);
    CHECK(moved->direction.y == 1.0);
    CHECK(table.IdOf(0) == Light(0, 2));
    // sky light가 바뀌지 않은 packet은 값을 지우지 않는다.
    CHECK(table.SkyLight().present);
    {
        SceneChangeList changes;
        changes.skyLightChanged = true;
        Apply(table, changes);
    }

    CHECK(!table.SkyLight().present);
}

// 볼륨 안개(28.2절 개정 226): 볼륨 안개를 켠 안개는 height fog 값으로 그대로 들어오고, 볼륨 안개는
// A25 전이라 Warning을 처음 한 번만 낸다. 끈 안개는 알리지 않는다.
TEST(RenderLightTable_VolumetricFogWarnsOnce) {
    constexpr const char* VolumetricFogTemplate =
        "Height fog enables volumetric fog; volumetric fog is not implemented yet and only the "
        "height fog is drawn (reported once)";
    CapturedLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    RenderLightTable table(allocator);
    {
        SceneChangeList changes;
        changes.fogChanged = true;
        changes.fog.present = true;
        changes.fog.maxOpacity = 0.5f;
        Apply(table, changes);
    }

    CHECK(table.HeightFog().present && !table.HeightFog().volumetricFog);
    CHECK(logs.Count(LogLevel::Warning, VolumetricFogTemplate) == 0);
    for (int repeat = 0; repeat < 2; ++repeat) {
        SceneChangeList changes;
        changes.fogChanged = true;
        changes.fog.present = true;
        changes.fog.volumetricFog = true;
        changes.fog.maxOpacity = 0.25f;
        Apply(table, changes);
    }

    // 볼륨 안개는 그린다(Renderer 40.5b절 VF2) — Warning이 없다.
    CHECK(table.HeightFog().volumetricFog && table.HeightFog().maxOpacity == 0.25f);
    CHECK(logs.Count(LogLevel::Warning, VolumetricFogTemplate) == 0);
}

// 시험 2: 계약 위반 명령은 그 명령만 무시하고 센다(죽은 id 제거·교체·변환, 살아 있는 index 추가,
// 옛 generation 추가, 상한 넘는 index, 잘못된 기술). 다른 명령은 그대로 적용된다.
TEST(RenderLightTable_ContractViolationsAreIgnored) {
    CapturedLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    RenderLightTable table(allocator);
    {
        const RenderLightAdd adds[] = {{Light(0, 3), PointLight(Vec3d(), 100.0)}};
        SceneChangeList changes;
        changes.lightAdds = adds;
        Apply(table, changes);
    }

    RenderLightDesc notUnit = PointLight(Vec3d(), 100.0);
    notUnit.direction = Vec3d(0.0, 0.0, 2.0);
    const RenderLightId removes[] = {Light(5), Light(0, 2)};
    const RenderLightAdd adds[] = {{Light(0, 4), PointLight(Vec3d(), 100.0)}, // index 0은 살아 있다
                                   {Light(render::RenderIdIndexLimit), DirectionalLight(0)}, // 상한
                                   {RenderLightId{}, DirectionalLight(0)},                   // null
                                   {Light(1), notUnit},                    // 기술 검사
                                   {Light(2), PointLight(Vec3d(), 50.0)}}; // 정상
    RenderLightDesc negative = PointLight(Vec3d(), -1.0);
    const RenderLightUpdate updates[] = {{Light(0, 3), negative}, {Light(7), DirectionalLight(0)}};
    const RenderLightTransform transforms[] = {
        {Light(0, 3), Vec3d(), Vec3d(0.0, 0.0, 0.5), Vec3d(1.0, 0.0, 0.0)},
        {Light(2), Vec3d(1.0, 2.0, 3.0), Vec3d(1.0, 0.0, 0.0), Vec3d(0.0, 1.0, 0.0)}};
    SceneChangeList changes;
    changes.lightRemoves = removes;
    changes.lightAdds = adds;
    changes.lightUpdates = updates;
    changes.lightTransforms = transforms;
    Apply(table, changes);
    CHECK(table.ContractViolations() == 9);
    CHECK(table.RowCount() == 3);
    CHECK(table.LiveCount() == 2);
    CHECK(table.Find(Light(0, 3))->attenuationRadius == 100.0);
    CHECK(table.Find(Light(2))->position.y == 2.0);
    CHECK(logs.Count(LogLevel::Error,
                     "Render light {Command} ignored for light {Index}:{Generation}: {Reason}") ==
          9);
    // 지운 index는 더 큰 generation만 다시 받는다.
    {
        const RenderLightId remove[] = {Light(2)};
        SceneChangeList removal;
        removal.lightRemoves = remove;
        Apply(table, removal);
        const RenderLightAdd stale[] = {{Light(2), PointLight(Vec3d(), 50.0)}};
        SceneChangeList again;
        again.lightAdds = stale;
        Apply(table, again);
    }

    CHECK(table.ContractViolations() == 10);
    CHECK(!table.IsRowAlive(2));
}

// 시험 3: 기술 검사는 종류별 조건을 본다.
TEST(RenderLightTable_ValidateDesc) {
    CHECK(RenderLightTable::ValidateDesc(PointLight(Vec3d(), 10.0)) == nullptr);
    CHECK(RenderLightTable::ValidateDesc(DirectionalLight(0)) == nullptr);
    // directional은 반경을 보지 않는다.
    RenderLightDesc directional = DirectionalLight(0);
    directional.attenuationRadius = 0.0;
    CHECK(RenderLightTable::ValidateDesc(directional) == nullptr);
    RenderLightDesc desc = PointLight(Vec3d(), 0.0);
    CHECK(RenderLightTable::ValidateDesc(desc) != nullptr);
    desc = PointLight(Vec3d(), 10.0);
    desc.kind = static_cast<RenderLightKind>(3);
    CHECK(RenderLightTable::ValidateDesc(desc) != nullptr);
    desc = PointLight(Vec3d(), 10.0);
    desc.color = Vec3d(1.0, -0.5, 1.0);
    CHECK(RenderLightTable::ValidateDesc(desc) != nullptr);
    desc = PointLight(Vec3d(), 10.0);
    desc.sourceRadius = platform::PlatformMath::QuietNaN<float>();
    CHECK(RenderLightTable::ValidateDesc(desc) != nullptr);
    desc = PointLight(Vec3d(), 10.0);
    desc.falloffExponent = -1.0f;
    CHECK(RenderLightTable::ValidateDesc(desc) != nullptr);
    // spot 원뿔: point 기본값(−2)은 spot에서 범위 밖, (cos 30°, 양수 역차)는 맞다.
    desc = PointLight(Vec3d(), 10.0);
    desc.kind = RenderLightKind::Spot;
    CHECK(RenderLightTable::ValidateDesc(desc) != nullptr);
    desc.cosOuterCone = 0.866f;
    desc.invCosConeDifference = 10.0f;
    CHECK(RenderLightTable::ValidateDesc(desc) == nullptr);
    desc.invCosConeDifference = 0.0f;
    CHECK(RenderLightTable::ValidateDesc(desc) != nullptr);
}

// 시험 4: view 가시 광원. directional은 우선순위 높은 순·같으면 id 순으로 상한까지, local은 감쇠
// 구가 frustum과 겹치는 것만이다(카메라를 감싼 구, 옆으로 벗어난 구, 반경을 키운 구, 뒤쪽 구).
TEST(RenderLightTable_GatherViewLights) {
    SystemAllocator allocator;
    RenderLightTable table(allocator);
    const RenderLightAdd adds[] = {
        {Light(0), DirectionalLight(0)},
        {Light(1), PointLight(Vec3d(1000.0, 0.0, 0.0), 100.0)}, // 앞
        {Light(2), DirectionalLight(5)},
        {Light(3), PointLight(Vec3d(-1000.0, 0.0, 0.0), 100.0)}, // 뒤
        {Light(4), DirectionalLight(0)},
        {Light(5), PointLight(Vec3d(0.0, 0.0, 0.0), 100.0)}, // 카메라를 감싼다
        {Light(6), DirectionalLight(-3)},
        {Light(7), PointLight(Vec3d(1000.0, 3000.0, 0.0), 100.0)}, // 45° 밖
        {Light(8), DirectionalLight(5)},
        {Light(9), PointLight(Vec3d(1000.0, 3000.0, 0.0), 2000.0)}, // 반경이 닿는다
        {Light(10), DirectionalLight(1)}};
    SceneChangeList changes;
    changes.lightAdds = adds;
    Apply(table, changes);

    ViewLights visible(allocator);
    REQUIRE(table.GatherViewLights(MakeView(), visible));
    // 우선순위 5(행 2, 8) → 1(행 10) → 0(행 0, 4) → −3(행 6)에서 앞 넷이다.
    REQUIRE(visible.directional.Size() == render::RendererMaxDirectionalLights);
    CHECK(visible.directional[0] == 2);
    CHECK(visible.directional[1] == 8);
    CHECK(visible.directional[2] == 10);
    CHECK(visible.directional[3] == 0);
    CHECK(visible.droppedDirectional == 2);
    REQUIRE(visible.local.Size() == 3);
    CHECK(visible.local[0] == 1);
    CHECK(visible.local[1] == 5);
    CHECK(visible.local[2] == 9);

    // 원점에서 먼 카메라도 같은 판정이다(translated world).
    const Vec3d far(1.0e7, -2.0e7, 5.0e6);
    const RenderLightTransform transforms[] = {
        {Light(1), far + Vec3d(1000.0, 0.0, 0.0), Vec3d(0.0, 0.0, 1.0), Vec3d(1.0, 0.0, 0.0)},
        {Light(3), far + Vec3d(-1000.0, 0.0, 0.0), Vec3d(0.0, 0.0, 1.0), Vec3d(1.0, 0.0, 0.0)}};
    SceneChangeList moved;
    moved.lightTransforms = transforms;
    Apply(table, moved);
    REQUIRE(table.GatherViewLights(MakeView(far), visible));
    REQUIRE(visible.local.Size() == 1);
    CHECK(visible.local[0] == 1);
    CHECK(visible.directional.Size() == render::RendererMaxDirectionalLights);
}

// 거리 fade(53.4절 FU4 — UE GetLightFadeFactor): 최대 거리의 fade 구간, 화면 크기 항, 배율 설정,
// 화각 배율, 직교 view의 규칙이다.
TEST(RenderLightTable_LocalLightDistanceFade) {
    const render::LightDistanceSettings settings;
    const RenderView view = MakeView();
    const auto fade = [&view](const RenderLightDesc& light,
                              const render::LightDistanceSettings& distance) noexcept {
        return render::ComputeLocalLightFade(view, light, distance);
    };
    const auto near = [](float value, double expected) noexcept {
        return math::Abs(static_cast<double>(value) - expected) < 1.0e-5;
    };

    // 반경 1000 → 크기 항 (0.00003 × 1000)² = 0.0009라 크기 fade는 1이다.
    RenderLightDesc light = PointLight(Vec3d(1000.0, 0.0, 0.0), 1000.0);
    CHECK(fade(light, settings).factor == 1.0f && !fade(light, settings).culled);
    light.maxDrawDistance = 1200.0f;
    light.maxDistanceFadeRange = 400.0f;
    CHECK(near(fade(light, settings).factor, 0.5) && !fade(light, settings).culled);
    light.maxDrawDistance = 1000.0f;
    CHECK(fade(light, settings).factor == 0.0f && fade(light, settings).culled);

    // 배율은 최대 거리와 fade 구간에 함께 곱한다: (2000 − 1000) ÷ 800은 1로 잘린다.
    render::LightDistanceSettings doubled;
    doubled.maxDrawDistanceScale = 2.0f;
    CHECK(fade(light, doubled).factor == 1.0f && !fade(light, doubled).culled);

    // 작은 광원: 반경 100이면 0.0002를 쓴다. s = (0.0002 × D)².
    RenderLightDesc small = PointLight(Vec3d(4750.0, 0.0, 0.0), 100.0);
    CHECK(near(fade(small, settings).factor, 6.0 - 6.0 * 0.95 * 0.95));
    small.position = Vec3d(5001.0, 0.0, 0.0);
    CHECK(fade(small, settings).factor == 0.0f && fade(small, settings).culled);

    // 확대한 카메라(배율 0.5)는 같은 광원을 더 멀리까지 그린다.
    RenderView zoomed = MakeView();
    zoomed.lodDistanceFactor = 0.5;
    const render::LocalLightFade far = render::ComputeLocalLightFade(zoomed, small, settings);
    CHECK(far.factor == 1.0f && !far.culled);

    // 직교 view는 거리로 빼지 않는다. 색 배율은 그대로 곱한다.
    const render::LocalLightFade flat =
        render::ComputeLocalLightFade(MakeOrthographicView(), small, settings);
    CHECK(flat.factor == 0.0f && !flat.culled);

    // directional은 바뀌지 않는다.
    CHECK(fade(DirectionalLight(0), settings).factor == 1.0f);

    // 가시 목록은 거리로 뺀 광원을 담지 않고 남은 광원의 배율을 준다.
    SystemAllocator allocator;
    RenderLightTable table(allocator);
    RenderLightDesc half = PointLight(Vec3d(1000.0, 0.0, 0.0), 1000.0);
    half.maxDrawDistance = 1200.0f;
    half.maxDistanceFadeRange = 400.0f;
    const RenderLightAdd adds[] = {{Light(0), small}, {Light(1), half}};
    SceneChangeList changes;
    changes.lightAdds = adds;
    Apply(table, changes);
    ViewLights visible(allocator);
    REQUIRE(table.GatherViewLights(view, visible));
    REQUIRE(visible.local.Size() == 1 && visible.localFade.Size() == 1);
    CHECK(visible.local[0] == 1 && near(visible.localFade[0], 0.5));
}

// 시험 5: 렌더러는 인스턴스 적용 뒤 광원을 적용하고 view 결과에 가시 광원을 담는다. directional
// 상한 초과는 렌더러마다 Warning 한 번이다. 할당 확보가 장면 Reserve에 들어 있다.
TEST(RenderLightTable_RendererIntegration) {
    CapturedLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    Renderer renderer(allocator, {&scheduler, render::DefaultFrameSlots});
    const RenderLightAdd adds[] = {
        {Light(0), DirectionalLight(0)}, {Light(1), DirectionalLight(0)},
        {Light(2), DirectionalLight(0)}, {Light(3), DirectionalLight(0)},
        {Light(4), DirectionalLight(0)}, {Light(5), PointLight(Vec3d(500.0, 0.0, 0.0), 100.0)}};
    ViewDesc views[1];
    views[0].id = ViewId{SlotHandle{0, 1}};
    views[0].horizontalFov = math::HalfPi<double>;
    views[0].nearPlane = 10.0;
    views[0].renderSize = IntVec2(64, 64);
    views[0].bufferSize = IntVec2(64, 64);
    RendererFramePacket packet;
    packet.scene = Scene;
    packet.views = views;
    packet.changes.lightAdds = adds;
    REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
    REQUIRE(renderer.FindScene(Scene) != nullptr);
    CHECK(renderer.FindScene(Scene)->Lights().LiveCount() == 6);
    REQUIRE(renderer.Views().Size() == 1);
    CHECK(renderer.Views()[0].lights.directional.Size() == render::RendererMaxDirectionalLights);
    CHECK(renderer.Views()[0].lights.droppedDirectional == 1);
    REQUIRE(renderer.Views()[0].lights.local.Size() == 1);
    CHECK(renderer.Views()[0].lights.local[0] == 5);

    RendererFramePacket next;
    next.scene = Scene;
    next.views = views;
    REQUIRE(renderer.ApplyFrame(next, renderer.FrameNumber() + 1));
    CHECK(renderer.Views()[0].lights.droppedDirectional == 1);
    CHECK(logs.Count(LogLevel::Warning, DirectionalCapTemplate) == 1);
}

// 시험 6: 용량 확보가 어느 열에서 실패해도 표 크기가 바뀌지 않고(열 크기 어긋남 없음), 실패를
// 끈 다음 packet은 그대로 적용된다(리뷰 반영 — 부분 확보 뒤 범위 밖 쓰기).
TEST(RenderLightTable_ReserveFailureKeepsColumnsAligned) {
    SystemAllocator system;
    test::NFailAllocator allocator(system);
    RenderLightTable table(allocator);
    const RenderLightAdd adds[] = {{Light(4), PointLight(Vec3d(), 100.0)}};
    SceneChangeList changes;
    changes.lightAdds = adds;
    // 열마다 새 표로 그 열의 첫 할당을 실패시킨다(앞 열은 확보된 채 남는다).
    constexpr uint64 ColumnCount = 3;
    for (uint64 attempt = 1; attempt <= ColumnCount; ++attempt) {
        RenderLightTable partial(allocator);
        allocator.FailOnAttempt(attempt);
        CHECK(partial.Reserve(changes).Error() == ErrorCode::OutOfMemory);
        CHECK(partial.RowCount() == 0);
        allocator.DisableFailure();
        Apply(partial, changes);
        CHECK(partial.RowCount() == 5);
        CHECK(partial.Find(Light(4)) != nullptr);
    }

    allocator.DisableFailure();
    Apply(table, changes);
    CHECK(table.RowCount() == 5);
    CHECK(table.LiveCount() == 1);
    CHECK(table.Find(Light(4)) != nullptr);
    CHECK(table.ContractViolations() == 0);
}

// 시험 7: 기술 검사의 나머지 조건(리뷰 반영)이다 — lighting channel 범위, tangent 단위·수직,
// point 원뿔 (−2, 1), directional source sin ≤ 1. 변환도 수직 단위 틀을 본다.
TEST(RenderLightTable_ValidateDescFrameAndRanges) {
    RenderLightDesc desc = PointLight(Vec3d(), 10.0);
    desc.lightingChannels = render::RenderLightChannelMask;
    CHECK(RenderLightTable::ValidateDesc(desc) == nullptr);
    desc.lightingChannels = render::RenderLightChannelMask + 1;
    CHECK(RenderLightTable::ValidateDesc(desc) != nullptr);
    desc = PointLight(Vec3d(), 10.0);
    desc.tangent = Vec3d(2.0, 0.0, 0.0);
    CHECK(RenderLightTable::ValidateDesc(desc) != nullptr);
    desc.tangent = Vec3d(0.0, 0.6, 0.8);
    CHECK(RenderLightTable::ValidateDesc(desc) != nullptr);
    desc.tangent = Vec3d(0.0, 1.0, 0.0);
    CHECK(RenderLightTable::ValidateDesc(desc) == nullptr);
    desc = PointLight(Vec3d(), 10.0);
    desc.cosOuterCone = 0.5f;
    CHECK(RenderLightTable::ValidateDesc(desc) != nullptr);
    RenderLightDesc sun = DirectionalLight(0);
    sun.sourceRadius = 0.0047f;
    sun.softSourceRadius = 1.0f;
    CHECK(RenderLightTable::ValidateDesc(sun) == nullptr);
    sun.sourceRadius = 1.5f;
    CHECK(RenderLightTable::ValidateDesc(sun) != nullptr);
    // 캡슐 길이는 local 광원만이다(32.14절 RS9e1).
    sun = DirectionalLight(0);
    sun.sourceLength = 10.0f;
    CHECK(RenderLightTable::ValidateDesc(sun) != nullptr);
    desc = PointLight(Vec3d(), 10.0);
    desc.sourceLength = 10.0f;
    CHECK(RenderLightTable::ValidateDesc(desc) == nullptr);

    SystemAllocator allocator;
    RenderLightTable table(allocator);
    {
        const RenderLightAdd adds[] = {{Light(0), PointLight(Vec3d(), 10.0)}};
        SceneChangeList changes;
        changes.lightAdds = adds;
        Apply(table, changes);
    }

    // 방향과 같은 tangent는 단위지만 수직이 아니다.
    const RenderLightTransform transforms[] = {
        {Light(0), Vec3d(5.0, 0.0, 0.0), Vec3d(1.0, 0.0, 0.0), Vec3d(1.0, 0.0, 0.0)}};
    SceneChangeList moved;
    moved.lightTransforms = transforms;
    Apply(table, moved);
    CHECK(table.ContractViolations() == 1);
    CHECK(table.Find(Light(0))->position.x == 0.0);
}

// 시험 8: sky light는 유한·음수 아님만 받고(아니면 무시·계수, 이전 값 유지), 끄고 다시 켤 수 있다.
TEST(RenderLightTable_SkyLightValidation) {
    SystemAllocator allocator;
    RenderLightTable table(allocator);
    SceneChangeList on;
    on.skyLightChanged = true;
    on.skyLight.present = true;
    on.skyLight.color = Vec3d(1.0, 2.0, 3.0);
    Apply(table, on);
    CHECK(table.SkyLight().present);

    SceneChangeList broken;
    broken.skyLightChanged = true;
    broken.skyLight.present = true;
    broken.skyLight.color = Vec3d(platform::PlatformMath::QuietNaN<double>(), 0.0, 0.0);
    Apply(table, broken);
    broken.skyLight.color = Vec3d(1.0, 1.0, 1.0);
    broken.skyLight.lowerHemisphereColor = Vec3d(0.0, -1.0, 0.0);
    Apply(table, broken);
    CHECK(table.ContractViolations() == 2);
    CHECK(table.SkyLight().color.z == 3.0);

    SceneChangeList off;
    off.skyLightChanged = true;
    Apply(table, off);
    CHECK(!table.SkyLight().present);
    Apply(table, on);
    CHECK(table.SkyLight().present);
    CHECK(table.SkyLight().color.y == 2.0);
}

// 대기 광원(28.5절 RS5d2): 번호마다 휘도가 가장 큰 directional(같으면 행이 작은 것)이고, 대기가
// 있으면 그 조명 색은 색 × 지면 transmittance, 없거나 대기 광원이 아니면 색 그대로다. 광원을 빼면
// 다음 후보로 넘어간다.
TEST(RenderLightTable_AtmosphereLightTransmittance) {
    SystemAllocator allocator;
    RenderLightTable table(allocator);
    RenderLightDesc dim = DirectionalLight(0);
    dim.direction = Vec3d(0.0, 0.0, 1.0);
    dim.tangent = Vec3d(1.0, 0.0, 0.0);
    dim.atmosphereSunLightIndex = 0;
    RenderLightDesc bright = dim;
    bright.color = Vec3d(3.0, 3.0, 3.0);
    bright.direction = Vec3d(0.6, 0.0, 0.8);
    bright.tangent = Vec3d(0.8, 0.0, -0.6);
    RenderLightDesc tie = bright;
    RenderLightDesc second = dim;
    second.atmosphereSunLightIndex = 1;
    RenderLightDesc none = dim;
    none.atmosphereSunLightIndex = render::RenderNoAtmosphereSunLight;
    const RenderLightAdd adds[] = {
        {Light(0), dim}, {Light(1), bright}, {Light(2), tie}, {Light(3), second}, {Light(4), none}};
    SceneChangeList changes;
    changes.lightAdds = adds;
    Apply(table, changes);
    CHECK(table.AtmosphereLight(0) == &table.Desc(1));
    CHECK(table.AtmosphereLight(1) == &table.Desc(3));
    CHECK(table.AtmosphereLight(2) == nullptr);
    // 대기가 없으면 색 그대로다.
    CHECK(table.LightingColor(1).x == 3.0);

    render::RenderSkyAtmosphereDesc atmosphere;
    atmosphere.present = true;
    atmosphere.rayleighScattering = Vec3d(0.005802, 0.013558, 0.0331);
    atmosphere.mieScattering = Vec3d(0.003996, 0.003996, 0.003996);
    atmosphere.mieExtinction = Vec3d(0.00444, 0.00444, 0.00444);
    SceneChangeList on;
    on.skyAtmosphereChanged = true;
    on.skyAtmosphere = atmosphere;
    Apply(table, on);
    const Vec3d expected = render::ComputeSkyTransmittanceAtGround(atmosphere, bright.direction);
    CHECK(expected.z < expected.x && expected.x < 1.0);
    const Vec3d lit = table.LightingColor(1);
    CHECK(lit.x == 3.0 * expected.x && lit.z == 3.0 * expected.z);
    // 대기 밖 조도(44.5f절 VC6f — UE GetOuterSpaceIlluminance)는 색 그대로, 지면 조도는 조명
    // 색이다.
    CHECK(table.AtmosphereLightIlluminanceOuterSpace(0).x == 3.0 &&
          table.AtmosphereLightIlluminanceOnGround(0).x == lit.x);
    CHECK(table.AtmosphereLightIlluminanceOuterSpace(1).y == 1.0);
    CHECK(table.AtmosphereLightIlluminanceOuterSpace(2).x == 0.0);
    const Vec3d secondLit = table.LightingColor(3);
    const Vec3d secondExpected = render::ComputeSkyTransmittanceAtGround(atmosphere, dim.direction);
    CHECK(secondLit.y == secondExpected.y);
    // 같은 휘도의 뒤 행·대기 광원이 아닌 행은 그대로다.
    CHECK(table.LightingColor(2).x == 3.0);
    CHECK(table.LightingColor(4).x == 1.0);

    // 고른 광원을 빼면 같은 휘도의 다음 행이 대기 광원이다.
    const RenderLightId removed[] = {Light(1)};
    SceneChangeList remove;
    remove.lightRemoves = removed;
    Apply(table, remove);
    CHECK(table.AtmosphereLight(0) == &table.Desc(2));
    CHECK(table.LightingColor(2).x == 3.0 * expected.x);

    SceneChangeList off;
    off.skyAtmosphereChanged = true;
    Apply(table, off);
    CHECK(table.LightingColor(2).x == 3.0);
}

// 시험 9: 값 교체로 종류가 바뀌면 가시 목록도 따라간다(directional ↔ point). 빈 표는 빈 목록이다.
TEST(RenderLightTable_KindChangeAndEmptyTable) {
    SystemAllocator allocator;
    RenderLightTable table(allocator);
    ViewLights visible(allocator);
    REQUIRE(table.GatherViewLights(MakeView(), visible));
    CHECK(visible.directional.Size() == 0);
    CHECK(visible.local.Size() == 0);
    CHECK(visible.droppedDirectional == 0);

    const RenderLightAdd adds[] = {{Light(0), DirectionalLight(0)}};
    SceneChangeList added;
    added.lightAdds = adds;
    Apply(table, added);
    REQUIRE(table.GatherViewLights(MakeView(), visible));
    CHECK(visible.directional.Size() == 1);
    CHECK(visible.local.Size() == 0);

    const RenderLightUpdate updates[] = {{Light(0), PointLight(Vec3d(800.0, 0.0, 0.0), 50.0)}};
    SceneChangeList changed;
    changed.lightUpdates = updates;
    Apply(table, changed);
    REQUIRE(table.GatherViewLights(MakeView(), visible));
    CHECK(visible.directional.Size() == 0);
    REQUIRE(visible.local.Size() == 1);
    CHECK(visible.local[0] == 0);
    CHECK(table.IdOf(0) == Light(0));
}

// 시험 10: 직교 view는 far 너머 광원을 빼고 카메라 뒤 광원은 보수적으로 남긴다(near 평면 없음 —
// 메시 컬링과 같은 frustum). 같은 우선순위 directional은 행 순으로 상한까지다.
TEST(RenderLightTable_OrthographicAndEqualPriority) {
    SystemAllocator allocator;
    RenderLightTable table(allocator);
    const RenderLightAdd adds[] = {{Light(0), DirectionalLight(2)},
                                   {Light(1), DirectionalLight(2)},
                                   {Light(2), PointLight(Vec3d(500.0, 0.0, 0.0), 100.0)},
                                   {Light(3), PointLight(Vec3d(-500.0, 0.0, 0.0), 100.0)},
                                   {Light(7), PointLight(Vec3d(7000.0, 0.0, 0.0), 100.0)},
                                   {Light(4), DirectionalLight(2)},
                                   {Light(5), DirectionalLight(2)},
                                   {Light(6), DirectionalLight(2)}};
    SceneChangeList changes;
    changes.lightAdds = adds;
    Apply(table, changes);
    ViewLights visible(allocator);
    REQUIRE(table.GatherViewLights(MakeOrthographicView(), visible));
    REQUIRE(visible.local.Size() == 2);
    CHECK(visible.local[0] == 2);
    CHECK(visible.local[1] == 3);
    CHECK(!Contains(visible.local.View(), 7));
    REQUIRE(visible.directional.Size() == render::RendererMaxDirectionalLights);
    CHECK(visible.directional[0] == 0);
    CHECK(visible.directional[1] == 1);
    CHECK(visible.directional[2] == 4);
    CHECK(visible.directional[3] == 5);
    CHECK(visible.droppedDirectional == 1);
    // 장면 대표 directional은 view 목록의 첫 광원과 같다(28.8.1절 — 같은 우선순위면 행 순).
    CHECK(table.FirstDirectionalLight() == &table.Desc(visible.directional[0]));
}

// 시험: 장면 대표 directional(안개 방향성 광원 대체 — 28.8.1절)은 우선순위가 가장 높은
// directional이고, local만 있거나 비면 없다.
TEST(RenderLightTable_FirstDirectionalLight) {
    SystemAllocator allocator;
    RenderLightTable table(allocator);
    CHECK(table.FirstDirectionalLight() == nullptr);
    const RenderLightAdd points[] = {{Light(0), PointLight(Vec3d(500.0, 0.0, 0.0), 100.0)}};
    SceneChangeList pointChanges;
    pointChanges.lightAdds = points;
    Apply(table, pointChanges);
    CHECK(table.FirstDirectionalLight() == nullptr);
    const RenderLightAdd directionals[] = {{Light(1), DirectionalLight(1)},
                                           {Light(2), DirectionalLight(3)},
                                           {Light(3), DirectionalLight(3)}};
    SceneChangeList directionalChanges;
    directionalChanges.lightAdds = directionals;
    Apply(table, directionalChanges);
    CHECK(table.FirstDirectionalLight() == &table.Desc(2));
}

// 직접광을 구운 directional은 조명 목록과 대표 directional에서 빠지고 대기 광원으로는
// 남는다(30.6.6절 RS7e1).
TEST(RenderLightTable_BakedSunLightsOnlyTheSky) {
    SystemAllocator allocator;
    RenderLightTable table(allocator);
    RenderLightDesc baked = DirectionalLight(5);
    baked.atmosphereSunLightIndex = 0;
    baked.directLightingBaked = true;
    const RenderLightAdd adds[] = {{Light(0), baked}, {Light(1), DirectionalLight(1)}};
    SceneChangeList changes;
    changes.lightAdds = adds;
    Apply(table, changes);
    ViewLights visible(allocator);
    REQUIRE(table.GatherViewLights(MakeOrthographicView(), visible));
    REQUIRE(visible.directional.Size() == 1u);
    CHECK(visible.directional[0] == 1u);
    CHECK(table.FirstDirectionalLight() == &table.Desc(1));
    CHECK(table.AtmosphereLight(0) == &table.Desc(0));

    // 자료가 내려가면 다시 비춘다.
    baked.directLightingBaked = false;
    const render::RenderLightUpdate updates[] = {{Light(0), baked}};
    SceneChangeList unbaked;
    unbaked.lightUpdates = updates;
    Apply(table, unbaked);
    REQUIRE(table.GatherViewLights(MakeOrthographicView(), visible));
    REQUIRE(visible.directional.Size() == 2u);
    CHECK(visible.directional[0] == 0u);
    CHECK(table.FirstDirectionalLight() == &table.Desc(0));
}

// 구운 조명이 바뀌면(captureRevision) 장면을 찍는 sky light만 다시 찍는다.
TEST(RenderLightTable_SkyRecaptureFollowsLighting) {
    render::RenderSkyLightDesc before;
    before.present = true;
    render::RenderSkyLightDesc after = before;
    CHECK(render::SameSkyLightCapture(before, after));
    after.captureRevision = 1;
    CHECK(!render::SameSkyLightCapture(before, after));
    before.realTimeCapture = true;
    after.realTimeCapture = true;
    CHECK(render::SameSkyLightCapture(before, after));
    before.realTimeCapture = false;
    after.realTimeCapture = false;
    before.source = render::RenderSkyLightSource::SpecifiedCubemap;
    after.source = render::RenderSkyLightSource::SpecifiedCubemap;
    CHECK(render::SameSkyLightCapture(before, after));
    // 지정 cube는 그 내용의 번호를 본다.
    after.cubemapContentRevision = 1;
    CHECK(!render::SameSkyLightCapture(before, after));
    // 같은 텍스처의 mip 수가 달라져도 다시 찍는다.
    before.cubemapContentRevision = 1;
    CHECK(render::SameSkyLightCapture(before, after));
    after.cubemapMips = 1;
    CHECK(!render::SameSkyLightCapture(before, after));
}

// 시험 12: 지정 cube sky light는 cube가 있을 때만 있고 실시간 갱신·capture 노출·capture 위치의
// 대기·안개 상수가 없다(같은 장면의 CapturedScene sky는 둘 다 있다 — 대조). cube가 null이면 sky
// light 없음이다(게임 lane이 원인을 Warning으로 남겼다 — 30.3절 RS7b5b).
TEST(RenderLightTable_RendererSpecifiedSkyCubemap) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    Renderer renderer(allocator, {&scheduler, render::DefaultFrameSlots});
    RendererFramePacket packet;
    packet.scene = Scene;
    packet.changes.skyLightChanged = true;
    packet.changes.skyLight.present = true;
    packet.changes.skyLight.realTimeCapture = true;
    packet.changes.skyLight.source = render::RenderSkyLightSource::SpecifiedCubemap;
    packet.changes.skyLight.cubemap = render::RenderTextureRef{SlotHandle{3, 1}};
    packet.changes.skyLight.cubemapMips = 4;
    packet.changes.skyLight.sourceCubemapAngle = 30.0;
    packet.changes.fogChanged = true;
    packet.changes.fog.present = true;
    packet.changes.skyAtmosphereChanged = true;
    packet.changes.skyAtmosphere.present = true;
    REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
    const render::SkyLightFrame& specified = renderer.SkyLight();
    CHECK(specified.present);
    CHECK(!specified.desc.realTimeCapture);
    CHECK(specified.exposure == 1.0f && specified.colorScale == 1.0f);
    CHECK(specified.desc.cubemap.slot == (SlotHandle{3, 1}));
    CHECK(specified.desc.cubemapMips == 4);
    CHECK(specified.desc.sourceCubemapAngle == 30.0);
    CHECK(!specified.atmosphere && !specified.fog);

    RendererFramePacket captured;
    captured.scene = Scene;
    captured.changes.skyLightChanged = true;
    captured.changes.skyLight.present = true;
    captured.changes.skyLight.realTimeCapture = true;
    REQUIRE(renderer.ApplyFrame(captured, renderer.FrameNumber() + 1));
    CHECK(renderer.SkyLight().present && renderer.SkyLight().desc.realTimeCapture);
    CHECK(renderer.SkyLight().exposure < 1.0f);
    CHECK(renderer.SkyLight().atmosphere && renderer.SkyLight().fog);

    RendererFramePacket missing;
    missing.scene = Scene;
    missing.changes.skyLightChanged = true;
    missing.changes.skyLight.present = true;
    missing.changes.skyLight.source = render::RenderSkyLightSource::SpecifiedCubemap;
    REQUIRE(renderer.ApplyFrame(missing, renderer.FrameNumber() + 1));
    CHECK(!renderer.SkyLight().present);
}

// 시험 13(44.5f절 VC6c1·개정 451): 실시간 sky light capture의 안개는 안개의 실시간 capture 표시만
// 본다. 끔이면 안개가 없고, 주 pass 숨김은 보지 않는다(capture 안개 상수의 숨김 마커 0).
TEST(RenderLightTable_RealTimeSkyCaptureFog) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    Renderer renderer(allocator, {&scheduler, render::DefaultFrameSlots});
    const auto apply = [&](bool visible, bool mainPass) {
        RendererFramePacket packet;
        packet.scene = Scene;
        packet.changes.skyLightChanged = true;
        packet.changes.skyLight.present = true;
        packet.changes.skyLight.realTimeCapture = true;
        packet.changes.fogChanged = true;
        packet.changes.fog.present = true;
        packet.changes.fog.visibleInRealTimeSkyCaptures = visible;
        packet.changes.fog.renderInMainPass = mainPass;
        return renderer.ApplyFrame(packet, renderer.FrameNumber() + 1).IsOk();
    };

    REQUIRE(apply(false, true));
    CHECK(renderer.SkyLight().present && renderer.SkyLight().desc.realTimeCapture);
    CHECK(!renderer.SkyLight().fog);
    REQUIRE(apply(true, false));
    CHECK(renderer.SkyLight().fog);
    CHECK(renderer.SkyLight().fogConstants.fogDistances.w == 0.0f);
    REQUIRE(apply(true, true));
    CHECK(renderer.SkyLight().fog);
}

// 시험 14(44.5f절 VC6d1·개정 454): 실시간 sky light capture 구름 face 값이다. 구름이 실시간
// capture에 보이고 머티리얼이 있으면 face 여섯이 cube 크기 ÷ 나눔(128 ÷ 2 = 64) 정사각 90°
// view이고, capture 노출·반사 표본 수·emissive 상한 64512·공중 원근 설정 그대로·추적 안 height
// fog(안개 표시 마커를 보지 않는다)다. 나눔은 [1, 8]로 자르고, 표시 끔·머티리얼 없음·실시간 아님은
// 구름 없음이다. 대기가 있으면 capture 대기 상수에 360 AP 마커가 켜지고(VC6d2 — 분리 표지는 꺼짐),
// 구름이 없으면 꺼진다.
TEST(RenderLightTable_RealTimeSkyCaptureCloud) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    const auto run = [&](uint32 divider, bool visible, bool material, bool realTime,
                         render::SkyLightFrame& out, bool atmosphere = false) {
        render::RendererDesc desc;
        desc.scheduler = &scheduler;
        desc.frameSlots = render::DefaultFrameSlots;
        desc.volumetricCloud.skyCaptureResolutionDivider = divider;
        Renderer renderer(allocator, desc);
        RendererFramePacket packet;
        packet.scene = Scene;
        packet.changes.skyLightChanged = true;
        packet.changes.skyLight.present = true;
        packet.changes.skyLight.realTimeCapture = realTime;
        packet.changes.fogChanged = true;
        packet.changes.fog.present = true;
        packet.changes.fog.visibleInRealTimeSkyCaptures = false;
        packet.changes.volumetricCloudChanged = true;
        packet.changes.volumetricCloud.present = true;
        packet.changes.volumetricCloud.visibleInRealTimeSkyCaptures = visible;
        packet.changes.skyAtmosphereChanged = atmosphere;
        packet.changes.skyAtmosphere.present = atmosphere;
        if (material) {
            packet.changes.volumetricCloud.material = render::RenderMaterialId{SlotHandle{5, 1}};
        }

        const bool applied = renderer.ApplyFrame(packet, renderer.FrameNumber() + 1).IsOk();
        out = renderer.SkyLight();
        return applied;
    };

    render::SkyLightFrame frame;
    REQUIRE(
        run(render::VolumetricCloudSkyCaptureDefaultResolutionDivider, true, true, true, frame));
    REQUIRE(frame.present && frame.desc.realTimeCapture);
    CHECK(frame.cloud);
    CHECK(frame.cloudMaterial.slot == (SlotHandle{5, 1}));
    // 안개 표시 마커가 꺼져도 추적 안 height fog는 켜진다(UE :744).
    CHECK(!frame.fog);
    const render::VolumetricCloudSettings defaults;
    const double reflectionSamples =
        render::VolumetricCloudSampleCountMax(defaults, render::RenderVolumetricCloudDesc{}, true);
    for (uint32 face = 0; face < render::ReflectionCaptureFaceCount; ++face) {
        const render::SkyCloudCaptureFace& values = frame.cloudFaces[face];
        CHECK(values.view.renderSize == IntVec2(64, 64));
        CHECK(values.view.preExposure == frame.exposure);
        CHECK(values.view.nearPlane == render::ReflectionCaptureNearPlane);
        CHECK(values.constants.msaaSampleCount == 1);
        CHECK(values.cloudConstants.cloudFog.x == 1.0f);
        CHECK(values.cloudConstants.cloudFog.y == 0.0f && values.cloudConstants.cloudFog.z == 0.0f);
        CHECK(values.cloudConstants.cloudFog.w ==
              static_cast<float>(render::VolumetricCloudSkyCaptureMaxEmissive));
        CHECK(values.cloudConstants.cloudAerialPerspective.x ==
              (defaults.aerialPerspectiveSampling ? 1.0f : 0.0f));
        CHECK(values.cloudConstants.cloudTracing.y == static_cast<float>(reflectionSamples));
    }

    const uint32 dividers[] = {1, 8, 0, 9};
    const int32 sizes[] = {128, 16, 128, 16};
    for (usize index = 0; index < 4; ++index) {
        REQUIRE(run(dividers[index], true, true, true, frame));
        CHECK(frame.cloud);
        CHECK(frame.cloudFaces[5].view.renderSize == IntVec2(sizes[index], sizes[index]));
    }

    REQUIRE(run(2, false, true, true, frame));
    CHECK(frame.present && !frame.cloud);
    REQUIRE(run(2, true, false, true, frame));
    CHECK(frame.present && !frame.cloud);
    REQUIRE(run(2, true, true, false, frame));
    CHECK(frame.present && !frame.cloud);
    CHECK((frame.atmosphereConstants.atmosphereFlags.x &
           render::SkyAtmosphereFlag360AerialPerspective) == 0u);

    // 대기(VC6d2): 구름이 있으면 360 마커, 분리 표지 없음, 표면 AP 표지는 그대로다.
    REQUIRE(run(2, true, true, true, frame, true));
    REQUIRE(frame.cloud && frame.atmosphere);
    const uint32 flags = frame.atmosphereConstants.atmosphereFlags.x;
    CHECK((flags & render::SkyAtmosphereFlag360AerialPerspective) != 0u);
    CHECK((flags & render::SkyAtmosphereFlagSeparatedAerialPerspective) == 0u);
    CHECK((flags & render::SkyAtmosphereFlagAerialPerspectiveOnSurfaces) != 0u);
    REQUIRE(run(2, false, true, true, frame, true));
    REQUIRE(!frame.cloud && frame.atmosphere);
    CHECK((frame.atmosphereConstants.atmosphereFlags.x &
           render::SkyAtmosphereFlag360AerialPerspective) == 0u);
}

// 시험 15(44.5f절 VC6e·개정 455): 직교 view 구름은 직접 배치(추적 크기 = view 크기)·주 view 표본
// 수이고 구름 상수 투영 칸이 (1, 먼 평면)이다. 원근 view는 Mode 0 추적 크기·투영 0이다. 대기
// 상수는 직교 view만 직교 표지와 광선 방향을 갖는다(53.6절).
TEST(RenderLightTable_VolumetricCloudOrthographicView) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    Renderer renderer(allocator, {&scheduler, render::DefaultFrameSlots});
    ViewDesc views[2];
    views[0].id = ViewId{SlotHandle{0, 1}};
    views[0].renderSize = IntVec2(199, 100);
    views[0].bufferSize = views[0].renderSize;
    views[1] = views[0];
    views[1].id = ViewId{SlotHandle{1, 1}};
    views[1].projection = render::ViewProjection::Orthographic;
    views[1].orthoWidth = 1000.0;
    views[1].orthoFarPlane = 123456.0;
    RendererFramePacket packet;
    packet.scene = Scene;
    packet.views = views;
    packet.changes.volumetricCloudChanged = true;
    packet.changes.volumetricCloud.present = true;
    packet.changes.volumetricCloud.material = render::RenderMaterialId{SlotHandle{5, 1}};
    packet.changes.skyAtmosphereChanged = true;
    packet.changes.skyAtmosphere.present = true;
    REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
    REQUIRE(renderer.Views().Size() == 2);
    const render::RenderViewResult& perspective = renderer.Views()[0];
    const render::RenderViewResult& orthographic = renderer.Views()[1];
    REQUIRE(perspective.volumetricCloud && orthographic.volumetricCloud);
    CHECK(perspective.volumetricCloudTraceSize == IntVec2(50, 25));
    CHECK(perspective.volumetricCloudConstants.cloudProjection.x == 0.0f);
    CHECK(orthographic.view.orthoFarPlane == 123456.0);
    CHECK(orthographic.volumetricCloudTraceSize == IntVec2(199, 100));
    CHECK(orthographic.volumetricCloudConstants.cloudProjection.x == 1.0f &&
          orthographic.volumetricCloudConstants.cloudProjection.y == 123456.0f);
    const double mainSamples = render::VolumetricCloudSampleCountMax(
        render::VolumetricCloudSettings{}, render::RenderVolumetricCloudDesc{}, false);
    CHECK(orthographic.volumetricCloudConstants.cloudTracing.y == static_cast<float>(mainSamples));
    CHECK((perspective.skyAtmosphereConstants.atmosphereFlags.x &
           render::SkyAtmosphereFlagOrthographic) == 0u);
    CHECK((orthographic.skyAtmosphereConstants.atmosphereFlags.x &
           render::SkyAtmosphereFlagOrthographic) != 0u);
    const Vec3d forward = render::SkyAtmosphereViewForward(orthographic.view.viewToTranslatedWorld);
    CHECK((orthographic.skyAtmosphereView.orthographicDirection - forward).Length() < 1.0e-9);
    CHECK(orthographic.skyAtmosphereConstants.atmosphereReferentialForward.w ==
          static_cast<float>(orthographic.skyAtmosphereView.orthographicDirection.x));
    CHECK(orthographic.skyAtmosphereView.aerialPerspectiveStartDepthKm <
          perspective.skyAtmosphereView.aerialPerspectiveStartDepthKm + 1.0e-12);
}

// 구름 표본마다 대기 투과율(44.5f절 VC6f — UE :644–663·ShouldUsePerSampleAtmosphereTransmittance):
// 켬 + 대기면 raw 조도 = 대기 밖 조도(칸 w 1), 구름 조도 = raw × 산란 배율이다. 끄면 raw = 지면
// 조도(w 0)이고, 대기가 없으면 켜져 있어도 w 0이다.
TEST(RenderLightTable_VolumetricCloudPerSampleTransmittance) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    Renderer renderer(allocator, {&scheduler, render::DefaultFrameSlots});
    ViewDesc views[1];
    views[0].id = ViewId{SlotHandle{0, 1}};
    views[0].renderSize = IntVec2(64, 64);
    views[0].bufferSize = views[0].renderSize;
    RenderLightDesc sun = DirectionalLight(0);
    sun.color = Vec3d(3.0, 3.0, 3.0);
    sun.direction = Vec3d(0.6, 0.0, 0.8);
    sun.tangent = Vec3d(0.8, 0.0, -0.6);
    sun.atmosphereSunLightIndex = 0;
    sun.cloudScatteredLuminanceScale = Vec3d(0.5, 0.5, 0.5);
    const RenderLightAdd adds[] = {{Light(0), sun}};
    RendererFramePacket packet;
    packet.scene = Scene;
    packet.views = views;
    packet.changes.lightAdds = adds;
    packet.changes.volumetricCloudChanged = true;
    packet.changes.volumetricCloud.present = true;
    packet.changes.volumetricCloud.material = render::RenderMaterialId{SlotHandle{5, 1}};
    packet.changes.volumetricCloud.usePerSampleAtmosphericLightTransmittance = true;
    packet.changes.skyAtmosphereChanged = true;
    packet.changes.skyAtmosphere.present = true;
    packet.changes.skyAtmosphere.rayleighScattering = Vec3d(0.005802, 0.013558, 0.0331);
    REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
    REQUIRE(renderer.Views().Size() == 1 && renderer.Views()[0].volumetricCloud);
    const render::VolumetricCloudConstants& perSample =
        renderer.Views()[0].volumetricCloudConstants;
    CHECK(perSample.cloudLight0RawIlluminance.x == 3.0f &&
          perSample.cloudLight0RawIlluminance.w == 1.0f);
    CHECK(perSample.cloudLight0Illuminance.x == 1.5f);
    CHECK(perSample.cloudLight1RawIlluminance.x == 0.0f &&
          perSample.cloudLight1RawIlluminance.w == 0.0f);

    RendererFramePacket groundPacket;
    groundPacket.scene = Scene;
    groundPacket.views = views;
    groundPacket.changes.volumetricCloudChanged = true;
    groundPacket.changes.volumetricCloud = packet.changes.volumetricCloud;
    groundPacket.changes.volumetricCloud.usePerSampleAtmosphericLightTransmittance = false;
    REQUIRE(renderer.ApplyFrame(groundPacket, renderer.FrameNumber() + 1));
    const render::RenderLightTable& lights = renderer.FindScene(Scene)->Lights();
    const float ground = static_cast<float>(lights.AtmosphereLightIlluminanceOnGround(0).x);
    const render::VolumetricCloudConstants& onGround = renderer.Views()[0].volumetricCloudConstants;
    CHECK(ground < 3.0f && onGround.cloudLight0RawIlluminance.x == ground &&
          onGround.cloudLight0RawIlluminance.w == 0.0f);
    CHECK(onGround.cloudLight0Illuminance.x ==
          static_cast<float>(lights.AtmosphereLightIlluminanceOnGround(0).x * 0.5));

    RendererFramePacket noAtmosphere;
    noAtmosphere.scene = Scene;
    noAtmosphere.views = views;
    noAtmosphere.changes.volumetricCloudChanged = true;
    noAtmosphere.changes.volumetricCloud = packet.changes.volumetricCloud;
    noAtmosphere.changes.skyAtmosphereChanged = true;
    REQUIRE(renderer.ApplyFrame(noAtmosphere, renderer.FrameNumber() + 1));
    const render::VolumetricCloudConstants& plain = renderer.Views()[0].volumetricCloudConstants;
    CHECK(plain.cloudLight0RawIlluminance.x == 3.0f && plain.cloudLight0RawIlluminance.w == 0.0f);
}

} // namespace render_light_table_tests_file
