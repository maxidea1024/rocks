// 편집 World가 편집을 따라 navmesh를 짓는 시험이다(Docs/Design/Navigation 15.1·15.5절). 편집기처럼
// Tick이 아니라 UpdateEditorFrame만 돌린다.
#include "NavStreamedLevelFixture.h"

#include <World/WorldTypes.h>

namespace rocks::test::nav_editor_follow_tests_file {

using namespace nav_level_attach_fixture;
using namespace nav_streamed_level_fixture;

namespace {

// 경계 바뀜 뒤의 지연 전체 다시 짓기(0.5초)보다 길다.
constexpr int EditorFrames = 64;

bool RunEditorFrames(AttachFixture& fixture, int frames) noexcept {
    for (int i = 0; i < frames; ++i) {
        if (!fixture.world->UpdateEditorFrame(TickSeconds)) {
            return false;
        }
    }

    return true;
}

// 편집기에서 새 레벨을 연 것과 같다. 저장한 navigation 데이터가 없는 주 Level이다.
ObjectHandle OpenEmptyLevel(AttachFixture& fixture) noexcept {
    const ObjectHandle level = fixture.AdoptMain({});
    if (!level.IsNull()) {
        fixture.FinishAdoption(level);
    }

    return level;
}

} // namespace

TEST(NavEditorFollow_BoundsVolumeBuildsNavMesh) {
    // 고치기 전에는 편집 프레임이 navigation을 갱신하지 않아 실패한다(NV15-0).
    AttachFixture fixture({}, WorldKind::Editor);
    REQUIRE(fixture.ready);
    const ObjectHandle level = OpenEmptyLevel(fixture);
    REQUIRE(!level.IsNull());
    REQUIRE(RunEditorFrames(fixture, 2));
    REQUIRE(fixture.AddWideFloor(level));
    REQUIRE(RunEditorFrames(fixture, EditorFrames));
    CHECK(fixture.Navigation().AgentNavMesh(0).TileCount() > 0u);
    CHECK(HasFloorAt(fixture.Navigation(), Vec3d::Zero()));
}

TEST(NavEditorFollow_SavedLevelHoldsNavMesh) {
    // 고치기 전에는 지은 navmesh가 없어 NotReady다(NV15-0).
    AttachFixture fixture({}, WorldKind::Editor);
    REQUIRE(fixture.ready);
    const ObjectHandle level = OpenEmptyLevel(fixture);
    REQUIRE(!level.IsNull());
    REQUIRE(fixture.AddWideFloor(level));
    REQUIRE(RunEditorFrames(fixture, EditorFrames));
    Array<uint8> bytes(NavigationAllocator());
    const Result<uint32> exported = fixture.Navigation().ExportLevelData(level, {}, bytes);
    CHECK(exported.IsOk());
    CHECK(!bytes.IsEmpty());
}

} // namespace rocks::test::nav_editor_follow_tests_file
