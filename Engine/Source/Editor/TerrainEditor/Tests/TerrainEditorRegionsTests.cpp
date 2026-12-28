// 지형 region 조작의 기록 시험이다(Docs/Design/Terrain 9.8.7절 TN12b1 — 에디터 데이터 빌드): 격자
// 바꾸기와 Cancel, region을 만드는 Add, region을 비우는 Delete의 undo와 redo.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <TerrainTools/World/TerrainResize.h>
#include <TerrainTools/World/TerrainResizeOps.h>
#include <TestSupport/Test.h>

#include "TerrainEditorComponentsTestSupport.h"

namespace rocks::test::terrain_editor_components::regions_tests_file {

using editor::TransactionScope;

namespace {

int32 RegionsGrid(ComponentsScene& setup) noexcept {
    auto size = setup.editor.GetWorld().With<Terrain>(
        setup.Info().Owner(), [](Terrain& owner) noexcept { return owner.gridSizeInComponents; });
    CHECK(size);
    return size ? size.Value() : -1;
}

// 에디터 sink에 넘기되 Actor 만들기는 거부한다.
class RegionsRefusingSink final : public TerrainChangeSink {
public:
    explicit RegionsRefusingSink(TerrainEditorChangeSink& target) noexcept : inner_(target) {
    }

    Result<void> RecordChange(const TerrainChangeRecord& change) noexcept override {
        return inner_.RecordChange(change);
    }

    Result<void> RecordLayerEntry(const TerrainLayerEntryRecord& entry) noexcept override {
        return inner_.RecordLayerEntry(entry);
    }

    Result<void> SpawnActors(World&, Span<const TerrainActorSpawn>,
                             Span<ObjectHandle>) noexcept override {
        return Result<void>::Failure(ErrorCode::Cancelled);
    }

    Result<void> DestroyActors(World& world, Span<const ObjectHandle> actors) noexcept override {
        return inner_.DestroyActors(world, actors);
    }

    Result<void> AddComponents(World& world, Span<const TerrainComponentAdd> adds,
                               Span<ObjectHandle> added) noexcept override {
        return inner_.AddComponents(world, adds, added);
    }

    Result<void> DestroyComponents(World& world,
                                   Span<const ObjectHandle> components) noexcept override {
        return inner_.DestroyComponents(world, components);
    }

private:
    TerrainEditorChangeSink& inner_;
};

} // namespace

// region이 없던 지형에 격자를 주고, 다른 격자로 바꾼다. 되돌리면 region과 격자 값도 돌아간다.
TEST(TerrainEditorRegions_UndoGrid) {
    ComponentsScene setup;
    REQUIRE(setup.ready);
    {
        TransactionScope scope(setup.editor.History(), "Change Terrain Region Grid");
        auto changed = setup.SetGrid(2);
        REQUIRE(changed && changed.Value());
    }

    CHECK(setup.Info().RegionCount() == 2 && RegionsGrid(setup) == 2);
    ComponentsUndoRounds(setup);
    REQUIRE(setup.editor.History().Undo());
    CHECK(setup.Info().RegionCount() == 0 && RegionsGrid(setup) == 0);
    REQUIRE(setup.editor.History().Redo());
    CHECK(setup.Info().RegionCount() == 2 && RegionsGrid(setup) == 2);

    {
        TransactionScope scope(setup.editor.History(), "Change Terrain Region Grid");
        auto changed = setup.SetGrid(1);
        REQUIRE(changed && changed.Value());
    }

    CHECK(setup.Info().RegionCount() == ComponentsCount && RegionsGrid(setup) == 1);
    REQUIRE(setup.editor.History().Undo());
    REQUIRE(setup.editor.History().Undo());
    CHECK(setup.Is(setup.before) && setup.Info().RegionCount() == 0);
    setup.CheckQuiet();
}

// 옛 region을 없애는 두 경우다: region을 모두 없애기와 다른 크기로 나누기. undo는 옛 region을 같은
// handle로 되살린다.
TEST(TerrainEditorRegions_UndoRemovesOldRegions) {
    struct Step {
        int32 size = 0;
        usize regions = 0;
    };

    for (const Step& step : {Step{0, 0}, Step{3, 1}}) {
        ComponentsScene setup(2);
        REQUIRE(setup.ready);
        const ObjectHandle old = setup.Info().ComponentProxy(IntVec2(2, 0));
        {
            TransactionScope scope(setup.editor.History(), "Change Terrain Region Grid");
            auto changed = setup.SetGrid(step.size);
            REQUIRE(changed && changed.Value());
        }

        CHECK(setup.Info().RegionCount() == step.regions && !setup.Info().IsRegistered(old));
        ComponentsUndoRounds(setup);
        REQUIRE(setup.editor.History().Undo());
        CHECK(setup.Info().RegionCount() == 2 && RegionsGrid(setup) == 2);
        CHECK(setup.Info().ComponentProxy(IntVec2(2, 0)) == old);
        setup.CheckQuiet();
    }
}

// component를 이미 지운 뒤에 region을 만들지 못해도 Cancel이 모두 되돌린다.
TEST(TerrainEditorRegions_CancelFailedGrid) {
    ComponentsScene setup(2);
    REQUIRE(setup.ready);
    RegionsRefusingSink refusing(setup.sink);
    {
        TransactionScope scope(setup.editor.History(), "Change Terrain Region Grid");
        REQUIRE(setup.sink.BeginOperation());
        auto changed = ChangeTerrainGridSize(setup.editor.GetWorld(), setup.guid, 1, refusing);
        setup.sink.EndOperation();
        CHECK(!changed && changed.Error() == ErrorCode::Cancelled);
        CHECK(setup.Info().ComponentCount() == 0);
        REQUIRE(scope.Cancel());
    }

    CHECK(setup.Is(setup.before));
    CHECK(setup.Info().RegionCount() == 2 && RegionsGrid(setup) == 2);
    CHECK(setup.editor.scene.logs.ToolErrors() == 1);
}

// region이 있는 지형의 크기를 바꾼 것도 한 undo로 옛 주인과 region까지 돌아온다.
TEST(TerrainEditorRegions_UndoResize) {
    ComponentsScene setup(2);
    REQUIRE(setup.ready);
    World& world = setup.editor.GetWorld();
    Guid resized;
    {
        TransactionScope scope(setup.editor.History(), "Resize Terrain");
        REQUIRE(setup.sink.BeginOperation());
        const TerrainResize resize{.subsectionSizeQuads = PartsQuads,
                                   .numSubsections = 2,
                                   .mode = TerrainResizeMode::Expand};
        auto made = ResizeTerrain(world, setup.guid, resize, setup.sink);
        setup.sink.EndOperation();
        REQUIRE(made);
        auto guid = world.With<Terrain>(made.Value(),
                                        [](Terrain& owner) noexcept { return owner.terrainGuid; });
        REQUIRE(guid);
        resized = guid.Value();
    }

    for (uint32 round = 0; round < ComponentsRounds; ++round) {
        CHECK(PartsInfo(world, setup.guid) == nullptr);
        REQUIRE(PartsInfo(world, resized) != nullptr);
        CHECK(PartsInfo(world, resized)->RegionCount() == 1);
        REQUIRE(setup.editor.History().Undo());
        CHECK(PartsInfo(world, resized) == nullptr);
        CHECK(setup.Is(setup.before) && setup.Info().RegionCount() == 2);
        REQUIRE(setup.editor.History().Redo());
    }

    setup.CheckQuiet();
}

TEST(TerrainEditorRegions_CancelGrid) {
    ComponentsScene setup(2);
    REQUIRE(setup.ready);
    REQUIRE(setup.Info().RegionCount() == 2);
    const usize undoBefore = setup.editor.History().UndoCount();
    {
        TransactionScope scope(setup.editor.History(), "Change Terrain Region Grid");
        REQUIRE(setup.SetGrid(1));
        REQUIRE(scope.Cancel());
    }

    CHECK(setup.editor.History().UndoCount() == undoBefore);
    CHECK(setup.Is(setup.before));
    CHECK(setup.Info().RegionCount() == 2 && RegionsGrid(setup) == 2);
    setup.CheckQuiet();
}

// 값이 같으면 undo 항목을 만들지 않는다.
TEST(TerrainEditorRegions_SameGridRecordsNothing) {
    ComponentsScene setup(2);
    REQUIRE(setup.ready);
    const usize undoBefore = setup.editor.History().UndoCount();
    {
        TransactionScope scope(setup.editor.History(), "Change Terrain Region Grid");
        auto changed = setup.SetGrid(2);
        REQUIRE(changed && !changed.Value());
    }

    CHECK(setup.editor.History().UndoCount() == undoBefore);
    CHECK(setup.Is(setup.before));
    setup.CheckQuiet();
}

// 새 칸의 region은 component와 한 undo로 없어지고 돌아온다.
TEST(TerrainEditorRegions_UndoAdd) {
    ComponentsScene setup(1);
    REQUIRE(setup.ready);
    {
        TransactionScope scope(setup.editor.History(), "Add Terrain Components");
        const IntVec2 keys[] = {IntVec2(ComponentsCountX, 0)};
        REQUIRE(setup.Add(keys));
    }

    CHECK(setup.Info().RegionCount() == ComponentsCount + 1);
    ComponentsUndoRounds(setup);
    REQUIRE(setup.editor.History().Undo());
    CHECK(setup.Info().RegionCount() == ComponentsCount);
    setup.CheckQuiet();
}

// 마지막 component를 지운 region은 함께 없어지고, undo하면 같은 handle로 돌아온다.
TEST(TerrainEditorRegions_UndoRemoveLast) {
    ComponentsScene setup(1);
    REQUIRE(setup.ready);
    const ObjectHandle region = setup.Info().ComponentProxy(IntVec2(1, 0));
    {
        TransactionScope scope(setup.editor.History(), "Delete Terrain Components");
        REQUIRE(setup.Remove(IntVec2(1, 0)));
    }

    CHECK(!setup.Info().IsRegistered(region));
    CHECK(setup.Info().RegionCount() == ComponentsCount - 1);
    ComponentsUndoRounds(setup);
    REQUIRE(setup.editor.History().Undo());
    CHECK(setup.Info().ComponentProxy(IntVec2(1, 0)) == region);
    CHECK(setup.Info().RegionCount() == ComponentsCount);
    setup.CheckQuiet();
}

} // namespace rocks::test::terrain_editor_components::regions_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
