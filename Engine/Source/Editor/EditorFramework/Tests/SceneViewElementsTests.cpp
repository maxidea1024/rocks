#include <Core/Memory/SystemAllocator.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <TestSupport/Test.h>

// view 편집 요소 목록이 프레임 집합이 되는 시험이다(Docs/Design/RocksStrata 37.14절 2,
// 렌더러 39.5f절): 그룹마다 집합 하나, 가리는 삼각형은 따로, 빈 집합은 없음, 비우기.
namespace scene_view_elements_tests_file {

using namespace rocks;
using editor::SceneViewElements;
using render::RenderDepthGroup;
using render::RenderSimpleElementSet;
using render::RenderSimpleTriangle;

namespace {

constexpr render::ViewId View{SlotHandle{3, 7}};
constexpr uint32 Red = render::RenderSimpleColor(255, 0, 0);
constexpr uint32 Green = render::RenderSimpleColor(0, 255, 0);

RenderSimpleTriangle TriangleOf(uint32 color) noexcept {
    return RenderSimpleTriangle::Solid(Vec3d(0, 0, 0), Vec3d(1, 0, 0), Vec3d(0, 1, 0), color);
}

} // namespace

TEST(SceneViewElements_SetsSeparateOccluders) {
    SystemAllocator allocator;
    SceneViewElements elements(allocator);
    RenderSimpleElementSet sets[SceneViewElements::MaxSets];
    CHECK(elements.IsEmpty() && elements.FillSets(View, sets) == 0);

    REQUIRE(elements.AddTriangle(RenderDepthGroup::Foreground, TriangleOf(Red)));
    REQUIRE(elements.AddOccluderTriangle(TriangleOf(Green)));
    REQUIRE(elements.AddOccluderTriangle(TriangleOf(Red)));
    REQUIRE(elements.AddPoint(RenderDepthGroup::Foreground, {Vec3d(1, 2, 3), Green, 4.0f}));
    REQUIRE(elements.AddPoint(RenderDepthGroup::World, {Vec3d(4, 5, 6), Red, 2.0f}));
    REQUIRE(elements.AddLine(RenderDepthGroup::Foreground, {Vec3d(), Vec3d(1, 0, 0), Red}));
    REQUIRE(elements.FillSets(View, sets) == 3);
    for (const RenderSimpleElementSet& set : sets) {
        CHECK(set.collection == render::RenderSimpleElementCollection::Editor);
        CHECK(set.view.slot.index == 3 && set.view.slot.generation == 7);
    }

    CHECK(sets[0].group == RenderDepthGroup::World && !sets[0].occludesGroup);
    // Foreground 집합만 hit proxy가 메시 위에 덮는다(메시 안의 본도 클릭된다).
    CHECK(!sets[0].hitProxyOnTop && sets[1].hitProxyOnTop && sets[2].hitProxyOnTop);
    CHECK(sets[0].points.Size() == 1 && sets[0].points[0].size == 2.0f);
    CHECK(sets[0].lines.IsEmpty() && sets[0].triangles.IsEmpty());
    CHECK(sets[1].group == RenderDepthGroup::Foreground && sets[1].occludesGroup);
    CHECK(sets[1].triangles.Size() == 2 && sets[1].triangles[0].colors[0] == Green);
    CHECK(sets[1].lines.IsEmpty() && sets[1].points.IsEmpty());
    CHECK(sets[2].group == RenderDepthGroup::Foreground && !sets[2].occludesGroup);
    CHECK(sets[2].triangles.Size() == 1 && sets[2].triangles[0].colors[0] == Red);
    CHECK(sets[2].lines.Size() == 1 && sets[2].points.Size() == 1);
}

TEST(SceneViewElements_EmptySetsAreLeftOut) {
    SystemAllocator allocator;
    SceneViewElements elements(allocator);
    RenderSimpleElementSet sets[SceneViewElements::MaxSets];
    REQUIRE(elements.AddOccluderTriangle(TriangleOf(Green)));
    CHECK(!elements.IsEmpty());
    REQUIRE(elements.FillSets(View, sets) == 1);
    CHECK(sets[0].occludesGroup && sets[0].triangles.Size() == 1);

    elements.Clear();
    CHECK(elements.IsEmpty() && elements.FillSets(View, sets) == 0);
    REQUIRE(elements.AddPoint(RenderDepthGroup::World, {Vec3d(), Red, 1.0f}));
    REQUIRE(elements.FillSets(View, sets) == 1);
    CHECK(sets[0].group == RenderDepthGroup::World && sets[0].points.Size() == 1);
}

} // namespace scene_view_elements_tests_file
