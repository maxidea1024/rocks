#include <Core/Memory/SystemAllocator.h>
#include <SparksVm/VmBuffer.h>
#include <TestSupport/Test.h>

#include "VmTestSupport.h"

// host 언어 함수 시험이다(Docs/Design/ScriptRuntime/18-EI5a.ko.md 22절 a-D2·a-D3): 링크가
// `Deferred` 표의 언어 함수를 host에 묶고(이름·서술자 전달, 거부 사유), 창 부족을 거부하며,
// `CALLL`이 `CallNative`로 간다(값을 바꾸는 메서드는 수신자 창 0번으로 돌려받는다). host가 없으면
// 묶지 않고 부르면 ContractViolation이다. `NewTagSet`은 정규형만 받는다. 언어 함수 묶기 요청은 첫
// 타입 인자(보조 번호의 Type 참조)의 안정 ID를 싣는다(21-EI5d 25.12절 d5-D1).
using namespace rocks;
using namespace rocks::sparks;
namespace sparks_vm_host_language_tests_file {

using namespace rocks::sparks::vm_test_support;

namespace {

constexpr uint64 FindBinding = 3;
constexpr uint64 AddBinding = 4;
constexpr uint64 SettingsBinding = 5;
constexpr uint64 FoundTag = 7;
constexpr usize MaxMergedTags = 8;

// `Tag.Find`(`s>?<n>` — "A"면 FoundTag)와 `TagSet.Add`(`zb1,n>void` — 새 집합)를 묶는 host다. 그 밖
// 이름·서술자는 사유와 함께 거부한다.
class LanguageHost final : public VmHost {
public:
    Result<VmHostBinding> Bind(const VmBindRequest& request,
                               StringBuilderBase& reason) noexcept override {
        const bool find = request.name == "Tag.Find" && request.descriptor == "s>?<n>";
        const bool add = request.name == "TagSet.Add" && request.descriptor == "zb1,n>void";
        // 타입 인자의 Type 참조는 그대로 묶는다(이름만 본다 — 배치 없음).
        if (request.kind == BytecodeRefKind::Type && request.name == "Rules") {
            return Result<VmHostBinding>::Success(VmHostBinding());
        }

        if (request.kind == BytecodeRefKind::LanguageFunction &&
            request.name.StartsWith("Settings.Get")) {
            typeArgument = request.typeArgument;
            typeArgumentId = request.typeArgumentId;
            VmHostBinding binding;
            binding.id = SettingsBinding;
            return Result<VmHostBinding>::Success(binding);
        }

        if (request.kind == BytecodeRefKind::LanguageFunction && (find || add)) {
            VmHostBinding binding;
            binding.id = find ? FindBinding : AddBinding;
            ++binds;
            return Result<VmHostBinding>::Success(binding);
        }

        reason.AppendFormat("no host function '{}'", request.name);
        return Result<VmHostBinding>::Failure(ErrorCode::NotFound);
    }

    bool IsAlive(uint64) noexcept override {
        return false;
    }

    void ReleaseHeld(uint64) noexcept override {
    }

    uint64 StartLoad(uint64, uint64) noexcept override {
        return 0;
    }

    LoadState WatchLoad(uint64, bool, uint64&, uint64&) noexcept override {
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

    VmFaultKind CallNative(VmHostCall& call) noexcept override {
        ++calls;
        if (call.Binding() == FindBinding) {
            if (call.Buffers().Size() < 1 || call.Scalars().Size() < 2) {
                return VmFaultKind::ContractViolation;
            }

            const bool found = VmStringOf(call.Buffers()[0]) == "A";
            call.Scalars()[0] = found ? 1 : 0;
            call.Scalars()[1] = found ? FoundTag : 0;
            return VmFaultKind::None;
        }

        if (call.Binding() != AddBinding || call.Buffers().Size() < 1 ||
            call.Scalars().Size() < 1) {
            return VmFaultKind::ContractViolation;
        }

        // 수신자(Buf 창 0번)에 Scalar 0번 태그를 정렬 자리에 넣은 새 집합이다.
        const uint64 added = call.Scalars()[0];
        const Span<const uint64> tags = VmTagSetTags(call.Buffers()[0]);
        if (tags.Size() >= MaxMergedTags) {
            return VmFaultKind::ContractViolation;
        }

        uint64 merged[MaxMergedTags] = {};
        usize count = 0;
        bool placed = false;
        for (const uint64 tag : tags) {
            if (!placed && added <= tag) {
                if (added < tag) {
                    merged[count++] = added;
                }

                placed = true;
            }

            merged[count++] = tag;
        }

        if (!placed) {
            merged[count++] = added;
        }

        auto made = call.Execution().NewTagSet(Span<const uint64>(merged, count));
        if (!made) {
            call.Fail(made.Error());
            return VmFaultKind::None;
        }

        return call.PutBuffer(0, made.Value()) ? VmFaultKind::None : VmFaultKind::ContractViolation;
    }

    VmFaultKind MakeLiteral(VmHostCall&) noexcept override {
        return VmFaultKind::ContractViolation;
    }

    uint32 binds = 0;
    uint32 calls = 0;
    // 마지막 `Settings.Get` 묶기 요청의 타입 인자다.
    StringView typeArgument;
    BytecodeStableId typeArgumentId;
};

uint32 LanguageRef(Assembler& assembler, StringView name, StringView descriptor) noexcept {
    const uint32 ref = assembler.Ref(BytecodeRefKind::LanguageFunction, name);
    assembler.module.refs[ref].arguments = assembler.String(descriptor);
    return ref;
}

// 0 Find(b0: string): `Tag.Find(b0)` → Scalar 2 slot(있음·번호). Scalar frame이 2보다 작으면
// 그만큼만 돌려준다(창 부족 링크 거부 시험 — verifier는 통과한다).
void EmitFind(Assembler& assembler, uint32 find, uint16 scalarFrame) noexcept {
    Shape shape;
    shape.registers[2] = 1;
    shape.frame[0] = scalarFrame;
    shape.frame[2] = 2;
    shape.parameters[2] = 1;
    shape.returnSlots = static_cast<uint8>(scalarFrame < 2 ? scalarFrame : 2);
    assembler.Begin(scalarFrame < 2 ? "Narrow" : "Find", shape);
    assembler.Emit(EncodeABC(Opcode::MovB, 1, 0, 0));
    assembler.Emit(EncodeABx(Opcode::CallL, 0, find));
    assembler.Emit(EncodeABC(Opcode::Ret, 0, shape.returnSlots, 0));
    assembler.End();
}

// 1 Add(s0: tag, b0: TagSet): `b0.Add(s0)` → 바뀐 집합(Buf 창 0번에서 돌려받는다).
void EmitAdd(Assembler& assembler, uint32 add) noexcept {
    Shape shape;
    shape.registers[0] = 1;
    shape.registers[2] = 1;
    shape.frame[0] = 2;
    shape.frame[2] = 2;
    shape.parameters[0] = 1;
    shape.parameters[2] = 1;
    shape.returnBank = 2;
    shape.returnSlots = 1;
    assembler.Begin("Add", shape);
    assembler.Emit(EncodeABC(Opcode::MovB, 1, 0, 0));
    assembler.Emit(EncodeABC(Opcode::MovS, 1, 0, 0));
    assembler.Emit(EncodeABx(Opcode::CallL, 0, add));
    assembler.Emit(EncodeABC(Opcode::MovB, 0, 1, 0));
    assembler.Emit(EncodeABC(Opcode::Ret, 0, 1, 2));
    assembler.End();
}

// function을 Scalar·Buf 인자로 부른다(결과는 실행의 반환 자리).
Result<VmCallResult> CallWith(VmExecution& execution, const VmLinkedModule& linked, uint32 function,
                              Span<const uint64> scalars, VmBuffer* buffer) noexcept {
    VmBuffer* const buffers[] = {buffer};
    return execution.Call(linked, function, scalars, {}, Span<VmBuffer* const>(buffers, 1));
}

} // namespace

// host가 묶은 언어 함수: 이름·서술자 전달, 결과 창, 값을 바꾸는 메서드의 수신자 창.
TEST(SparksVmHostLanguage_CallsHostFunctions) {
    SystemAllocator allocator;
    LanguageHost host;
    Assembler assembler(allocator);
    const uint32 find = LanguageRef(assembler, "Tag.Find", "s>?<n>");
    const uint32 add = LanguageRef(assembler, "TagSet.Add", "zb1,n>void");
    EmitFind(assembler, find, 2);
    EmitAdd(assembler, add);
    REQUIRE(assembler.Verified());
    const VmLinkedModule& linked = assembler.Linked(&host);
    CHECK(host.binds == 2);
    CHECK(linked.HostBinding(find).id == FindBinding);
    CHECK(linked.HostBinding(add).id == AddBinding);

    VmExecution execution(allocator);
    auto name = execution.NewString("A");
    REQUIRE(name);
    auto found = CallWith(execution, linked, 0, {}, name.Value());
    REQUIRE(found);
    CHECK(found.Value().outcome == VmOutcome::Returned);
    REQUIRE(execution.ReturnedSlots().Size() == 2);
    CHECK(execution.ReturnedSlots()[0] == 1);
    CHECK(execution.ReturnedSlots()[1] == FoundTag);
    execution.Release(name.Value());

    auto other = execution.NewString("B");
    REQUIRE(other);
    auto missing = CallWith(execution, linked, 0, {}, other.Value());
    REQUIRE(missing);
    CHECK(execution.ReturnedSlots()[0] == 0);
    execution.Release(other.Value());

    // 빈 집합(null)에 5, 그 결과에 3·5(중복)를 넣는다.
    const uint64 five[] = {5};
    auto first = CallWith(execution, linked, 1, five, nullptr);
    REQUIRE(first);
    CHECK(first.Value().outcome == VmOutcome::Returned);
    REQUIRE(execution.ReturnedBuffers().Size() == 1);
    VmBuffer* held = execution.ReturnedBuffers()[0];
    REQUIRE(held != nullptr);
    CHECK(held->kind == VmBufferKind::TagSet);
    CHECK(VmTagSetTags(held).Size() == 1);
    execution.Retain(held);

    const uint64 three[] = {3};
    auto second = CallWith(execution, linked, 1, three, held);
    REQUIRE(second);
    const Span<const uint64> grown = VmTagSetTags(execution.ReturnedBuffers()[0]);
    REQUIRE(grown.Size() == 2);
    CHECK(grown[0] == 3);
    CHECK(grown[1] == 5);
    // 받은 집합(held)은 바뀌지 않는다(새 버퍼 — 공유 버퍼를 제자리에서 고치지 않는다).
    CHECK(VmTagSetTags(held).Size() == 1);

    auto again = CallWith(execution, linked, 1, five, held);
    REQUIRE(again);
    CHECK(VmTagSetTags(execution.ReturnedBuffers()[0]).Size() == 1);
    execution.Release(held);
    execution.ReleaseReturned();
    CHECK(host.calls == 5);
    CHECK(execution.LiveBuffers() == 0);
}

// 링크 거부(host 사유·창 부족)와 host 없는 링크(묶지 않고 부르면 ContractViolation).
TEST(SparksVmHostLanguage_LinkRejectsAndUnboundCalls) {
    SystemAllocator allocator;
    LanguageHost host;
    StringBuilder<256> reason(allocator);
    {
        Assembler assembler(allocator);
        LanguageRef(assembler, "Time.Delta", ">f64");
        REQUIRE(assembler.Verified());
        VmLinkedModule linked(allocator);
        auto link = LinkModule(assembler.module, &host, linked, reason);
        REQUIRE(!link);
        CHECK(link.Error() == ErrorCode::InvalidArgument);
        CHECK(reason.View() == "ref 0 (language Time.Delta): no host function 'Time.Delta'");
    }

    {
        // Scalar 창 1칸 — `Tag?` 결과(2 slot)가 들어가지 않는다.
        Assembler assembler(allocator);
        const uint32 find = LanguageRef(assembler, "Tag.Find", "s>?<n>");
        EmitFind(assembler, find, 1);
        REQUIRE(assembler.Verified());
        VmLinkedModule linked(allocator);
        reason.Clear();
        CHECK(!LinkModule(assembler.module, &host, linked, reason));
        CHECK(reason.View() ==
              "function Narrow word 1: the language call does not fit the call window");
    }

    {
        // host가 없으면 묶지 않는다(VM 단독 실행) — 부르면 ContractViolation.
        Assembler assembler(allocator);
        const uint32 find = LanguageRef(assembler, "Tag.Find", "s>?<n>");
        EmitFind(assembler, find, 2);
        REQUIRE(Verify(assembler));
        VmExecution execution(allocator);
        auto name = execution.NewString("A");
        REQUIRE(name);
        auto called = CallWith(execution, assembler.Linked(), 0, {}, name.Value());
        REQUIRE(called);
        CHECK(called.Value().outcome == VmOutcome::Faulted);
        CHECK(called.Value().fault.kind == VmFaultKind::ContractViolation);
        execution.Release(name.Value());
    }

    CHECK(host.calls == 0);
}

// NewTagSet: 정규형(0이 아님·오름차순·중복 없음, 빈 집합은 null)만 받는다.
TEST(SparksVmHostLanguage_NewTagSetCanonicalForm) {
    SystemAllocator allocator;
    VmExecution execution(allocator);
    const uint64 zero[] = {0, 4};
    const uint64 repeated[] = {3, 3};
    const uint64 descending[] = {5, 3};
    CHECK(execution.NewTagSet({}).Error() == ErrorCode::InvalidArgument);
    CHECK(execution.NewTagSet(zero).Error() == ErrorCode::InvalidArgument);
    CHECK(execution.NewTagSet(repeated).Error() == ErrorCode::InvalidArgument);
    CHECK(execution.NewTagSet(descending).Error() == ErrorCode::InvalidArgument);

    const uint64 tags[] = {3, 5, 9};
    auto made = execution.NewTagSet(tags);
    REQUIRE(made);
    CHECK(made.Value()->kind == VmBufferKind::TagSet);
    CHECK(made.Value()->references == 1);
    const Span<const uint64> stored = VmTagSetTags(made.Value());
    REQUIRE(stored.Size() == 3);
    CHECK(stored[2] == 9);
    CHECK(VmTagSetTags(nullptr).IsEmpty());
    execution.Release(made.Value());
    CHECK(execution.LiveBuffers() == 0);
}

// 가짜 host 값 장부다(Text 해제 hook이 놓은 값을 순서대로 적는다).
struct TextLedger {
    uint64 released[8] = {};
    uint32 count = 0;
};

void ReleaseLedgerText(void* context, uint64 value) noexcept {
    TextLedger& ledger = *static_cast<TextLedger*>(context);
    if (ledger.count < 8) {
        ledger.released[ledger.count] = value;
    }

    ++ledger.count;
}

// NewText(ScriptRuntime 23.2절 b-D5): hook 없이는 WrongContext, 0은 InvalidArgument, 버퍼는 host 값
// 1 slot(머리 + 8 byte)이고 0 참조로 풀릴 때 hook이 한 번 받는다. 살아 있는 Text가 있으면 hook을
// 바꿀 수 없다. 컨테이너·struct 원소의 Text도 바깥 버퍼와 함께 풀린다.
TEST(SparksVmHostLanguage_NewTextAndRelease) {
    SystemAllocator allocator;
    TextLedger ledger;
    {
        VmExecution execution(allocator);
        CHECK(execution.NewText(7).Error() == ErrorCode::WrongContext);
        CHECK(execution.LiveBuffers() == 0);
        REQUIRE(execution.SetHostValueHooks(&ReleaseLedgerText, nullptr, &ledger));
        CHECK(execution.NewText(0).Error() == ErrorCode::InvalidArgument);

        auto made = execution.NewText(7);
        REQUIRE(made);
        VmBuffer* text = made.Value();
        CHECK(text->kind == VmBufferKind::Text);
        CHECK(text->references == 1);
        CHECK(VmTextValue(text) == 7);
        CHECK(VmTextValue(nullptr) == 0);
        CHECK(execution.LiveTexts() == 1);
        CHECK(execution.LiveBytes() == VmBufferHeaderBytes + sizeof(uint64));
        CHECK(!execution.SetHostValueHooks(nullptr, nullptr, nullptr));

        execution.Retain(text);
        execution.Release(text);
        CHECK(ledger.count == 0);
        execution.Release(text);
        CHECK(ledger.count == 1);
        CHECK(ledger.released[0] == 7);
        CHECK(execution.LiveTexts() == 0);
        CHECK(execution.LiveBuffers() == 0);

        // 원소 Text: Array<Text>(Buf 1)와 struct Buf 멤버.
        auto first = execution.NewText(11);
        auto second = execution.NewText(12);
        REQUIRE(first);
        REQUIRE(second);
        const uint64 elements[] = {static_cast<uint64>(reinterpret_cast<usize>(first.Value())), 0};
        auto array = execution.NewContainer(
            VmBufferKind::Array,
            EncodeContainerMarker(static_cast<uint32>(BytecodeBank::Buf), 1, 0, 0), elements);
        REQUIRE(array);
        execution.Release(first.Value()); // 컨테이너가 참조를 더했다
        VmBuffer* const children[] = {second.Value()};
        auto shell = execution.NewStruct({}, {}, children);
        REQUIRE(shell);
        CHECK(execution.LiveTexts() == 2);
        execution.Release(array.Value());
        CHECK(ledger.count == 2);
        CHECK(ledger.released[1] == 11);
        execution.Release(shell.Value());
        CHECK(ledger.count == 3);
        CHECK(ledger.released[2] == 12);
        CHECK(execution.LiveBuffers() == 0);

        // Text가 모두 풀리면 hook을 다시 두거나 지울 수 있다(지운 뒤 NewText는 WrongContext).
        REQUIRE(execution.SetHostValueHooks(&ReleaseLedgerText, nullptr, &ledger));
        auto kept = execution.NewText(21);
        REQUIRE(kept);
        execution.Release(kept.Value());
        CHECK(ledger.count == 4);
        REQUIRE(execution.SetHostValueHooks(nullptr, nullptr, nullptr));
        CHECK(execution.NewText(5).Error() == ErrorCode::WrongContext);
    }
    CHECK(ledger.count == 4);
}

// 언어 함수의 타입 인자: 보조 번호가 Type 참조면 그 이름·안정 ID를 싣고(Sparks 타입은 TYPE 표의
// ID), 없으면 비운다.
TEST(SparksVmHostLanguage_PassesTypeArgumentId) {
    SystemAllocator allocator;
    {
        LanguageHost host;
        Assembler assembler(allocator);
        const uint32 type = assembler.Ref(BytecodeRefKind::Type, "Rules");
        assembler.module.refs[type].id = BytecodeStableId{0, 0x77};
        const uint32 get =
            assembler.Ref(BytecodeRefKind::LanguageFunction, "Settings.Get<Rules>", type);
        assembler.module.refs[get].arguments = assembler.String(">st");
        REQUIRE(assembler.Verified());
        const VmLinkedModule& linked = assembler.Linked(&host);
        CHECK(linked.HostBinding(get).id == SettingsBinding);
        CHECK(host.typeArgument == "Rules");
        CHECK(host.typeArgumentId.high == 0);
        CHECK(host.typeArgumentId.low == 0x77);
    }

    {
        LanguageHost host;
        Assembler assembler(allocator);
        const StringView cases[] = {"Low", "High"};
        const uint32 type = assembler.EnumRef("Mode", cases);
        assembler.module.types[assembler.module.refs[type].detail].id = BytecodeStableId{0, 0x78};
        const uint32 get =
            assembler.Ref(BytecodeRefKind::LanguageFunction, "Settings.Get<Mode>", type);
        assembler.module.refs[get].arguments = assembler.String(">e");
        REQUIRE(assembler.Verified());
        const VmLinkedModule& linked = assembler.Linked(&host);
        CHECK(linked.HostBinding(get).id == SettingsBinding);
        CHECK(host.typeArgument == "Mode");
        CHECK(host.typeArgumentId.low == 0x78);
    }

    {
        LanguageHost host;
        Assembler assembler(allocator);
        const uint32 get = LanguageRef(assembler, "Settings.Get", ">st");
        REQUIRE(assembler.Verified());
        const VmLinkedModule& linked = assembler.Linked(&host);
        CHECK(linked.HostBinding(get).id == SettingsBinding);
        CHECK(host.typeArgument.IsEmpty());
        CHECK(host.typeArgumentId.IsZero());
    }
}

} // namespace sparks_vm_host_language_tests_file
