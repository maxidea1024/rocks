#include <Core/Memory/SystemAllocator.h>
#include <ScriptRuntime/ScriptRequestTable.h>
#include <SparksVm/Vm.h>
#include <TestSupport/Test.h>

// 요청 handle 표의 칸 규칙이다(Docs/Design/ScriptRuntime/52-EI4e.ko.md e2-D7). 기다리는 실행을
// 깨우는 길은 bridge 시험(ScriptSave·ScriptStreaming)이 본다.
using namespace rocks;
namespace script_request_table_tests_file {

// 놓은 칸은 다시 쓰이지만 옛 key는 새 요청에 닿지 않는다.
TEST(ScriptRequestTable_ReusedSlotRefusesOldKey) {
    SystemAllocator allocator;
    ScriptRequestTable table(ScriptHostValueKind::StreamingRequest, allocator);
    auto first = table.Acquire();
    auto second = table.Acquire();
    REQUIRE(first && second);
    CHECK(first.Value() != second.Value());
    CHECK(table.UsedCount() == 2 && table.SlotCount() == 2);

    const uint64 key = table.KeyOf(first.Value());
    uint32 found = ~uint32(0);
    CHECK(table.Find(key, found) && found == first.Value());
    table.Release(first.Value());
    CHECK(!table.Find(key, found));
    CHECK(table.UsedCount() == 1);

    auto again = table.Acquire();
    REQUIRE(again);
    CHECK(again.Value() == first.Value() && table.SlotCount() == 2);
    CHECK(table.KeyOf(again.Value()) != key && !table.Find(key, found));
    CHECK(!table.IsDone(again.Value()));
    table.Close();
    CHECK(table.UsedCount() == 0);
}

// 끝난 칸만 결과를 준다. 다시 얻은 칸에 앞 결과가 남지 않는다.
TEST(ScriptRequestTable_OutcomeBelongsToOneRequest) {
    SystemAllocator allocator;
    ScriptRequestTable table(ScriptHostValueKind::StreamingRequest, allocator);
    auto index = table.Acquire();
    REQUIRE(index);
    CHECK(table.OutcomeOf(index.Value()) == nullptr);
    table.FinishFailed(index.Value(), sparks::VmScriptError::LoadFailed);
    REQUIRE(table.OutcomeOf(index.Value()) != nullptr);
    CHECK(table.OutcomeOf(index.Value())->error ==
          sparks::VmErrorResultCode(sparks::VmScriptError::LoadFailed));
    table.Release(index.Value());

    auto next = table.Acquire();
    REQUIRE(next && next.Value() == index.Value());
    CHECK(table.OutcomeOf(next.Value()) == nullptr);
    table.FinishEmpty(next.Value());
    REQUIRE(table.OutcomeOf(next.Value()) != nullptr);
    CHECK(table.OutcomeOf(next.Value())->error == 0);
    table.Close();
}

} // namespace script_request_table_tests_file
