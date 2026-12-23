#include "MaterialCookProcessorTestSupport.h"

#include <Base/Compiler.h>
#include <MaterialCook/SurfaceMaterialImport.h>

// 메시 임포트가 함께 받는 머티리얼의 재임포트 시험이다(Docs/Design/MeshEditor 10장 MXD19): 새
// 출력은 원본의 traits와 그래프를 받고, 다시 받은 출력은 사용자가 고친 값이 그대로다.
namespace rocks::material_cook_test {

#if ROCKS_WITH_EDITOR_DATA
TEST(SurfaceMaterialImport_ReimportKeepsGraph) {
    constexpr uint64 SurfaceIdValue = 0x9d5;
    ProcessorScene scene;
    REQUIRE(scene.ready);
    ObjectRegistry& registry = *scene.env.source;
    SurfaceMaterialInput input;
    input.pin = "Roughness";
    input.factor = {0.5f, 0.5f, 0.5f};
    const Span<const SurfaceMaterialInput> inputs(&input, 1);
    material::MaterialTraitsDesc traits;
    traits.twoSided = true;
    SourceImportContext first(scene, {}, SurfaceIdValue);
    REQUIRE(ImportSurfaceMaterial(first, {}, traits, inputs));
    usize nodes = 0;
    REQUIRE(asset_test::WithBorrow<Material>(registry, first.output, [&](Material& made) noexcept {
        CHECK(made.traits.twoSided);
        nodes = made.graph.graphs.IsEmpty() ? 0 : made.graph.graphs[0].nodes.Size();
        // 사용자 편집: 양면을 끄고 그래프의 연결을 지운다.
        made.traits.twoSided = false;
        if (!made.graph.graphs.IsEmpty()) {
            made.graph.graphs[0].edges.Clear();
        }

        return true;
    }));
    CHECK(nodes != 0);
    SourceImportContext again(scene, {}, SurfaceIdValue);
    again.existing = first.output;
    auto kept = ImportSurfaceMaterial(again, {}, traits, inputs);
    REQUIRE(kept);
    CHECK(kept.Value() == first.output);
    REQUIRE(asset_test::WithBorrow<Material>(registry, first.output, [&](Material& made) noexcept {
        CHECK(!made.traits.twoSided && made.graph.graphs[0].nodes.Size() == nodes &&
              made.graph.graphs[0].edges.IsEmpty());
        return true;
    }));
}
#endif

} // namespace rocks::material_cook_test
