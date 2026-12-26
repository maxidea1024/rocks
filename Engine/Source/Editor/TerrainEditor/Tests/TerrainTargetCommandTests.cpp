// render target 콘솔 명령 시험이다(Docs/Design/Terrain 17.8절 — 에디터 데이터 빌드): 줄 나누기,
// 인자의 오류, 묶고 풀기, 도는 중의 두 번째 명령.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Config/ConfigContext.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <GraphicsTypes/PixelFormat.h>
#include <Terrain/TerrainAllocator.h>
#include <TestSupport/Test.h>

#include "../Private/RenderTargets/TerrainTargetArguments.h"
#include "../Private/RenderTargets/TerrainTargetCommands.h"
#include "TerrainTargetTestSupport.h"

namespace rocks::test::terrain_editor::target_command_tests_file {

using namespace target_support;

namespace {

using Operation = TerrainTargetOperation;

// 줄을 나누고 읽은 결과다.
struct ReadLine {
    explicit ReadLine(Operation operation, StringView line) noexcept {
        auto read = SplitTerrainTargetLine(line, arguments);
        if (read && !read.Value()) {
            read = ReadTerrainTargetRequest(operation, arguments, request);
        }

        CHECK(read);
        wrong = read ? read.Value() : Optional<TerrainCommandUsage>();
    }

    bool IsWrong(StringView argument) const noexcept {
        return wrong && wrong->argument == argument && !wrong->reason.IsEmpty();
    }

    Array<String> arguments{TerrainAllocator()};
    TerrainTargetRequest request;
    Optional<TerrainCommandUsage> wrong;
};

// 콘솔에 쓴 글이다.
class CommandSink final : public rocks::config::ConsoleSink {
public:
    Result<void> Write(StringView value) noexcept override {
        return text.TryAppend(value);
    }

    String text{TerrainAllocator()};
};

// line을 콘솔에 적고 답을 answer에 준다.
bool Execute(rocks::config::ConfigContext& context, StringView line, String& answer) noexcept {
    auto sink = SharedPtr<CommandSink>::TryMake(TerrainAllocator());
    return sink && context.ExecuteConsoleLine(line, sink.Value()) && context.Sync() &&
           answer.TryAssign(sink.Value()->text.View());
}

} // namespace

TEST(TerrainTargetCommand_SplitsLines) {
    const ReadLine line(Operation::ExportWeights,
                        "  /Game/Textures/RT \t --terrain=\"Big Terrain\"  \"--layer=My Layer\" "
                        "--paint=\xED\x92\x80\"  \"x ");
    REQUIRE(!line.wrong && line.arguments.Size() == 4);
    CHECK(line.request.target.View() == "/Game/Textures/RT");
    CHECK(line.request.terrain.View() == "Big Terrain" && line.request.layer.View() == "My Layer");
    CHECK(line.request.paint.View() == "\xED\x92\x80  x");
    CHECK(line.request.operation == Operation::ExportWeights);
    CHECK(ReadLine(Operation::ExportHeights, "/Game/RT --layer=\"Base").wrong);
}

TEST(TerrainTargetCommand_ReadsOptions) {
    const ReadLine plain(Operation::ExportHeights, "/Game/RT");
    REQUIRE(!plain.wrong);
    CHECK(plain.request.terrain.IsEmpty() && plain.request.layer.IsEmpty() &&
          plain.request.channels == TerrainHeightChannels::RedGreen);
    const ReadLine red(Operation::ImportHeights, "--red-only --layer=Base /Game/RT");
    REQUIRE(!red.wrong);
    CHECK(red.request.channels == TerrainHeightChannels::Red &&
          red.request.target.View() == "/Game/RT");

    CHECK(ReadLine(Operation::ExportHeights, "").IsWrong("<render target>"));
    CHECK(ReadLine(Operation::ExportHeights, "--layer=Base").IsWrong("<render target>"));
    CHECK(ReadLine(Operation::ExportHeights, "/Game/RT /Game/Other").IsWrong("/Game/Other"));
    CHECK(ReadLine(Operation::ExportHeights, "/Game/RT --paint=Grass").IsWrong("--paint=Grass"));
    CHECK(ReadLine(Operation::ExportHeights, "/Game/RT --red-only=1").IsWrong("--red-only"));
    CHECK(ReadLine(Operation::ExportHeights, "/Game/RT --layer=").IsWrong("--layer"));
    CHECK(ReadLine(Operation::ExportHeights, "/Game/RT --terrain=A --terrain=B")
              .IsWrong("--terrain"));
    CHECK(ReadLine(Operation::ExportWeights, "/Game/RT").IsWrong("--paint"));
    CHECK(ReadLine(Operation::ImportWeights, "/Game/RT --paint=Grass --red-only")
              .IsWrong("--red-only"));
}

// 묶기 전과 푼 뒤에는 그렇게 답하고, 묶으면 요청이 된다. 도는 중의 두 번째는 거절한다.
TEST(TerrainTargetCommand_RunsFromConsole) {
    AssetEnv env;
    REQUIRE(env.Ready());
    TargetScene scene(env);
    REQUIRE(scene.StartTargets(env));
    scene.store.Add(TargetId, PixelFormat::RGBA8Unorm, OpsSide, OpsSide);
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    rocks::config::ConfigContext& context = settings.Context();
    REQUIRE(RegisterTerrainTargetCommands(context));
    REQUIRE(context.Sync() && context.CompleteStartup());

    constexpr StringView Export =
        "terrain.render_target.export_heights /Game/Textures/RT_Terrain --layer=Base";
    String answer(TerrainAllocator());
    REQUIRE(Execute(context, Export, answer));
    CHECK(answer.View().Contains("the terrain editor is not running"));

    REQUIRE(BindTerrainTargetCommands(context, scene.transfer));
    REQUIRE(Execute(context, "terrain.render_target.export_heights", answer));
    CHECK(answer.View().Contains("missing argument (<render target>)") &&
          answer.View().Contains("[--red-only]") && !scene.transfer.IsBusy());
    REQUIRE(Execute(context, Export, answer));
    CHECK(answer.View() == "terrain.render_target.export_heights: started\n");
    // 명령 안에서는 요청만 넣는다.
    CHECK(scene.transfer.IsBusy() && scene.store.Users() == 0);
    REQUIRE(Execute(context, Export, answer));
    CHECK(answer.View().Contains("is still running"));
    scene.Update();
    CHECK(!scene.transfer.IsBusy() && scene.Succeeded());
    CHECK(IsSame(TargetScene::HeightsOf(*scene.store.Find(TargetId)), scene.Heights(OpsBase)));

    for (const StringView command :
         {StringView("terrain.render_target.import_heights /Game/Textures/RT_Terrain"),
          StringView("terrain.render_target.export_weights /Game/Textures/RT_Terrain "
                     "--paint=Grass"),
          StringView("terrain.render_target.import_weights /Game/Textures/RT_Terrain "
                     "--paint=Grass")}) {
        scene.capture.Clear();
        REQUIRE(Execute(context, command, answer));
        CHECK(answer.View().Contains("started"));
        scene.Update();
        CHECK(!scene.transfer.IsBusy() && scene.Succeeded());
        // 결과의 줄은 그 명령의 이름으로 시작한다.
        StringView name;
        StringView rest;
        REQUIRE(command.Split(" ", name, rest));
        CHECK(scene.capture.out.View().StartsWith(name));
    }

    UnbindTerrainTargetCommands(context, scene.transfer);
    REQUIRE(Execute(context, Export, answer));
    CHECK(answer.View().Contains("the terrain editor is not running") && !scene.transfer.IsBusy());
}

} // namespace rocks::test::terrain_editor::target_command_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
