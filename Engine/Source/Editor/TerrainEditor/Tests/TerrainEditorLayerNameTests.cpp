// 칠 layer 이름 맞추기 시험이다(Docs/Design/Terrain 14.7.1절 — 에디터 데이터 빌드): 레벨이 닫힌
// 동안 바뀐 이름을 여는 검사가 배치에 다시 적고, 목록에 없고 칠만 남은 layer의 변경도 예약하며,
// undo는 조합 레시피를 되돌린다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Span.h>
#include <Core/Optional.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Layers/TerrainPaintLayerBlend.h>
#include <Terrain/Render/TerrainCombinationSource.h>
#include <Terrain/Render/TerrainCombinations.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainEditor/TerrainEditorChangeSink.h>
#include <TerrainEditor/TerrainEditorMerge.h>
#include <TerrainTools/World/TerrainEditLayerOps.h>
#include <TerrainTools/World/TerrainPaintLayerSource.h>
#include <TestSupport/Test.h>

#include "TerrainEditorTestSupport.h"

namespace rocks::test::terrain_editor::layer_name_tests_file {

namespace {

// 이름이 있는 칠 layer 테이블이다. missing은 읽지 못한다.
class NamedPaint final : public TerrainPaintLayerSource {
public:
    explicit NamedPaint(NamePool& names) noexcept {
        grass = Intern(names, "Grass");
        rock = Intern(names, "Rock");
        hole = Intern(names, "Hole");
    }

    Result<void> Find(const AssetId& layerInfo, TerrainPaintLayerBlend& out) noexcept override {
        if (layerInfo == missing) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (auto found = table.Find(layerInfo, out); !found) {
            return found;
        }

        out.layerName = layerInfo == OpsGrass ? grass : layerInfo == OpsRock ? rock : hole;
        return Result<void>::Success();
    }

    static Name Intern(NamePool& names, StringView text) noexcept {
        auto name = names.TryIntern(text);
        CHECK(name);
        return name ? name.Value() : Name{};
    }

    OpsPaintTable table;
    Name grass;
    Name rock;
    Name hole;
    AssetId missing{};
};

// 칠한 지형 하나와 처리기다. 지형의 칠 layer 목록은 비어 있다.
struct LayerNameScene {
    LayerNameScene() noexcept {
        ready = editor.ready && merge.Attach().IsOk();
    }

    World& GetWorld() noexcept {
        return editor.GetWorld();
    }

    // 예약을 기록 없는 구간에서 모두 처리한다.
    void Settle() noexcept {
        auto scope = editor.History().BeginUnrecorded();
        REQUIRE(scope);
        REQUIRE(editor.scene.Subsystem().RequestFullMerge(OpsTerrainGuid(),
                                                          TerrainMergeKind::Weightmap));
        REQUIRE(merge.ProcessPending());
    }

    void CheckOpened() noexcept {
        auto scope = editor.History().BeginUnrecorded();
        REQUIRE(scope);
        merge.CheckOpenedTerrains();
    }

    // 배치에 적힌 layerInfo의 이름이다(배치에 없으면 빈 Optional).
    Optional<Name> NameOf(const AssetId& layerInfo) noexcept {
        Optional<Name> name;
        CHECK(GetWorld().With<TerrainComponent>(
            editor.scene.component, [&](TerrainComponent& value) noexcept {
                for (const TerrainWeightmapAllocation& allocation :
                     value.weightmapLayerAllocations) {
                    if (allocation.layerInfo.asset == layerInfo) {
                        name = allocation.layerName;
                    }
                }
            }));
        return name;
    }

    // component가 쓰는 조합의 값 글이다.
    String Layers() noexcept {
        TerrainCombinations combinations(allocator);
        CHECK(GetWorld().With<TerrainProxy>(editor.scene.owner, [&](TerrainProxy& proxy) noexcept {
            CHECK(GetWorld().With<TerrainComponent>(
                editor.scene.component, [&](TerrainComponent& component) noexcept {
                    CHECK(combinations.Build(TerrainCombinationSource::Of(component, proxy),
                                             component.subsectionSizeQuads,
                                             editor.scene.fixture.names));
                }));
        }));
        return Move(combinations.layers);
    }

    SystemAllocator allocator;
    EditorScene editor{OpsLayerCount, true, false};
    NamedPaint paint{editor.scene.fixture.names};
    TerrainEditorMerge merge{editor.GetWorld(),
                             editor.History(),
                             paint,
                             TerrainTestCollision(),
                             TerrainTestSplineModulation(),
                             TerrainTestSplineMeshes()};
    bool ready = false;
};

} // namespace

// 이름이 바뀐 layer info와 이름이 없는 옛 배치를 여는 검사가 맞춘다. 맞는 지형과 읽지 못하는
// layer는 건드리지 않는다.
TEST(TerrainEditor_LayerNamesFollowLevelOpen) {
    LayerNameScene scene;
    REQUIRE(scene.ready);
    scene.Settle();
    REQUIRE(scene.NameOf(OpsGrass).HasValue() && scene.NameOf(OpsRock).HasValue());
    CHECK(*scene.NameOf(OpsGrass) == scene.paint.grass);

    scene.paint.grass = NamedPaint::Intern(scene.editor.scene.fixture.names, StringView("Meadow"));
    scene.CheckOpened();
    CHECK(!scene.editor.scene.HasMerge());
    CHECK(*scene.NameOf(OpsGrass) == scene.paint.grass);
    CHECK(*scene.NameOf(OpsRock) == scene.paint.rock);

    {
        auto scope = scene.editor.History().BeginUnrecorded();
        REQUIRE(scope);
        REQUIRE(scene.GetWorld().With<TerrainComponent>(
            scene.editor.scene.component, [](TerrainComponent& value) noexcept {
                for (TerrainWeightmapAllocation& allocation : value.weightmapLayerAllocations) {
                    allocation.layerName = Name{};
                }
            }));
    }

    scene.CheckOpened();
    CHECK(*scene.NameOf(OpsGrass) == scene.paint.grass);
    CHECK(*scene.NameOf(OpsRock) == scene.paint.rock);

    const Name kept = scene.paint.rock;
    scene.paint.rock = NamedPaint::Intern(scene.editor.scene.fixture.names, StringView("Stone"));
    scene.paint.missing = OpsRock;
    scene.CheckOpened();
    CHECK(!scene.editor.scene.HasMerge());
    CHECK(*scene.NameOf(OpsRock) == kept);
    CHECK(scene.editor.EditorWarnings() == 0);
    CHECK(scene.editor.EditorErrors() == 0);
}

// 칠 layer 목록에 없어도 칠이 남은 layer의 변경은 weight 병합을 예약한다.
TEST(TerrainEditor_LayerNamesReserveAllocatedLayer) {
    LayerNameScene scene;
    REQUIRE(scene.ready);
    scene.Settle();
    const AssetId other[] = {AssetId{OpsTerrainGuid()}};
    scene.merge.ReservePaintLayersChanged(other);
    CHECK(!scene.editor.scene.HasMerge());
    const AssetId rock[] = {OpsRock};
    scene.merge.ReservePaintLayersChanged(rock);
    CHECK(scene.editor.scene.HasMerge());
}

// 칠을 지웠다가 되돌리면 같은 조합 레시피다.
TEST(TerrainEditor_LayerNamesUndoRestoresCombination) {
    LayerNameScene scene;
    REQUIRE(scene.ready);
    scene.Settle();
    const String before = scene.Layers();
    CHECK(before.View().Contains("grass") && before.View().Contains("rock"));
    TerrainEditorChangeSink sink(scene.editor.History(), scene.GetWorld());
    {
        editor::TransactionScope transaction(scene.editor.History(), "Delete Layer");
        REQUIRE(sink.BeginOperation());
        REQUIRE(DeleteTerrainEditLayer(scene.GetWorld(), scene.editor.scene.owner,
                                       OpsLayerGuid(OpsUpper), sink));
        sink.EndOperation();
    }

    const String deleted = scene.Layers();
    CHECK(!deleted.View().Contains("rock"));
    REQUIRE(scene.editor.History().Undo());
    CHECK(scene.Layers().View() == before.View());
    REQUIRE(scene.editor.History().Redo());
    CHECK(scene.Layers().View() == deleted.View());
    CHECK(scene.editor.EditorErrors() == 0);
}

} // namespace rocks::test::terrain_editor::layer_name_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
