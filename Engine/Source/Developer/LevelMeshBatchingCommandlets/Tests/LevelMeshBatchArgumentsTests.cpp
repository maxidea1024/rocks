// level-mesh-batch의 인수 규칙이다(Docs/Design/Prefab/35-Pf9cMeshBatch.ko.md 16.43.8절 2).
#include "../Private/LevelMeshBatchArguments.h"

#include <Base/InitializerList.h>
#include <TestSupport/Test.h>

namespace rocks::level_mesh_batch_arguments_tests_file {

namespace {

using namespace rocks::commandlet_host;

bool Parse(std::initializer_list<StringView> args, LevelMeshBatchArguments& out) noexcept {
    return ParseLevelMeshBatchArguments(Span<const StringView>(args.begin(), args.size()), out);
}

bool IsRefused(std::initializer_list<StringView> args) noexcept {
    LevelMeshBatchArguments out;
    return !Parse(args, out);
}

} // namespace

TEST(LevelMeshBatchArguments_ReadsBothForms) {
    LevelMeshBatchArguments given;
    CHECK(Parse(
        {"--level=/Game/Maps/A", "--prefab=/Game/P", "--check", "--project=C:/Game", "--wait=5"},
        given));
    CHECK((given.level == "/Game/Maps/A" && given.prefab == "/Game/P" && given.updateOf.IsEmpty()));
    CHECK((given.isCheck && !given.isHelp && given.project == "C:/Game" && given.wait == "5"));

    LevelMeshBatchArguments users;
    CHECK(Parse({"--update-of=/Game/Maps/A"}, users));
    CHECK((users.updateOf == "/Game/Maps/A" && users.level.IsEmpty() && !users.isCheck));

    LevelMeshBatchArguments forced;
    CHECK((Parse({"--update-of=/Game/Maps/A", "--force"}, forced) && forced.isForced));

    // 값의 `=`는 첫 것만 나눈다.
    LevelMeshBatchArguments equals;
    CHECK(
        (Parse({"--update-of=/Game/A", "--project=C:/a=b"}, equals) && equals.project == "C:/a=b"));

    LevelMeshBatchArguments help;
    CHECK((Parse({"--help"}, help) && help.isHelp));
}

TEST(LevelMeshBatchArguments_RefusesOtherForms) {
    CHECK(IsRefused({}));
    CHECK(IsRefused({"--check"}));
    CHECK(IsRefused({"--level=/Game/A"}));
    CHECK(IsRefused({"--prefab=/Game/P"}));
    CHECK(IsRefused({"--level=/Game/A", "--prefab=/Game/P", "--update-of=/Game/A"}));
    CHECK(IsRefused({"--level=/Game/A", "--update-of=/Game/A"}));
    CHECK(IsRefused({"--level=", "--prefab=/Game/P"}));
    CHECK(IsRefused({"--level", "--prefab=/Game/P"}));
    CHECK(IsRefused({"--update-of=/Game/A", "--update-of=/Game/B"}));
    CHECK(IsRefused({"--update-of=/Game/A", "--check", "--check"}));
    CHECK(IsRefused({"--update-of=/Game/A", "--check=1"}));
    CHECK(IsRefused({"--update-of=/Game/A", "--check", "--force"}));
    CHECK(IsRefused({"--update-of=/Game/A", "--force", "--force"}));
    CHECK(IsRefused({"--update-of=/Game/A", "--Level=/Game/A"}));
    CHECK(IsRefused({"--update-of=/Game/A", "--wait=soon"}));
    CHECK(IsRefused({"--update-of=/Game/A", "/Game/B"}));
    CHECK(IsRefused({"--help", "--check"}));
}

} // namespace rocks::level_mesh_batch_arguments_tests_file
