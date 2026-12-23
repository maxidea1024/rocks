#include "StateTreeCompileMessages.h"
#include "StateTreeExecTestSupport.h"

#include <Base/InitializerList.h>

// 노드가 컴파일 때 instance 기본값을 고치는 StateTreeNode::CompileInstance의 시험이다
// (Docs/Design/StateTree 11.17절, SR5c2).
namespace rocks::test {

namespace state_tree_compile_instance_tests_file {

namespace {

using state_tree_exec_test::ExecScene;
using state_tree_fixture::ProbeTask;
using state_tree_fixture::TestTaskInstanceData;

constexpr const char* CompileInstanceError =
    "State Tree ({Asset}) node ({Node}) instance data can't be compiled ({Code})";
constexpr const char* IgnoredLinkError =
    "State Tree ({Asset}) node ({Node}) failed to resolve its references";
constexpr int32 AssetValue = 4;
constexpr int32 AddedValue = 3;

struct OneTask : ExecScene {
    OneTask() noexcept : ExecScene(1) {
        task = Get<ProbeTask>(Task(Root("Root"), "T"));
    }

    ProbeTask* task = nullptr;
};

} // namespace

// 고치는 것은 template의 사본이다. 에셋의 값은 그대로다.
TEST(StateTreeCompileInstance_ChangesTemplateOnly) {
    OneTask tree;
    REQUIRE(tree.task != nullptr);
    tree.task->instance.value = AssetValue;
    tree.task->compileAdds = AddedValue;
    const auto built = tree.scene.Build(tree.tree);
    REQUIRE(built && built.Value()->InstanceTemplates().Size() != 0);
    const StateTreeTemplate& templ = *built.Value();
    const void* const data =
        templ.InstanceTemplates()[templ.Node(0).InstanceTemplateIndex().value].Data();
    CHECK(static_cast<const TestTaskInstanceData*>(data)->value == AssetValue + AddedValue);
    CHECK(tree.task->instance.value == AssetValue);
    CHECK(!templ.NeedsTagDictionary() && !templ.NeedsObjectAccess());
}

TEST(StateTreeCompileInstance_Requirements) {
    OneTask tree;
    REQUIRE(tree.task != nullptr);
    tree.task->compileNeedsAccess = true;
    const auto built = tree.scene.Build(tree.tree);
    REQUIRE(built);
    CHECK(built.Value()->NeedsTagDictionary() && built.Value()->NeedsObjectAccess());
}

TEST(StateTreeCompileInstance_Errors) {
    for (const bool ignored : {false, true}) {
        state_tree_test::TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        OneTask tree;
        REQUIRE(tree.task != nullptr);
        tree.task->compileLinkFails = ignored;
        tree.task->compileError = ignored ? ErrorCode::None : ErrorCode::Busy;
        const auto built = tree.scene.Build(tree.tree);
        REQUIRE(!built);
        CHECK(ignored || built.Error() == ErrorCode::Busy);
        CHECK(logs.Count(LogLevel::Error, CompileInstanceError) == (ignored ? 0u : 1u));
        CHECK(logs.Count(LogLevel::Error, IgnoredLinkError) == (ignored ? 1u : 0u));
    }
}

} // namespace state_tree_compile_instance_tests_file

} // namespace rocks::test
