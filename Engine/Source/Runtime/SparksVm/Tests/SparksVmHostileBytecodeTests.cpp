#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <SparksVm/VmSession.h>
#include <TestSupport/Test.h>

#include "VmTestSupport.h"

// 컴파일러는 내지 않지만 손상된 `.sparkc`에는 있을 수 있는 모듈의 시험이다(Docs/Design/
// SparksRelease.ko.md 7.8절). bytecode fuzz가 찾은 틈마다 하나씩, 검증이 거부하거나 실행이 fault로
// 끝나 host가 무너지지 않는지 본다.
using namespace rocks;
using namespace rocks::sparks;
namespace sparks_vm_hostile_bytecode_tests_file {

using namespace rocks::sparks::vm_test_support;

namespace {

constexpr uint32 BufBank = 2;
constexpr uint32 BankCount = 3;
constexpr uint64 BoxHandle = 0x10;

// BoxHandle만 살아 있는 host다. 엔진 호출은 없다.
class BoxHost final : public VmHost {
public:
    Result<VmHostBinding> Bind(const VmBindRequest& request,
                               StringBuilderBase& reason) noexcept override {
        reason.AppendFormat("unexpected host reference '{}'", request.name);
        return Result<VmHostBinding>::Failure(ErrorCode::NotFound);
    }

    bool IsAlive(uint64 handle) noexcept override {
        return handle == BoxHandle;
    }

    void ReleaseHeld(uint64) noexcept override {
    }

    LoadState WatchLoad(uint64, bool, VmLoadOutcome&) noexcept override {
        return LoadState::NotRequest;
    }

    VmFaultKind GetContext(VmHostCall&) noexcept override {
        return VmFaultKind::ContractViolation;
    }

    VmFaultKind GetField(VmHostCall&, uint64) noexcept override {
        return VmFaultKind::ContractViolation;
    }

    VmFaultKind SetField(VmHostCall&, uint64) noexcept override {
        return VmFaultKind::ContractViolation;
    }

    VmFaultKind CallNative(VmHostCall&) noexcept override {
        return VmFaultKind::ContractViolation;
    }

    VmFaultKind MakeLiteral(VmHostCall&) noexcept override {
        return VmFaultKind::ContractViolation;
    }
};

// Buf 레지스터 둘과 반환 Buf 하나인 frame이다.
Shape BufferShape() noexcept {
    Shape shape;
    shape.registers[2] = 2;
    shape.frame[2] = 2;
    shape.returnBank = 2;
    shape.returnSlots = 1;
    return shape;
}

// word와 marker(EXTRA) 하나로 b0을 바꾸는 함수의 검증 결과다. b0·b1은 빈 컨테이너다.
BytecodeLoadError VerifyStore(uint32 word, uint32 marker) noexcept {
    SystemAllocator allocator;
    Assembler assembler(allocator);
    const uint32 type = assembler.Ref(BytecodeRefKind::Type, "Map");
    assembler.Begin("Store", BufferShape());
    assembler.Emit(EncodeABx(Opcode::NewM, 0, type));
    assembler.Emit(EncodeABx(Opcode::NewM, 1, type));
    assembler.Emit(word);
    assembler.Emit(EncodeAx(Opcode::Extra, marker));
    assembler.Emit(EncodeABC(Opcode::Ret, 0, 1, 2));
    assembler.End();
    return VerifyBytecode(assembler.module).error;
}

// 빈 배열을 depth번 새 배열에 담아 돌려주는 함수다.
void BuildNest(Assembler& assembler, uint32 depth) noexcept {
    const uint32 type = assembler.Ref(BytecodeRefKind::Type, "Array");
    assembler.Begin("Nest", BufferShape());
    assembler.Emit(EncodeABx(Opcode::NewA, 0, type));
    for (uint32 level = 0; level < depth; ++level) {
        assembler.Emit(EncodeABx(Opcode::NewA, 1, type));
        assembler.Emit(EncodeABC(Opcode::Append, 1, 0, 0));
        assembler.Emit(EncodeAx(Opcode::Extra, EncodeContainerMarker(BufBank, 1, 0, 0)));
        assembler.Emit(EncodeABC(Opcode::MovB, 0, 1, 0));
    }

    assembler.Emit(EncodeABC(Opcode::Ret, 0, 1, 2));
    assembler.End();
}

// 원소가 있는 것처럼 보이는(count가 0이 아닌) 버퍼다.
enum class CountedBuffer : uint8 {
    String,
    Struct,
    Result,
    Array,
    Map,
    Set
};

// source 버퍼를 b0에 만들고 op(GETKEY·GETVAL)로 0번 항목을 bank 레지스터에 읽는 함수다. 원소와 값은
// 정수 1이다.
void BuildEntryRead(Assembler& assembler, CountedBuffer source, Opcode op, uint32 bank) noexcept {
    const StringView names[] = {"Value"};
    const uint8 banks[] = {0};
    const uint8 slots[] = {1};
    const uint32 structure = assembler.StructRef("Boxed", names, banks, slots);
    const uint32 type = assembler.Ref(BytecodeRefKind::Type, "Container");
    const uint32 element = EncodeContainerMarker(0, 1, 0, 0);
    Shape shape = BufferShape();
    shape.registers[0] = 3;
    shape.frame[0] = 3;
    shape.registers[1] = 1;
    shape.frame[1] = 1;
    assembler.Begin("Read", shape);
    assembler.Emit(EncodeAsBx(Opcode::LoadI, 0, 0));
    assembler.Emit(EncodeAsBx(Opcode::LoadI, 1, 1));
    switch (source) {
    case CountedBuffer::String:
        assembler.Emit(EncodeABx(Opcode::LoadStr, 0, assembler.String("eight by")));
        break;
    case CountedBuffer::Struct:
        assembler.Emit(EncodeABx(Opcode::NewS, 0, structure));
        assembler.Emit(EncodeABC(Opcode::SetSFS, 0, 1, 1));
        assembler.Emit(EncodeAx(Opcode::Extra, assembler.FieldRef(structure, 0)));
        break;
    case CountedBuffer::Result:
        assembler.Emit(EncodeABC(Opcode::Err, 0, 1, 0));
        break;
    case CountedBuffer::Array:
    case CountedBuffer::Set:
        assembler.Emit(
            EncodeABx(source == CountedBuffer::Array ? Opcode::NewA : Opcode::NewSet, 0, type));
        assembler.Emit(EncodeABC(Opcode::Append, 0, 1, 0));
        assembler.Emit(EncodeAx(Opcode::Extra, element));
        break;
    case CountedBuffer::Map:
        assembler.Emit(EncodeABx(Opcode::NewM, 0, type));
        assembler.Emit(EncodeABC(Opcode::Put, 0, 1, 1));
        assembler.Emit(EncodeAx(Opcode::Extra, EncodeContainerMarker(0, 1, 0, 1)));
        break;
    }

    // 결과 자리는 s2, r0, b1이다.
    const uint32 results[BankCount] = {2, 0, 1};
    assembler.Emit(EncodeABC(op, results[bank], 0, 0));
    assembler.Emit(EncodeAx(Opcode::Extra, EncodeContainerMarker(bank, 1, 0, 0)));
    assembler.Emit(EncodeABC(Opcode::Ret, 0, 1, 2));
    assembler.End();
}

// 필드 하나(Count)인 클래스 Box와 그 `$init`이다. body가 `$init`의 명령을 낸다(self는 r0, 호출 창은
// r1). 첫 함수 Work는 this만 받고 할 일이 없다.
template <class Body>
void BuildInitialized(Assembler& assembler, Body body) noexcept {
    Shape work;
    work.registers[1] = 1;
    work.frame[1] = 1;
    work.parameters[1] = 1;
    assembler.Begin("Work", work);
    assembler.Emit(EncodeABC(Opcode::Ret, 0, 0, 0));
    assembler.End();
    BytecodeTypeField count;
    count.name = assembler.String("Count");
    count.bank = static_cast<uint8>(BytecodeBank::Scalar);
    count.slots = 1;
    count.type = assembler.String("int");
    count.shape = count.type;
    CHECK(assembler.module.classFields.TryPushBack(count));
    Shape shape;
    shape.registers[1] = 1;
    shape.frame[1] = 2;
    shape.parameters[1] = 1;
    BytecodeClass box;
    box.name = assembler.String("Box");
    box.fieldCount = 1;
    box.slots[static_cast<uint32>(BytecodeBank::Scalar)] = 1;
    box.initializer = assembler.Begin("Box.$init", shape);
    body();
    assembler.Emit(EncodeABC(Opcode::Ret, 0, 0, 0));
    assembler.End();
    CHECK(assembler.module.classes.TryPushBack(box));
    CHECK(assembler.Verified());
}

} // namespace

TEST(SparksVmHostile_StringsMustBeUtf8) {
    SystemAllocator allocator;
    Assembler assembler(allocator);
    assembler.Begin("F", Shape());
    assembler.Emit(EncodeABC(Opcode::Ret, 0, 0, 0));
    assembler.End();
    static_cast<void>(assembler.String("\xEA\xB0\x80"));
    CHECK(assembler.Verified());
    // 이어지는 byte가 모자란 글자다.
    static_cast<void>(assembler.String("\xEA\xB0"));
    CHECK(VerifyBytecode(assembler.module).error == BytecodeLoadError::BadTable);
}

TEST(SparksVmHostile_UnusedOperandsAreZero) {
    // NEG는 C를 읽지 않는다. 0이 아니면 frame 밖 레지스터를 가리킬 수 있어 거부한다.
    for (const uint32 unused : {0u, 1u, 255u}) {
        SystemAllocator allocator;
        Assembler assembler(allocator);
        assembler.Begin("Negate", BinaryShape());
        assembler.Emit(EncodeABC(Opcode::NegI64, 2, 0, unused));
        assembler.Emit(EncodeABC(Opcode::Ret, 2, 1, 0));
        assembler.End();
        CHECK(VerifyBytecode(assembler.module).error ==
              (unused == 0 ? BytecodeLoadError::None : BytecodeLoadError::BadOperand));
    }
}

TEST(SparksVmHostile_ContainersCannotHoldThemselves) {
    const uint32 element = EncodeContainerMarker(BufBank, 1, 0, 0);
    const uint32 entry = EncodeContainerMarker(BufBank, 1, BufBank, 1);
    CHECK(VerifyStore(EncodeABC(Opcode::Append, 0, 1, 0), element) == BytecodeLoadError::None);
    CHECK(VerifyStore(EncodeABC(Opcode::Append, 0, 0, 0), element) ==
          BytecodeLoadError::BadOperand);
    for (const Opcode store : {Opcode::Put, Opcode::SetE}) {
        CHECK(VerifyStore(EncodeABC(store, 0, 1, 1), entry) == BytecodeLoadError::None);
        CHECK(VerifyStore(EncodeABC(store, 0, 1, 0), entry) == BytecodeLoadError::BadOperand);
        CHECK(VerifyStore(EncodeABC(store, 0, 0, 1), entry) == BytecodeLoadError::BadOperand);
    }

    SystemAllocator allocator;
    Assembler assembler(allocator);
    const StringView names[] = {"Inner"};
    const uint8 banks[] = {BufBank};
    const uint8 slots[] = {1};
    const uint32 type = assembler.StructRef("Holder", names, banks, slots);
    assembler.Begin("Store", BufferShape());
    assembler.Emit(EncodeABx(Opcode::NewS, 0, type));
    assembler.Emit(EncodeABC(Opcode::SetSFB, 0, 0, 1));
    assembler.Emit(EncodeAx(Opcode::Extra, assembler.FieldRef(type, 0)));
    assembler.Emit(EncodeABC(Opcode::Ret, 0, 1, 2));
    assembler.End();
    CHECK(VerifyBytecode(assembler.module).error == BytecodeLoadError::BadOperand);
}

TEST(SparksVmHostile_OnlyContainersHaveEntries) {
    // GETKEY·GETVAL은 컨테이너의 원소만 읽는다. 문자열·struct·Result의 byte를 원소로 읽으면 정수가
    // 버퍼 포인터가 된다. 컨테이너에서는 종류와 원소의 bank가 모두 맞는 짝만 읽힌다.
    for (const CountedBuffer source :
         {CountedBuffer::String, CountedBuffer::Struct, CountedBuffer::Result, CountedBuffer::Array,
          CountedBuffer::Map, CountedBuffer::Set}) {
        for (const Opcode op : {Opcode::GetKey, Opcode::GetVal}) {
            const bool readable =
                source == CountedBuffer::Map ||
                source == (op == Opcode::GetKey ? CountedBuffer::Set : CountedBuffer::Array);
            for (uint32 bank = 0; bank < BankCount; ++bank) {
                SystemAllocator allocator;
                Assembler assembler(allocator);
                BuildEntryRead(assembler, source, op, bank);
                REQUIRE(Verify(assembler));
                VmExecution execution(allocator);
                const Outcome outcome = Run(execution, assembler.Linked(), 0, Span<const uint64>());
                if (readable && bank == 0) {
                    CHECK(outcome.outcome == VmOutcome::Returned);
                } else {
                    CHECK(Faults(outcome, VmFaultKind::ContractViolation));
                }

                execution.ReleaseReturned();
                CHECK(execution.LiveBuffers() == 0);
            }
        }
    }
}

TEST(SparksVmHostile_NestingHasALimit) {
    // 겹이 깊은 값은 비교하거나 참조를 세는 재귀가 스택을 다 쓰므로 상한에서 fault로 끝난다.
    for (const uint32 depth : {uint32(MaxBufferDepth), MaxBufferDepth + 1u}) {
        SystemAllocator allocator;
        Assembler assembler(allocator);
        BuildNest(assembler, depth);
        REQUIRE(Verify(assembler));
        VmExecution execution(allocator);
        const Outcome outcome = Run(execution, assembler.Linked(), 0, Span<const uint64>());
        if (depth <= MaxBufferDepth) {
            CHECK(outcome.outcome == VmOutcome::Returned);
            CHECK(execution.LiveBuffers() == depth + 1);
        } else {
            CHECK(Faults(outcome, VmFaultKind::ContractViolation));
        }

        execution.ReleaseReturned();
        CHECK(execution.LiveBuffers() == 0);
        CHECK(execution.LiveBytes() == 0);
    }
}

TEST(SparksVmHostile_ReloadInitializersLeaveNothingBehind) {
    // 새 `$init`이 실행을 떼어 내거나 대기를 만들면 그 reload는 거부되고 session은 그대로다.
    for (const bool waits : {false, true}) {
        SystemAllocator allocator;
        Assembler before(allocator);
        Assembler after(allocator);
        BuildInitialized(before, []() noexcept {});
        BoxHost host;
        BytecodeRef next;
        next.kind = waits ? BytecodeRefKind::LanguageFunction : BytecodeRefKind::Function;
        next.name = after.String(waits ? "NextTick" : "Work");
        next.arguments = waits ? after.String(">w") : NoBytecodeIndex;
        next.detail = waits ? NoBytecodeIndex : 0;
        REQUIRE(after.module.refs.TryPushBack(next));
        BuildInitialized(after, [&]() noexcept {
            after.Emit(EncodeABC(Opcode::MovR, 1, 0, 0));
            after.Emit(EncodeABx(waits ? Opcode::CallL : Opcode::CallD, 0, 0));
        });
        static_cast<void>(before.Linked(&host));
        static_cast<void>(after.Linked(&host));
        VmSession session(allocator, &host);
        REQUIRE(session.AddModule(before.linked));
        VmCallResult init;
        REQUIRE(session.CreateInstance(BoxHandle, before.linked, 0, init));
        VmReloadPlan plan(allocator);
        StringBuilder<256> reason(allocator);
        const VmReloadModule pairs[] = {{&before.linked, &after.linked}};
        REQUIRE(session.PlanReload(pairs, VmReloadExecutions::Cancel, plan, reason));
        auto applied = session.ApplyReload(plan);
        CHECK(!applied && applied.Error() == ErrorCode::InvalidArgument);
        CHECK(session.LaunchCount() == 0);
        CHECK(session.WaitCount() == 0);
        CHECK(session.SuspendedCount() == 0);
        CHECK(session.References(before.linked) && !session.References(after.linked));
        session.DetachAll();
    }
}

} // namespace sparks_vm_hostile_bytecode_tests_file
