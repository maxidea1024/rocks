// 레벨에 놓는 타입의 모듈을 시작하는 함수(StartLevelTypeModules)의 시험이다(Docs/Design/Ignis
// 14.16.5절): 목록의 모듈이 모두 시작되고, 없는 모듈은 명령 이름을 단 한 줄과 종료 코드 1이다.
#include "AssetCommandletTestSupport.h"

#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>

namespace rocks::level_type_modules_tests_file {

namespace {

using namespace rocks::commandlet_host;
using namespace rocks::commandlet_test;

constexpr StringView CommandName = "level-type-modules-test";

} // namespace

TEST(LevelTypeModules_StartsEveryModuleOrNamesTheMissingOne) {
    SystemAllocator allocator;
    CommandScene project("LevelTypeModules");
    REQUIRE(project.ready);
    AssetCommandContext context;
    context.allocator = &allocator;
    context.modules = &test::ProcessModules();
    EditSession session(context);
    Captured captured(allocator);
    CommandletOutput output = captured.Output();
    auto code = Result<int32>::Success(0);
    REQUIRE(OpenSession(output, allocator, CommandName, project.root.Root(), StringView(),
                        StringView(), false, session, code));

    code = Result<int32>::Success(0);
    CHECK(StartLevelTypeModules(output, allocator, CommandName, session, "World", code));
    CHECK((code && code.Value() == 0 && captured.error.IsEmpty()));

    CHECK(!StartLevelTypeModules(output, allocator, CommandName, session, "NoSuchModule", code));
    CHECK((code && code.Value() == 1));
    CHECK(captured.error.View().Contains("NoSuchModule: cannot start the module"));
    CHECK(captured.error.View().StartsWith("level-type-modules-test: "));
}

} // namespace rocks::level_type_modules_tests_file
