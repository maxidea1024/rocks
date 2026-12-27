// terrain-import와 terrain-export의 weight 파일 시험이다(Docs/Design/Terrain 8.10.6절 TN8e4 —
// 에디터 데이터 빌드): 인자, 저장한 레벨에 넣고 꺼내기, 칠 layer 찾기, 크기, 겹치는 파일.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/World/TerrainTargetLayerOps.h>
#include <TestSupport/Test.h>
#include <World/World.h>

#include "../Private/Commandlets/TerrainExportOptions.h"
#include "../Private/Commandlets/TerrainImportOptions.h"
#include "../Private/Import/TerrainExportFiles.h"
#include "../Private/Import/TerrainExportPath.h"
#include "../Private/Import/TerrainExportProblem.h"
#include "TerrainCommandTestSupport.h"

namespace rocks::test::terrain_editor::weight_command_tests_file {

using namespace command_support;

namespace {

constexpr int32 WeightCommandSmall = 8;
constexpr uint32 WeightCommandFirst = 3;

struct WeightCommandScene : CommandScene {
    using CommandScene::CommandScene;

    // 두 칠 layer의 layer info가 있는 지형이다. 구멍의 엔진 패키지도 있다.
    bool StartWeights(AssetEnv& env) noexcept {
        return folder.created && Start(env, true) && Register() && OpenLevel() &&
               MakeLayerInfo(ServiceGrassPath, OpsGrass,
                             TerrainLayerBlendMethod::FinalWeightBlending) &&
               MakeLayerInfo(ServiceRockPath, OpsRock,
                             TerrainLayerBlendMethod::FinalWeightBlending) &&
               SpawnTerrain(false) && Label(spawned.owner, CommandLabel) && SaveAndClose();
    }

    // 저장한 레벨의 칠 layer 이름을 바꾼다. layer info는 떨어진다.
    bool RenameSaved(StringView from, StringView to) noexcept {
        if (!OpenLevel()) {
            return false;
        }

        {
            auto unrecorded = History().BeginUnrecorded();
            NamePool* names = GetWorld().Objects().Names();
            const auto name = names->TryIntern(from);
            const auto newName = names->TryIntern(to);
            auto terrain = Owner();
            if (!unrecorded || !name || !newName ||
                !RenameTerrainTargetLayer(GetWorld(), terrain, name.Value(), newName.Value())) {
                return false;
            }
        }

        return SaveAndClose();
    }

    ObjectHandle Owner() noexcept {
        const TerrainWorldSubsystem* terrains = GetWorld().GetSubsystem<TerrainWorldSubsystem>();
        const TerrainInfo* info =
            terrains != nullptr ? terrains->FindInfo(OpsTerrainGuid()) : nullptr;
        CHECK(info != nullptr);
        return info != nullptr ? info->Owner() : ObjectHandle{};
    }

    // "--weight=<layer>=<시험 폴더>/<name>"이다. index마다 다른 버퍼라 둘을 함께 줄 수 있다.
    StringView Weight(StringView layer, StringView name, usize index = 0) noexcept {
        FixedStringBuilder builder{Span<char>(weightArguments[index])};
        (void)builder.TryAppendFormat("--weight={}={}", layer, folder.Path(name));
        return StringView(weightArguments[index], builder.ByteCount());
    }

    static TerrainWeightImage Pattern(int32 side, uint32 first) noexcept {
        TerrainWeightImage image;
        image.size = {.width = side, .height = side};
        CHECK(image.values.TryResize(image.size.Count()));
        for (usize index = 0; index < image.values.Size(); ++index) {
            image.values[index] = static_cast<uint8>(first + index);
        }

        return image;
    }

    bool WriteWeights(StringView name, const TerrainWeightImage& image) noexcept {
        const StringView path = folder.Path(name);
        return TerrainWeightFile::Write(ImportTestFolder::Files(), path,
                                        service.FileFormats().FindWeight(path), image)
                   .outcome == TerrainFileOutcome::Success;
    }

    static bool IsSame(const TerrainWeightImage& left, const TerrainWeightImage& right) noexcept {
        if (!(left.size == right.size) || left.values.Size() != right.values.Size()) {
            return false;
        }

        for (usize index = 0; index < left.values.Size(); ++index) {
            if (left.values[index] != right.values[index]) {
                return false;
            }
        }

        return true;
    }

    char weightArguments[2][CommandArgumentBytes]{};
};

} // namespace

TEST(TerrainWeightCommand_Options) {
    constexpr StringView Level("--level=/Game/A");
    TerrainImportOptions import;
    REQUIRE(!ReadOptions(import, Level, StringView("--weight=Wet Grass=A=1.png"),
                         StringView("--weight=Rock=B.r8")));
    REQUIRE(import.weights.Size() == 2);
    CHECK(import.file.IsEmpty());
    // 처음 '='에서 나눈다.
    CHECK(import.weights[0].key == "Wet Grass" && import.weights[0].value == "A=1.png");
    CHECK(import.weights[1].key == "Rock" && import.weights[1].value == "B.r8");

    TerrainExportOptions merged;
    REQUIRE(!ReadOptions(merged, Level, StringView("--file=A.png"),
                         StringView("--weight=Rock=B.png"), StringView("--merged")));
    CHECK(merged.isMerged && merged.file == "A.png" && merged.weights.Size() == 1);

    using Import = TerrainImportOptions;
    using Export = TerrainExportOptions;
    CHECK(IsWrong<Import>("--file", Level));
    CHECK(IsWrong<Export>("--file", Level));
    for (const StringView wrong :
         {StringView("--weight"), StringView("--weight="), StringView("--weight=Rock"),
          StringView("--weight==B.png"), StringView("--weight=Rock=")}) {
        CHECK(IsWrong<Import>("--weight", Level, wrong));
        CHECK(IsWrong<Export>("--weight", Level, wrong));
    }

    CHECK(IsWrong<Import>("--weight", Level, StringView("--weight=Rock=A.png"),
                          StringView("--weight=rOCK=B.png")));
}

// 쓸 수 있는지는 파일의 순서와 상관없고, 모르는 확장자를 먼저 알린다.
TEST(TerrainWeightCommand_ExportProblems) {
    AssetEnv env;
    REQUIRE(env.Ready());
    WeightCommandScene scene(env);
    REQUIRE(scene.StartWeights(env));
    const TerrainFileFormatRegistry& formats = scene.service.FileFormats();
    const auto check = [&](StringView heights, StringView first, StringView second) noexcept {
        TerrainExportFiles files;
        CHECK(files.AddHeights(heights, formats) && files.AddWeights(first, formats) &&
              files.AddWeights(second, formats));
        const auto problem = CheckTerrainExport(files);
        CHECK(problem);
        return problem ? problem.Value() : TerrainExportProblem::None;
    };
    CHECK(check("D:/A", "D:/B", "D:/C.r8") == TerrainExportProblem::None);
    CHECK(check("D:/A", "D:/B", "D:/b.PNG") == TerrainExportProblem::Clash);
    CHECK(check("D:/A", "D:/a.png", "D:/C.txt") == TerrainExportProblem::UnknownFormat);
}

// 넣은 레벨을 다시 열면 그 값이고, 꺼낸 파일이 같다. 주지 않은 layer와 높이는 그대로다.
TEST(TerrainWeightCommand_ImportsAndExports) {
    AssetEnv env;
    REQUIRE(env.Ready());
    WeightCommandScene scene(env);
    REQUIRE(scene.StartWeights(env));
    const TerrainWeightImage grass = WeightCommandScene::Pattern(OpsSide, WeightCommandFirst);
    const TerrainWeightImage rock = scene.SavedWeights(OpsRock);
    REQUIRE(scene.WriteWeights("Grass.png", grass) &&
            scene.folder.WriteHeights("In.r16", OpsSide, CommandHeight));

    // 높이 없이도 된다. layer 이름은 대소문자를 가리지 않는다.
    CHECK(scene.Import(CommandLevel, scene.Weight("gRASS", "Grass.png")) == CommandDone);
    CHECK(scene.capture.err.IsEmpty());
    CHECK(WeightCommandScene::IsSame(scene.SavedWeights(OpsGrass), grass));
    CHECK(WeightCommandScene::IsSame(scene.SavedWeights(OpsRock), rock));
    CHECK(IsAll(scene.SavedHeights(OpsBase), OpsBaseHeight));

    // 높이와 함께 준다. 구멍도 파일 하나다.
    const TerrainWeightImage holes = WeightCommandScene::Pattern(OpsSide, 0);
    REQUIRE(scene.WriteWeights("Holes.r8", holes));
    CHECK(scene.Import(CommandLevel, scene.File("In.r16"),
                       scene.Weight("Visibility", "Holes.r8")) == CommandDone);
    CHECK(scene.capture.out.View().Contains(" and 1 more (", StringComparison::CaseSensitive));
    CHECK(IsAll(scene.SavedHeights(OpsBase), CommandHeight));
    CHECK(WeightCommandScene::IsSame(scene.SavedWeights(EngineTerrainHoleLayerId), holes));

    CHECK(scene.Export(CommandLevel, scene.File("Out"), scene.Weight("Grass", "OutGrass"),
                       scene.Weight("Visibility", "OutHoles.r8", 1)) == CommandDone);
    CHECK(scene.capture.out.View().Contains(" and 2 more\n", StringComparison::CaseSensitive));
    CHECK(IsAll(scene.ReadFile("Out.png"), CommandHeight));
    CHECK(WeightCommandScene::IsSame(scene.ReadWeightFile("OutGrass.png"), grass));
    CHECK(WeightCommandScene::IsSame(scene.ReadWeightFile("OutHoles.r8"), holes));

    // 꺼낸 것을 다시 넣으면 바뀌는 것이 없다.
    CHECK(scene.Import(CommandLevel, scene.Weight("Grass", "OutGrass.png")) == CommandDone);
    CHECK(scene.capture.out.View().Contains("the level was not saved",
                                            StringComparison::CaseSensitive));
    CHECK(scene.EditorErrors() == 0 && scene.EditorWarnings() == 0);
}

// 한 파일을 쓰지 못해도 나머지는 쓰고 종료 코드로 알린다. 병합한 값도 weight까지 쓴다.
TEST(TerrainWeightCommand_ExportsMergedAndPartly) {
    AssetEnv env;
    REQUIRE(env.Ready());
    WeightCommandScene scene(env);
    REQUIRE(scene.StartWeights(env));
    const TerrainWeightImage rock = WeightCommandScene::Pattern(OpsSide, WeightCommandFirst);
    REQUIRE(scene.WriteWeights("Rock.r8", rock));
    // .r8은 크기를 담지 않는다. 지형과 같은 크기 후보를 고른다.
    CHECK(scene.Import(CommandLevel, scene.Weight("Rock", "Rock.r8")) == CommandDone);
    CHECK(WeightCommandScene::IsSame(scene.SavedWeights(OpsRock), rock));

    // 없는 폴더는 만들므로, 파일을 폴더로 쓰는 경로가 실패한다.
    CHECK(scene.Export(CommandLevel, scene.File("Out.png"),
                       scene.Weight("Grass", "Rock.r8/Grass.png"),
                       scene.Weight("Rock", "Rock.png", 1)) == CommandFailed);
    CHECK(scene.Said("Grass.png"));
    CHECK(scene.ReadFile("Out.png").IsValid());
    CHECK(WeightCommandScene::IsSame(scene.ReadWeightFile("Rock.png"), rock));

    CHECK(scene.Export(CommandLevel, StringView("--merged"), scene.Weight("Rock", "Merged.png")) ==
          CommandDone);
    CHECK(scene.ReadWeightFile("Merged.png").IsValid());
}

// layer info가 없는 칠 layer에는 weight를 넣거나 꺼낼 수 없다.
TEST(TerrainWeightCommand_NeedsLayerInfo) {
    AssetEnv env;
    REQUIRE(env.Ready());
    WeightCommandScene scene(env);
    REQUIRE(scene.StartWeights(env) && scene.RenameSaved("Rock", "Stone"));
    REQUIRE(
        scene.WriteWeights("Rock.png", WeightCommandScene::Pattern(OpsSide, WeightCommandFirst)));
    CHECK(scene.Import(CommandLevel, scene.Weight("Stone", "Rock.png")) == CommandFailed);
    CHECK(scene.Said("has no layer info"));
    CHECK(scene.Export(CommandLevel, scene.Weight("Stone", "Out.png")) == CommandFailed);
    CHECK(scene.Said("has no layer info"));
}

// 까닭에는 파일 이름이 있고, 저장된 레벨은 그대로다.
TEST(TerrainWeightCommand_RefusesWithoutSaving) {
    AssetEnv env;
    REQUIRE(env.Ready());
    WeightCommandScene scene(env);
    REQUIRE(scene.StartWeights(env));
    const TerrainWeightImage before = scene.SavedWeights(OpsGrass);
    REQUIRE(
        scene.WriteWeights("Grass.png", WeightCommandScene::Pattern(OpsSide, WeightCommandFirst)));
    REQUIRE(scene.WriteWeights(
        "Small.png", WeightCommandScene::Pattern(WeightCommandSmall, WeightCommandFirst)));
    REQUIRE(scene.folder.WriteText("Broken.png", "not a png"));

    CHECK(scene.Import(CommandLevel, StringView("--weight=Grass")) == CommandMisused);
    CHECK(scene.Said("needs <layer>=<file> (--weight)\n") &&
          scene.Said("usage: --run=terrain-import"));

    CHECK(scene.Import(CommandLevel, scene.Weight("Grass", "Grass.png"),
                       scene.Weight("Rock", "Missing.png", 1)) == CommandFailed);
    CHECK(scene.Said("Missing.png"));
    CHECK(scene.Import(CommandLevel, scene.Weight("Grass", "Grass.png"),
                       scene.Weight("Rock", "Broken.png", 1)) == CommandFailed);
    CHECK(scene.Said("Broken.png"));

    // 크기의 기준은 처음 파일이다.
    CHECK(scene.Import(CommandLevel, scene.Weight("Grass", "Grass.png"),
                       scene.Weight("Rock", "Small.png", 1)) == CommandFailed);
    CHECK(scene.Said("Small.png"));

    CHECK(scene.Import(CommandLevel, scene.Weight("Moss", "Grass.png")) == CommandFailed);
    CHECK(scene.Said("the terrain 'Alps' has no paint layer named 'Moss'\n") &&
          scene.Said("  paint layer 'Grass'\n") && scene.Said("  paint layer 'Rock'\n") &&
          scene.Said("  paint layer 'Visibility'\n"));
    CHECK(scene.capture.out.IsEmpty());
    CHECK(WeightCommandScene::IsSame(scene.SavedWeights(OpsGrass), before));

    // 겹치거나 모르는 형식이면 레벨을 열기 전에 끝난다. 레벨이 없다는 까닭이 아니다.
    constexpr StringView Missing("--level=/Game/Maps/Missing");
    CHECK(scene.Export(Missing, scene.File("Out.png"), scene.Weight("Grass", "out.PNG")) ==
          CommandFailed);
    CHECK(!scene.Said("was not found"));
    CHECK(scene.Export(Missing, scene.Weight("Grass", "Out.txt")) == CommandFailed);
    CHECK(!scene.Said("was not found"));
    CHECK(scene.Export(CommandLevel, scene.Weight("Moss", "Out.png")) == CommandFailed);
    CHECK(scene.Said("no paint layer named 'Moss'"));
}

} // namespace rocks::test::terrain_editor::weight_command_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
