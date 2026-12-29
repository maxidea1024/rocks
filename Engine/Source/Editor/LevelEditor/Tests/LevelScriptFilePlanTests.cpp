#include "../Private/LevelScript/LevelScriptFilePlan.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/Path.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/TextContext.h>
#include <Platform/File.h>
#include <Platform/Process.h>
#include <Projects/EngineDirectory.h>
#include <SparksTools/LevelScriptWorkspace.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 레벨 스크립트 파일 계획 시험이다(Docs/Design/LevelScript 11.10절 LS4c4): 패키지 고르기, 이름
// 번호, 있는 파일 쓰기, 쓸 수 없는 기반과 막힌 폴더, 파일 만들기, 프로젝트의 첫 패키지.
using namespace rocks;
using namespace rocks::editor;

namespace level_script_file_plan_tests_file {

using sparks::tools::LevelScriptWorkspace;

namespace {

constexpr usize PlanPathBytes = 1024;
constexpr uint64 MaxPlanAttempts = 20000;

// 프로젝트 폴더다. 실행 폴더 아래에 만들고 끝나면 지운다.
class PlanProject final {
public:
    PlanProject(const char* tag, Allocator& allocator) noexcept
        : root_(allocator), allocator_(allocator) {
        root_.AppendFormat("rocks-level-script-{}-{}", tag, platform::CurrentProcessId());
    }

    ~PlanProject() noexcept {
        (void)platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), root_.View().Data(),
                                            root_.ByteCount());
    }

    PlanProject(const PlanProject&) = delete;
    PlanProject& operator=(const PlanProject&) = delete;

    StringView Root() const noexcept {
        return root_.View();
    }

    String PathOf(StringView relative) const noexcept {
        StringBuilder<PlanPathBytes> path(allocator_);
        path.AppendFormat("{}/{}", root_.View(), relative);
        String result(allocator_);
        CHECK(result.TryAssign(path.View()));
        return result;
    }

    void Write(StringView relative, StringView text) const noexcept {
        LevelScriptFilePlan file(allocator_);
        CHECK(file.file.TryAssign(PathOf(relative).View()));
        CHECK(file.source.TryAssign(text));
        CHECK(WriteLevelScriptFile(platform::PhysicalFileSystem(), file));
    }

    String Read(StringView path) const noexcept {
        String text(allocator_);
        platform::File file;
        char bytes[1024];
        uint64 size = 0;
        if (file.Open(platform::PhysicalFileSystem(), path.Data(), path.ByteCount(),
                      platform::FileOpenMode::ReadExisting) &&
            file.Size(size) && size <= sizeof(bytes) &&
            file.ReadExact(bytes, static_cast<usize>(size)).status) {
            CHECK(text.TryAssign(StringView(bytes, static_cast<usize>(size))));
        }

        (void)file.Close();
        return text;
    }

    void Load(LevelScriptWorkspace& scripts) const noexcept {
        char engine[PlanPathBytes];
        auto found = FindEngineDirectory(Span<char>(engine, sizeof(engine)));
        REQUIRE(found);
        auto schema = Path::Combine(allocator_, StringView(engine, found.Value()),
                                    "Source/Developer/SparksTestHost/Schema");
        REQUIRE(schema);
        const StringView paths[] = {root_.View()};
        const StringView schemas[] = {schema.Value().View()};
        String problem(allocator_);
        auto loaded = scripts.Load(platform::PhysicalFileSystem(), paths, schemas, problem);
        REQUIRE(loaded);
        CHECK(loaded.Value());
        CHECK(problem.IsEmpty());
    }

private:
    StringBuilder<PlanPathBytes> root_;
    Allocator& allocator_;
};

usize PackageNamed(const LevelScriptWorkspace& scripts, StringView name) noexcept {
    for (usize index = 0; index < scripts.PackageCount(); ++index) {
        if (scripts.Package(index).name == name) {
            return index;
        }
    }

    CHECK(false);
    return 0;
}

bool Shows(const Text& text, StringView part) noexcept {
    auto shown = ResolveText(text, TextContextSnapshot::Source());
    return shown && shown.Value().value.View().Contains(part, StringComparison::CaseSensitive);
}

constexpr LevelScriptBase EnginePlanBase{
    .className = "LevelScript", .packageName = {}, .modulePath = {}, .canDerive = true};

} // namespace

TEST(LevelScriptFilePlan_PicksThePackagesOfTheLevelOwner) {
    SystemAllocator allocator;
    {
        const PlanProject project("packages", allocator);
        project.Write("Scripts/Ai/SparksPackage.json5",
                      "{ name: \"Ai\", sparks: 1, profile: \"core\" }");
        project.Write("Scripts/Game/SparksPackage.json5",
                      "{ name: \"Game\", sparks: 1, profile: \"core\" }");
        project.Write("Content/Ui/SparksPackage.json5",
                      "{ name: \"Ui\", sparks: 1, profile: \"core\" }");
        project.Write("Plugins/Weapons/Sparks/SparksPackage.json5",
                      "{ name: \"Weapons\", sparks: 1, profile: \"core\" }");
        LevelScriptWorkspace scripts(allocator);
        project.Load(scripts);
        REQUIRE(scripts.PackageCount() == 4);

        const String weapons = project.PathOf("Plugins/Weapons");
        const String empty = project.PathOf("Plugins/Empty");
        const String maps = project.PathOf("Content/Maps");
        const String ui = project.PathOf("Content/Ui/Maps");
        const String uiRoot = project.PathOf("Content/Ui");
        const String weaponMaps = project.PathOf("Plugins/Weapons/Content/Maps");
        const StringView plugins[] = {weapons.View(), empty.View()};
        Array<usize> found(allocator);

        // 프로젝트의 레벨이면 플러그인의 패키지를 뺀 모두다.
        LevelScriptPlace place{maps.View(), project.Root(), plugins};
        REQUIRE(FindLevelScriptPackages(scripts, place, found));
        REQUIRE(found.Size() == 3);
        CHECK(scripts.Package(found[0]).name == "Ui");
        CHECK(scripts.Package(found[1]).name == "Ai");
        CHECK(scripts.Package(found[2]).name == "Game");

        // 레벨을 담은 폴더가 패키지면 그것 하나다.
        for (const StringView folder : {ui.View(), uiRoot.View()}) {
            place.levelFolder = folder;
            REQUIRE(FindLevelScriptPackages(scripts, place, found));
            REQUIRE(found.Size() == 1);
            CHECK(scripts.Package(found[0]).name == "Ui");
        }

        // 플러그인의 레벨이면 그 플러그인의 것만이다. 없으면 프로젝트의 것으로 대신하지 않는다.
        REQUIRE(FindLevelScriptPackages(scripts, {weaponMaps.View(), weapons.View(), {}}, found));
        REQUIRE(found.Size() == 1);
        CHECK(scripts.Package(found[0]).name == "Weapons");
        REQUIRE(FindLevelScriptPackages(scripts, {empty.View(), empty.View(), {}}, found));
        CHECK(found.IsEmpty());
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(LevelScriptFilePlan_NewAndExistingFiles) {
    SystemAllocator allocator;
    {
        const PlanProject project("files", allocator);
        project.Write("Scripts/SparksPackage.json5",
                      "{ name: \"Game\", sparks: 1, profile: \"full\" }");
        project.Write("Scripts/Levels/Used.spark", "class Used : LevelScript {\n}\n");
        project.Write("Scripts/Levels/Forest.spark", "class Forest : Character {\n}\n");
        project.Write("Scripts/Levels/Forest2.spark", "class Forest2 : LevelScript {\n}\n");
        project.Write("Scripts/Rules.spark", "class Score {\n}\n");
        project.Write("Scripts/Stages/Base.spark",
                      "open class Base : LevelScript {\n}\n\nclass Sealed : LevelScript {\n}\n");
        LevelScriptWorkspace scripts(allocator);
        project.Load(scripts);
        const usize package = PackageNamed(scripts, "Game");
        LevelScriptFilePlan plan(allocator);
        Text problem;
        const auto planned = [&](StringView path, const LevelScriptBase& base) noexcept {
            auto done = PlanLevelScriptFile(scripts, package, path, base, plan, problem);
            CHECK(done);
            return done && done.Value();
        };

        REQUIRE(planned("Levels/Stage01", EnginePlanBase));
        CHECK(!plan.exists);
        CHECK(plan.toolName.View() == "Levels.Stage01.Stage01");
        CHECK(plan.file.View() == project.PathOf("Scripts/Levels/Stage01.spark").View());
        CHECK(plan.source.View() == "class Stage01 : LevelScript {\n    on Start() {\n    }\n}\n");

        // 만든 파일을 다시 읽으면 그 클래스가 있고, 다시 만들지 않는다.
        REQUIRE(WriteLevelScriptFile(platform::PhysicalFileSystem(), plan));
        CHECK(project.Read(plan.file.View()).View() == plan.source.View());
        auto again = WriteLevelScriptFile(platform::PhysicalFileSystem(), plan);
        CHECK(!again);
        CHECK(again.Error() == ErrorCode::AlreadyExists);

        // LevelScript 파생이 있으면 그 파일이다. 대소문자는 파일의 것이다.
        REQUIRE(planned("levels/used", EnginePlanBase));
        CHECK(plan.exists);
        CHECK(plan.toolName.View() == "Levels.Used.Used");
        CHECK(plan.source.IsEmpty());
        CHECK(plan.file.View().EndsWith("Used.spark", StringComparison::CaseSensitive));

        // 다른 클래스의 파일이면 번호다. 번호를 붙인 이름에 있는 다른 레벨의 스크립트는 건너뛴다.
        REQUIRE(planned("Levels/Forest", EnginePlanBase));
        CHECK(!plan.exists);
        CHECK(plan.toolName.View() == "Levels.Forest3.Forest3");
        CHECK(plan.source.View().StartsWith("class Forest3 :", StringComparison::CaseSensitive));

        // 엔진 타입과 최상위 선언의 이름은 쓰지 않는다.
        REQUIRE(planned("Levels/Actor", EnginePlanBase));
        CHECK(plan.toolName.View() == "Levels.Actor2.Actor2");

        // Sparks 기반이면 import 줄이 붙고, 기반과 같은 이름도 피한다.
        const LevelScriptBase base = ResolveLevelScriptBase(scripts, "Stages.Base.Base");
        CHECK(base.packageName == "Game");
        CHECK(base.modulePath == "Stages.Base");
        CHECK(base.canDerive);
        REQUIRE(planned("Levels/Base", base));
        CHECK(plan.source.View() == "import Stages.Base;\n\nclass Base2 : Base {\n"
                                    "    on Start() {\n    }\n}\n");

        // 실패하면 앞 계획을 두고 까닭을 답한다.
        CHECK(!planned("Rules/Stage", EnginePlanBase));
        CHECK(Shows(problem, "is a .spark file"));
        CHECK(plan.toolName.View() == "Levels.Base2.Base2");
        const LevelScriptBase sealed = ResolveLevelScriptBase(scripts, "Stages.Base.Sealed");
        CHECK(!sealed.canDerive);
        CHECK(!planned("Levels/Stage02", sealed));
        CHECK(Shows(problem, "open"));
        const LevelScriptBase native = ResolveLevelScriptBase(scripts, "NotExposed");
        CHECK(native.className == "NotExposed");
        CHECK(native.modulePath.IsEmpty());
        CHECK(!planned("Levels/Stage02", native));
        CHECK(ResolveLevelScriptBase(scripts, "LevelScript").canDerive);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(LevelScriptFilePlan_FirstProjectPackage) {
    SystemAllocator allocator;
    {
        struct Case {
            const char* tag;
            StringView project;
            StringView package;
        };
        constexpr Case Cases[] = {
            {"first-a", "my-game", "MyGame"},
            {"first-b", "Rocks", "Game"},
            {"first-c", "\xEA\xB2\x8C\xEC\x9E\x84", "Game"},
            {"first-d", "2048", "Game2048"},
            {"first-e", "Abcdefghijklmnopqrstuvwxyzabcdefghijklmnopqrstuvwxyzabcdefghij", "Game"},
        };
        for (const Case& entry : Cases) {
            const PlanProject project(entry.tag, allocator);
            String folder(allocator);
            REQUIRE(CreateProjectScriptsPackage(platform::PhysicalFileSystem(), project.Root(),
                                                entry.project, folder));
            LevelScriptWorkspace scripts(allocator);
            project.Load(scripts);
            REQUIRE(scripts.PackageCount() == 1);
            CHECK(scripts.Package(0).valid);
            CHECK(!scripts.Package(0).fullProfile);
            CHECK(scripts.Package(0).name == entry.package);
            LevelScriptFilePlan plan(allocator);
            Text problem;
            auto planned =
                PlanLevelScriptFile(scripts, 0, "Levels/Stage01", EnginePlanBase, plan, problem);
            CHECK(planned);
            CHECK(planned && planned.Value());

            // 있는 패키지는 덮어쓰지 않는다.
            CHECK(CreateProjectScriptsPackage(platform::PhysicalFileSystem(), project.Root(),
                                              entry.project, folder)
                      .Error() == ErrorCode::AlreadyExists);
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(LevelScriptFilePlan_BrokenPackageAndAllocationFailure) {
    SystemAllocator backing;
    {
        const PlanProject project("broken", backing);
        project.Write("Broken/SparksPackage.json5", "{ name: \"Broken\", sparks: 1 }");
        project.Write("Game/SparksPackage.json5",
                      "{ name: \"Game\", sparks: 1, profile: \"core\" }");
        project.Write("Game/Levels/Forest.spark", "class Forest {\n}\n");
        LevelScriptWorkspace scripts(backing);
        project.Load(scripts);
        {
            LevelScriptFilePlan plan(backing);
            Text problem;
            auto planned = PlanLevelScriptFile(scripts, PackageNamed(scripts, "Broken"),
                                               "Levels/Forest", EnginePlanBase, plan, problem);
            REQUIRE(planned);
            CHECK(!planned.Value());
            CHECK(Shows(problem, "has errors"));
        }

        const usize package = PackageNamed(scripts, "Game");
        uint64 attempts = 0;
        for (uint64 failAt = 0; failAt == 0 || failAt <= attempts; ++failAt) {
            test::NFailAllocator allocator(backing);
            LevelScriptFilePlan plan(allocator);
            Text problem;
            allocator.FailOnAttempt(failAt); // 0이면 실패 없이 세기만 한다
            auto planned = PlanLevelScriptFile(scripts, package, "Levels/Forest", EnginePlanBase,
                                               plan, problem);
            attempts = failAt == 0 ? allocator.Attempts() : attempts;
            allocator.DisableFailure();
            if (planned) {
                CHECK(planned.Value());
                CHECK(plan.toolName.View() == "Levels.Forest2.Forest2");
            } else {
                CHECK(planned.Error() == ErrorCode::OutOfMemory);
                CHECK(plan.file.IsEmpty());
            }
        }

        CHECK(attempts > 0);
        CHECK(attempts < MaxPlanAttempts);
    }

    CHECK(backing.Stats().liveAllocations == 0);
}

} // namespace level_script_file_plan_tests_file
