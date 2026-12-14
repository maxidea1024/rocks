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

} // namespace rocks::test::render_scene_debug_draw_tests_file
