// 셸 명령 시험이다(Docs/Design/RocksStrata 55.5절): 등록 규칙, 토큰, 부르기, 레벨 열기와 저장.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <EditorBackend/WorldEditing/EditorWorldServices.h>
#include <EditorFramework/Shell/CommandletExtension.h>
#include <EditorFramework/Shell/ShellCommandletContext.h>
#include <EditorFramework/Shell/ShellCommandletLevel.h>
#include <EditorFramework/Shell/ShellExtensionToken.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <TestSupport/Test.h>

#include "../../EditorBackend/Tests/EditorLevelSessionTestSupport.h"
#include "ShellCommandletTestSupport.h"

namespace rocks::test::shell_commandlet_tests_file {

using asset_test::AssetEnv;
using editor::CommandletExtension;
using editor::EditorWorldServices;
using editor::ShellCommandletContext;
using editor::ShellExtensions;
using editor::ShellExtensionToken;
using editor_level_session_test::LevelScene;
using editor_level_session_test::MainLevelPath;
using editor_level_session_test::PlainAssetId;
using editor_level_session_test::PlainAssetPath;
using shell_commandlet_test::CommandletCapture;

namespace {

constexpr StringView CommandName("test-command");
// 명령이 돌려줄 종료 코드다.
constexpr int32 CommandExit = 7;
constexpr int32 SavedScore = 4321;

CommandletExtension::Run EmptyRun() noexcept {
    return CommandletExtension::Run::CreateLambda(
        [](ShellCommandletContext&, Span<const StringView>) noexcept {
            return Result<int32>::Success(0);
        });
}

// 레벨 둘이 있는 프로젝트와 셸 명령의 재료다.
struct CommandletScene {
    explicit CommandletScene(AssetEnv& env) noexcept
        : services(env.allocator), level(env), capture(env.allocator) {
        ready = level.Start(env, nullptr, nullptr, {}, {}, nullptr, &services);
    }

    ShellCommandletContext Context() noexcept {
        return ShellCommandletContext{.allocator = level.allocator,
                                      .assets = level.base.session,
                                      .levels = *level.levels,
                                      .worldServices = services,
                                      .output = capture.output};
    }

    // path를 열어 본다. 열지 못했고 까닭 한 줄이 명령 이름으로 시작하면 참이다.
    bool Refuses(StringView path, StringView reason) noexcept {
        capture.Clear();
        ShellCommandletContext context = Context();
        const auto opened = editor::OpenCommandletLevel(context, CommandName, path);
        const StringView said = capture.err.View();
        return opened && !opened.Value() && !level.levels->IsOpen() &&
               said.StartsWith("test-command: ", StringComparison::CaseSensitive) &&
               said.EndsWith("\n", StringComparison::CaseSensitive) &&
               said.Contains(reason, StringComparison::CaseSensitive) && capture.out.IsEmpty();
    }

    EditorWorldServices services;
    LevelScene level;
    CommandletCapture capture;
    bool ready = false;
};

} // namespace

TEST(ShellCommandlet_RegisterRules) {
    SystemAllocator allocator;
    ShellExtensions extensions(allocator);
    constexpr StringView WrongNames[] = {"", "Upper", "two words", "under_score"};
    for (const StringView name : WrongNames) {
        auto token = extensions.RegisterCommandlet({.name = name, .run = EmptyRun()});
        CHECK(!token && token.Error() == ErrorCode::InvalidArgument);
    }

    CHECK(extensions.CommandletCount() == 0);
    auto unbound = extensions.RegisterCommandlet({.name = CommandName});
    CHECK(!unbound && unbound.Error() == ErrorCode::InvalidArgument);

    auto first = extensions.RegisterCommandlet({.name = CommandName, .run = EmptyRun()});
    auto second = extensions.RegisterCommandlet({.name = "another-2", .run = EmptyRun()});
    REQUIRE(first && second);
    auto twice = extensions.RegisterCommandlet({.name = CommandName, .run = EmptyRun()});
    CHECK(!twice && twice.Error() == ErrorCode::AlreadyExists);
    CHECK(extensions.CommandletCount() == 2 && extensions.CommandletNameAt(0) == CommandName &&
          extensions.CommandletNameAt(1) == "another-2" &&
          extensions.CommandletNameAt(2).IsEmpty());

    // 장면이 필요한지는 등록이 정한다. 모르는 이름은 거짓이다.
    auto drawing =
        extensions.RegisterCommandlet({.name = "drawing", .run = EmptyRun(), .needsScene = true});
    REQUIRE(drawing);
    CHECK(extensions.CommandletNeedsScene("drawing") &&
          !extensions.CommandletNeedsScene(CommandName) &&
          !extensions.CommandletNeedsScene("missing"));
    drawing.Value().Reset();
    CHECK(!extensions.CommandletNeedsScene("drawing"));

    // 토큰을 놓으면 그것만 사라지고, 같은 이름을 다시 쓸 수 있다.
    first.Value().Reset();
    CHECK(!extensions.HasCommandlet(CommandName) && extensions.HasCommandlet("another-2"));
    auto again = extensions.RegisterCommandlet({.name = CommandName, .run = EmptyRun()});
    CHECK(again && extensions.CommandletNameAt(1) == CommandName);
}

TEST(ShellCommandlet_RunsWithArguments) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CommandletScene scene(env);
    REQUIRE(scene.ready);
    ShellExtensions extensions(env.allocator);
    ShellCommandletContext context = scene.Context();
    ShellCommandletContext* expected = &context;
    auto token = extensions.RegisterCommandlet(
        {.name = CommandName,
         .run = CommandletExtension::Run::CreateLambda(
             [expected](ShellCommandletContext& given, Span<const StringView> args) noexcept {
                 if (&given != expected || args.Size() != 2) {
                     return Result<int32>::Failure(ErrorCode::InvalidArgument);
                 }

                 auto printed = given.Print(CommandletStream::Output, "{}|{}\n", args[0], args[1]);
                 return printed ? Result<int32>::Success(CommandExit)
                                : Result<int32>::Failure(printed.Error());
             })});
    REQUIRE(token);

    const StringView args[] = {"--level=A", "--flag"};
    const auto ran = extensions.RunCommandlet(CommandName, context, Span<const StringView>(args));
    CHECK(ran && ran.Value() == CommandExit);
    CHECK(scene.capture.out.View() == "--level=A|--flag\n" && scene.capture.err.IsEmpty());

    const auto failed = extensions.RunCommandlet(CommandName, context, {});
    CHECK(!failed && failed.Error() == ErrorCode::InvalidArgument);
    const auto missing = extensions.RunCommandlet("missing", context, {});
    CHECK(!missing && missing.Error() == ErrorCode::NotFound);
}

// 멈춤 요청을 묻겠다고 등록한 명령만 호스트가 Ctrl-C를 요청으로 받는다(기본과 없는 이름은 거짓).
// 답은 호스트의 함수가 하고, 함수가 없으면 요청이 없는 것이다. 명령은 도는 동안 바뀐 답을 본다.
TEST(ShellCommandlet_SeesStopRequest) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CommandletScene scene(env);
    REQUIRE(scene.ready);
    static bool isStopping = false;
    isStopping = false;
    ShellExtensions extensions(env.allocator);
    auto token = extensions.RegisterCommandlet(
        {.name = CommandName,
         .run = CommandletExtension::Run::CreateLambda([](ShellCommandletContext& given,
                                                          Span<const StringView>) noexcept {
             const bool before = given.IsStopRequested();
             isStopping = true;
             return Result<int32>::Success((before ? 2 : 0) + (given.IsStopRequested() ? 1 : 0));
         }),
         .stopsOnRequest = true});
    REQUIRE(token);

    auto plain = extensions.RegisterCommandlet({.name = "plain", .run = EmptyRun()});
    REQUIRE(plain);
    CHECK(extensions.CommandletStopsOnRequest(CommandName) &&
          !extensions.CommandletStopsOnRequest("plain") &&
          !extensions.CommandletStopsOnRequest("missing"));

    ShellCommandletContext context = scene.Context();
    const auto unasked = extensions.RunCommandlet(CommandName, context, {});
    CHECK(unasked && unasked.Value() == 0);

    isStopping = false;
    context.isStopRequested = []() noexcept { return isStopping; };
    const auto asked = extensions.RunCommandlet(CommandName, context, {});
    CHECK(asked && asked.Value() == 1);
}

TEST(ShellCommandlet_RefusesWrongLevels) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CommandletScene scene(env);
    REQUIRE(scene.ready);
    REQUIRE(scene.level.base.CreateSaved(PlainAssetPath, PlainAssetId));
    CHECK(scene.Refuses("Maps/Main", "is not a content path"));
    CHECK(scene.Refuses("/Game/Maps/Missing", "was not found"));
    CHECK(scene.Refuses(PlainAssetPath, "is not a level"));
}

// 고친 뒤 미룬 일이 남은 World도 저장된다. 다시 연 레벨에 그 값이 있다.
TEST(ShellCommandlet_OpensAndSavesALevel) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CommandletScene scene(env);
    REQUIRE(scene.ready);
    ShellCommandletContext context = scene.Context();
    {
        const auto opened = editor::OpenCommandletLevel(context, CommandName, MainLevelPath);
        REQUIRE(opened && opened.Value());
    }

    const ObjectHandle actor = scene.level.Spawn();
    REQUIRE(!actor.IsNull());
    REQUIRE(scene.level.SetScore(actor, SavedScore));
    const auto saved = editor::SaveCommandletLevel(context, CommandName, MainLevelPath);
    REQUIRE(saved && saved.Value());
    CHECK(!scene.level.levels->IsDirty());
    REQUIRE(scene.level.levels->Close(true));

    const auto opened = editor::OpenCommandletLevel(context, CommandName, MainLevelPath);
    REQUIRE(opened && opened.Value());
    CHECK(!scene.level.FindByScore(SavedScore).IsNull());
    CHECK(scene.capture.err.IsEmpty() && scene.capture.out.IsEmpty());
}

} // namespace rocks::test::shell_commandlet_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
