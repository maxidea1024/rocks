#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include "../Private/VmValues.h"
#include "VmTestSupport.h"

// NetArray 버퍼 시험이다(Docs/Design/ScriptRuntime/56-EI7b.ko.md 56.6절, EI7b2a): 연산마다 원소
// ID와 다음 번호, 복제·늘리기·새로 매기기, 원소 버퍼의 해제, 할당 실패. 원소 이벤트는 `.run`
// corpus가 본다.
using namespace rocks;
using namespace rocks::sparks;
namespace sparks_vm_net_container_tests_file {

using namespace rocks::sparks::vm_test_support;

namespace {

constexpr uint32 ScalarBank = 0;
constexpr uint32 BufBank = 2;
constexpr uint32 IntMarker = EncodeContainerMarker(ScalarBank, 1, 0, 0);
constexpr uint32 TextMarker = EncodeContainerMarker(BufBank, 1, 0, 0);

uint64 BufferBits(const VmBuffer* buffer) noexcept {
    return static_cast<uint64>(reinterpret_cast<usize>(buffer));
}

// 함수: 목록(b0)과 Scalar 인자를 받아 언어 함수 name을 부르고 바뀐 목록을 돌려준다.
uint32 BuildMethod(Assembler& assembler, StringView name, StringView descriptor,
                   uint16 scalars) noexcept {
    const uint32 ref = assembler.Ref(BytecodeRefKind::LanguageFunction, name);
    assembler.module.refs[ref].arguments = assembler.String(descriptor);
    Shape shape;
    shape.registers[0] = scalars;
    shape.registers[2] = 1;
    shape.frame[0] = static_cast<uint16>(scalars + (scalars == 0 ? 1 : scalars));
    shape.frame[2] = 2;
    shape.parameters[0] = scalars;
    shape.parameters[2] = 1;
    shape.returnBank = 2;
    shape.returnSlots = 1;
    const uint32 function = assembler.Begin(name, shape);
    assembler.Emit(EncodeABC(Opcode::MovB, 1, 0, 0));
    for (uint32 at = 0; at < scalars; ++at) {
        assembler.Emit(EncodeABC(Opcode::MovS, scalars + at, at, 0));
    }

    assembler.Emit(EncodeABx(Opcode::CallL, 0, ref));
    assembler.Emit(EncodeABC(Opcode::MovB, 0, 1, 0));
    assembler.Emit(EncodeABC(Opcode::Ret, 0, 1, 2));
    assembler.End();
    return function;
}

// 정수 목록의 메서드와 그 실행이다.
class IntLists final {
public:
    explicit IntLists(Allocator& allocator, Allocator& run) noexcept
        : assembler(allocator), execution(run) {
        add = BuildMethod(assembler, "NetArray.Add", "N<i64>,i64>void", 1);
        removeAt = BuildMethod(assembler, "NetArray.RemoveAt", "N<i64>,i64>void", 1);
        clear = BuildMethod(assembler, "NetArray.Clear", "N<i64>>void", 0);
        insert = BuildMethod(assembler, "NetList.Insert", "N<i64>,i64,i64>void", 2);
        listRemoveAt = BuildMethod(assembler, "NetList.RemoveAt", "N<i64>,i64>void", 1);
        set = BuildSet();
        CHECK(Verify(assembler));
    }

    // list를 function에 넘기고 그 자리에 결과를 둔다(list의 참조는 이 함수가 옮긴다).
    VmFaultKind Apply(VmBuffer*& list, uint32 function,
                      std::initializer_list<uint64> scalars) noexcept {
        VmBuffer* const buffers[] = {list};
        auto called =
            execution.Call(assembler.Linked(), function,
                           Span<const uint64>(scalars.begin(), scalars.size()), {}, buffers);
        if (!called) {
            CHECK(called.Error() == ErrorCode::OutOfMemory);
            failed = true;
            return VmFaultKind::None;
        }

        if (called.Value().outcome != VmOutcome::Returned) {
            return called.Value().fault.kind;
        }

        VmBuffer* changed = execution.ReturnedBuffers()[0];
        execution.Retain(changed);
        execution.ReleaseReturned();
        execution.Release(list);
        list = changed;
        return VmFaultKind::None;
    }

    Assembler assembler;
    VmExecution execution;
    uint32 add = 0;
    uint32 removeAt = 0;
    uint32 clear = 0;
    uint32 insert = 0;
    uint32 listRemoveAt = 0;
    uint32 set = 0;
    bool failed = false;

private:
    // 함수: b0[s0] = s1.
    uint32 BuildSet() noexcept {
        Shape shape;
        shape.registers[0] = 2;
        shape.registers[2] = 1;
        shape.frame[0] = 2;
        shape.frame[2] = 1;
        shape.parameters[0] = 2;
        shape.parameters[2] = 1;
        shape.returnBank = 2;
        shape.returnSlots = 1;
        const uint32 function = assembler.Begin("Set", shape);
        assembler.Emit(EncodeABC(Opcode::SetE, 0, 0, 1));
        assembler.Emit(
            EncodeAx(Opcode::Extra, EncodeContainerMarker(ScalarBank, 1, ScalarBank, 1)));
        assembler.Emit(EncodeABC(Opcode::Ret, 0, 1, 2));
        assembler.End();
        return function;
    }
};

struct Element {
    uint32 id = 0;
    uint64 value = 0;
};

// 목록이 차례로 expected이고 다음 ID가 next인지다.
bool Holds(const VmBuffer* list, uint32 next, std::initializer_list<Element> expected) noexcept {
    if (list == nullptr || list->kind != VmBufferKind::NetArray || list->nextElementId != next ||
        list->count != expected.size()) {
        return false;
    }

    uint32 at = 0;
    for (const Element& element : expected) {
        const uint64* slots = VmContainerElement(list, at);
        if (slots[0] != element.id || slots[1] != element.value) {
            return false;
        }

        ++at;
    }

    return true;
}

} // namespace

TEST(SparksVmNetContainer_ElementIdsFollowElements) {
    SystemAllocator allocator;
    IntLists lists(allocator, allocator);
    auto made = lists.execution.NewContainer(VmBufferKind::NetArray, IntMarker, {});
    REQUIRE(made);
    VmBuffer* list = made.Value();
    CHECK(list->count == 0);
    CHECK(list->nextElementId == 1);
    for (const uint64 value : {10u, 20u, 30u, 40u}) {
        CHECK(lists.Apply(list, lists.add, {value}) == VmFaultKind::None);
    }

    CHECK(Holds(list, 5, {{1, 10}, {2, 20}, {3, 30}, {4, 40}}));
    // 원소를 고치면 ID는 그대로다.
    CHECK(lists.Apply(list, lists.set, {1, 21}) == VmFaultKind::None);
    CHECK(Holds(list, 5, {{1, 10}, {2, 21}, {3, 30}, {4, 40}}));
    // NetArray는 마지막 원소를 빈자리로 옮긴다. 마지막을 지우면 옮길 것이 없다.
    CHECK(lists.Apply(list, lists.removeAt, {0}) == VmFaultKind::None);
    CHECK(Holds(list, 5, {{4, 40}, {2, 21}, {3, 30}}));
    CHECK(lists.Apply(list, lists.removeAt, {2}) == VmFaultKind::None);
    CHECK(Holds(list, 5, {{4, 40}, {2, 21}}));
    // 지운 ID는 다시 쓰지 않는다. 비워도 같다.
    CHECK(lists.Apply(list, lists.add, {30}) == VmFaultKind::None);
    CHECK(Holds(list, 6, {{4, 40}, {2, 21}, {5, 30}}));
    CHECK(lists.Apply(list, lists.clear, {}) == VmFaultKind::None);
    CHECK(Holds(list, 6, {}));
    CHECK(lists.Apply(list, lists.add, {7}) == VmFaultKind::None);
    CHECK(Holds(list, 7, {{6, 7}}));
    // 실패한 연산은 아무것도 바꾸지 않는다.
    CHECK(lists.Apply(list, lists.removeAt, {1}) == VmFaultKind::IndexOutOfRange);
    CHECK(lists.Apply(list, lists.set, {1, 0}) == VmFaultKind::IndexOutOfRange);
    CHECK(Holds(list, 7, {{6, 7}}));
    lists.execution.Release(list);
    CHECK(lists.execution.LiveBuffers() == 0);
    CHECK(lists.execution.LiveBytes() == 0);
}

TEST(SparksVmNetContainer_ListKeepsOrderAndRenumbersFromInsert) {
    SystemAllocator allocator;
    IntLists lists(allocator, allocator);
    const uint64 values[] = {10, 20, 30};
    auto made = lists.execution.NewContainer(VmBufferKind::NetArray, IntMarker, values);
    REQUIRE(made);
    VmBuffer* list = made.Value();
    CHECK(Holds(list, 4, {{1, 10}, {2, 20}, {3, 30}}));
    // 받는 쪽은 ID 순서로 놓으므로 넣은 원소부터 끝까지 새 ID를 받는다.
    CHECK(lists.Apply(list, lists.insert, {1, 15}) == VmFaultKind::None);
    CHECK(Holds(list, 7, {{1, 10}, {4, 15}, {5, 20}, {6, 30}}));
    CHECK(lists.Apply(list, lists.insert, {4, 40}) == VmFaultKind::None); // 끝에 넣기
    CHECK(Holds(list, 8, {{1, 10}, {4, 15}, {5, 20}, {6, 30}, {7, 40}}));
    // 지우면 뒤를 당긴다.
    CHECK(lists.Apply(list, lists.listRemoveAt, {1}) == VmFaultKind::None);
    CHECK(Holds(list, 8, {{1, 10}, {5, 20}, {6, 30}, {7, 40}}));
    CHECK(lists.Apply(list, lists.insert, {5, 1}) == VmFaultKind::IndexOutOfRange);
    CHECK(Holds(list, 8, {{1, 10}, {5, 20}, {6, 30}, {7, 40}}));
    lists.execution.Release(list);
    CHECK(lists.execution.LiveBuffers() == 0);
}

TEST(SparksVmNetContainer_CopiesKeepTheNextId) {
    SystemAllocator allocator;
    IntLists lists(allocator, allocator);
    const uint64 values[] = {10, 20};
    auto made = lists.execution.NewContainer(VmBufferKind::NetArray, IntMarker, values);
    REQUIRE(made);
    VmBuffer* const first = made.Value();
    first->nextElementId = 9; // 앞에서 여러 번 더하고 지운 목록
    // 공유한 목록을 고치면 복제본만 바뀐다.
    VmBuffer* copy = first;
    lists.execution.Retain(copy);
    CHECK(lists.Apply(copy, lists.add, {30}) == VmFaultKind::None);
    CHECK(copy != first);
    CHECK(Holds(copy, 10, {{1, 10}, {2, 20}, {9, 30}}));
    CHECK(Holds(first, 9, {{1, 10}, {2, 20}}));
    // 공유한 목록을 비운 복제본도 다음 번호를 잇는다.
    VmBuffer* cleared = first;
    lists.execution.Retain(cleared);
    CHECK(lists.Apply(cleared, lists.clear, {}) == VmFaultKind::None);
    CHECK(Holds(cleared, 9, {}));
    // 자리를 늘릴 때도 같다.
    for (uint64 at = 0; at < 20; ++at) {
        CHECK(lists.Apply(copy, lists.add, {at}) == VmFaultKind::None);
    }

    CHECK(copy->nextElementId == 30);
    CHECK(VmContainerElement(copy, 22)[0] == 29);
    lists.execution.Release(copy);
    lists.execution.Release(cleared);
    lists.execution.Release(first);
    CHECK(lists.execution.LiveBuffers() == 0);
}

TEST(SparksVmNetContainer_RenumbersPastTheLastId) {
    SystemAllocator allocator;
    IntLists lists(allocator, allocator);
    const uint64 values[] = {10, 20};
    auto made = lists.execution.NewContainer(VmBufferKind::NetArray, IntMarker, values);
    REQUIRE(made);
    VmBuffer* list = made.Value();
    list->nextElementId = VmLastElementId - 1;
    CHECK(lists.Apply(list, lists.add, {30}) == VmFaultKind::None);
    CHECK(Holds(list, VmLastElementId, {{1, 10}, {2, 20}, {VmLastElementId - 1, 30}}));
    // 마지막 번호를 쓰면 모든 원소에 1부터 새로 매긴다.
    CHECK(lists.Apply(list, lists.add, {40}) == VmFaultKind::None);
    CHECK(Holds(list, 5, {{1, 10}, {2, 20}, {3, 30}, {4, 40}}));
    // 끼우기가 여러 번호를 쓰며 넘을 때도 같다.
    list->nextElementId = VmLastElementId - 1;
    CHECK(lists.Apply(list, lists.insert, {0, 5}) == VmFaultKind::None);
    CHECK(Holds(list, 6, {{1, 5}, {2, 10}, {3, 20}, {4, 30}, {5, 40}}));
    lists.execution.Release(list);
}

// 한 필드에 배치가 다른 버퍼를 쓰는 bytecode도 메모리를 잘못 읽지 않고 다른 값으로 본다.
TEST(SparksVmNetContainer_OtherLayoutsAreDifferentValues) {
    SystemAllocator allocator;
    VmExecution execution(allocator);
    auto text = execution.NewString("a");
    REQUIRE(text);
    const uint64 number[] = {1};
    const uint64 pair[] = {1, 2};
    const uint64 word[] = {BufferBits(text.Value())};
    VmBuffer* buffers[] = {
        execution.NewContainer(VmBufferKind::NetArray, IntMarker, number).Value(),
        execution.NewContainer(VmBufferKind::NetArray, TextMarker, word).Value(),
        execution
            .NewContainer(VmBufferKind::NetArray, EncodeContainerMarker(ScalarBank, 2, 0, 0), pair)
            .Value(),
        execution.NewContainer(VmBufferKind::Array, IntMarker, number).Value()};
    for (const VmBuffer* const left : buffers) {
        for (const VmBuffer* const right : buffers) {
            CHECK(VmNetValuesSame(left, right, execution, allocator) == (left == right));
        }
    }

    for (VmBuffer* const buffer : buffers) {
        execution.Release(buffer);
    }

    execution.Release(text.Value());
    CHECK(execution.LiveBuffers() == 0);
}

TEST(SparksVmNetContainer_WholeWritesKeepIdsByPosition) {
    SystemAllocator allocator;
    VmExecution execution(allocator);
    const uint64 values[] = {10, 20, 30};
    auto made = execution.NewContainer(VmBufferKind::NetArray, IntMarker, values);
    REQUIRE(made);
    VmBuffer* previous = made.Value();
    // 네트워크로 받은 ID는 다음 번호보다 클 수 있다.
    const_cast<uint64*>(VmContainerElement(previous, 1))[0] = uint64{3} << 30;
    const uint64 longer[] = {11, 21, 31, 41};
    auto grown = execution.NewContainer(VmBufferKind::NetArray, IntMarker, longer, previous);
    REQUIRE(grown);
    CHECK(Holds(grown.Value(), 5, {{1, 11}, {uint32{3} << 30, 21}, {3, 31}, {4, 41}}));
    auto shrunk = execution.NewContainer(VmBufferKind::NetArray, IntMarker,
                                         Span<const uint64>(longer, 1), previous);
    REQUIRE(shrunk);
    CHECK(Holds(shrunk.Value(), 4, {{1, 11}}));
    auto emptied = execution.NewContainer(VmBufferKind::NetArray, IntMarker, {}, previous);
    REQUIRE(emptied);
    CHECK(Holds(emptied.Value(), 4, {}));
    // 앞 값은 NetArray끼리만 잇고, ID 자리는 부르는 쪽이 주지 않는다.
    CHECK(execution.NewContainer(VmBufferKind::Array, IntMarker, values, previous).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(execution
              .NewContainer(VmBufferKind::NetArray,
                            EncodeContainerMarker(ScalarBank, 1, ScalarBank, 1), longer)
              .Error() == ErrorCode::InvalidArgument);
    execution.Release(grown.Value());
    execution.Release(shrunk.Value());
    execution.Release(emptied.Value());
    execution.Release(previous);
    CHECK(execution.LiveBuffers() == 0);
    CHECK(execution.LiveBytes() == 0);
}

TEST(SparksVmNetContainer_InstructionsReadPastTheId) {
    // NEWNA·APPEND·GETE·GETVAL이 ID를 건너뛰고 값만 읽는다.
    SystemAllocator allocator;
    Assembler assembler(allocator);
    Shape shape;
    shape.registers[0] = 5;
    shape.frame[0] = 5;
    shape.registers[2] = 1;
    shape.frame[2] = 1;
    shape.returnSlots = 3;
    assembler.Begin("Read", shape);
    assembler.Emit(
        EncodeABx(Opcode::NewNa, 0, assembler.Ref(BytecodeRefKind::Type, "NetArray<int>")));
    for (const int32 value : {70, 80}) {
        assembler.Emit(EncodeAsBx(Opcode::LoadI, 0, value));
        assembler.Emit(EncodeABC(Opcode::Append, 0, 0, 0));
        assembler.Emit(EncodeAx(Opcode::Extra, IntMarker));
    }

    assembler.Emit(EncodeAsBx(Opcode::LoadI, 3, 1));
    assembler.Emit(EncodeABC(Opcode::GetVal, 0, 0, 3));
    assembler.Emit(EncodeAx(Opcode::Extra, IntMarker));
    assembler.Emit(EncodeAsBx(Opcode::LoadI, 3, 0));
    assembler.Emit(EncodeABC(Opcode::GetVal, 1, 0, 3));
    assembler.Emit(EncodeAx(Opcode::Extra, IntMarker));
    assembler.Emit(EncodeABC(Opcode::Len, 2, 0, 0));
    assembler.Emit(EncodeABC(Opcode::Ret, 0, 3, 0));
    assembler.End();
    REQUIRE(Verify(assembler));
    VmExecution execution(allocator);
    REQUIRE(Run(execution, assembler.Linked(), 0, {}).outcome == VmOutcome::Returned);
    const Span<const uint64> returned = execution.ReturnedSlots();
    REQUIRE(returned.Size() == 3);
    CHECK(returned[0] == 80);
    CHECK(returned[1] == 70);
    CHECK(returned[2] == 2);
    CHECK(execution.LiveBuffers() == 0);
}

TEST(SparksVmNetContainer_ElementBuffersAreReleased) {
    SystemAllocator allocator;
    Assembler assembler(allocator);
    const uint32 removeAt = BuildMethod(assembler, "NetArray.RemoveAt", "N<s>,i64>void", 1);
    const uint32 clear = BuildMethod(assembler, "NetArray.Clear", "N<s>>void", 0);
    REQUIRE(Verify(assembler));
    VmExecution execution(allocator);
    uint64 texts[3] = {};
    const StringView words[] = {"one", "two", "three"};
    for (uint32 at = 0; at < 3; ++at) {
        auto text = execution.NewString(words[at]);
        REQUIRE(text);
        texts[at] = BufferBits(text.Value());
    }

    auto made = execution.NewContainer(VmBufferKind::NetArray, TextMarker, texts);
    REQUIRE(made);
    for (const uint64 text : texts) {
        execution.Release(reinterpret_cast<VmBuffer*>(static_cast<usize>(text)));
    }

    CHECK(execution.LiveBuffers() == 4);
    // 이 목록은 시험이 쥐고 있어 복제본에서 지운다. 두 문자열은 함께 쓴다.
    const uint64 first[] = {0};
    VmBuffer* const buffers[] = {made.Value()};
    REQUIRE(execution.Call(assembler.Linked(), removeAt, first, {}, buffers));
    const VmBuffer* removed = execution.ReturnedBuffers()[0];
    REQUIRE(removed != nullptr && removed->count == 2);
    CHECK(VmContainerElement(removed, 0)[0] == 3);
    CHECK(VmContainerElement(removed, 0)[1] == texts[2]);
    CHECK(VmContainerElement(removed, 1)[1] == texts[1]);
    CHECK(execution.LiveBuffers() == 5);
    execution.ReleaseReturned();
    REQUIRE(execution.Call(assembler.Linked(), clear, {}, {}, buffers));
    CHECK(execution.ReturnedBuffers()[0]->count == 0);
    CHECK(made.Value()->count == 3);
    execution.ReleaseReturned();
    CHECK(execution.LiveBuffers() == 4);
    execution.Release(made.Value());
    CHECK(execution.LiveBuffers() == 0);
    CHECK(execution.LiveBytes() == 0);
}

TEST(SparksVmNetContainer_AllocationFailureKeepsTheList) {
    SystemAllocator backing;
    uint64 attempts = 0;
    uint64 failures = 0;
    for (uint64 failAt = 0; failAt == 0 || failAt <= attempts; ++failAt) {
        test::NFailAllocator allocator(backing);
        const uint64 before = backing.Stats().liveAllocations;
        {
            IntLists lists(backing, allocator);
            const uint64 values[] = {1, 2, 3, 4};
            auto made = lists.execution.NewContainer(VmBufferKind::NetArray, IntMarker, values);
            REQUIRE(made);
            VmBuffer* list = made.Value();
            list->nextElementId = VmLastElementId;
            const uint64 used = allocator.Attempts();
            if (failAt != 0) {
                allocator.FailOnAttempt(failAt);
            }

            CHECK(lists.Apply(list, lists.insert, {1, 9}) == VmFaultKind::None);
            if (failAt == 0) {
                attempts = allocator.Attempts() - used;
            }

            allocator.DisableFailure(); // 횟수도 0으로 되돌린다

            if (lists.failed) {
                ++failures;
                CHECK(Holds(list, VmLastElementId, {{1, 1}, {2, 2}, {3, 3}, {4, 4}}));
            } else {
                CHECK(Holds(list, 6, {{1, 1}, {2, 9}, {3, 2}, {4, 3}, {5, 4}}));
            }

            lists.execution.Release(list);
            CHECK(lists.execution.LiveBuffers() == 0);
        }

        CHECK(backing.Stats().liveAllocations == before);
    }

    CHECK(attempts > 0);
    CHECK(failures > 0);
}

} // namespace sparks_vm_net_container_tests_file
