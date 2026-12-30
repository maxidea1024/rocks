#include "PolyteSceneBench.h"
#include "RadiaTestScene.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Span.h>
#include <Core/Math/MathUtility.h>
#include <Renderer/PolyteCullView.h>
#include <Renderer/PolyteRowSource.h>
#include <Renderer/PolyteSettings.h>
#include <Renderer/PolyteShadowView.h>
#include <Renderer/RadiaCaptureDraws.h>
#include <Renderer/RadiaCardView.h>
#include <Renderer/RadiaMeshCardTable.h>
#include <Renderer/RadiaScene.h>
#include <Renderer/RadiaSettings.h>
#include <Shared/PolyteCullLayout.h>
#include <TestSupport/Test.h>

// Radia 카드를 Polyte로 찍을 때의 CPU 쪽 시험이다(Docs/Design/Polyte 5.8.4절).
using namespace rocks;
using namespace rocks::render;

namespace polyte_card_capture_tests_file {

using polyte_scene_test::PolyteSceneBench;
using renderer_test::DrawMaterialId;
using renderer_test::PlainInstanceFlags;

// 메시 0(Polyte 있음)과 1(없음)에 카드가 여섯씩 있는 장면이다.
struct CardBench {
    CardBench()
        : cards(50.0f), table(scene.allocator), radia(scene.allocator), draws(scene.allocator) {
        view.maxDistance = 20000.0;
        settings.refreshFraction = 0.0f;
        ready =
            scene.ready && table.Track(0, cards.desc).IsOk() && table.Track(1, cards.desc).IsOk();
    }

    bool UpdateRadia() {
        RadiaSceneInput input;
        input.views = Span<const RadiaSceneView>(&view, 1);
        input.settings = settings;
        input.frame = scene.frame;
        return radia.Update(scene.scene, table, input).IsOk();
    }

    bool Build(bool polyte, uint32 maxPolytePages = RadiaMaxPolytePages) {
        const PolyteRowSource source(scene.scene, scene.gpu, scene.meshes, scene.polyte);
        return BuildRadiaCaptureDraws(radia, scene.scene, scene.gpu, polyte ? &source : nullptr,
                                      scene.allocator, draws, maxPolytePages)
            .IsOk();
    }

    PolyteSceneBench scene;
    renderer_test::BoxCards cards;
    RadiaMeshCardTable table;
    RadiaScene radia;
    RadiaSceneView view;
    RadiaSettings settings;
    RadiaCaptureDraws draws;
    bool ready = false;
};

// Polyte로 그릴 수 있는 행은 묶음 대신 GPU Scene 행과 자기 bin을 갖고, 나머지는 그대로다.
TEST(PolyteCardCapture_SplitsTheRows) {
    CardBench bench;
    REQUIRE(bench.ready && bench.scene.Add(0, DrawMaterialId));
    REQUIRE(bench.scene.Add(1, DrawMaterialId, PlainInstanceFlags, 1));
    REQUIRE(bench.scene.Add(2, PolyteSceneBench::MaskedId) && bench.UpdateRadia());
    REQUIRE(bench.Build(true) && bench.draws.rows.Size() == 3);
    const RenderMaterialId materials[] = {DrawMaterialId, DrawMaterialId,
                                          PolyteSceneBench::MaskedId};
    for (uint32 number = 0; number < 3; ++number) {
        const RadiaCaptureRow& row = bench.draws.rows[number];
        CHECK(row.instance.row == number && !row.pending && row.captureCount == 6);
        CHECK(row.polyte == (number != 1));
        if (!row.polyte) {
            CHECK(row.batchCount == 1 && row.binCount == 0);
            continue;
        }

        CHECK(row.batchCount == 0 && row.gpuRow == bench.scene.gpu.GpuRowOf(number));
        REQUIRE(row.binCount == 1);
        CHECK(bench.draws.bins[row.firstBin].key.material == materials[number]);
    }

    CHECK(bench.draws.bins.Size() == 2 && bench.draws.batches.Size() == 1);
}

// 묶음의 카드는 자기 인스턴스의 GPU 행만 그린다.
TEST(PolyteCardCapture_DrawsOneInstanceOfAGroup) {
    CardBench bench;
    REQUIRE(bench.ready && bench.scene.AddGroup(0, DrawMaterialId, 3, 400.0));
    REQUIRE(bench.scene.Apply() && bench.UpdateRadia());
    REQUIRE(bench.Build(true) && bench.draws.rows.Size() == 3);
    for (uint32 slot = 0; slot < 3; ++slot) {
        const RadiaCaptureRow& row = bench.draws.rows[slot];
        CHECK(row.instance == (SceneInstance{0, slot}) && row.polyte && !row.pending);
        CHECK(row.gpuRow == bench.scene.SlotRow(0, slot) && row.binCount == 1);
    }

    CHECK(bench.draws.batches.IsEmpty());
}

// Polyte를 그리는 view가 없으면 모두 보통 메시다. 다시 만들 때 앞의 결과가 남지 않는다.
TEST(PolyteCardCapture_FollowsTheViews) {
    CardBench bench;
    REQUIRE(bench.ready && bench.scene.Add(0, DrawMaterialId) && bench.UpdateRadia());
    REQUIRE(bench.Build(true) && bench.draws.rows.Size() == 1 && bench.draws.rows[0].polyte);
    REQUIRE(bench.Build(false) && bench.draws.rows.Size() == 1);
    CHECK(!bench.draws.rows[0].polyte && bench.draws.rows[0].batchCount == 1);
    CHECK(bench.draws.bins.IsEmpty());
}

// culling 한 번이 받는 view보다 페이지가 많으면 넘는 물체는 보통 메시로 찍는다.
TEST(PolyteCardCapture_OverflowUsesTheMeshes) {
    CardBench bench;
    REQUIRE(bench.ready && bench.scene.Add(0, DrawMaterialId));
    REQUIRE(bench.scene.Add(1, DrawMaterialId) && bench.scene.Add(2, DrawMaterialId));
    REQUIRE(bench.UpdateRadia() && bench.Build(true, 12) && bench.draws.rows.Size() == 3);
    CHECK(bench.draws.rows[0].polyte && bench.draws.rows[1].polyte);
    CHECK(!bench.draws.rows[2].polyte && bench.draws.rows[2].batchCount == 1);
    REQUIRE(bench.Build(true, 11) && bench.draws.rows.Size() == 3);
    CHECK(bench.draws.rows[0].polyte && !bench.draws.rows[1].polyte);
    CHECK(!bench.draws.rows[2].polyte);
    CHECK(RadiaMaxPolytePages == polyte_layout::PolyteMaxCullViews);
}

// GPU 행이 아직 없는 물체는 Polyte로도 그리지 못한다.
TEST(PolyteCardCapture_WaitsForTheGpuRow) {
    CardBench bench;
    REQUIRE(bench.ready && bench.scene.Apply());
    const RenderMaterialId material = DrawMaterialId;
    RenderInstanceAdd add =
        renderer_test::InstanceAddOf(0, renderer_test::TranslationOf(0.0), PlainInstanceFlags);
    add.desc.sectionMaterials = Span<const RenderMaterialId>(&material, 1);
    SceneChangeList changes;
    changes.adds = Span<const RenderInstanceAdd>(&add, 1);
    REQUIRE(bench.scene.scene.ApplyInstanceChanges(changes, bench.scene.meshes,
                                                   bench.scene.materials, bench.scene.frame + 1));
    REQUIRE(bench.UpdateRadia() && bench.Build(true) && bench.draws.rows.Size() == 1);
    CHECK(!bench.draws.rows[0].polyte && bench.draws.rows[0].pending);
}

// culling view는 카드 안쪽을 보는 직교 카메라이고, 배율은 페이지의 texel 밀도다.
TEST(PolyteCardCapture_CullViewMatchesTheTexels) {
    CardBench bench;
    REQUIRE(bench.ready && bench.scene.Add(0, DrawMaterialId) && bench.UpdateRadia());
    const RadiaCard& card = bench.radia.Card(0);
    RadiaCapture capture;
    // 높이의 절반이 32 texel이다.
    capture.cardRect = RadiaCardRect{0.0f, 0.0f, 1.0f, 0.5f};
    capture.source = RadiaAtlasRect{128, 64, 64, 32};
    ViewConstants constants;
    MakeRadiaCardViewConstants(MakeRadiaCardView(card, capture), 640, 1.0f, ViewConstants{},
                               constants);
    const PolyteCullView view = MakeRadiaCardCullView(card, capture, constants);
    CHECK(view.raster == PolyteRasterMode::Hardware && !view.occlusion);
    CHECK(view.current.viewSize.x == 64 && view.current.viewSize.y == 32);
    CHECK(view.cullCameraCount == 0);
    CHECK(view.forward.x == -card.axisZ.x && view.forward.y == -card.axisZ.y &&
          view.forward.z == -card.axisZ.z);
    PolyteSettings settings;
    settings.maxPixelsPerEdge = 1.0f;
    shader::ShaderFloat4 rows[PolyteCullViewRows];
    EncodePolyteCullView(view, settings, rows);
    const float texelsPerCm = 32.0f / card.halfExtent.y;
    CHECK(math::Abs(rows[polyte_layout::PolyteViewCameraLow].w - texelsPerCm) < 1.0e-4f);
    const uint32 flags = static_cast<uint32>(rows[polyte_layout::PolyteViewForward].w);
    CHECK((flags & polyte_layout::PolyteViewOrtho) != 0);
}

// 화면의 상세도를 바꿔도 카드는 texel 하나에 맞춘다. 스트리밍이 낮춘 화질은 따른다: 그 페이지는
// 실제로 없다.
TEST(PolyteCardCapture_DetailIgnoresTheScreenSetting) {
    for (const float pixels : {0.5f, 1.0f, 4.0f}) {
        PolyteSettings settings;
        settings.maxPixelsPerEdge = pixels;
        settings.streamingQuality = 0.5f;
        const PolyteSettings card = PolyteCardSettingsOf(settings);
        CHECK(card.maxPixelsPerEdge == 1.0f);
        CHECK(card.streamingQuality == 0.5f);
        CHECK(card.enabled == settings.enabled);
    }
}

} // namespace polyte_card_capture_tests_file
