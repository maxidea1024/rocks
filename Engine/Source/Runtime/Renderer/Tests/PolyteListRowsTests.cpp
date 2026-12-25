#include "PolyteSceneBench.h"

#include <RenderData/RenderCustomDepth.h>
#include <Renderer/PolyteListRows.h>
#include <Renderer/PolyteRowSource.h>
#include <Shared/PolyteCullLayout.h>
#include <TestSupport/Test.h>

// custom depth, 집기, 선택의 행을 보통 메시와 Polyte로 나누는 시험이다(Docs/Design/Polyte 5.8.3절).
using namespace rocks;
using namespace rocks::render;

namespace polyte_list_rows_tests_file {

using polyte_scene_test::PolyteSceneBench;
using renderer_test::DrawMaterialId;
using renderer_test::PlainInstanceFlags;

struct ListBench {
    ListBench() : meshRows(scene.allocator), rows(scene.allocator) {
    }

    // custom depth를 켠 인스턴스를 더한다.
    bool AddCustom(uint32 index, uint8 stencil, RenderStencilMask mask,
                   RenderMaterialId material = DrawMaterialId, uint32 meshIndex = 0,
                   uint32 flags = PlainInstanceFlags) {
        RenderInstanceAdd add =
            renderer_test::InstanceAddOf(index, renderer_test::TranslationOf(200.0 * index), flags,
                                         renderer_test::BoxMeshId(meshIndex));
        add.desc.sectionMaterials = Span<const RenderMaterialId>(&material, 1);
        add.desc.customDepth = RenderCustomDepthDesc{true, stencil, mask};
        SceneChangeList changes;
        changes.adds = Span<const RenderInstanceAdd>(&add, 1);
        return scene.Apply(changes);
    }

    bool Append(Span<const uint32> sceneRows, PolyteListUse use) {
        const PolyteRowSource source(scene.scene, scene.gpu, scene.meshes, scene.polyte);
        return AppendPolyteListRows(source, scene.scene, sceneRows, use, meshRows, rows).IsOk();
    }

    // 후보 index가 sceneRow이고 view에 든다.
    bool Is(uint32 index, uint32 sceneRow, uint32 view, uint32 flags = 0) const noexcept {
        const PolyteCullCandidate& candidate = rows.candidates[index];
        return candidate.row == (scene.gpu.GpuRowOf(sceneRow) | flags) && candidate.view == view;
    }

    PolyteSceneBench scene;
    Array<uint32> meshRows;
    PolyteListRows rows;
};

// 켠 물체만, 스텐실의 값과 mask마다 view 하나로 모은다. 주 pass에서 숨긴 물체도 그린다.
TEST(PolyteListRows_CustomDepthGroupsByTheStencil) {
    ListBench bench;
    REQUIRE(bench.scene.ready && bench.AddCustom(0, 7, RenderStencilMask::Default));
    REQUIRE(bench.AddCustom(1, 3, RenderStencilMask::Default, PolyteSceneBench::MaskedId));
    REQUIRE(bench.scene.Add(2, DrawMaterialId));
    REQUIRE(bench.AddCustom(3, 7, RenderStencilMask::Mask4));
    REQUIRE(bench.AddCustom(4, 7, RenderStencilMask::Default, PolyteSceneBench::MaskedId, 0,
                            PlainInstanceFlags | RenderInstanceNoMainPass));
    REQUIRE(bench.AddCustom(5, 7, RenderStencilMask::Default, DrawMaterialId, 1));
    REQUIRE(bench.scene.Apply());
    const uint32 sceneRows[] = {0, 1, 2, 3, 4, 5};
    REQUIRE(bench.Append(sceneRows, PolyteListUse::CustomDepth));
    REQUIRE(bench.meshRows.Size() == 2);
    CHECK(bench.meshRows[0] == 2 && bench.meshRows[1] == 5);
    REQUIRE(bench.rows.views.Size() == 3 && bench.rows.candidates.Size() == 4);
    CHECK(bench.Is(0, 1, 0) && bench.Is(1, 0, 1) && bench.Is(2, 4, 1) && bench.Is(3, 3, 2));
    const PolyteListView* views = bench.rows.views.Data();
    CHECK(views[0].stencilValue == 3 && views[0].stencilMask == RenderStencilMask::Default);
    CHECK(views[1].stencilValue == 7 && views[1].stencilMask == RenderStencilMask::Default);
    CHECK(views[2].stencilValue == 7 && views[2].stencilMask == RenderStencilMask::Mask4);
    // 물체 0과 4는 머티리얼이 다르다.
    REQUIRE(bench.rows.BinsOf(views[0]).Size() == 1 && bench.rows.BinsOf(views[1]).Size() == 2);
    REQUIRE(bench.rows.BinsOf(views[2]).Size() == 1);
    CHECK(bench.rows.BinsOf(views[0])[0].key.material == PolyteSceneBench::MaskedId);
    CHECK(bench.rows.BinsOf(views[2])[0].key.material == DrawMaterialId);
    CHECK(bench.rows.Has(PolyteListUse::CustomDepth) && !bench.rows.Has(PolyteListUse::HitProxy));
}

// 집기와 선택은 view 하나씩이고 앞의 것 뒤에 이어진다. 선택 깊이는 컬하지 않는다.
TEST(PolyteListRows_EditorViewsFollowTheOthers) {
    ListBench bench;
    REQUIRE(bench.scene.ready && bench.scene.Add(0, DrawMaterialId));
    REQUIRE(bench.scene.Add(1, PolyteSceneBench::MaskedId));
    REQUIRE(bench.scene.Add(2, DrawMaterialId, PlainInstanceFlags, 1) && bench.scene.Apply());
    const uint32 sceneRows[] = {0, 1, 2};
    REQUIRE(bench.Append(sceneRows, PolyteListUse::HitProxy));
    REQUIRE(bench.meshRows.Size() == 1 && bench.meshRows[0] == 2);
    const uint32 selected[] = {1};
    REQUIRE(bench.Append(selected, PolyteListUse::EditorSelection));
    CHECK(bench.meshRows.IsEmpty());
    REQUIRE(bench.rows.views.Size() == 2 && bench.rows.candidates.Size() == 3);
    CHECK(bench.rows.views[0].use == PolyteListUse::HitProxy);
    CHECK(bench.rows.views[1].use == PolyteListUse::EditorSelection);
    CHECK(bench.Is(0, 0, 0) && bench.Is(1, 1, 0));
    CHECK(bench.Is(2, 1, 1, polyte_layout::PolyteDrawsTwoSided));
    CHECK(bench.rows.BinsOf(bench.rows.views[0]).Size() == 2);
    CHECK(bench.rows.BinsOf(bench.rows.views[1]).Size() == 1);

    bench.rows.Clear();
    CHECK(!bench.rows.Has(PolyteListUse::HitProxy) && bench.rows.bins.IsEmpty());
}

// 고를 수 없는 물체는 집기에서만 빠진다. 보통 메시로 넘기지도 않고, 선택 깊이에는 남는다.
TEST(PolyteListRows_UnpickableRowsLeaveOnlyTheHitProxy) {
    ListBench bench;
    constexpr uint32 Unpickable = PlainInstanceFlags | RenderInstanceEditorUnpickable;
    REQUIRE(bench.scene.ready && bench.scene.Add(0, DrawMaterialId, Unpickable));
    REQUIRE(bench.scene.Add(1, DrawMaterialId));
    REQUIRE(bench.scene.Add(2, DrawMaterialId, Unpickable, 1) && bench.scene.Apply());
    const uint32 sceneRows[] = {0, 1, 2};
    REQUIRE(bench.Append(sceneRows, PolyteListUse::HitProxy));
    CHECK(bench.meshRows.IsEmpty());
    REQUIRE(bench.rows.candidates.Size() == 1);
    CHECK(bench.Is(0, 1, 0));
    REQUIRE(bench.Append(sceneRows, PolyteListUse::EditorSelection));
    REQUIRE(bench.meshRows.Size() == 1 && bench.meshRows[0] == 2);
    CHECK(bench.rows.candidates.Size() == 3);
}

// 변위 한도가 없는 WPO는 상자 밖으로 움직이므로 화면 밖을 시험하지 않는다. custom depth만 켠
// 물체는 시험한다.
TEST(PolyteListRows_UnboundedOffsetsStayVisible) {
    ListBench bench;
    REQUIRE(bench.scene.ready &&
            bench.AddCustom(0, 1, RenderStencilMask::Default, PolyteSceneBench::WorldOffsetId));
    REQUIRE(bench.AddCustom(1, 1, RenderStencilMask::Default) && bench.scene.Apply());
    const uint32 sceneRows[] = {0, 1};
    REQUIRE(bench.Append(sceneRows, PolyteListUse::CustomDepth));
    REQUIRE(bench.rows.candidates.Size() == 2);
    CHECK(bench.Is(0, 0, 0, polyte_layout::PolyteAlwaysVisible) && bench.Is(1, 1, 0));
    REQUIRE(bench.Append(sceneRows, PolyteListUse::EditorSelection));
    REQUIRE(bench.rows.candidates.Size() == 4);
    CHECK(
        bench.Is(2, 0, 1, polyte_layout::PolyteAlwaysVisible | polyte_layout::PolyteDrawsTwoSided));
}

// 그릴 Polyte 물체가 없으면 view도 없다.
TEST(PolyteListRows_OrdinaryMeshesMakeNoView) {
    ListBench bench;
    REQUIRE(bench.scene.ready && bench.scene.Add(0, PolyteSceneBench::TranslucentId));
    REQUIRE(bench.scene.Add(1, DrawMaterialId, PlainInstanceFlags, 1) && bench.scene.Apply());
    const uint32 sceneRows[] = {0, 1};
    REQUIRE(bench.Append(sceneRows, PolyteListUse::HitProxy));
    CHECK(bench.meshRows.Size() == 2);
    CHECK(bench.rows.views.IsEmpty() && bench.rows.candidates.IsEmpty());
}
} // namespace polyte_list_rows_tests_file
