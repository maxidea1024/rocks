#include "RenderSceneTestSupport.h"

#include <World/Debug/DebugDraw.h>

// 렌더 장면의 World 디버그 그리기 packet 시험이다(Docs/Design/Renderer 39.5d절 RS13d1): line
// batcher 항목이 깊이 그룹별 단순 요소 집합(디버그 그리기 빌드면 Debug 수집)이 되고, 일시 항목은 한
// packet에만, 지속 항목은 Flush까지 실린다.
namespace rocks::test::render_scene_debug_draw_tests_file {

using namespace rocks::test::render_scene_test_support;

constexpr float DebugLineThickness = 2.0f;
constexpr float DebugPointSize = 6.0f;

const render::RenderSimpleElementSet* FindSet(const RenderSceneFrame& frame,
                                              render::RenderDepthGroup group) noexcept {
    for (const render::RenderSimpleElementSet& set : frame.packets[0].simpleElements) {
        if (set.group == group) {
            return &set;
        }
    }

    return nullptr;
}

TEST(WorldIntegration_RenderSceneSendsDebugDraw) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    World& world = *rig.world;
    const Vec3d start(0.0, 0.0, 0.0);
    const Vec3d end(100.0, 0.0, 0.0);
    DrawDebugLine(world, start, end, Color::Red(), false, -1.0f, DebugDepthGroup::World,
                  DebugLineThickness);
    DrawDebugPoint(world, end, DebugPointSize, Color::Blue(), false, -1.0f,
                   DebugDepthGroup::Foreground);
    DrawDebugSolidBox(world, end, Vec3d(10.0, 10.0, 10.0), Color::Green(), true);
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(!frame.packets.IsEmpty());
#if ROCKS_DEBUG_DRAWING
    REQUIRE(frame.packets[0].simpleElements.Size() == 2);
    const render::RenderSimpleElementSet* worldSet =
        FindSet(frame, render::RenderDepthGroup::World);
    const render::RenderSimpleElementSet* foregroundSet =
        FindSet(frame, render::RenderDepthGroup::Foreground);
    REQUIRE(worldSet != nullptr && foregroundSet != nullptr);
    CHECK(worldSet->collection == render::RenderSimpleElementCollection::Debug &&
          worldSet->view.IsNull());
    REQUIRE(worldSet->lines.Size() == 1 && worldSet->triangles.Size() == 12);
    CHECK(worldSet->lines[0].color == render::RenderSimpleColor(255, 0, 0) &&
          worldSet->lines[0].thickness == DebugLineThickness && worldSet->lines[0].end.x == end.x);
    REQUIRE(foregroundSet->points.Size() == 1);
    CHECK(foregroundSet->points[0].size == DebugPointSize &&
          foregroundSet->points[0].color == render::RenderSimpleColor(0, 0, 255));
    rig.connection->Commit(true);

    // 일시 항목은 실린 뒤 비었고, 지속 상자는 남는다.
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].simpleElements.Size() == 1);
    CHECK(frame.packets[0].simpleElements[0].lines.IsEmpty() &&
          frame.packets[0].simpleElements[0].triangles.Size() == 12);
    rig.connection->Commit(true);

    FlushPersistentDebugLines(world);
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].simpleElements.IsEmpty());
    rig.connection->Commit(true);
#else
    CHECK(frame.packets[0].simpleElements.IsEmpty());
#endif
}

namespace {

const Vec3d SourceCamera(1000.0, -2000.0, 300.0);

uint32 SourceCameraView(void*, World&, Span<render::ViewDesc> views) noexcept {
    views[0].cameraLocation = SourceCamera;
    views[0].renderSize = IntVec2(256, 256);
    return 1;
}

// 카메라 자리에 선(World)과 삼각형(Foreground)을 그린다.
class CameraMarker final : public DebugDrawSource {
public:
    void DrawDebug(const DebugDrawView& view, LineBatcher& out) noexcept override {
        ++calls;
        out.DrawLine(view.location, Vec3d(), Color::Red(), DebugDepthGroup::World);
        out.DrawTriangle(view.location, Vec3d(), Vec3d(1.0, 0.0, 0.0), Color(1, 2, 3, 4),
                         DebugDepthGroup::Foreground, 0.0f, LineBatcherNoBatchId);
    }

    uint32 calls = 0;
};

} // namespace

// 공급자는 packet을 만들 때 그 view의 카메라 위치를 받고, 그린 것은 그 packet에 실린다.
TEST(WorldIntegration_RenderSceneDrawsDebugSources) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    LineBatchSubsystem* lines = rig.world->GetSubsystem<LineBatchSubsystem>();
    REQUIRE(lines != nullptr);
    CameraMarker marker;
    REQUIRE(lines->AddSource(marker));

    // view가 없는 packet은 공급자를 부르지 않는다.
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    CHECK(marker.calls == 0 && frame.packets[0].simpleElements.IsEmpty());
    rig.connection->Commit(true);

    REQUIRE(rig.world->Tick(1.0 / 60.0));
    (void)rig.arena.Reset();
    REQUIRE(rig.connection->BuildFrame(rig.arena, &SourceCameraView, nullptr, frame));
#if ROCKS_DEBUG_DRAWING
    CHECK(marker.calls == 1);
    const render::RenderSimpleElementSet* worldSet =
        FindSet(frame, render::RenderDepthGroup::World);
    const render::RenderSimpleElementSet* foregroundSet =
        FindSet(frame, render::RenderDepthGroup::Foreground);
    REQUIRE(worldSet != nullptr && foregroundSet != nullptr);
    REQUIRE(worldSet->lines.Size() == 1 && worldSet->triangles.IsEmpty());
    CHECK(worldSet->lines[0].start == SourceCamera);
    REQUIRE(foregroundSet->triangles.Size() == 1 && foregroundSet->lines.IsEmpty());
    CHECK(foregroundSet->triangles[0].colors[0] == render::RenderSimpleColor(1, 2, 3, 4));
#else
    CHECK(marker.calls == 0 && frame.packets[0].simpleElements.IsEmpty());
#endif
    rig.connection->Commit(true);

    REQUIRE(lines->RemoveSource(marker));
    REQUIRE(rig.world->Tick(1.0 / 60.0));
    (void)rig.arena.Reset();
    REQUIRE(rig.connection->BuildFrame(rig.arena, &SourceCameraView, nullptr, frame));
    CHECK(frame.packets[0].simpleElements.IsEmpty());
    rig.connection->Commit(true);
}

} // namespace rocks::test::render_scene_debug_draw_tests_file
