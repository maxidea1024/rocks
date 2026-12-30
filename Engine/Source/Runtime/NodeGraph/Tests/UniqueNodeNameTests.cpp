#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <NodeGraph/UniqueNodeName.h>
#include <TestSupport/Test.h>

// 새 노드 이름 규칙 시험이다(Docs/Design/NodeGraph 7장).
using namespace rocks;
namespace unique_node_name_tests_file {

namespace {

bool AddName(Array<String>& names, StringView name) noexcept {
    String copied(names.GetAllocator());
    return copied.TryAssign(name) && names.TryPushBack(Move(copied));
}

} // namespace

// 겹치지 않으면 그대로, 겹치면 첫 빈 번호다. ASCII 대소문자는 가리지 않는다.
TEST(NodeGraph_UniqueNodeName) {
    SystemAllocator allocator;
    Array<String> names(allocator);
    StringBuilder<> name(allocator);
    REQUIRE(name.TryAppend("stale"));
    REQUIRE(nodegraph::MakeUniqueNodeName(names.View(), "Input", name));
    CHECK(name.View() == "Input");

    REQUIRE(AddName(names, "INPUT") && AddName(names, "Input_2"));
    CHECK(nodegraph::IsNodeNameTaken(names.View(), "input"));
    CHECK(!nodegraph::IsNodeNameTaken(names.View(), "Input_1"));
    REQUIRE(nodegraph::MakeUniqueNodeName(names.View(), "Input", name));
    CHECK(name.View() == "Input_1");

    REQUIRE(AddName(names, "input_1"));
    REQUIRE(nodegraph::MakeUniqueNodeName(names.View(), "Input", name));
    CHECK(name.View() == "Input_3");
}

} // namespace unique_node_name_tests_file
