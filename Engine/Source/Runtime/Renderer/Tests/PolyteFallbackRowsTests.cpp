#include <Renderer/PolyteFallbackRows.h>

#include "PolyteSceneBench.h"

#include <Renderer/PolyteRowSource.h>
#include <Renderer/RenderLightmapAtlasTable.h>
#include <Shared/GpuSceneLayout.h>
#include <TestSupport/Test.h>

// 보통 메시로 그린 까닭의 시험이다(Docs/Design/Polyte 6.5.2절).

using namespace rocks;
using namespace rocks::render;

namespace polyte_fallback_rows_tests_file {

using polyte_scene_test::PolyteSceneBench;
using renderer_test::DrawMaterialId;
using renderer_test::InstanceId;
using renderer_test::PlainInstanceFlags;
using Reason = PolyteFallbackReason;

PolyteFallbackInputs InputsOf(const PolyteSceneBench& bench, Span<const uint32> rows,
                              bool viewDrawsPolyte = true) {
    return PolyteFallbackInputs{&bench.scene,  &bench.gpu, &bench.meshes,
                                &bench.polyte, rows,       viewDrawsPolyte};
}

uint32 CountOf(const PolyteFallbackRows& rows, Reason reason) {
    return rows.counts[static_cast<uint32>(reason)];
}

// 조건을 하나씩 깨면 그 이유가 나오고, 이유가 없는 행만 Polyte로 그린다.
TEST(PolyteFallback_ReasonsFollowTheConditions) {
    PolyteSceneBench bench;
    REQUIRE(bench.ready && bench.Add(0, DrawMaterialId));
    REQUIRE(bench.Add(1, DrawMaterialId, PlainInstanceFlags, 1));
    REQUIRE(bench.Add(2, DrawMaterialId, PlainInstanceFlags | RenderInstanceNoPolyte));
    REQUIRE(bench.Add(3, PolyteSceneBench::TranslucentId));
    REQUIRE(bench.Add(4, PolyteSceneBench::MaskedId));
    REQUIRE(bench.Add(5, PolyteSceneBench::MaskedId,
                      PlainInstanceFlags | RenderInstancePolyteForceMasked));
    PolyteSettings settings = bench.polyte.Settings();
    settings.allowMasked = false;
    bench.polyte.SetSettings(settings);
    REQUIRE(bench.Apply());
    const Reason expected[] = {Reason::None,     Reason::NoData, Reason::Component,
                               Reason::Material, Reason::Masked, Reason::None};
    const PolyteRowSource source(bench.scene, bench.gpu, bench.meshes, bench.polyte);
    for (uint32 row = 0; row < 6; ++row) {
        CHECK(source.FallbackReasonOf(row) == expected[row]);
        CHECK((source.GpuRowOf(row) != NoGpuSceneRow) == (expected[row] == Reason::None));
    }

    // 메시에 데이터가 없으면 머티리얼도 틀렸어도 데이터가 이유다.
    REQUIRE(bench.Assign(1, PolyteSceneBench::TranslucentId));
    CHECK(source.FallbackReasonOf(1) == Reason::NoData);
}

// 라이트맵을 가진 인스턴스는 보통 메시다. GPU Scene 항목에는 라이트맵 행만 있고 Polyte 행은 없다.
TEST(PolyteFallback_LightmapDrawsTheMesh) {
    PolyteSceneBench bench;
    REQUIRE(bench.ready);
    RenderLightmapAtlasTable atlases(bench.allocator);
    constexpr RenderLightmapAtlasId Atlas{SlotHandle{0, 1}};
    RenderLightmapAtlasDesc atlas;
    atlas.coefficients = RenderTextureRef{SlotHandle{0, 1}};
    REQUIRE(atlases.Add(Atlas, atlas).IsOk());
    bench.scene.SetLightmapAtlases(&atlases);

    RenderInstanceAdd add = renderer_test::InstanceAddOf(0, renderer_test::TranslationOf(0.0));
    add.desc.staticLighting.atlas = Atlas;
    SceneChangeList changes;
    changes.adds = Span<const RenderInstanceAdd>(&add, 1);
    REQUIRE(bench.Apply(changes));
    const PolyteRowSource source(bench.scene, bench.gpu, bench.meshes, bench.polyte);
    CHECK(source.FallbackReasonOf(0) == Reason::Lightmap);
    CHECK(source.GpuRowOf(0) == NoGpuSceneRow);
    const shader::ShaderFloat4* entry = bench.gpu.UploadData().Data();
    CHECK(entry[GpuSceneBoundsExtentFloat4].w == 2.0f);
    CHECK(entry[GpuSceneWorldOffsetFloat4].z == 0.0f && entry[GpuSceneWorldOffsetFloat4].w == 0.0f);
    REQUIRE(bench.Remove(0));
}

// 루트 page가 없거나 렌더러가 Polyte를 끄면 그 이유다.
TEST(PolyteFallback_ReasonsFollowTheRenderer) {
    PolyteSceneBench bench;
    REQUIRE(bench.ready && bench.Add(0, DrawMaterialId));
    const auto reason = [&bench]() {
        return PolyteRowSource(bench.scene, bench.gpu, bench.meshes, bench.polyte)
            .FallbackReasonOf(0);
    };
    CHECK(reason() == Reason::None);
    bench.polyte.Streaming().Reset();
    CHECK(reason() == Reason::NotLoaded);
    bench.polyte.MarkUnavailable("test");
    REQUIRE(bench.Apply());
    CHECK(reason() == Reason::Off);
}

// 상자는 큰 것부터이고, 숨긴 행은 세지 않는다.
TEST(PolyteFallback_CollectsTheBoxes) {
    PolyteSceneBench bench;
    REQUIRE(bench.ready && bench.Add(0, DrawMaterialId));
    REQUIRE(bench.Add(1, DrawMaterialId, PlainInstanceFlags, 1));
    REQUIRE(bench.Add(2, PolyteSceneBench::TranslucentId));
    REQUIRE(bench.Add(3, DrawMaterialId, PlainInstanceFlags | RenderInstanceNoMainPass, 1));
    RenderInstanceTransform grown;
    grown.id = InstanceId(2);
    grown.localToWorld = Mat4d::Scale(Vec3d(3.0, 3.0, 3.0));
    SceneChangeList changes;
    changes.transforms = Span<const RenderInstanceTransform>(&grown, 1);
    REQUIRE(bench.Apply(changes));
    const uint32 rows[] = {1, 2, 3};
    PolyteFallbackRows out(bench.allocator);
    REQUIRE(CollectPolyteFallbacks(InputsOf(bench, rows), out).IsOk());
    REQUIRE(out.boxes.Size() == 2);
    CHECK(out.boxes[0].gpuRow == bench.gpu.GpuRowOf(2));
    CHECK(out.boxes[1].gpuRow == bench.gpu.GpuRowOf(1));
    CHECK(out.boxes[1].color == PolyteFallbackColorOf(Reason::NoData).ToPackedABGR());
    CHECK(CountOf(out, Reason::NoData) == 1 && CountOf(out, Reason::Material) == 1);

    // Polyte로 그릴 수 있는 행도 화면이 쓰지 않으면 보통 메시다.
    const uint32 all[] = {0, 1, 2};
    REQUIRE(CollectPolyteFallbacks(InputsOf(bench, all, false), out).IsOk());
    CHECK(out.boxes.Size() == 3 && CountOf(out, Reason::Off) == 3);
    CHECK(CountOf(out, Reason::NoData) == 0);
}

// 이유마다 색이 다르고, 그리지 못한 이유에는 이름이 있다.
TEST(PolyteFallback_ColorsAreDistinct) {
    for (uint32 a = 0; a < PolyteFallbackReasonCount; ++a) {
        const Reason first = static_cast<Reason>(a);
        CHECK((PolyteFallbackNameOf(first)[0] != 0) == (first != Reason::None));
        for (uint32 b = a + 1; b < PolyteFallbackReasonCount; ++b) {
            CHECK(PolyteFallbackColorOf(first) != PolyteFallbackColorOf(static_cast<Reason>(b)));
        }
    }
}

} // namespace polyte_fallback_rows_tests_file
