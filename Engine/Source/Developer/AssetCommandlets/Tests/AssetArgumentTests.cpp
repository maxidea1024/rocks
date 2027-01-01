// 에셋을 가리키는 인수 풀이(ResolveAssetArgument)의 시험이다(Docs/Design/Prefab/
// 35-Pf9cMeshBatch.ko.md 16.43.8절 3): 경로는 색인에서 찾고, AssetId는 색인을 보지 않으며, 실패는
// 명령 이름을 단 한 줄과 종료 코드 1이다.
#include "AssetCommandletTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <TestSupport/Test.h>

namespace rocks::asset_argument_tests_file {

namespace {

using namespace rocks::commandlet_host;
using namespace rocks::commandlet_test;

constexpr AssetId LevelId{Guid{0x4153534554415247ull, 1}};
constexpr AssetId UnknownId{Guid{0x4153534554415247ull, 2}};
constexpr StringView LevelPath = "/Game/Maps/Fade";
constexpr StringView MovedPath = "/Game/Maps/Moved";
constexpr StringView AliasFile = "Config/AssetAliases.json";
constexpr StringView CommandName = "asset-argument-test";

struct ArgumentScene {
    explicit ArgumentScene(const char* tag) noexcept
        : project(tag), captured(allocator), session(Context()) {
        CommandletOutput output = captured.Output();
        auto failure = Result<int32>::Success(1);
        if (!project.ready || !OpenSession(output, allocator, CommandName, project.root.Root(),
                                           StringView(), StringView(), true, session, failure)) {
            return;
        }

        auto path = ParseLogicalPath(allocator, LevelPath);
        EditorPackageSet& packages = session.service->Packages();
        ready = path &&
                NewLevelAsset(allocator, packages, session.types.Types(), path.Value(), LevelId) &&
                packages.Save(LevelId, session.lock, EditorSaveOptions{});
    }

    const AssetCommandContext& Context() noexcept {
        context.allocator = &allocator;
        context.modules = &test::ProcessModules();
        return context;
    }

    // 풀리면 id를 돌려주고, 아니면 null id다. 종료 코드는 code에 남는다.
    AssetId Resolve(StringView argument) noexcept {
        captured.out.Clear();
        captured.error.Clear();
        code = Result<int32>::Success(0);
        CommandletOutput output = captured.Output();
        AssetId id;
        return ResolveAssetArgument(output, allocator, CommandName, session, argument, id, code)
                   ? id
                   : AssetId{};
    }

    // 에셋을 옮긴다. 옛 경로는 별칭으로 남는다.
    bool Move(StringView from, StringView to) noexcept {
        AssetMoveResult moved(allocator);
        return static_cast<bool>(session.service->Move(session.lock, from, to, moved));
    }

    // 프로젝트의 별칭 표를 text로 쓴다.
    bool WriteAliases(StringView text) noexcept {
        return project.MakeDirectory("Config") && project.WriteFile(AliasFile, text);
    }

    bool Refuses(StringView argument, StringView line) noexcept {
        return Resolve(argument).IsNull() && code && code.Value() == 1 && captured.out.IsEmpty() &&
               StringView(captured.error.View()) == line;
    }

    SystemAllocator allocator;
    CommandScene project;
    AssetCommandContext context;
    Captured captured;
    EditSession session;
    Result<int32> code = Result<int32>::Success(0);
    bool ready = false;
};

} // namespace

TEST(AssetArgument_ResolvesPathsAndIds) {
    ArgumentScene scene("asset-argument");
    REQUIRE(scene.ready);
    CHECK(scene.Resolve(LevelPath) == LevelId);
    CHECK(scene.captured.error.IsEmpty());
    for (const AssetId id : {LevelId, UnknownId}) {
        // 색인에 없는 id도 풀린다. 여는 쪽이 NotFound를 낸다.
        auto text = TryFormat(scene.allocator, "{}", id);
        REQUIRE(text);
        CHECK(scene.Resolve(text.Value().View()) == id);
        CHECK(scene.captured.error.IsEmpty());
    }
}

TEST(AssetArgument_RefusesBadNames) {
    ArgumentScene scene("asset-argument-bad");
    REQUIRE(scene.ready);
    CHECK(scene.Refuses("/Game/Maps/None",
                        "asset-argument-test: NotFound: /Game/Maps/None: no package\n"));
    CHECK(scene.Refuses("/Game//Fade", "asset-argument-test: InvalidPath: /Game//Fade: not a "
                                       "path\n"));
    CHECK(scene.Refuses("Fade", "asset-argument-test: InvalidPath: Fade: not a path or AssetId\n"));
    CHECK(scene.Refuses("0", "asset-argument-test: InvalidPath: 0: not a path or AssetId\n"));
    CHECK(scene.Refuses(
        "00000000-0000-0000-0000-000000000000",
        "asset-argument-test: InvalidPath: 00000000-0000-0000-0000-000000000000: not a path or "
        "AssetId\n"));
}

// 옮긴 에셋의 옛 경로는 별칭으로 풀리고 경고 한 줄이 남는다. 경고를 쓰지 못하면 실행 오류다.
TEST(AssetArgument_FollowsAliases) {
    ArgumentScene scene("asset-argument-alias");
    REQUIRE(scene.ready);
    REQUIRE(scene.Move(LevelPath, MovedPath));
    CHECK(scene.Resolve(MovedPath) == LevelId);
    CHECK(scene.captured.error.IsEmpty());

    auto line = TryFormat(scene.allocator,
                          "asset-argument-test: AliasResolved: {}: warning resolved through an "
                          "alias to {}\n",
                          LevelPath, LevelId);
    REQUIRE(line);
    CHECK(scene.Resolve(LevelPath) == LevelId);
    CHECK(StringView(scene.captured.error.View()) == line.Value().View());
    CHECK(scene.captured.out.IsEmpty());

    scene.captured.failStream = CommandletStream::Error;
    scene.captured.failWrites = true;
    CHECK(scene.Resolve(LevelPath).IsNull());
    CHECK(!scene.code && scene.code.Error() == ErrorCode::Busy);
    scene.captured.failWrites = false;

    // 별칭에도 없는 경로는 앞과 같은 줄이다.
    CHECK(scene.Refuses("/Game/Maps/None",
                        "asset-argument-test: NotFound: /Game/Maps/None: no package\n"));
}

// 별칭의 대상이 색인에 없으면 풀리지 않는다. 무엇으로 풀었는지는 경고 줄이 알린다.
TEST(AssetArgument_RefusesAliasesToMissingAssets) {
    ArgumentScene scene("asset-argument-alias-missing");
    REQUIRE(scene.ready);
    auto table = TryFormat(scene.allocator,
                           "{{\"version\": 1, \"aliases\": [{{\"path\": \"/Game/Maps/Old\", "
                           "\"asset\": \"{}\", \"created\": \"2026-12-31T00:00:00Z\", "
                           "\"days\": 90}}]}}",
                           UnknownId);
    REQUIRE(table && scene.WriteAliases(table.Value().View()));
    auto lines = TryFormat(scene.allocator,
                           "asset-argument-test: AliasResolved: /Game/Maps/Old: warning resolved "
                           "through an alias to {}\nasset-argument-test: NotFound: "
                           "/Game/Maps/Old: no package\n",
                           UnknownId);
    REQUIRE(lines);
    CHECK(scene.Refuses("/Game/Maps/Old", lines.Value().View()));
}

// 별칭 표가 깨져도 색인에 있는 경로는 풀린다. 없는 경로는 표의 진단으로 실패한다.
TEST(AssetArgument_ReportsBrokenAliasTable) {
    ArgumentScene scene("asset-argument-alias-broken");
    REQUIRE(scene.ready);
    REQUIRE(scene.WriteAliases("{"));
    CHECK(scene.Resolve(LevelPath) == LevelId);
    CHECK(scene.captured.error.IsEmpty());
    CHECK(scene.Resolve("/Game/Maps/Old").IsNull());
    REQUIRE(scene.code);
    CHECK(scene.code.Value() == 1);
    const StringView error = scene.captured.error.View();
    CHECK(error.Contains("warning AliasTableUnreadable"));
    CHECK(error.EndsWith("asset-argument-test: CorruptAliasTable: /Game/Maps/Old: the alias table "
                         "is unreadable\n",
                         StringComparison::CaseSensitive));
}

} // namespace rocks::asset_argument_tests_file
