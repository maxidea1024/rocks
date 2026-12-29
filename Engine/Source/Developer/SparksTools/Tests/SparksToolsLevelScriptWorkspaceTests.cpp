#include <SparksTools/LevelScriptWorkspace.h>
#include "SparksToolsLspTestSupport.h"

// 레벨 스크립트 작업 공간 조회 시험이다(Docs/Design/LevelScript 11.10절 LS4c3): 패키지 목록, 클래스
// 찾기, 경로의 상태, 새 파일 검사, 참조 필드의 타입과 이벤트, 읽지 못하는 작업 공간, 할당 실패.
using namespace rocks;
namespace sparks_tools_level_script_workspace_tests_file {

using namespace rocks::test::sparks_lsp;
using sparks::tools::LevelScriptClass;
using sparks::tools::LevelScriptFileCheck;
using sparks::tools::LevelScriptPackage;
using sparks::tools::LevelScriptPathState;
using sparks::tools::LevelScriptReferenceType;
using sparks::tools::LevelScriptWorkspace;

namespace {

constexpr StringView GameManifest =
    "{ name: \"Game\", sparks: 1, profile: \"full\", dependencies: [\"Shared\"] }\n";
constexpr StringView SharedManifest = "{ name: \"Shared\", sparks: 1, profile: \"full\" }\n";
constexpr StringView CoreManifest = "{ name: \"Plain\", sparks: 1, profile: \"core\" }\n";
constexpr StringView BrokenManifest = "{ name: \"Broken\", sparks: 1 }\n";

// 패키지 넷이다: Broken, Game, Plain, Shared(이름 순으로 읽는다).
class ScriptFolder final {
public:
    explicit ScriptFolder(Allocator& allocator) noexcept
        : folder(allocator), root(folder.PathOf("")), schema(LspSchemaFolder(allocator)) {
        CHECK(folder.Write("Broken/SparksPackage.json5", BrokenManifest));
        CHECK(folder.Write("Game/SparksPackage.json5", GameManifest));
        CHECK(folder.Write("Game/Levels/Stage01.spark", "class Stage01 : LevelScript {\n}\n"));
        CHECK(folder.Write("Game/Levels/Helper.spark", "class Helper : Character {\n}\n"));
        CHECK(folder.Write("Game/Levels/Torn.spark", "class Torn : LevelScript {\n    on (\n}\n"));
        CHECK(folder.Write("Game/Levels/Derived.spark",
                           "import Shared.Stages.StageBase;\n\nclass Derived : StageBase {\n}\n"));
        CHECK(folder.Write("Game/Rules.spark", "const Limit: int = 3;\nclass Score {\n}\n"));
        CHECK(folder.Write("Plain/SparksPackage.json5", CoreManifest));
        CHECK(folder.Write("Shared/SparksPackage.json5", SharedManifest));
        CHECK(folder.Write("Shared/Stages/StageBase.spark",
                           "open class StageBase : LevelScript {\n    fn Intro() {\n    }\n}\n\n"
                           "class Marker {\n}\n"));
    }

    Result<bool> Load(LevelScriptWorkspace& scripts, String& problem) const noexcept {
        const StringView paths[] = {root.View()};
        const StringView schemas[] = {schema.View()};
        return scripts.Load(platform::PhysicalFileSystem(), paths, schemas, problem);
    }

    LspFolder folder;
    String root;
    String schema;
};

constexpr usize BrokenPackage = 0;
constexpr usize GamePackage = 1;
constexpr usize PlainPackage = 2;
constexpr usize SharedPackage = 3;

// 새 파일을 검사하고, 결과와 까닭의 일부를 본다.
void ExpectCheck(const LevelScriptWorkspace& scripts, usize package, StringView path,
                 StringView source, LevelScriptFileCheck expected, StringView reason,
                 Allocator& allocator) noexcept {
    String problem(allocator);
    CHECK(problem.TryAssign("stale"));
    auto check = scripts.CheckNewFile(package, path, source, problem);
    CHECK(check);
    CHECK(check && check.Value() == expected);
    const bool matched = reason.IsEmpty()
                             ? problem.IsEmpty()
                             : problem.View().Contains(reason, StringComparison::CaseSensitive);
    CHECK(matched);
    if (!matched) {
        LspExpectText(problem.View(), reason, "new level script problem");
    }
}

} // namespace

TEST(SparksLevelScriptWorkspace_Packages) {
    SystemAllocator allocator;
    {
        const ScriptFolder files(allocator);
        LevelScriptWorkspace scripts(allocator);
        CHECK(scripts.PackageCount() == 0);
        String problem(allocator);
        auto loaded = files.Load(scripts, problem);
        CHECK(loaded);
        CHECK(loaded && loaded.Value());
        CHECK(problem.IsEmpty());
        REQUIRE(scripts.PackageCount() == 4);

        const LevelScriptPackage game = scripts.Package(GamePackage);
        CHECK(game.name == "Game");
        CHECK(game.valid);
        CHECK(game.fullProfile);
        REQUIRE(game.dependencies.Size() == 1);
        CHECK(game.dependencies[0] == "Shared");
        CHECK(game.root.EndsWith("Game", StringComparison::CaseSensitive));

        const LevelScriptPackage plain = scripts.Package(PlainPackage);
        CHECK(plain.name == "Plain");
        CHECK(plain.valid);
        CHECK(!plain.fullProfile);
        CHECK(plain.dependencies.IsEmpty());
        CHECK(scripts.Package(SharedPackage).dependencies.IsEmpty());

        // manifest가 틀린 패키지도 목록에는 있다.
        CHECK(!scripts.Package(BrokenPackage).valid);
        CHECK(!scripts.Package(BrokenPackage).fullProfile);
        CHECK(scripts.Package(BrokenPackage).dependencies.IsEmpty());
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(SparksLevelScriptWorkspace_FindClass) {
    SystemAllocator allocator;
    {
        const ScriptFolder files(allocator);
        LevelScriptWorkspace scripts(allocator);
        LevelScriptClass found;
        CHECK(!scripts.FindClass("Levels.Stage01.Stage01", found)); // 읽기 전
        String problem(allocator);
        CHECK(files.Load(scripts, problem));

        REQUIRE(scripts.FindClass("Levels.Stage01.Stage01", found));
        CHECK(found.name == "Stage01");
        CHECK(found.package == GamePackage);
        CHECK(found.modulePath == "Levels.Stage01");
        CHECK(found.file.EndsWith("Stage01.spark", StringComparison::CaseSensitive));
        CHECK(found.declared);
        CHECK(found.levelScript);
        CHECK(!found.open);

        // 다른 패키지의 기반을 거쳐도 LevelScript 파생이다.
        REQUIRE(scripts.FindClass("Levels.Derived.Derived", found));
        CHECK(found.levelScript);
        REQUIRE(scripts.FindClass("Stages.StageBase.StageBase", found));
        CHECK(found.package == SharedPackage);
        CHECK(found.levelScript);
        CHECK(found.open);
        REQUIRE(scripts.FindClass("Levels.Helper.Helper", found));
        CHECK(found.declared);
        CHECK(!found.levelScript);

        // 구문 오류가 있거나 클래스를 지운 파일도 연다.
        REQUIRE(scripts.FindClass("Levels.Torn.Torn", found));
        CHECK(found.file.EndsWith("Torn.spark", StringComparison::CaseSensitive));
        REQUIRE(scripts.FindClass("Levels.Stage01.Gone", found));
        CHECK(!found.declared);
        CHECK(!found.levelScript);

        CHECK(!scripts.FindClass("Levels.Stage02.Stage02", found));
        CHECK(!scripts.FindClass("Stage01", found));
        CHECK(!scripts.FindClass(".Stage01", found));
        CHECK(!scripts.FindClass("Levels.Stage01.", found));
        CHECK(!scripts.FindClass("", found));

        CHECK(scripts.CanDerive("LevelScript"));
        CHECK(!scripts.CanDerive("Stage01")); // Sparks 클래스는 open으로 답한다
        CHECK(!scripts.CanDerive("Missing"));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(SparksLevelScriptWorkspace_PathState) {
    SystemAllocator allocator;
    {
        const ScriptFolder files(allocator);
        LevelScriptWorkspace scripts(allocator);
        String problem(allocator);
        CHECK(files.Load(scripts, problem));
        LevelScriptClass found;
        CHECK(scripts.PathState(GamePackage, "Levels/Stage01", &found) ==
              LevelScriptPathState::LevelScript);
        CHECK(found.name == "Stage01");
        CHECK(scripts.PathState(GamePackage, "levels/STAGE01", &found) ==
              LevelScriptPathState::LevelScript);
        CHECK(found.name == "Stage01"); // 파일의 글자다

        CHECK(scripts.PathState(GamePackage, "Levels/Helper") == LevelScriptPathState::Taken);
        CHECK(scripts.PathState(GamePackage, "Levels") == LevelScriptPathState::Taken);
        CHECK(scripts.PathState(GamePackage, "rules/Stage01") == LevelScriptPathState::Blocked);
        CHECK(scripts.PathState(GamePackage, "Rules/A/B") == LevelScriptPathState::Blocked);

        CHECK(scripts.PathState(GamePackage, "Levels/Stage0") == LevelScriptPathState::Free);
        CHECK(scripts.PathState(GamePackage, "Levels/Stage011") == LevelScriptPathState::Free);
        CHECK(scripts.PathState(GamePackage, "Level") == LevelScriptPathState::Free);
        CHECK(scripts.PathState(PlainPackage, "Levels/Stage01") == LevelScriptPathState::Free);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(SparksLevelScriptWorkspace_CheckNewFile) {
    SystemAllocator allocator;
    {
        const ScriptFolder files(allocator);
        LevelScriptWorkspace scripts(allocator);
        String problem(allocator);
        CHECK(files.Load(scripts, problem));
        const auto check = [&](usize package, StringView path, StringView source,
                               LevelScriptFileCheck expected, StringView reason) noexcept {
            ExpectCheck(scripts, package, path, source, expected, reason, allocator);
        };
        constexpr LevelScriptFileCheck Ok = LevelScriptFileCheck::Ok;
        constexpr LevelScriptFileCheck Taken = LevelScriptFileCheck::NameTaken;
        constexpr LevelScriptFileCheck Rejected = LevelScriptFileCheck::Rejected;

        // 다른 파일(Torn)의 오류는 막지 않는다.
        check(GamePackage, "Levels/Forest",
              "class Forest : LevelScript {\n    on Start() {\n    }\n}\n", Ok, "");
        check(PlainPackage, "Levels/Forest", "class Forest : LevelScript {\n}\n", Ok, "");
        check(GamePackage, "Levels/Cave",
              "import Shared.Stages.StageBase;\n\nclass Cave : StageBase {\n}\n", Ok, "");

        // 엔진 타입, 같은 import가 들여오는 이름, 물려받는 멤버, 이미 있는 경로다.
        check(GamePackage, "Levels/Actor", "class Actor : LevelScript {\n}\n", Taken, "S03");
        check(GamePackage, "Levels/Marker",
              "import Shared.Stages.StageBase;\n\nclass Marker : StageBase {\n}\n", Taken, "S03");
        check(GamePackage, "Levels/Intro",
              "import Shared.Stages.StageBase;\n\nclass Intro : StageBase {\n}\n", Taken, "S03");
        check(GamePackage, "Levels/Stage01", "class Stage01 : LevelScript {\n}\n", Taken,
              "'Levels/Stage01' is already used in the package 'Game'.");
        check(GamePackage, "Rules/Forest", "class Forest : LevelScript {\n}\n", Rejected,
              "A folder of 'Rules/Forest' is a .spark file");

        // 이름을 바꿔도 되지 않는다. 이름 충돌이 함께 있어도 그 까닭을 보인다.
        check(GamePackage, "Levels/Lost", "class Lost : Missing {\n}\n", Rejected, "Missing");
        check(GamePackage, "Levels/Actor", "class Actor : Missing {\n}\n", Rejected, "Missing");
        check(PlainPackage, "Levels/Cave",
              "import Shared.Stages.StageBase;\n\nclass Cave : StageBase {\n}\n", Rejected, "S0");
        check(BrokenPackage, "Levels/Forest", "class Forest : LevelScript {\n}\n", Rejected,
              "has errors");

        CHECK(scripts.CheckNewFile(4, "Levels/Forest", "", problem).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(scripts.CheckNewFile(GamePackage, "", "", problem).Error() ==
              ErrorCode::InvalidArgument);

        // 검사는 작업 공간을 바꾸지 않는다.
        CHECK(scripts.PathState(GamePackage, "Levels/Forest") == LevelScriptPathState::Free);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(SparksLevelScriptWorkspace_FindReferenceType) {
    SystemAllocator allocator;
    {
        const ScriptFolder files(allocator);
        CHECK(files.folder.Write("Shared/Props/Gate.spark",
                                 "class Gate : Actor {\n    event Opened();\n"
                                 "    event Destroyed2();\n}\n"));
        CHECK(files.folder.Write("Shared/Signals.spark", "event Actor.Rang();\n"));
        CHECK(files.folder.Write("Plain/Signals.spark", "event Actor.Hidden();\n"));
        LevelScriptWorkspace scripts(allocator);
        String problem(allocator);
        LevelScriptReferenceType target(allocator);
        const StringView gate[] = {"Props.Gate.Gate", "Actor"};
        CHECK(scripts.FindReferenceType(0, gate, target).Error() == ErrorCode::InvalidArgument);
        auto loaded = files.Load(scripts, problem);
        REQUIRE(loaded && loaded.Value());
        const auto has = [&](StringView name, StringView owner) noexcept {
            for (const auto& event : target.events) {
                if (event.name == name) {
                    return event.owner == owner;
                }
            }

            return false;
        };

        // Sparks 클래스와 의존 패키지: 모듈을 함께 답하고, 자기 이벤트가 기반의 것보다 앞이다.
        auto found = scripts.FindReferenceType(GamePackage, gate, target);
        CHECK(found && found.Value());
        CHECK(target.type == "Gate");
        CHECK(target.module.View() == "Shared/Props/Gate");
        CHECK(target.events.Size() > 2 && target.events[0].name == "Opened" &&
              target.events[1].name == "Destroyed2");
        CHECK(has("Opened", "Gate"));
        CHECK(has("Destroyed", "Actor"));
        // 확장 이벤트는 import할 수 있는 패키지의 것만이다.
        CHECK(has("Rang", "Actor"));
        CHECK(!has("Hidden", "Actor"));

        // 의존하지 않는 패키지의 클래스는 건너뛰고 기반으로 답한다.
        found = scripts.FindReferenceType(PlainPackage, gate, target);
        CHECK(found && found.Value());
        CHECK(target.type == "Actor");
        CHECK(target.module.IsEmpty());
        CHECK(!has("Opened", "Gate"));
        CHECK(!has("Rang", "Actor"));
        CHECK(has("Hidden", "Actor"));

        // Sparks가 모르는 C++ 클래스도 건너뛴다.
        const StringView native[] = {"UnknownDoor", "Actor"};
        found = scripts.FindReferenceType(GamePackage, native, target);
        CHECK(found && found.Value());
        CHECK(target.type == "Actor");
        const StringView unknown[] = {"UnknownDoor", "Props.Missing.Missing", "Props.Gate.Missing"};
        found = scripts.FindReferenceType(GamePackage, unknown, target);
        CHECK(found && !found.Value());
        CHECK(target.type.IsEmpty());
        CHECK(target.module.IsEmpty());
        CHECK(target.events.IsEmpty());
        CHECK(scripts.FindReferenceType(scripts.PackageCount(), native, target).Error() ==
              ErrorCode::InvalidArgument);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(SparksLevelScriptWorkspace_LoadFailures) {
    SystemAllocator allocator;
    {
        const ScriptFolder files(allocator);
        LevelScriptWorkspace scripts(allocator);
        String problem(allocator);
        CHECK(files.Load(scripts, problem));
        CHECK(scripts.PackageCount() == 4);

        // 읽지 못하면 앞 결과도 없다.
        const String missing = files.folder.PathOf("Nowhere");
        const StringView paths[] = {missing.View()};
        const StringView schemas[] = {files.schema.View()};
        auto loaded = scripts.Load(platform::PhysicalFileSystem(), paths, schemas, problem);
        CHECK(loaded);
        CHECK(loaded && !loaded.Value());
        CHECK(problem.View().Contains("not a folder", StringComparison::CaseSensitive));
        CHECK(scripts.PackageCount() == 0);
        CHECK(!scripts.CanDerive("LevelScript"));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(SparksLevelScriptWorkspace_AllocationFailure) {
    // 모든 할당 실패가 OutOfMemory로 돌아오고, 실패한 읽기는 패키지를 남기지 않으며, 새는 할당이
    // 없다.
    SystemAllocator backing;
    const ScriptFolder files(backing);
    uint64 attempts = 0;
    uint64 failures = 0;
    for (uint64 failAt = 0; failAt == 0 || failAt <= attempts; ++failAt) {
        test::NFailAllocator allocator(backing);
        const uint64 before = backing.Stats().liveAllocations;
        {
            LevelScriptWorkspace scripts(allocator);
            String problem(allocator);
            allocator.FailOnAttempt(failAt); // 0이면 실패 없이 세기만 한다
            auto loaded = files.Load(scripts, problem);
            auto checked = loaded
                               ? scripts.CheckNewFile(GamePackage, "Levels/Actor",
                                                      "class Actor : LevelScript {\n}\n", problem)
                               : Result<LevelScriptFileCheck>::Failure(loaded.Error());
            LevelScriptReferenceType target(allocator);
            if (checked) {
                const StringView classes[] = {"Stages.StageBase.Marker", "Actor"};
                auto found = scripts.FindReferenceType(GamePackage, classes, target);
                if (!found) {
                    CHECK(target.events.IsEmpty());
                    checked = Result<LevelScriptFileCheck>::Failure(found.Error());
                }
            }

            const uint64 used = allocator.Attempts();
            allocator.DisableFailure();
            CHECK(loaded || scripts.PackageCount() == 0);
            if (failAt == 0) {
                attempts = used;
                CHECK(checked);
            }

            if (checked) {
                CHECK(checked.Value() == LevelScriptFileCheck::NameTaken);
            } else {
                CHECK(checked.Error() == ErrorCode::OutOfMemory);
                ++failures;
            }
        }

        CHECK(backing.Stats().liveAllocations == before);
    }

    CHECK(failures > 0);
}

} // namespace sparks_tools_level_script_workspace_tests_file
