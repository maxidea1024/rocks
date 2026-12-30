// terrain-grass 명령의 시험이다(Docs/Design/Terrain 6.8.2절 "명령 terrain-grass", 6.8.7절 4 —
// 에디터 데이터 빌드): 인자, 만들고 저장, 할 일 없음, 모두 다시 만들기, 그릴 수 없음, 실패 목록,
// 일부 실패와 저장 중에 만든 것, 충돌만 낡은 레벨, 저장하지 않은 머티리얼, 읽기 전용 레벨.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <EditorBackend/AssetEditing/EditableContent.h>

#include "../Private/Commandlets/TerrainGrassCommand.h"
#include "../Private/Commandlets/TerrainGrassOptions.h"
#include "TerrainCommandTestSupport.h"
#include "TerrainGrassServiceTestSupport.h"

namespace rocks::test::terrain_editor::grass_command_tests_file {

using namespace command_support;
using grass_service_support::FakeGrassRenderer;
using grass_service_support::GrassAssets;
using grass_service_support::GrassMaterialId;
using grass_service_support::ReadGrass;

namespace {

constexpr uint64 ReadOnlyLevelId = 5713;
constexpr StringView ReadOnlyLevelPath = "/Engine/Maps/GrassCommandReadOnly";
constexpr StringView ReadOnlyLevel = "--level=/Engine/Maps/GrassCommandReadOnly";

// grass 머티리얼을 쓰는 지형의 레벨을 저장하고 닫은 프로젝트다. isWide면 component가 둘이다.
struct GrassCommandScene : CommandScene {
    explicit GrassCommandScene(AssetEnv& env, bool isWide = false) noexcept
        : CommandScene(env), tokens(env.allocator) {
        level.extraTypes = &grass_service_support::RegisterGrassTypes;
        ready = StartEmpty(env) && MakeAssets(env) && SpawnTerrain(false) && (!isWide || Widen()) &&
                Label(spawned.owner, CommandLabel) &&
                assets->UseMaterial(GetWorld(), spawned.owner, GrassMaterialId) && SaveAndClose();
    }

    ~GrassCommandScene() {
        service.SetGrassRenderer(nullptr);
    }

    // 오른쪽에 component를 하나 더한다.
    bool Widen() noexcept {
        auto unrecorded = History().BeginUnrecorded();
        TerrainDiscardChangeSink sink;
        Array<ObjectHandle> added(level.allocator);
        const IntVec2 key(1, 0);
        return unrecorded && AddTerrainComponents(GetWorld(), OpsTerrainGuid(),
                                                  Span<const IntVec2>(&key, 1), sink, added)
                                 .IsOk();
    }

    // 쓰기 구간은 에셋을 만드는 동안만 쥔다. 레벨 저장이 자기 구간을 연다.
    bool MakeAssets(AssetEnv& env) noexcept {
        auto begun = level.base.session.BeginWrite();
        if (!begun) {
            return false;
        }

        auto created = UniquePtr<GrassAssets>::TryMake(
            env.allocator, env, Packages(), begun.Value().Lock(), level.base.hooks, tokens);
        if (!created) {
            return false;
        }

        assets = Move(created.Value());
        return assets->ready;
    }

    template <typename... Args>
    int32 Grass(const Args&... args) noexcept {
        const StringView given[] = {args...};
        return Run(&RunTerrainGrassCommand, Span<const StringView>(given));
    }

    // 저장된 레벨에 grass map이 있는지다.
    bool HasSavedGrass() noexcept {
        if (!OpenLevel()) {
            return false;
        }

        const TerrainInfo* info = Subsystem().FindInfo(OpsTerrainGuid());
        const bool has =
            info != nullptr && ReadGrass(GetWorld(), info->FindComponent(IntVec2{})).map;
        return level.levels->Close(true).IsOk() && has;
    }

    // 저장된 그림의 충돌 값만 바꿔, 충돌을 만들기 전에 저장된 레벨처럼 만든다.
    bool LeaveCollisionBehind() noexcept {
        if (!OpenLevel()) {
            return false;
        }

        const TerrainInfo* info = Subsystem().FindInfo(OpsTerrainGuid());
        Array<int16> offsets(level.allocator);
        if (info == nullptr || !offsets.TryResize(OpsVertices)) {
            return false;
        }

        for (int16& offset : offsets) {
            offset = 16;
        }

        auto changed =
            TerrainCollisionMap::TryCreate(OpsQuads, Move(offsets), Array<uint8>(level.allocator),
                                           Array<AssetId>(level.allocator));
        if (!changed) {
            return false;
        }

        const ObjectHandle component = info->FindComponent(IntVec2{});
        {
            auto unrecorded = History().BeginUnrecorded();
            const bool stored =
                unrecorded && GetWorld()
                                  .With<TerrainComponent>(component,
                                                          [&](TerrainComponent& value) noexcept {
                                                              value.EditData()->grass.collision =
                                                                  Move(changed.Value());
                                                          })
                                  .IsOk();
            if (!stored) {
                return false;
            }

            History().MarkPackages(Span<const ObjectHandle>(&component, 1));
        }

        return SaveAndClose();
    }

    Array<AssetTypeHookRegistration> tokens;
    UniquePtr<GrassAssets> assets;
    bool ready = false;
};

} // namespace

TEST(TerrainGrassCommand_Options) {
    TerrainGrassOptions given;
    REQUIRE(!ReadOptions(given, CommandLevel, StringView("--rebuild")));
    CHECK(given.level == "/Game/Maps/Main" && given.isRebuild);
    TerrainGrassOptions plain;
    REQUIRE(!ReadOptions(plain, CommandLevel));
    CHECK(!plain.isRebuild);
    CHECK(IsWrong<TerrainGrassOptions>("--level", StringView("--rebuild")));
    CHECK(IsWrong<TerrainGrassOptions>("--rebuild", CommandLevel, StringView("--rebuild=1")));
    CHECK(
        IsWrong<TerrainGrassOptions>("--terrain=Alps", CommandLevel, StringView("--terrain=Alps")));
}

TEST(TerrainGrassCommand_BuildsAndSaves) {
    AssetEnv env;
    REQUIRE(env.Ready());
    FakeGrassRenderer renderer;
    GrassCommandScene scene(env);
    REQUIRE(scene.ready);
    CHECK(scene.Grass(StringView("--rebuild")) == CommandMisused);
    CHECK(scene.Said("usage: --run=terrain-grass"));

    // 그릴 수 없는 프로세스다.
    CHECK(scene.Grass(CommandLevel) == CommandFailed);
    CHECK(scene.Said("no renderer") && !scene.HasSavedGrass());

    scene.service.SetGrassRenderer(&renderer);
    CHECK(scene.Grass(CommandLevel) == CommandDone);
    CHECK(scene.capture.out.View().Contains("updated 1 grass maps"));
    CHECK(scene.HasSavedGrass());
    const uint32 begins = renderer.begins;
    CHECK(scene.Grass(CommandLevel) == CommandDone);
    CHECK(scene.capture.out.View().Contains("not saved") && renderer.begins == begins);
    CHECK(scene.Grass(CommandLevel, StringView("--rebuild")) == CommandDone);
    CHECK(renderer.begins > begins);

    // 만들지 못하면 어느 지형의 무엇인지 말한다.
    renderer.isRefusingAll = true;
    CHECK(scene.Grass(CommandLevel, StringView("--rebuild")) == CommandFailed);
    CHECK(scene.Said("component (0, 0) of 'Alps': its terrain is hidden"));
    CHECK(scene.Said("1 grass maps of /Game/Maps/Main could not be built"));
}

// 하나를 만들지 못해도 만든 것은 저장한다. 레벨을 저장하는 동안 마저 만든 것은 실패가 아니다.
TEST(TerrainGrassCommand_SavesWhatWasBuilt) {
    AssetEnv env;
    REQUIRE(env.Ready());
    FakeGrassRenderer renderer;
    GrassCommandScene scene(env, true);
    REQUIRE(scene.ready);
    scene.service.SetGrassRenderer(&renderer);
    renderer.acceptsLeft = 1;
    CHECK(scene.Grass(CommandLevel) == CommandFailed);
    CHECK(scene.capture.out.View().Contains("updated 1 grass maps"));
    CHECK(scene.Said("1 grass maps of /Game/Maps/Main could not be built"));

    renderer.acceptsLeft = NumericLimits<uint32>::Max();
    renderer.singleUntilWaits = renderer.waits + 1;
    CHECK(scene.Grass(CommandLevel, StringView("--rebuild")) == CommandDone);
    CHECK(scene.capture.out.View().Contains("updated 2 grass maps"));
}

// 그림은 맞고 충돌만 낡은 레벨은 열 때 맞춘 충돌을 저장한다. 다시 돌리면 할 일이 없다.
TEST(TerrainGrassCommand_SavesRepairedCollision) {
    AssetEnv env;
    REQUIRE(env.Ready());
    FakeGrassRenderer renderer;
    GrassCommandScene scene(env);
    REQUIRE(scene.ready);
    scene.service.SetGrassRenderer(&renderer);
    REQUIRE(scene.Grass(CommandLevel) == CommandDone);
    REQUIRE(scene.LeaveCollisionBehind());
    const uint32 begins = renderer.begins;
    CHECK(scene.Grass(CommandLevel) == CommandDone);
    CHECK(scene.capture.out.View().Contains("finished the terrain updates"));
    CHECK(scene.Grass(CommandLevel) == CommandDone);
    CHECK(scene.capture.out.View().Contains("not saved") && renderer.begins == begins);
}

// 저장하지 않은 머티리얼의 map은 만들 수 없다. 레벨은 저장하지 않는다.
TEST(TerrainGrassCommand_WaitsForMaterials) {
    AssetEnv env;
    REQUIRE(env.Ready());
    FakeGrassRenderer renderer;
    GrassCommandScene scene(env);
    REQUIRE(scene.ready);
    scene.service.SetGrassRenderer(&renderer);
    EditorPackageSet& set = scene.Packages();
    REQUIRE(asset_test::WithBorrow<Material>(
        set.Registry(), editor_set_test::RepresentativeOf(set, GrassMaterialId),
        [&](Material& material) noexcept {
            return scene.assets->AddNode(material.graph, TerrainLayerWeightNodeType,
                                         TerrainLayerWeightProperties{});
        }));
    REQUIRE(set.MarkDirty(FixedId(GrassMaterialId)));
    CHECK(scene.Grass(CommandLevel) == CommandFailed);
    CHECK(scene.Said("its material has unsaved changes or cannot be read"));
    CHECK(renderer.begins == 0 && scene.capture.out.View().IsEmpty());
}

TEST(TerrainGrassCommand_RefusesReadOnlyLevels) {
    AssetEnv env;
    REQUIRE(env.Ready());
    GrassCommandScene scene(env);
    REQUIRE(scene.ready);
    EditorPackageSet& set = scene.Packages();
    REQUIRE(scene.level.MakeLevel(env, ReadOnlyLevelPath, ReadOnlyLevelId));
    REQUIRE(set.Open(FixedId(ReadOnlyLevelId)));
    auto marked = editor::MarkReadOnlyContent(set, FixedId(ReadOnlyLevelId));
    REQUIRE(marked && marked.Value());
    CHECK(scene.Grass(ReadOnlyLevel) == CommandFailed);
    CHECK(scene.Said("the level /Engine/Maps/GrassCommandReadOnly is read-only"));
}

} // namespace rocks::test::terrain_editor::grass_command_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
