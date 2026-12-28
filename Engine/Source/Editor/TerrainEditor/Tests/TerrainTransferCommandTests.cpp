// terrain-import와 terrain-export 명령의 시험이다(Docs/Design/Terrain 8.9.8절 명령줄 — 에디터
// 데이터 빌드): 인자, 저장한 레벨에 넣고 꺼내기, 대상 고르기, 저장하지 않는 까닭. weight 파일은
// TerrainWeightCommandTests.cpp에 있다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <TerrainTools/World/TerrainEditLayerOps.h>
#include <TerrainTools/World/TerrainRegionOps.h>
#include <TestSupport/Test.h>

#include "../Private/Commandlets/TerrainExportOptions.h"
#include "../Private/Commandlets/TerrainImportOptions.h"
#include "TerrainCommandTestSupport.h"

namespace rocks::test::terrain_editor::transfer_command_tests_file {

using namespace command_support;

namespace {

constexpr uint16 CommandOtherHeight = 25000;
// 지형보다 작은 파일의 한 변이다.
constexpr int32 CommandSmallSide = 8;
constexpr StringView CommandBaseLayer("--layer=Base");
// 지형 밖의 자리다.
constexpr int32 CommandOutside = 100000;

uint16 HeightAt(const TerrainHeightImage& image, IntVec2 at) noexcept {
    return image.values[static_cast<usize>(at.y) * static_cast<usize>(image.size.width) +
                        static_cast<usize>(at.x)];
}

} // namespace

TEST(TerrainTransferCommand_Options) {
    TerrainImportOptions import;
    REQUIRE(!ReadOptions(import, StringView("--level=/Game/A"), StringView("--file=A B.png")));
    CHECK(import.level == "/Game/A" && import.file == "A B.png" && import.terrain.IsEmpty() &&
          import.layer.IsEmpty() && !import.flipY);
    CHECK(import.placement.transform == TerrainImportTransform::Expand &&
          import.placement.position == IntVec2());

    TerrainImportOptions full;
    REQUIRE(!ReadOptions(full, StringView("--level=/Game/A"), StringView("--file=A=1.png"),
                         StringView("--terrain=Alps"), StringView("--layer=Top"),
                         StringView("--type=subregion"), StringView("--position=-3,12"),
                         StringView("--flip-y")));
    CHECK(full.file == "A=1.png" && full.terrain == "Alps" && full.layer == "Top" && full.flipY);
    CHECK(full.placement.transform == TerrainImportTransform::Subregion &&
          full.placement.position == IntVec2(-3, 12));

    using Import = TerrainImportOptions;
    constexpr StringView Level("--level=/Game/A");
    constexpr StringView File("--file=A.png");
    CHECK(IsWrong<Import>("--level", File));
    CHECK(IsWrong<Import>("--file", Level));
    CHECK(IsWrong<Import>("--file", Level, StringView("--file=")));
    CHECK(IsWrong<Import>("--file", Level, StringView("--file")));
    CHECK(IsWrong<Import>("--level", Level, File, Level));
    CHECK(IsWrong<Import>("--merged", Level, File, StringView("--merged")));
    CHECK(IsWrong<Import>("--levels=1", Level, File, StringView("--levels=1")));
    CHECK(IsWrong<Import>("--flip-y", Level, File, StringView("--flip-y=1")));
    CHECK(IsWrong<Import>("--type", Level, File, StringView("--type=Expand")));
    CHECK(IsWrong<Import>("--position", Level, File, StringView("--position=3")));
    CHECK(IsWrong<Import>("--position", Level, File, StringView("--position=3,4,5")));
    CHECK(IsWrong<Import>("--position", Level, File, StringView("--position=1.5,2")));
    CHECK(IsWrong<Import>("--position", Level, File, StringView("--position=0,1048577")));
    CHECK(IsWrong<Import>("--position", Level, File, StringView("--type=resample"),
                          StringView("--position=0,0")));

    TerrainExportOptions merged;
    REQUIRE(!ReadOptions(merged, Level, File, StringView("--merged")));
    CHECK(merged.isMerged && !merged.isPerRegion && !merged.flipY);
    TerrainExportOptions split;
    REQUIRE(!ReadOptions(split, Level, File, StringView("--per-region"), StringView("--flip-y")));
    CHECK(split.isPerRegion && split.flipY);
    CHECK(IsWrong<TerrainExportOptions>("--flip-y", Level, File, StringView("--flip-y")));
    CHECK(IsWrong<TerrainExportOptions>("--merged", Level, File, StringView("--merged"),
                                        StringView("--layer=Base")));
}

// 넣은 레벨을 다시 열면 그 값이고, 다시 꺼낸 파일이 같다. 다른 layer는 그대로다.
TEST(TerrainTransferCommand_ImportsAndExports) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CommandScene scene(env);
    REQUIRE(scene.StartSaved(env));
    const TerrainHeightImage upper = scene.SavedHeights(OpsUpper);
    REQUIRE(scene.folder.WriteHeights("In.r16", OpsSide, CommandHeight));

    CHECK(scene.Import(CommandLevel, scene.File("In.r16")) == CommandDone);
    CHECK(scene.capture.err.IsEmpty() &&
          scene.capture.out.View().StartsWith("terrain-import: imported ",
                                              StringComparison::CaseSensitive));
    CHECK(IsAll(scene.SavedHeights(OpsBase), CommandHeight));
    const TerrainHeightImage kept = scene.SavedHeights(OpsUpper);
    REQUIRE(kept.IsValid() && kept.size == upper.size);
    for (usize index = 0; index < upper.values.Size(); ++index) {
        REQUIRE(kept.values[index] == upper.values[index]);
    }

    CHECK(scene.Export(CommandLevel, scene.File("Out.r16")) == CommandDone);
    const TerrainHeightImage written = scene.ReadFile("Out.r16");
    CHECK(written.size == kept.size && IsAll(written, CommandHeight));

    // 확장자가 없으면 png다. 병합한 높이는 위 layer가 더해져 있다.
    CHECK(scene.Export(CommandLevel, scene.File("Merged"), StringView("--merged")) == CommandDone);
    const TerrainHeightImage merged = scene.ReadFile("Merged.png");
    CHECK(merged.size == kept.size && !IsAll(merged, CommandHeight));

    // 같은 파일을 또 넣으면 저장하지 않는다.
    CHECK(scene.Import(CommandLevel, scene.File("In.r16")) == CommandDone);
    CHECK(scene.capture.out.View().Contains("the level was not saved",
                                            StringComparison::CaseSensitive));
    CHECK(scene.EditorErrors() == 0 && scene.EditorWarnings() == 0);
}

// layer 이름은 대소문자를 가리지 않고, original은 놓은 자리만 바꾼다. 크기가 달라도 묻지 않는다.
TEST(TerrainTransferCommand_ChoosesLayerAndPlace) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CommandScene scene(env);
    REQUIRE(scene.StartSaved(env));
    const TerrainHeightImage before = scene.SavedHeights(OpsUpper);
    REQUIRE(before.IsValid());
    REQUIRE(scene.folder.WriteHeights("Small.r16", CommandSmallSide, CommandHeight));
    CHECK(scene.Import(CommandLevel, scene.File("Small.r16"), StringView("--terrain=Alps"),
                       StringView("--layer=uPPer"), StringView("--type=original"),
                       StringView("--position=2,3")) == CommandDone);
    const TerrainHeightImage after = scene.SavedHeights(OpsUpper);
    REQUIRE(after.size == before.size);
    bool isRight = true;
    for (int32 y = 0; y < after.size.height; ++y) {
        for (int32 x = 0; x < after.size.width; ++x) {
            const bool isInside =
                x >= 2 && x < 2 + CommandSmallSide && y >= 3 && y < 3 + CommandSmallSide;
            const IntVec2 at(x, y);
            isRight =
                isRight && HeightAt(after, at) == (isInside ? CommandHeight : HeightAt(before, at));
        }
    }

    CHECK(isRight);
    CHECK(IsAll(scene.SavedHeights(OpsBase), OpsBaseHeight));
}

// 자리는 지형의 최소 모서리에서 센다. 꺼낸 파일을 다시 넣으면 바뀌는 것이 없다.
TEST(TerrainTransferCommand_CountsFromCorner) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CommandScene scene(env);
    REQUIRE(scene.StartSavedBeforeOrigin(env));
    const TerrainHeightImage before = scene.SavedHeights(OpsBase);
    REQUIRE(before.IsValid() && before.size.width > OpsSide && before.size.height > OpsSide);
    REQUIRE(scene.folder.WriteHeights("Small.r16", CommandSmallSide, CommandHeight));
    CHECK(scene.Import(CommandLevel, scene.File("Small.r16"), StringView("--type=original"),
                       StringView("--position=2,3")) == CommandDone);
    const TerrainHeightImage after = scene.SavedHeights(OpsBase);
    REQUIRE(after.size == before.size);
    bool isRight = true;
    for (int32 y = 0; y < after.size.height; ++y) {
        for (int32 x = 0; x < after.size.width; ++x) {
            const bool isInside =
                x >= 2 && x < 2 + CommandSmallSide && y >= 3 && y < 3 + CommandSmallSide;
            const IntVec2 at(x, y);
            isRight =
                isRight && HeightAt(after, at) == (isInside ? CommandHeight : HeightAt(before, at));
        }
    }

    CHECK(isRight);
    CHECK(scene.Export(CommandLevel, scene.File("Out.r16")) == CommandDone);
    CHECK(scene.Import(CommandLevel, scene.File("Out.r16")) == CommandDone);
    CHECK(scene.capture.out.View().Contains("the level was not saved",
                                            StringComparison::CaseSensitive));
}

// region마다의 파일이다. 지형의 시작이 region 격자에 맞지 않아도 번호는 0부터이고, 다시 넣으면
// 같은 값이다.
TEST(TerrainTransferCommand_ExportsRegions) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CommandScene scene(env);
    REQUIRE(scene.StartSavedBeforeOrigin(env));
    CHECK(scene.Export(CommandLevel, scene.File("Tile.r16"), StringView("--per-region")) ==
          CommandFailed);
    CHECK(scene.Said("has no regions"));

    // 칸은 (-1, -1)–(0, 0)이고 격자 2의 region도 넷이다.
    REQUIRE(scene.OpenLevel());
    {
        auto unrecorded = scene.History().BeginUnrecorded();
        TerrainDiscardChangeSink sink;
        REQUIRE(unrecorded && ChangeTerrainGridSize(scene.GetWorld(), OpsTerrainGuid(), 2, sink));
    }

    REQUIRE(scene.SaveAndClose());
    // 자리마다 다른 값이어야 타일의 자리와 뒤집기가 틀렸을 때 드러난다.
    TerrainHeightImage before = scene.SavedHeights(OpsBase);
    for (usize index = 0; index < before.values.Size(); ++index) {
        before.values[index] = static_cast<uint16>(CommandHeight + index * 7);
    }

    const StringView pattern = scene.folder.Path("Pattern.png");
    REQUIRE(!TerrainHeightFile::Write(ImportTestFolder::Files(), pattern,
                                      scene.service.FileFormats().FindHeight(pattern), before)
                 .IsError());
    REQUIRE(scene.Import(CommandLevel, scene.File("Pattern.png"), CommandBaseLayer) == CommandDone);
    for (const bool flipY : {false, true}) {
        const StringView name = flipY ? StringView("Flip") : StringView("Tile");
        CHECK((flipY ? scene.Export(CommandLevel, scene.File("Flip.r16"), CommandBaseLayer,
                                    StringView("--per-region"), StringView("--flip-y"))
                     : scene.Export(CommandLevel, scene.File("Tile.r16"), CommandBaseLayer,
                                    StringView("--per-region"))) == CommandDone);
        CHECK(scene.capture.out.View().Contains("and 3 more", StringComparison::CaseSensitive));
        CHECK(scene.capture.out.View().Contains(name, StringComparison::CaseSensitive));
        CHECK((flipY ? scene.Import(CommandLevel, scene.File("Flip_x<x>_y<y>.r16"),
                                    CommandBaseLayer, StringView("--flip-y"))
                     : scene.Import(CommandLevel, scene.File("Tile_x<x>_y<y>.r16"),
                                    CommandBaseLayer)) == CommandDone);
        CHECK(scene.capture.out.View().Contains("the level was not saved",
                                                StringComparison::CaseSensitive));
    }

    const TerrainHeightImage joined = scene.ReadFile("Tile_x<x>_y<y>.r16");
    REQUIRE(joined.size == before.size);
    for (usize index = 0; index < before.values.Size(); ++index) {
        REQUIRE(joined.values[index] == before.values[index]);
    }

    // 뒤집은 이름을 그대로 읽으면 줄이 섞인다.
    const TerrainHeightImage mixed = scene.ReadFile("Flip_x<x>_y<y>.r16");
    REQUIRE(mixed.size == before.size);
    CHECK(mixed.values[0] != before.values[0]);

    // 앞서 더 크게 나눈 타일이 남았으면 쓰고 나서 알린다.
    REQUIRE(scene.folder.WriteHeights("Tile_x5_y0.r16", CommandSmallSide, CommandHeight));
    CHECK(scene.Export(CommandLevel, scene.File("Tile.r16"), CommandBaseLayer,
                       StringView("--per-region")) == CommandDone);
    CHECK(scene.Said("Tile_x5_y0.r16") && scene.Said("earlier export"));

    CHECK(scene.EditorErrors() == 0);
}

TEST(TerrainTransferCommand_ChoosesTerrain) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CommandScene scene(env);
    REQUIRE(scene.StartEmpty(env));
    REQUIRE(scene.folder.WriteHeights("In.r16", OpsSide, CommandOtherHeight));
    REQUIRE(scene.SaveAndClose());
    CHECK(scene.Import(CommandLevel, scene.File("In.r16")) == CommandFailed);
    CHECK(scene.Said("the level has no terrain\n"));

    REQUIRE(scene.OpenLevel());
    OpsSpawned other;
    REQUIRE(scene.SpawnTerrain(false));
    REQUIRE(OpsSpawnTerrain(scene.GetWorld(), scene.names, OpsLayerCount, false, {}, other,
                            ServiceOtherTerrainGuid, scene.level.levels->Level()));
    REQUIRE(scene.Label(scene.spawned.owner, CommandLabel) &&
            scene.Label(other.owner, CommandOtherLabel));
    REQUIRE(scene.SaveAndClose());

    CHECK(scene.Import(CommandLevel, scene.File("In.r16")) == CommandFailed);
    CHECK(scene.Said("choose one with --terrain=") && scene.Said("terrain 'Alps'") &&
          scene.Said("terrain 'Andes'"));
    // 이름은 대소문자를 가린다.
    CHECK(scene.Import(CommandLevel, scene.File("In.r16"), StringView("--terrain=alps")) ==
          CommandFailed);
    CHECK(scene.Said("no terrain named 'alps'"));
    CHECK(scene.Import(CommandLevel, scene.File("In.r16"), StringView("--terrain=Alps")) ==
          CommandDone);
    CHECK(IsAll(scene.SavedHeights(OpsBase), CommandOtherHeight));
    CHECK(scene.Export(CommandLevel, scene.File("Andes.r16"), StringView("--terrain=Andes")) ==
          CommandDone);
    CHECK(IsAll(scene.ReadFile("Andes.r16"), OpsBaseHeight));

    REQUIRE(scene.OpenLevel());
    const TerrainInfo* info = scene.Subsystem().FindInfo(ServiceOtherTerrainGuid);
    REQUIRE(info != nullptr);
    REQUIRE(scene.Label(info->Owner(), CommandLabel));
    REQUIRE(scene.SaveAndClose());
    CHECK(scene.Export(CommandLevel, scene.File("Any.r16"), StringView("--terrain=Alps")) ==
          CommandFailed);
    CHECK(scene.Said("2 terrains are named 'Alps'"));
}

// 실패하면 까닭을 쓰고, 저장된 레벨과 파일은 그대로다.
TEST(TerrainTransferCommand_RefusesWithoutSaving) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CommandScene scene(env);
    REQUIRE(scene.StartEmpty(env));
    REQUIRE(scene.SpawnTerrain(false));
    {
        auto scope = scene.History().BeginUnrecorded();
        REQUIRE(scope);
        REQUIRE(SetTerrainEditLayerLocked(scene.GetWorld(), scene.spawned.owner,
                                          OpsLayerGuid(OpsUpper), true));
    }

    REQUIRE(scene.SaveAndClose());
    REQUIRE(scene.folder.WriteHeights("In.r16", OpsSide, CommandHeight));
    REQUIRE(scene.folder.WriteText("Notes.txt", "not heights"));
    REQUIRE(scene.folder.WriteText("Broken.png", "not a png"));

    CHECK(scene.Import(CommandLevel) == CommandMisused);
    CHECK(scene.Said("missing argument (--file)\n") && scene.Said("usage: --run=terrain-import"));
    CHECK(scene.Export(scene.File("Out.r16")) == CommandMisused);
    CHECK(scene.Said("usage: --run=terrain-export"));

    CHECK(scene.Import(CommandLevel, scene.File("Missing.r16")) == CommandFailed);
    CHECK(scene.Import(CommandLevel, scene.File("Notes.txt")) == CommandFailed);
    CHECK(scene.Import(CommandLevel, scene.File("Broken.png")) == CommandFailed);
    CHECK(scene.Import(StringView("--level=/Game/Maps/Missing"), scene.File("In.r16")) ==
          CommandFailed);
    CHECK(scene.Said("was not found"));
    CHECK(scene.Import(CommandLevel, scene.File("In.r16"), StringView("--layer=Missing")) ==
          CommandFailed);
    CHECK(scene.Said("no edit layer named 'Missing'") && scene.Said("layer 'Base'") &&
          scene.Said("layer 'Upper'"));
    CHECK(scene.Import(CommandLevel, scene.File("In.r16"), StringView("--layer=Upper")) ==
          CommandFailed);
    CHECK(scene.Said("locked"));
    CHECK(scene.Import(CommandLevel, scene.File("In.r16"), StringView("--layer=Splines")) ==
          CommandFailed);

    StringBuilder<CommandArgumentBytes> position(env.allocator);
    position.AppendFormat("--position={},0", CommandOutside);
    CHECK(scene.Import(CommandLevel, scene.File("In.r16"), StringView("--type=original"),
                       position.View()) == CommandFailed);
    CHECK(!scene.capture.err.IsEmpty() && scene.capture.out.IsEmpty());
    CHECK(IsAll(scene.SavedHeights(OpsBase), OpsBaseHeight));

    // 쓸 수 없는 형식이다. 잠근 layer도 읽을 수는 있다.
    CHECK(scene.Export(CommandLevel, scene.File("Out.txt")) == CommandFailed);
    CHECK(scene.Export(CommandLevel, scene.File("Out.r16"), StringView("--layer=Upper")) ==
          CommandDone);
    CHECK(IsAll(scene.ReadFile("Out.r16"), OpsUpperHeight));
}

} // namespace rocks::test::terrain_editor::transfer_command_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
