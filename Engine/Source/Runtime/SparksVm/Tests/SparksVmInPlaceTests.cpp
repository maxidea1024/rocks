#include "VmTestSupport.h"

// 안쪽 목록을 복제하지 않고 고쳐도 되는지의 판정을 손으로 만든 명령으로 본다(Docs/Design/
// ScriptRuntime 57장 ip-D2). 컴파일러가 내지 않는 순서라 소스 시험(SparksInPlaceTests.cpp)으로는
// 닿지 않는다.
using namespace rocks;
using namespace rocks::sparks;
using namespace rocks::sparks::vm_test_support;
namespace sparks_vm_in_place_tests_file {

namespace {

constexpr uint32 ScalarBank = 0;
constexpr uint32 BufBank = 2;
constexpr uint32 IntMarker = EncodeContainerMarker(ScalarBank, 1, 0, 0);
constexpr uint32 RowMarker = EncodeContainerMarker(BufBank, 1, 0, 0);
constexpr uint32 IntAtMarker = EncodeContainerMarker(ScalarBank, 1, ScalarBank, 1);
constexpr uint32 RowAtMarker = EncodeContainerMarker(BufBank, 1, ScalarBank, 1);

// 레지스터다. Zero·One은 원소 번호, Value는 쓸 값(9)이다.
constexpr uint32 Zero = 0;
constexpr uint32 One = 1;
constexpr uint32 Value = 2;
constexpr uint32 Spare = 3;
constexpr uint32 Grid = 0;
constexpr uint32 Row = 1;
constexpr uint32 Copy = 2;
// 호출 창의 첫 자리다.
constexpr uint32 WindowNumber = 4;
constexpr uint32 WindowList = 3;

void EmitWithMarker(Assembler& assembler, Opcode op, uint32 a, uint32 b, uint32 c,
                    uint32 marker) noexcept {
    assembler.Emit(EncodeABC(op, a, b, c));
    assembler.Emit(EncodeAx(Opcode::Extra, marker));
}

// 함수: grid = [[5, 6], [7]], row = grid[0], row[0] = 9를 한 뒤 between을 넣고 grid[0] = row로
// 되쓴다. 레지스터 returned를 돌려준다.
uint32 BuildWriteBack(Assembler& assembler, void (*between)(Assembler& assembler) noexcept,
                      uint32 returned) noexcept {
    Shape shape;
    shape.registers[0] = 4;
    shape.frame[0] = 6;
    shape.registers[2] = 3;
    shape.frame[2] = 4;
    shape.returnBank = 2;
    shape.returnSlots = 1;
    const uint32 list = assembler.Ref(BytecodeRefKind::Type, "Array");
    const uint32 function = assembler.Begin("WriteBack", shape);
    const auto number = [&](uint32 at, int32 value) noexcept {
        assembler.Emit(EncodeAsBx(Opcode::LoadI, at, value));
    };
    assembler.Emit(EncodeABx(Opcode::NewA, Grid, list));
    assembler.Emit(EncodeABx(Opcode::NewA, Row, list));
    for (int32 value = 5; value < 7; ++value) {
        number(Spare, value);
        EmitWithMarker(assembler, Opcode::Append, Row, Spare, 0, IntMarker);
    }

    EmitWithMarker(assembler, Opcode::Append, Grid, Row, 0, RowMarker);
    assembler.Emit(EncodeABx(Opcode::NewA, Row, list));
    number(Spare, 7);
    EmitWithMarker(assembler, Opcode::Append, Row, Spare, 0, IntMarker);
    EmitWithMarker(assembler, Opcode::Append, Grid, Row, 0, RowMarker);
    number(Zero, 0);
    number(One, 1);
    number(Value, 9);
    number(Spare, 0);
    EmitWithMarker(assembler, Opcode::GetE, Row, Grid, Zero, RowAtMarker);
    EmitWithMarker(assembler, Opcode::SetE, Row, Zero, Value, IntAtMarker);
    between(assembler);
    assembler.Emit(EncodeABC(Opcode::Ret, returned, 1, 2));
    assembler.End();
    return function;
}

void WriteBack(Assembler& assembler) noexcept {
    EmitWithMarker(assembler, Opcode::SetE, Grid, Zero, Row, RowAtMarker);
}

const VmBuffer* Child(const VmBuffer* list, uint32 at) noexcept {
    return reinterpret_cast<const VmBuffer*>(static_cast<usize>(VmContainerElement(list, at)[0]));
}

// list가 정수 두 개의 목록인지다.
bool Holds(const VmBuffer* list, uint64 first, uint64 second) noexcept {
    return list != nullptr && list->count == 2 && VmContainerElement(list, 0)[0] == first &&
           VmContainerElement(list, 1)[0] == second;
}

struct Result final {
    uint64 copies = 0;
    VmOutcome outcome = VmOutcome::Returned;
    bool row = false;     // 돌려준 목록의 [0]이 [9, 6]
    bool initial = false; // 돌려준 목록의 [0]이 [5, 6]
};

Result Check(void (*between)(Assembler& assembler) noexcept, uint32 returned = Grid,
             uint64 instructions = VmLimits().instructions) noexcept {
    SystemAllocator allocator;
    Result result;
    {
        Assembler assembler(allocator);
        const uint32 function = BuildWriteBack(assembler, between, returned);
        if (!Verify(assembler)) {
            return result;
        }

        VmExecution execution(allocator);
        VmLimits limits;
        limits.instructions = instructions;
        const Outcome outcome = Run(execution, assembler.Linked(), function, {}, {}, limits);
        result.copies = execution.CopiedContainers();
        result.outcome = outcome.outcome;
        if (outcome.outcome == VmOutcome::Returned) {
            const VmBuffer* list = execution.ReturnedBuffers()[0];
            result.row = Holds(Child(list, 0), 9, 6);
            result.initial = Holds(Child(list, 0), 5, 6);
        }

        execution.ReleaseReturned();
        CHECK(execution.LiveBuffers() == 0);
        CHECK(execution.LiveBytes() == 0);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
    return result;
}

} // namespace

TEST(SparksVmInPlace_WriteBackSkipsTheCopy) {
    Result result = Check(WriteBack);
    CHECK(result.copies == 0);
    CHECK(result.row);

    // 고친 목록을 다른 레지스터로 옮겨 되써도 같다.
    result = Check([](Assembler& at) noexcept {
        at.Emit(EncodeABC(Opcode::MovB, Copy, Row, 0));
        at.Emit(EncodeABC(Opcode::LoadNullB, Row, 0, 0));
        at.Emit(EncodeABC(Opcode::MovS, Spare, Value, 0));
        EmitWithMarker(at, Opcode::SetE, Grid, Zero, Copy, RowAtMarker);
    });
    CHECK(result.copies == 0);
    CHECK(result.row);
}

TEST(SparksVmInPlace_OuterCopiedInBetweenStaysApart) {
    // 사이에서 바깥을 복사하면 그 사본은 고치기 전 값을 보여야 한다.
    const auto between = [](Assembler& at) noexcept {
        at.Emit(EncodeABC(Opcode::MovB, Copy, Grid, 0));
        WriteBack(at);
    };
    Result result = Check(between, Copy);
    CHECK(result.copies == 2); // 안쪽과 바깥
    CHECK(result.initial);
    result = Check(between, Grid);
    CHECK(result.row);
}

TEST(SparksVmInPlace_OtherPlacesAreNotWriteBacks) {
    // 다른 원소에 쓰면 원래 원소는 그대로다.
    Result result = Check([](Assembler& at) noexcept {
        EmitWithMarker(at, Opcode::SetE, Grid, One, Row, RowAtMarker);
    });
    CHECK(result.copies == 1);
    CHECK(result.initial);

    // key 레지스터가 사이에서 바뀐다.
    result = Check([](Assembler& at) noexcept {
        at.Emit(EncodeABC(Opcode::MovS, Zero, One, 0));
        WriteBack(at);
    });
    CHECK(result.copies == 1);
    CHECK(result.initial);

    // 고친 값을 되쓰지 않고 놓는다.
    result =
        Check([](Assembler& at) noexcept { at.Emit(EncodeABC(Opcode::LoadNullB, Row, 0, 0)); });
    CHECK(result.copies == 1);
    CHECK(result.initial);

    // 놓은 자리를 되쓴다(없음을 쓴다).
    result = Check([](Assembler& at) noexcept {
        at.Emit(EncodeABC(Opcode::LoadNullB, Row, 0, 0));
        WriteBack(at);
    });
    CHECK(result.copies == 1);

    // 되쓰지 않고 돌아간다.
    result = Check([](Assembler&) noexcept {});
    CHECK(result.copies == 1);
    CHECK(result.initial);
}

TEST(SparksVmInPlace_UnknownInstructionsStopTheSearch) {
    // 값을 바꾸지 않아도 모르는 명령이면 복제한다.
    Result result = Check([](Assembler& at) noexcept {
        at.Emit(EncodeAsBx(Opcode::LoadI, Spare, 3));
        WriteBack(at);
    });
    CHECK(result.copies == 1);
    CHECK(result.row);

    // 명령 32개를 읽어도 끝나지 않으면 복제한다.
    const auto far = [](Assembler& at, uint32 moves) noexcept {
        for (uint32 count = 0; count < moves; ++count) {
            at.Emit(EncodeABC(Opcode::MovS, Spare, Value, 0));
        }

        WriteBack(at);
    };
    static constexpr auto Far = far;
    result = Check([](Assembler& at) noexcept { Far(at, 31); });
    CHECK(result.copies == 0);
    CHECK(result.row);
    result = Check([](Assembler& at) noexcept { Far(at, 32); });
    CHECK(result.copies == 1);
    CHECK(result.row);
}

TEST(SparksVmInPlace_FailingWriteBackIsNotPromised) {
    // 되쓰는 명령의 마커가 틀리면 그 명령이 fault를 낸다. 고치는 명령은 미리 복제한다.
    const Result result = Check([](Assembler& at) noexcept {
        EmitWithMarker(at, Opcode::SetE, Grid, Zero, Value, IntAtMarker);
    });
    CHECK(result.copies == 1);
    CHECK(result.outcome == VmOutcome::Faulted);
}

TEST(SparksVmInPlace_BudgetMustReachTheWriteBack) {
    // 되쓰기까지 예산이 남지 않으면 복제한 뒤 멈춘다. 예산을 하나씩 늘리면 복제 0·1·0번 차례다.
    uint32 refused = 0;
    for (uint64 instructions = 1; instructions < 64; ++instructions) {
        const Result result = Check(
            [](Assembler& at) noexcept {
                for (uint32 count = 0; count < 5; ++count) {
                    at.Emit(EncodeABC(Opcode::MovS, Spare, Value, 0));
                }

                WriteBack(at);
            },
            Grid, instructions);
        refused += static_cast<uint32>(result.copies);
        if (result.outcome == VmOutcome::Returned) {
            CHECK(result.copies == 0);
            CHECK(result.row);
            break;
        }
    }

    CHECK(refused == 6);
}

TEST(SparksVmInPlace_OtherStructFieldIsNotAWriteBack) {
    // pair.First를 고쳐 같은 struct의 written번 필드에 쓴다. 다른 필드에 쓰면 First는 그대로다.
    for (uint32 written = 0; written < 2; ++written) {
        SystemAllocator allocator;
        Assembler assembler(allocator);
        const StringView names[] = {"First", "Second"};
        const uint8 banks[] = {BufBank, BufBank};
        const uint8 slots[] = {1, 1};
        const uint32 pair = assembler.StructRef("Pair", names, banks, slots);
        const uint32 fields[] = {assembler.FieldRef(pair, 0), assembler.FieldRef(pair, 1)};
        const uint32 list = assembler.Ref(BytecodeRefKind::Type, "Array");
        Shape shape;
        shape.registers[0] = 2;
        shape.frame[0] = 2;
        shape.registers[2] = 2;
        shape.frame[2] = 2;
        shape.returnBank = 2;
        shape.returnSlots = 1;
        // b0 = pair, b1 = 목록이다.
        const uint32 function = assembler.Begin("Fields", shape);
        assembler.Emit(EncodeABx(Opcode::NewS, 0, pair));
        assembler.Emit(EncodeABx(Opcode::NewA, 1, list));
        assembler.Emit(EncodeAsBx(Opcode::LoadI, 0, 0));
        assembler.Emit(EncodeAsBx(Opcode::LoadI, 1, 5));
        EmitWithMarker(assembler, Opcode::Append, 1, 1, 0, IntMarker);
        EmitWithMarker(assembler, Opcode::SetSFB, 0, 1, 1, fields[0]);
        assembler.Emit(EncodeABC(Opcode::LoadNullB, 1, 0, 0));
        EmitWithMarker(assembler, Opcode::GetSFB, 1, 0, 1, fields[0]);
        assembler.Emit(EncodeAsBx(Opcode::LoadI, 1, 9));
        EmitWithMarker(assembler, Opcode::SetE, 1, 0, 1, IntAtMarker);
        EmitWithMarker(assembler, Opcode::SetSFB, 0, 1, 1, fields[written]);
        assembler.Emit(EncodeABC(Opcode::Ret, 0, 1, 2));
        assembler.End();
        REQUIRE(Verify(assembler));
        VmExecution execution(allocator);
        REQUIRE(Run(execution, assembler.Linked(), function, {}).outcome == VmOutcome::Returned);
        CHECK(execution.CopiedContainers() == written);
        const VmBuffer* made = execution.ReturnedBuffers()[0];
        const uint64* values = reinterpret_cast<const uint64*>(made->Bytes());
        const VmBuffer* first = reinterpret_cast<const VmBuffer*>(static_cast<usize>(values[0]));
        CHECK(VmContainerElement(first, 0)[0] == (written == 0 ? 9u : 5u));
        execution.ReleaseReturned();
        CHECK(execution.LiveBuffers() == 0);
    }
}

TEST(SparksVmInPlace_ListKeyIsNotAWriteBack) {
    // key 자리의 버퍼는 문자열만 믿는다. map = [text: [5]] 또는 [[7]: [5]]에서 꺼낸 목록을 고쳐
    // 되쓴다.
    constexpr uint32 Map = 0;
    constexpr uint32 Key = 1;
    constexpr uint32 Held = 2;
    constexpr uint32 AtMarker = EncodeContainerMarker(BufBank, 1, BufBank, 1);
    for (uint32 listKey = 0; listKey < 2; ++listKey) {
        SystemAllocator allocator;
        Assembler assembler(allocator);
        const uint32 list = assembler.Ref(BytecodeRefKind::Type, "Array");
        const uint32 map = assembler.Ref(BytecodeRefKind::Type, "Map");
        Shape shape;
        shape.registers[0] = 2;
        shape.frame[0] = 2;
        shape.registers[2] = 3;
        shape.frame[2] = 3;
        shape.returnBank = 2;
        shape.returnSlots = 1;
        const uint32 function = assembler.Begin("ListKey", shape);
        const auto number = [&](uint32 at, int32 value) noexcept {
            assembler.Emit(EncodeAsBx(Opcode::LoadI, at, value));
        };
        assembler.Emit(EncodeABx(Opcode::NewM, Map, map));
        if (listKey != 0) {
            number(0, 7);
            assembler.Emit(EncodeABx(Opcode::NewA, Key, list));
            EmitWithMarker(assembler, Opcode::Append, Key, 0, 0, IntMarker);
        } else {
            assembler.Emit(EncodeABx(Opcode::LoadStr, Key, assembler.String("k")));
        }

        assembler.Emit(EncodeABx(Opcode::NewA, Held, list));
        number(0, 5);
        EmitWithMarker(assembler, Opcode::Append, Held, 0, 0, IntMarker);
        EmitWithMarker(assembler, Opcode::SetE, Map, Key, Held, AtMarker);
        EmitWithMarker(assembler, Opcode::GetE, Held, Map, Key, AtMarker);
        number(0, 0);
        number(1, 9);
        EmitWithMarker(assembler, Opcode::SetE, Held, 0, 1, IntAtMarker);
        EmitWithMarker(assembler, Opcode::SetE, Map, Key, Held, AtMarker);
        EmitWithMarker(assembler, Opcode::GetE, Held, Map, Key, AtMarker);
        assembler.Emit(EncodeABC(Opcode::Ret, Held, 1, 2));
        assembler.End();
        REQUIRE(Verify(assembler));
        VmExecution execution(allocator);
        REQUIRE(Run(execution, assembler.Linked(), function, {}).outcome == VmOutcome::Returned);
        CHECK(execution.CopiedContainers() == listKey);
        CHECK(VmContainerElement(execution.ReturnedBuffers()[0], 0)[0] == 9);
        execution.ReleaseReturned();
        CHECK(execution.LiveBuffers() == 0);
    }
}

TEST(SparksVmInPlace_CallResultIsNotAKnownKey) {
    // 언어 함수는 결과를 호출 창에 쓴다. 창에 있던 값은 되쓰기의 key로 믿을 수 없다. key로 쓰는
    // 창의 자리에 결과 true(1)가 들어와 다른 원소를 가리키는 경우다.
    SystemAllocator allocator;
    {
        Assembler assembler(allocator);
        const uint32 function = BuildWriteBack(
            assembler,
            [](Assembler& at) noexcept {
                // grid[0]을 [0, 6]으로 바꾼 뒤 창에서 Array.Remove(grid[0], 0)을 부른다.
                EmitWithMarker(at, Opcode::SetE, Row, Zero, Zero, IntAtMarker);
                WriteBack(at);
                at.Emit(EncodeABC(Opcode::LoadNullB, Row, 0, 0));
                EmitWithMarker(at, Opcode::GetE, WindowList, Grid, Zero, RowAtMarker);
                at.Emit(EncodeABC(Opcode::MovS, WindowNumber, Zero, 0));
                const uint32 remove = at.Ref(BytecodeRefKind::LanguageFunction, "Array.Remove");
                at.module.refs[remove].arguments = at.String("A<i64>,i64>b");
                at.Emit(EncodeABx(Opcode::CallL, 0, remove));
                EmitWithMarker(at, Opcode::SetE, Grid, WindowNumber, WindowList, RowAtMarker);
            },
            Grid);
        REQUIRE(Verify(assembler));
        VmExecution execution(allocator);
        REQUIRE(Run(execution, assembler.Linked(), function, {}).outcome == VmOutcome::Returned);
        CHECK(execution.CopiedContainers() == 2); // row[0] = 9의 것과 Remove의 것
        const VmBuffer* grid = execution.ReturnedBuffers()[0];
        CHECK(Holds(Child(grid, 0), 0, 6));
        CHECK(Child(grid, 1)->count == 1);
        CHECK(VmContainerElement(Child(grid, 1), 0)[0] == 6);
        execution.ReleaseReturned();
        CHECK(execution.LiveBuffers() == 0);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace sparks_vm_in_place_tests_file
