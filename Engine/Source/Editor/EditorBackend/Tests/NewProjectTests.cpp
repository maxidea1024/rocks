#include <cstdio>
#include <cstring>

#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/Path.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/ProjectBuild/NewProjectCheck.h>
#include <EditorBackend/ProjectBuild/ProjectTemplate.h>
#include <Platform/File.h>
#include <Platform/Path.h>
#include <Platform/Process.h>
#include <TestSupport/Test.h>

// 새 프로젝트의 템플릿 찾기와 이름·위치 검사 시험이다(Docs/Design/RocksStrata 43.4.3절 3·4·5).
namespace new_project_tests_file {

using namespace rocks;
using namespace rocks::editor;

namespace {

// 임시 폴더다(`<Temp>/rocks-new-project-<tag>-<pid>` — 끝나면 지운다).
struct TempFolder {
    explicit TempFolder(const char* tag) noexcept : root(allocator) {
        char temp[1024];
        usize bytes = 0;
        if (!platform::GetStandardDirectory(platform::StandardDirectory::Temporary, temp,
                                            sizeof(temp), bytes)) {
            return;
        }

        made = root.TryAppendFormat("{}/rocks-new-project-{}-{}", StringView(temp, bytes),
                                    StringView(tag), platform::CurrentProcessId()) &&
               platform::MakeDirectoryTree(platform::PhysicalFileSystem(), root.View().Data(),
                                           root.View().ByteCount());
    }

    ~TempFolder() noexcept {
        if (made) {
            CHECK(platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), root.View().Data(),
                                                root.View().ByteCount()));
        }
    }

    // root 아래 relative의 경로다. 다음 호출까지만 쓴다.
    StringView At(StringView relative) noexcept {
        path.Clear();
        CHECK(path.TryAppendFormat("{}/{}", root.View(), relative));
        return path.View();
    }

    bool MakeFolder(StringView relative) noexcept {
        const StringView at = At(relative);
        return static_cast<bool>(
            platform::MakeDirectoryTree(platform::PhysicalFileSystem(), at.Data(), at.ByteCount()));
    }

    // 부모 폴더는 있어야 한다.
    bool Write(StringView relative, StringView text) noexcept {
        const StringView at = At(relative);
        platform::File file;
        return file.Open(platform::PhysicalFileSystem(), at.Data(), at.ByteCount(),
                         platform::FileOpenMode::CreateAlways) &&
               file.WriteAll(text.Data(), text.ByteCount()).status && file.Close();
    }

    SystemAllocator allocator;
    StringBuilder<> root;
    StringBuilder<> path{allocator};
    bool made = false;
};

NewProjectProblem ProblemOf(const NewProjectPlace& place) noexcept {
    SystemAllocator allocator;
    auto problem = CheckNewProject(allocator, place);
    CHECK(problem);
    return problem ? problem.Value() : NewProjectProblem::None;
}

} // namespace

// 순서는 sortKey이고, 선택 칸이 없으면 이름과 폴더로 채운다. 그림은 있는 파일만 준다.
TEST(ProjectTemplates_ReadsTheFoldersBesideTheEngine) {
    TempFolder temp("templates");
    REQUIRE(temp.made);
    REQUIRE(temp.MakeFolder("Engine") && temp.MakeFolder("Templates/Game/Alpha/Media") &&
            temp.MakeFolder("Templates/Game/Beta") && temp.MakeFolder("Templates/Game/Broken") &&
            temp.MakeFolder("Templates/Game/Empty") && temp.MakeFolder("Templates/Game/Wrong") &&
            temp.MakeFolder("Templates/Game/NoName") && temp.MakeFolder("Templates/Game/NoGroup") &&
            temp.MakeFolder("Templates/Game/NoOrder"));
    REQUIRE(temp.Write("Templates/Game/Alpha/Template.json",
                       R"({"fileVersion": 1, "templateName": "AlphaTemplate",
                           "description": "First", "sortKey": "9"})"));
    REQUIRE(temp.Write("Templates/Game/Alpha/Media/AlphaTemplate.svg", "<svg/>"));
    REQUIRE(temp.Write("Templates/Game/Beta/Template.json",
                       R"({"fileVersion": 1, "templateName": "BetaTemplate",
                           "displayName": "Beta", "category": "Film", "description": "Second",
                           "sortKey": "1", "ignore": []})"));
    REQUIRE(temp.Write("Templates/Game/Broken/Template.json", "{"));
    REQUIRE(temp.Write("Templates/Game/Wrong/Template.json",
                       R"({"fileVersion": 2, "templateName": "WrongTemplate"})"));
    // 적은 선택 칸은 비지 않아야 한다.
    REQUIRE(temp.Write("Templates/Game/NoName/Template.json",
                       R"({"fileVersion": 1, "templateName": "NoNameTemplate",
                           "displayName": ""})"));
    REQUIRE(temp.Write("Templates/Game/NoGroup/Template.json",
                       R"({"fileVersion": 1, "templateName": "NoGroupTemplate",
                           "category": ""})"));
    REQUIRE(temp.Write("Templates/Game/NoOrder/Template.json",
                       R"({"fileVersion": 1, "templateName": "NoOrderTemplate",
                           "sortKey": ""})"));

    SystemAllocator allocator;
    Array<ProjectTemplate> templates(allocator);
    REQUIRE(FindProjectTemplates(allocator, temp.At("Engine"), templates));
    REQUIRE(templates.Size() == 2);
    CHECK(templates[0].displayName.View() == "Beta" && templates[0].category.View() == "Film");
    CHECK(templates[0].templateName.View() == "BetaTemplate");
    CHECK(templates[0].icon.IsEmpty() && templates[0].preview.IsEmpty());
    CHECK(templates[1].displayName.View() == "AlphaTemplate");
    CHECK(templates[1].category.View() == DefaultProjectTemplateCategory);
    CHECK(templates[1].description.View() == "First");
    CHECK(templates[1].directory.View().EndsWith("Templates/Game/Alpha"));
    CHECK(templates[1].icon.View().EndsWith("Alpha/Media/AlphaTemplate.svg"));
    CHECK(templates[1].preview.IsEmpty());
}

TEST(ProjectTemplates_NoFolderIsAnEmptyList) {
    TempFolder temp("notemplates");
    REQUIRE(temp.made && temp.MakeFolder("Engine"));
    SystemAllocator allocator;
    Array<ProjectTemplate> templates(allocator);
    REQUIRE(FindProjectTemplates(allocator, temp.At("Engine"), templates));
    CHECK(templates.IsEmpty());
    CHECK(FindProjectTemplates(allocator, {}, templates).Error() == ErrorCode::InvalidArgument);
}

// 이름의 규칙마다 하나씩이다. 앞의 까닭이 먼저다.
TEST(NewProjectCheck_NameRules) {
    TempFolder temp("names");
    REQUIRE(temp.made);
    struct Case {
        StringView name;
        NewProjectProblem problem;
    };

    constexpr Case Cases[] = {
        {"", NewProjectProblem::NameMissing},
        {"My Project", NewProjectProblem::NameHasSpace},
        {" ", NewProjectProblem::NameHasSpace},
        {"myProject", NewProjectProblem::NameStart},
        {"1Project", NewProjectProblem::NameStart},
        {"_Project", NewProjectProblem::NameStart},
        {"My-Project", NewProjectProblem::NameCharacters},
        {"My/Project", NewProjectProblem::NameCharacters},
        {"My프로젝트", NewProjectProblem::NameCharacters},
        {"My", NewProjectProblem::NameLength},
        {"M12", NewProjectProblem::None},
        {"M1234567890123456789012345678901", NewProjectProblem::None},
        {"M12345678901234567890123456789012", NewProjectProblem::NameLength},
        {"Rocks", NewProjectProblem::NameReserved},
        {"ENGINE", NewProjectProblem::NameReserved},
        {"Con", NewProjectProblem::NameReserved},
        {"Com1", NewProjectProblem::NameReserved},
        {"Comet", NewProjectProblem::None},
        {"Template", NewProjectProblem::NameReserved},
        {"Stdin", NewProjectProblem::NameReserved},
        {"MyFoundationtemplate", NewProjectProblem::NameHasTemplate},
        {"My_Project2", NewProjectProblem::None},
    };
    for (const Case& entry : Cases) {
        CHECK(ProblemOf({.location = temp.root.View(),
                         .name = entry.name,
                         .templateName = "FoundationTemplate"}) == entry.problem);
    }

    SystemAllocator allocator;
    String bad(allocator);
    CHECK(CollectBadProjectNameCharacters("My-프 -/프", bad));
    CHECK(bad.View() == "-프 /");
}

TEST(NewProjectCheck_LocationRules) {
    TempFolder temp("places");
    REQUIRE(temp.made && temp.MakeFolder("Engine/Tools") && temp.MakeFolder("Games/Empty") &&
            temp.MakeFolder("Games/Full") && temp.Write("Games/Full/a.txt", "a") &&
            temp.Write("Games/Taken", "a"));
    const auto problem = [&](StringView location, StringView name) noexcept {
        return ProblemOf({.location = location, .name = name});
    };
    CHECK(problem({}, "MyProject") == NewProjectProblem::BadLocation);
    CHECK(problem("Games", "MyProject") == NewProjectProblem::BadLocation);
    CHECK(problem("../Games", "MyProject") == NewProjectProblem::BadLocation);
    // 파일 아래에는 만들 수 없다.
    CHECK(problem(temp.At("Games/Taken"), "MyProject") == NewProjectProblem::BadLocation);
    if (Path::HostStyle() == PathStyle::Windows) {
        CHECK(problem("C:/Ga|mes", "MyProject") == NewProjectProblem::BadLocation);
        CHECK(problem("C:Games", "MyProject") == NewProjectProblem::BadLocation);
        // Windows가 끝의 빈칸과 점을 없애므로 다른 폴더가 된다.
        CHECK(problem(temp.At("Games "), "MyProject") == NewProjectProblem::BadLocation);
        CHECK(problem(temp.At("Games./Inner"), "MyProject") == NewProjectProblem::BadLocation);
        CHECK(problem("//server", "MyProject") == NewProjectProblem::BadLocation);
    }

    // 정규화하면 풀리는 자리는 쓴다. 뿌리 위로 가는 자리는 없다.
    CHECK(problem(temp.At("Games/./Empty/.."), "MyProject") == NewProjectProblem::None);
    CHECK(problem(Path::HostStyle() == PathStyle::Windows ? "C:/.." : "/..", "MyProject") ==
          NewProjectProblem::BadLocation);

    // 없는 폴더는 만들 때 생긴다. 빈 폴더도 쓴다.
    CHECK(problem(temp.At("Later/Games"), "MyProject") == NewProjectProblem::None);
    CHECK(problem(temp.At("Games"), "Empty") == NewProjectProblem::None);
    CHECK(problem(temp.At("Games"), "Full") == NewProjectProblem::FolderNotEmpty);
    CHECK(problem(temp.At("Games"), "Taken") == NewProjectProblem::FolderNotEmpty);

    StringBuilder<> engine(temp.allocator);
    REQUIRE(engine.TryAppend(temp.At("Engine")));
    CHECK(ProblemOf({.location = temp.At("Engine/Tools"),
                     .name = "MyProject",
                     .engineDirectory = engine.View()}) == NewProjectProblem::UnderEngine);
    // 이름의 앞이 같은 옆 폴더는 안이 아니다.
    CHECK(ProblemOf({.location = temp.root.View(),
                     .name = "EngineGame",
                     .engineDirectory = engine.View()}) == NewProjectProblem::None);

    // SDK 안에서는 만든 프로젝트를 빌드할 수 없다. 엔진 폴더의 까닭이 먼저다.
    CHECK(ProblemOf({.location = temp.At("Games"),
                     .name = "MyProject",
                     .engineDirectory = engine.View(),
                     .sdkRoot = temp.root.View()}) == NewProjectProblem::UnderSdk);
    CHECK(ProblemOf({.location = temp.At("Engine/Tools"),
                     .name = "MyProject",
                     .engineDirectory = engine.View(),
                     .sdkRoot = temp.root.View()}) == NewProjectProblem::UnderEngine);
    CHECK(
        ProblemOf({.location = temp.At("Games"), .name = "MyProject", .sdkRoot = engine.View()}) ==
        NewProjectProblem::None);

    StringBuilder<> deep(temp.allocator);
    REQUIRE(deep.TryAppend(temp.root.View()));
    while (deep.View().ByteCount() < MaxProjectPathLength) {
        REQUIRE(deep.TryAppend("/Folder"));
    }

    CHECK(problem(deep.View(), "MyProject") == NewProjectProblem::PathTooLong);
}

TEST(NewProjectCheck_DefaultNameCountsUp) {
    TempFolder temp("defaults");
    REQUIRE(temp.made);
    SystemAllocator allocator;
    String name(allocator);
    const NewProjectPlace place{.location = temp.root.View()};
    REQUIRE(MakeDefaultProjectName(allocator, place, name));
    CHECK(name.View() == "MyProject");
    REQUIRE(temp.Write("MyProject", "a") && temp.MakeFolder("MyProject2/Content"));
    REQUIRE(MakeDefaultProjectName(allocator, place, name));
    CHECK(name.View() == "MyProject3");
    // 위치가 틀리면 숫자로 풀리지 않는다.
    REQUIRE(MakeDefaultProjectName(allocator, {.location = "Games"}, name));
    CHECK(name.View() == "MyProject");
}

} // namespace new_project_tests_file
