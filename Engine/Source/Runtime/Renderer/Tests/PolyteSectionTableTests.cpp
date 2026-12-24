#include "PolyteSceneBench.h"

#include <Core/Memory/SystemAllocator.h>
#include <Renderer/InstanceBatches.h>
#include <Renderer/PolyteSectionTable.h>
#include <Renderer/PolyteViewRows.h>
#include <Shared/GpuSceneLayout.h>
#include <Shared/PolyteCullLayout.h>
#include <Shared/PolyteVisibilityLayout.h>
#include <TestSupport/Test.h>

// 섹션 상태 표와, view의 보이는 행을 Polyte와 보통 메시로 나누는 시험이다(Docs/Design/Polyte
// 5.1.1절과 6.3절).
using namespace rocks;
using namespace rocks::render;

namespace polyte_section_table_tests_file {

using polyte_scene_test::PolyteSceneBench;
using renderer_test::DrawMaterialId;
using renderer_test::InstanceId;
using renderer_test::PlainInstanceFlags;
using renderer_test::TranslationOf;

bool Split(PolyteSceneBench& bench, Span<const uint32> rows, PolyteViewRows& out,
           bool velocity = true, const InstanceScreenSizeLimit* limit = nullptr) {
    PolyteViewRowsInputs inputs;
    inputs.scene = &bench.scene;
    inputs.gpuScene = &bench.gpu;
    inputs.meshes = &bench.meshes;
    inputs.polyte = &bench.polyte;
    inputs.visibleRows = rows;
    inputs.velocity = velocity;
    inputs.sizeLimit = limit;
    return SplitPolyteRows(inputs, out).IsOk();
}

} // namespace polyte_section_table_tests_file

using namespace polyte_section_table_tests_file;

// 머티리얼마다 줄의 값과, 고정 기능으로 그릴 수 있는가가 정해진다.
TEST(PolyteSectionTable_StatesFollowTheMaterials) {
    struct Case {
        RenderMaterialId material;
        uint32 state;
        bool drawable;
    };

    const Case cases[] = {
        {DrawMaterialId, 0, true},
        {PolyteSceneBench::TwoSidedId, polyte_layout::PolyteSectionTwoSided, true},
        {PolyteSceneBench::AnimatedId, polyte_layout::PolyteSectionPixelAnimation, true},
        {PolyteSceneBench::MaskedId, 0, false},
        {PolyteSceneBench::WorldOffsetId, 0, false},
        {PolyteSceneBench::ResponsiveId, 0, false}};
    PolyteSceneBench bench;
    REQUIRE(bench.ready && bench.Add(0, DrawMaterialId));
    PolyteSectionTable* sections = bench.Sections();
    REQUIRE(sections != nullptr);
    const uint32 start = sections->StartOf(0);
    REQUIRE(start == 1);
    for (const Case& value : cases) {
        REQUIRE(bench.Assign(0, value.material));
        CHECK(sections->StartOf(0) == start);
        CHECK(sections->States()[start - 1] == value.state);
        CHECK(sections->IsDrawable(0) == value.drawable);
    }
}

// Polyte 데이터가 있는 메시의 행만 줄을 갖고, 지금 대체 메시로 그리는 행도 줄을 잃지 않는다.
TEST(PolyteSectionTable_RowsComeFromTheMesh) {
    PolyteSceneBench bench;
    REQUIRE(bench.ready && bench.Add(0, DrawMaterialId, PlainInstanceFlags, 1));
    REQUIRE(bench.Add(1, PolyteSceneBench::TranslucentId));
    REQUIRE(bench.Add(2, DrawMaterialId, PlainInstanceFlags | RenderInstanceNoPolyte));
    const PolyteSectionTable& sections = *bench.Sections();
    CHECK(sections.StartOf(0) == 0 && !sections.IsDrawable(0));
    CHECK(sections.StartOf(1) != 0 && sections.StartOf(2) != 0);
    CHECK(sections.StartOf(1) != sections.StartOf(2));
    CHECK(sections.StartOf(100) == 0 && !sections.IsDrawable(100));
}

// 바뀐 줄만 올리고, 올리지 못한 구간은 다음 갱신까지 남는다.
TEST(PolyteSectionTable_KeepsDirtyRangesUntilUploaded) {
    PolyteSceneBench bench;
    REQUIRE(bench.ready && bench.Add(0, DrawMaterialId) && bench.Add(1, DrawMaterialId));
    PolyteSectionTable& sections = *bench.Sections();
    sections.MarkUploaded();
    REQUIRE(bench.Apply());
    CHECK(sections.DirtyRanges().IsEmpty());

    REQUIRE(bench.Assign(1, PolyteSceneBench::TwoSidedId));
    const ElementRange expected{sections.StartOf(1) - 1, 1};
    REQUIRE(sections.DirtyRanges().Size() == 1);
    CHECK(sections.DirtyRanges()[0] == expected);
    REQUIRE(bench.Apply());
    REQUIRE(sections.DirtyRanges().Size() == 1);
    CHECK(sections.DirtyRanges()[0] == expected);
    sections.MarkUploaded();

    // 같은 상태의 머티리얼로 바꾸면 올릴 것이 없다.
    REQUIRE(bench.Assign(1, PolyteSceneBench::TwoSidedId));
    CHECK(sections.DirtyRanges().IsEmpty());
}

// 지운 행의 줄은 다른 인스턴스가 다시 쓴다.
TEST(PolyteSectionTable_ReusesRemovedRows) {
    PolyteSceneBench bench;
    REQUIRE(bench.ready && bench.Add(0, PolyteSceneBench::TwoSidedId));
    REQUIRE(bench.Add(1, DrawMaterialId) && bench.Remove(0));
    const PolyteSectionTable& sections = *bench.Sections();
    CHECK(sections.StartOf(0) == 0);
    REQUIRE(bench.Add(2, DrawMaterialId));
    CHECK(sections.StartOf(2) == 1);
    CHECK(sections.States()[0] == 0 && sections.States().Size() == 2);
    REQUIRE(bench.Add(0, DrawMaterialId, PlainInstanceFlags, 0, 2));
    CHECK(sections.StartOf(0) == 3);
}

// 자리가 모자란 행은 줄이 없고, 자리가 생긴 뒤 다시 만든 행은 줄을 갖는다.
TEST(PolyteSectionTable_FullTableFallsBack) {
    PolyteSceneBench bench;
    REQUIRE(bench.ready && bench.Add(0, DrawMaterialId));
    PolyteSectionTable small(bench.allocator, 1);
    RenderScene scene(bench.allocator, PolyteSceneBench::Scene);
    RenderInstanceAdd adds[] = {renderer_test::InstanceAddOf(0, TranslationOf(0.0)),
                                renderer_test::InstanceAddOf(1, TranslationOf(0.0))};
    SceneChangeList changes;
    changes.adds = adds;
    REQUIRE(scene.ApplyInstanceChanges(changes, bench.meshes, bench.materials, 1));
    REQUIRE(small.Update(scene, bench.meshes));
    CHECK((small.StartOf(0) != 0) != (small.StartOf(1) != 0));
    CHECK(!small.TakeRecovered());

    // 줄을 가진 인스턴스를 지우고 남은 행을 다시 만들면 그 행이 줄을 얻고 한 번 알린다.
    const uint32 dropped = small.StartOf(0) != 0 ? 0u : 1u;
    const RenderInstanceId removes[] = {renderer_test::InstanceId(dropped)};
    const RenderMaterialAssignment repaint[] = {
        {renderer_test::InstanceId(1u - dropped), 0, PolyteSceneBench::TwoSidedId}};
    REQUIRE(bench.Add(2, PolyteSceneBench::TwoSidedId));
    SceneChangeList swap;
    swap.removes = removes;
    swap.materialAssignments = repaint;
    REQUIRE(scene.ApplyInstanceChanges(swap, bench.meshes, bench.materials, 2));
    REQUIRE(small.Update(scene, bench.meshes));
    if (small.StartOf(1u - dropped) == 0) {
        // 지운 행보다 먼저 보았으면 다음 갱신에서 얻는다.
        REQUIRE(small.Update(scene, bench.meshes));
    }

    CHECK(small.StartOf(1u - dropped) != 0 && small.StartOf(dropped) == 0);
    CHECK(small.TakeRecovered() && !small.TakeRecovered());
    scene.Clear(bench.meshes, bench.materials);
    REQUIRE(small.Update(scene, bench.meshes));
    CHECK(small.StartOf(0) == 0 && small.StartOf(1) == 0);
}

// 조건을 모두 만족한 행만 후보가 되고, 나머지는 순서대로 보통 메시 쪽에 남는다.
TEST(PolyteViewRows_SplitsByTheConditions) {
    PolyteSceneBench bench;
    REQUIRE(bench.ready && bench.Add(0, DrawMaterialId));
    REQUIRE(bench.Add(1, DrawMaterialId, PlainInstanceFlags, 1));
    REQUIRE(bench.Add(2, PolyteSceneBench::MaskedId));
    REQUIRE(bench.Add(3, DrawMaterialId, PlainInstanceFlags | RenderInstanceNoMainPass));
    REQUIRE(bench.Add(4, DrawMaterialId, PlainInstanceFlags | RenderInstanceNoPolyte));
    REQUIRE(bench.Add(5, PolyteSceneBench::TwoSidedId));
    const uint32 rows[] = {0, 1, 2, 3, 4, 5};
    PolyteViewRows out(bench.allocator);
    REQUIRE(bench.Apply() && Split(bench, rows, out));
    REQUIRE(out.candidates.Size() == 2 && out.meshRows.Size() == 4);
    CHECK(out.candidates[0].row == bench.gpu.GpuRowOf(0));
    CHECK(out.candidates[1].row == bench.gpu.GpuRowOf(5));
    CHECK(out.meshRows[0] == 1 && out.meshRows[1] == 2 && out.meshRows[2] == 3 &&
          out.meshRows[3] == 4);
    CHECK(!out.writesVelocity);

    // GPU가 그리지 못하면 다음 프레임부터 모두 보통 메시다. 렌더 lane은 능력을 프레임마다 다시
    // 넣는다.
    bench.polyte.MarkUnavailable("test");
    PolyteCaps caps;
    caps.supported = true;
    caps.maxBufferBytes = 64ull * 1024ull * 1024ull;
    for (uint32 frame = 0; frame < 2; ++frame) {
        bench.polyte.SetCaps(caps);
        REQUIRE(bench.Apply() && Split(bench, rows, out));
        CHECK(out.candidates.IsEmpty() && out.meshRows.Size() == 6);
    }

    bench.polyte.MarkAvailable();
    REQUIRE(bench.Apply() && Split(bench, rows, out));
    CHECK(out.candidates.Size() == 2);
}

// velocity 표시는 보통 메시의 velocity 묶음과 같은 판정이다.
TEST(PolyteViewRows_FlagsVelocityWriters) {
    PolyteSceneBench bench;
    REQUIRE(bench.ready && bench.Add(0, DrawMaterialId) && bench.Add(1, DrawMaterialId));
    REQUIRE(bench.Add(2, PolyteSceneBench::AnimatedId) && bench.Apply());
    RenderInstanceTransform moved;
    moved.id = InstanceId(1);
    moved.localToWorld = TranslationOf(200.0, 30.0);
    moved.actorWorldPosition = moved.localToWorld.GetTranslation();
    SceneChangeList changes;
    changes.transforms = Span<const RenderInstanceTransform>(&moved, 1);
    REQUIRE(bench.Apply(changes));
    const uint32 rows[] = {0, 1, 2};
    PolyteViewRows out(bench.allocator);
    REQUIRE(Split(bench, rows, out) && out.candidates.Size() == 3);
    const auto writes = [&out](usize index) {
        return (out.candidates[index].row & polyte_layout::PolyteWritesVelocity) != 0;
    };
    CHECK(!writes(0) && writes(1) && writes(2) && out.writesVelocity);

    // 이전 화면이 없는 view와, 한도보다 작은 물체는 쓰지 않는다.
    REQUIRE(Split(bench, rows, out, false));
    CHECK(!writes(1) && !writes(2) && !out.writesVelocity);
    InstanceScreenSizeLimit limit;
    limit.viewOrigin = Vec3d(1.0e7, 0.0, 0.0);
    limit.viewToClip.At(2, 3) = 1.0;
    limit.viewToClip.At(3, 3) = 0.0;
    limit.minScreenRadiusSquared = 0.01f;
    REQUIRE(Split(bench, rows, out, true, &limit));
    CHECK(!writes(1) && !writes(2) && !out.writesVelocity);
}
