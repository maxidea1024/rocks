// terrain-import와 terrain-export 명령의 시험이다(Docs/Design/Terrain 8.9.8절 명령줄 — 에디터
// 데이터 빌드): 인자, 저장한 레벨에 넣고 꺼내기, 대상 고르기, 저장하지 않는 까닭.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Containers/Array.h>
#include <Core/Optional.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/EditorWorldServices.h>
#include <EditorFramework/Shell/ShellCommandletContext.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Actors/TerrainProxy.h>
#include <TerrainEditor/TerrainEditorWorldService.h>
#include <TerrainTools/Edit/TerrainDiscardChangeSink.h>
#include <TerrainTools/Files/TerrainFileFormatRegistry.h>
#include <TerrainTools/Files/TerrainHeightFile.h>
#include <TerrainTools/Files/TerrainHeightImage.h>
#include <TerrainTools/World/TerrainComponentOps.h>
#include <TerrainTools/World/TerrainEditLayerOps.h>
#include <TerrainTools/World/TerrainHeightExport.h>
#include <TestSupport/Test.h>
#include <World/World.h>

#include "../../EditorFramework/Tests/ShellCommandletTestSupport.h"
#include "../Private/Commandlets/TerrainExportOptions.h"
#include "../Private/Commandlets/TerrainImportOptions.h"
#include "../Private/Commandlets/TerrainTransferCommands.h"
#include "TerrainEditorServiceTestSupport.h"
#include "TerrainImportTestFolder.h"

namespace rocks::test::terrain_editor::transfer_command_tests_file {

using namespace service_support;
using editor::ShellCommandletContext;
using editor_level_session_test::MainLevelPath;
using import_support::ImportTestFolder;
using shell_commandlet_test::CommandletCapture;

namespace {

constexpr StringView CommandLevel("--level=/Game/Maps/Main");
constexpr StringView CommandLabel("Alps");
constexpr StringView CommandOtherLabel("Andes");
constexpr int32 CommandDone = 0;
constexpr int32 CommandFailed = 1;
constexpr int32 CommandMisused = 2;
constexpr uint16 CommandHeight = 41000;
constexpr uint16 CommandOtherHeight = 25000;
// 지형보다 작은 파일의 한 변이다.
constexpr int32 CommandSmallSide = 8;
// 지형 밖의 자리다.
constexpr int32 CommandOutside = 100000;
constexpr usize CommandArgumentBytes = 320;
constexpr usize CommandMaxArguments = 8;

// 지형이 있는 레벨을 저장하고 닫은 프로젝트다. 명령은 그 레벨을 연다.
struct CommandScene : ServiceTerrainScene {
    explicit CommandScene(AssetEnv& env) noexcept
        : ServiceTerrainScene(env), capture(env.allocator) {
    }

    bool StartEmpty(AssetEnv& env) noexcept {
        return folder.created && Start(env, false) && Register() && OpenLevel();
    }

    bool StartSaved(AssetEnv& env) noexcept {
        return StartEmpty(env) && SpawnTerrain(false) && Label(spawned.owner, CommandLabel) &&
               SaveAndClose();
    }

    // 최소 모서리가 (0, 0)이 아닌 지형이다: 왼쪽 위에 component를 더한다.
    bool StartSavedBeforeOrigin(AssetEnv& env) noexcept {
        if (!StartEmpty(env) || !SpawnTerrain(false) || !Label(spawned.owner, CommandLabel)) {
            return false;
        }

        {
            auto unrecorded = History().BeginUnrecorded();
            TerrainDiscardChangeSink sink;
            Array<ObjectHandle> added(level.allocator);
            const IntVec2 keys[] = {IntVec2(-1, 0), IntVec2(-1, -1), IntVec2(0, -1)};
            if (!unrecorded ||
                !AddTerrainComponents(GetWorld(), OpsTerrainGuid(), keys, sink, added)) {
                return false;
            }
        }

        return SaveAndClose();
    }

    bool Label(ObjectHandle terrain, StringView label) noexcept {
        auto set = GetWorld().With<TerrainProxy>(
            terrain, [label](TerrainProxy& proxy) noexcept { return proxy.SetLabel(label); });
        return set.IsOk();
    }

    bool SaveAndClose() noexcept {
        return level.SaveSettled() && level.levels->Close(true).IsOk();
    }

    // 명령을 부르고 종료 코드를 돌려준다. 레벨은 셸처럼 버리고 닫는다.
    template <typename... Args>
    int32 Import(const Args&... args) noexcept {
        const StringView given[] = {args...};
        return Run(&RunTerrainImportCommand, Span<const StringView>(given));
    }

    template <typename... Args>
    int32 Export(const Args&... args) noexcept {
        const StringView given[] = {args...};
        return Run(&RunTerrainExportCommand, Span<const StringView>(given));
    }

    int32 Run(Result<int32> (*command)(TerrainEditorWorldService&, ShellCommandletContext&,
                                       Span<const StringView>) noexcept,
              Span<const StringView> args) noexcept {
        capture.Clear();
        ShellCommandletContext context{.allocator = level.allocator,
                                       .assets = level.base.session,
                                       .levels = *level.levels,
                                       .worldServices = services,
                                       .output = capture.output};
        const auto ran = command(service, context, args);
        CHECK(ran);
        CHECK(!level.levels->IsOpen() || level.levels->Close(true));
        return ran ? ran.Value() : -1;
    }

    // "--file=<시험 폴더>/<name>"이다. 다음 호출까지 유효하다.
    StringView File(StringView name) noexcept {
        FixedStringBuilder builder{Span<char>(fileArgument)};
        (void)builder.TryAppendFormat("--file={}", folder.Path(name));
        return StringView(fileArgument, builder.ByteCount());
    }

    TerrainHeightImage ReadFile(StringView name) noexcept {
        const StringView path = folder.Path(name);
        TerrainHeightFile file;
        TerrainHeightImage image;
        TerrainFileReport report = file.Open(ImportTestFolder::Files(), path,
                                             service.FileFormats().FindHeight(path), false);
        CHECK(!report.IsError());
        if (!report.IsError()) {
            image.size = file.Sizes()[0];
            CHECK(!file.Read(ImportTestFolder::Files(), 0, image.heights).IsError());
        }

        return image;
    }

    // 저장된 레벨을 다시 열어 읽은 layer의 높이다. 레벨은 닫는다.
    TerrainHeightImage SavedHeights(usize layer) noexcept {
        TerrainHeightImage image;
        CHECK(OpenLevel());
        CHECK(ReadTerrainLayerHeights(GetWorld(), OpsTerrainGuid(), OpsLayerGuid(layer), image));
        CHECK(level.levels->Close(true));
        return image;
    }

    bool Said(StringView text) const noexcept {
        return capture.err.View().Contains(text, StringComparison::CaseSensitive);
    }

    ImportTestFolder folder;
    CommandletCapture capture;
    char fileArgument[CommandArgumentBytes]{};
};

bool IsAll(const TerrainHeightImage& image, uint16 height) noexcept {
    for (const uint16 value : image.heights) {
        if (value != height) {
            return false;
        }
    }

    return image.IsValid();
}

uint16 HeightAt(const TerrainHeightImage& image, IntVec2 at) noexcept {
    return image.heights[static_cast<usize>(at.y) * static_cast<usize>(image.size.width) +
                         static_cast<usize>(at.x)];
}

template <typename Options, typename... Args>
Optional<TerrainCommandUsage> ReadOptions(Options& out, const Args&... args) noexcept {
    static_assert(sizeof...(Args) <= CommandMaxArguments);
    const StringView given[] = {args...};
    return Options::Read(Span<const StringView>(given), out);
}

template <typename Options, typename... Args>
bool IsWrong(StringView argument, const Args&... args) noexcept {
    Options options;
    const auto wrong = ReadOptions(options, args...);
    return wrong && wrong->argument == argument && !wrong->reason.IsEmpty();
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
    CHECK(merged.isMerged);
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
    for (usize index = 0; index < upper.heights.Size(); ++index) {
        REQUIRE(kept.heights[index] == upper.heights[index]);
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
