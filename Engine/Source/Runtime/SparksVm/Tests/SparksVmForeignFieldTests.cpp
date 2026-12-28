#include <Core/Memory/SystemAllocator.h>
#include <SparksVm/VmSession.h>
#include <TestSupport/Test.h>

#include "VmTestSupport.h"

// 다른 모듈 Sparks 클래스 필드 시험이다(Docs/Design/ScriptRuntime/34-EI6e.ko.md 32.92절 EI6e4,
// SparksVm 6.5절): LinkModule은 `<경로>:Class.Field`를 host에 보내지 않고 남기고(host 없어도
// 된다), LinkImports가 주인 모듈 선언 클래스 필드로 묶는다(거부 사유·서술자·명령 대조). 실행은
// 주인 링크의 instance 저장소를 쓰고, 주인을 다시 링크하면 ContractViolation이다(유지 자원 새
// 값은 멈춘다). 주인 모듈 빼기는 import로 거부된다. 컴파일러가 낸
// 모듈의 실행(상속·순환·Changed 양방향·유지 자원)은 `.run` golden(Run/ForeignFields)이 덮는다.
using namespace rocks;
using namespace rocks::sparks;
namespace sparks_vm_foreign_field_tests_file {

using namespace rocks::sparks::vm_test_support;

namespace {

constexpr uint64 BoxHandle = 0x10;
constexpr uint64 FirstHeld = 0x100;
constexpr uint64 SecondHeld = 0x200;
constexpr uint32 CountField = 0; // Box.Count(Scalar 1)
constexpr uint32 HumField = 1;   // Box.Hum(Ref 1, 유지 자원)
// BuildUser가 더하는 Game/Use의 Field 참조 번호다.
constexpr uint32 UseCountRef = 0;
constexpr uint32 UseHumRef = 1;

// BoxHandle만 살아 있고 유지 자원 해제·필드 쓰기 통지를 기록하는 host다(host 참조는 묶지 않는다).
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

    void ReleaseHeld(uint64 handle) noexcept override {
        released = handle;
        ++releases;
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

    void OnFieldWritten(uint64 handle, const VmLinkedModule& module, uint32 classIndex,
                        uint32 field) noexcept override {
        writtenHandle = handle;
        writtenModule = &module;
        writtenClass = classIndex;
        writtenField = field;
        ++written;
    }

    VmFaultKind OnFieldWriting(uint64 handle) noexcept override {
        ++writings;
        writingHandle = handle;
        writingValue = watched != nullptr ? *watched : 0;
        writingReleases = releases;
        return refusal;
    }

    uint64 released = 0;
    uint32 releases = 0;
    uint64 writtenHandle = 0;
    const VmLinkedModule* writtenModule = nullptr;
    uint32 writtenClass = NoBytecodeIndex;
    uint32 writtenField = NoBytecodeIndex;
    uint32 written = 0;
    // OnFieldWriting이 부를 때 본 것이다: watched가 가리키는 저장소 값과 그때까지의 해제 수.
    uint32 writings = 0;
    uint64 writingHandle = 0;
    const uint64* watched = nullptr;
    uint64 writingValue = 0;
    uint32 writingReleases = 0;
    VmFaultKind refusal = VmFaultKind::None;
};

// 경로 Game/Lib에 클래스 Box(Count: Scalar 1, Hum: Ref 1 유지 자원)를 둔 모듈을 조립한다.
void BuildOwner(Assembler& assembler) noexcept {
    assembler.module.path = assembler.String("Game/Lib");
    BytecodeTypeField count;
    count.name = assembler.String("Count");
    count.bank = static_cast<uint8>(BytecodeBank::Scalar);
    count.slots = 1;
    count.type = assembler.String("int");
    count.shape = count.type;
    BytecodeTypeField hum;
    hum.name = assembler.String("Hum");
    hum.bank = static_cast<uint8>(BytecodeBank::Ref);
    hum.slots = 1;
    hum.flags = BytecodeFieldHeld;
    hum.type = assembler.String("LoopHandle?");
    hum.shape = hum.type;
    CHECK(assembler.module.classFields.TryPushBack(count));
    CHECK(assembler.module.classFields.TryPushBack(hum));
    BytecodeClass box;
    box.name = assembler.String("Box");
    box.fieldCount = 2;
    box.slots[static_cast<uint32>(BytecodeBank::Scalar)] = 1;
    box.slots[static_cast<uint32>(BytecodeBank::Ref)] = 1;
    CHECK(assembler.module.classes.TryPushBack(box));
    CHECK(assembler.Verified());
}

// name의 Field 참조(서술자 descriptor)를 더한다.
uint32 FieldRef(Assembler& assembler, StringView name, StringView descriptor) noexcept {
    BytecodeRef ref;
    ref.kind = BytecodeRefKind::Field;
    ref.name = assembler.String(name);
    ref.arguments = assembler.String(descriptor);
    CHECK(assembler.module.refs.TryPushBack(ref));
    return static_cast<uint32>(assembler.module.refs.Size() - 1);
}

void EmitField(Assembler& assembler, Opcode op, uint32 a, uint32 b, uint32 c, uint32 ref) noexcept {
    assembler.Emit(EncodeABC(op, a, b, c));
    assembler.Emit(EncodeAx(Opcode::Extra, ref));
}

// 경로 Game/Use에 Touch(box: r0, n: s0) — box.Count = n; return box.Count — 와 Hold(box: r0,
// value: r1) — box.Hum = value — 를 둔다. count는 Count 참조 이름, countSlots는 Touch 명령의 C다.
void BuildUser(Assembler& assembler, StringView count, StringView countDescriptor,
               uint32 countSlots = 1) noexcept {
    assembler.module.path = assembler.String("Game/Use");
    const uint32 countRef = FieldRef(assembler, count, countDescriptor);
    const uint32 humRef = FieldRef(assembler, "Game/Lib:Box.Hum", ">x");
    CHECK(countRef == UseCountRef);
    CHECK(humRef == UseHumRef);
    Shape touch;
    touch.registers[0] = 1;
    touch.registers[1] = 1;
    touch.frame[0] = 2;
    touch.frame[1] = 1;
    touch.parameters[0] = 1;
    touch.parameters[1] = 1;
    touch.returnSlots = 1;
    assembler.Begin("Touch", touch);
    EmitField(assembler, Opcode::SetFS, 0, 0, countSlots, countRef);
    EmitField(assembler, Opcode::GetFS, 0, 0, countSlots, countRef);
    assembler.Emit(EncodeABC(Opcode::Ret, 0, 1, 0));
    assembler.End();
    Shape hold;
    hold.registers[1] = 2;
    hold.frame[1] = 2;
    hold.parameters[1] = 2;
    assembler.Begin("Hold", hold);
    EmitField(assembler, Opcode::SetFR, 0, 1, 1, humRef);
    assembler.Emit(EncodeABC(Opcode::Ret, 0, 0, 0));
    assembler.End();
    CHECK(assembler.Verified());
}

// values에 use 모듈 초안 하나와 그 초안의 local 쓰기 하나(참조 ref, bank, 값 value)를
// 둔다(컴파일러의 생성 인자 캡처가 만드는 모양 — VmComponentDraft·VmComponentWrite).
void AddDraftWrite(VmInitialValues& values, const VmLinkedModule& use, uint32 ref,
                   BytecodeBank bank, uint64 value) noexcept {
    VmComponentDraft draft;
    draft.module = &use;
    CHECK(values.components.TryPushBack(draft));
    VmComponentWrite write;
    write.draft = static_cast<uint32>(values.components.Size() - 1);
    write.ref = ref;
    write.local = true;
    write.bank = static_cast<uint8>(bank);
    write.slots = 1;
    write.at = static_cast<uint32>(values.componentValues.Size());
    CHECK(values.componentValues.TryPushBack(value));
    CHECK(values.componentWrites.TryPushBack(write));
}

// use의 import를 owner로 푼다. 실패면 reason을 돌려준다.
Result<void> Resolve(VmLinkedModule& use, const VmLinkedModule& owner,
                     StringBuilderBase& reason) noexcept {
    VmLinkedModule* modules[] = {&use};
    const VmLinkedModule* targets[] = {&owner};
    reason.Clear();
    return LinkImports(Span<VmLinkedModule* const>(modules, 1),
                       Span<const VmLinkedModule* const>(targets, 1), reason);
}

} // namespace

TEST(SparksVmForeignField_LinkLeavesFieldsToImports) {
    // host 없는 LinkModule도 `<경로>:` Field를 거부하지 않는다. 함수 import 없이 필드 import만
    // 있어도 LinkImports 전에는 실행이 거부된다. 풀면 묶음의 bank·slot이 주인 필드의 것이다.
    SystemAllocator allocator;
    Assembler owner(allocator);
    Assembler use(allocator);
    BuildOwner(owner);
    BuildUser(use, "Game/Lib:Box.Count", ">i64");
    StringBuilder<256> reason(allocator);
    REQUIRE(LinkModule(owner.module, nullptr, owner.linked, reason));
    REQUIRE(LinkModule(use.module, nullptr, use.linked, reason));
    CHECK(use.linked.Linked());
    CHECK(!use.linked.ImportsLinked());
    VmExecution execution(allocator);
    const uint64 seven[] = {7};
    const uint64 box[] = {BoxHandle};
    CHECK(
        execution.Call(use.linked, 0, Span<const uint64>(seven, 1), Span<const uint64>(box, 1), {})
            .Error() == ErrorCode::InvalidArgument);
    REQUIRE(Resolve(use.linked, owner.linked, reason));
    CHECK(use.linked.ImportsLinked());
    CHECK(use.linked.HostBinding(0).bank == static_cast<uint8>(BytecodeBank::Scalar));
    CHECK(use.linked.HostBinding(0).slots == 1);
    CHECK(use.linked.HostBinding(0).id == 0);
    CHECK(use.linked.HostBinding(1).bank == static_cast<uint8>(BytecodeBank::Ref));
}

TEST(SparksVmForeignField_LinkImportsRejects) {
    // 경로·클래스·필드가 없거나, 서술자가 잘못됐거나 필드 모양과 다르거나, 필드 명령의 slot 수가
    // 다르면 LinkImports가 사유와 함께 거부한다(InvalidArgument).
    SystemAllocator allocator;
    Assembler owner(allocator);
    BuildOwner(owner);
    StringBuilder<256> reason(allocator);
    REQUIRE(LinkModule(owner.module, nullptr, owner.linked, reason));
    const auto rejects = [&](StringView name, StringView descriptor, uint32 slots,
                             StringView why) noexcept {
        Assembler use(allocator);
        BuildUser(use, name, descriptor, slots);
        StringBuilder<256> local(allocator);
        REQUIRE(LinkModule(use.module, nullptr, use.linked, local));
        auto resolved = Resolve(use.linked, owner.linked, local);
        CHECK(!resolved && resolved.Error() == ErrorCode::InvalidArgument);
        CHECK(local.View() == why);
        CHECK(!use.linked.ImportsLinked());
    };
    rejects("Game/Nope:Box.Count", ">i64", 1,
            "ref 0 (field Game/Nope:Box.Count): no linked module has this path");
    rejects("Game/Lib:Crate.Count", ">i64", 1,
            "ref 0 (field Game/Lib:Crate.Count): the module has no such class");
    rejects("Game/Lib:Box.Size", ">i64", 1,
            "ref 0 (field Game/Lib:Box.Size): the class declares no such field");
    rejects("Game/Lib:Count", ">i64", 1,
            "ref 0 (field Game/Lib:Count): a field name needs 'Class.Field'");
    rejects("Game/Lib:Box.Count", "i64>i64", 1,
            "ref 0 (field Game/Lib:Box.Count): invalid field descriptor");
    rejects("Game/Lib:Box.Count", ">x", 1,
            "ref 0 (field Game/Lib:Box.Count): the descriptor does not match the field [>x]");
    rejects("Game/Lib:Box.Count", ">i64", 2,
            "function Touch word 0: the field instruction does not match the bound field "
            "'Game/Lib:Box.Count'");
}

TEST(SparksVmForeignField_RunsOnOwnerStorage) {
    // 다른 모듈 필드 쓰기·읽기는 주인 클래스 instance 저장소를 쓰고, 쓰기 통지는 주인 링크·클래스·
    // 필드로 간다. 유지 자원 필드 쓰기는 이전 값을 놓는다. 주인을 다시 링크하면(세대) 그 명령은
    // ContractViolation이고, 다시 풀면 같은 저장소를 본다.
    SystemAllocator allocator;
    BoxHost host;
    Assembler owner(allocator);
    Assembler use(allocator);
    BuildOwner(owner);
    BuildUser(use, "Game/Lib:Box.Count", ">i64");
    StringBuilder<256> reason(allocator);
    REQUIRE(LinkModule(owner.module, &host, owner.linked, reason));
    REQUIRE(LinkModule(use.module, &host, use.linked, reason));
    REQUIRE(Resolve(use.linked, owner.linked, reason));
    VmLinkedModule* ownerOnly[] = {&owner.linked};
    REQUIRE(LinkImports(Span<VmLinkedModule* const>(ownerOnly, 1), reason));
    {
        VmSession session(allocator, &host);
        REQUIRE(session.AddModule(owner.linked));
        REQUIRE(session.AddModule(use.linked));
        VmCallResult init;
        auto created = session.CreateInstance(BoxHandle, owner.linked, 0, init);
        REQUIRE(created);
        const uint64 box[] = {BoxHandle};
        const uint64 seven[] = {7};
        auto touched = session.CallFunction(use.linked, 0, Span<const uint64>(seven, 1),
                                            Span<const uint64>(box, 1), {});
        REQUIRE(touched);
        CHECK(touched.Value().outcome == VmOutcome::Returned);
        REQUIRE(session.Execution().ReturnedSlots().Size() == 1);
        CHECK(session.Execution().ReturnedSlots()[0] == 7);
        CHECK(session.InstanceStorage(created.Value()).scalars[0] == 7);
        CHECK(host.writtenHandle == BoxHandle);
        CHECK(host.writtenModule == &owner.linked);
        CHECK(host.writtenClass == 0);
        CHECK(host.writtenField == CountField);

        const uint64 first[] = {BoxHandle, FirstHeld};
        const uint64 second[] = {BoxHandle, SecondHeld};
        REQUIRE(session.CallFunction(use.linked, 1, {}, Span<const uint64>(first, 2), {}));
        CHECK(host.releases == 0);
        CHECK(host.writtenField == HumField);
        REQUIRE(session.CallFunction(use.linked, 1, {}, Span<const uint64>(second, 2), {}));
        CHECK(host.releases == 1);
        CHECK(host.released == FirstHeld);

        // 주인을 다시 링크하면 푼 필드가 무효다(함수 import의 CALL과 같다).
        REQUIRE(LinkModule(owner.module, &host, owner.linked, reason));
        REQUIRE(LinkImports(Span<VmLinkedModule* const>(ownerOnly, 1), reason));
        const uint64 nine[] = {9};
        auto stale = session.CallFunction(use.linked, 0, Span<const uint64>(nine, 1),
                                          Span<const uint64>(box, 1), {});
        REQUIRE(stale);
        CHECK(stale.Value().outcome == VmOutcome::Faulted);
        CHECK(stale.Value().fault.kind == VmFaultKind::ContractViolation);
        CHECK(session.InstanceStorage(created.Value()).scalars[0] == 7);
        // 무효 주인의 유지 자원 필드 쓰기는 새 자원(우변)을 멈춘다(누수 없음).
        constexpr uint64 Orphan = 0x300;
        const uint64 orphan[] = {BoxHandle, Orphan};
        auto dropped = session.CallFunction(use.linked, 1, {}, Span<const uint64>(orphan, 2), {});
        REQUIRE(dropped);
        CHECK(dropped.Value().fault.kind == VmFaultKind::ContractViolation);
        CHECK(host.releases == 2);
        CHECK(host.released == Orphan);

        REQUIRE(Resolve(use.linked, owner.linked, reason));
        auto again = session.CallFunction(use.linked, 0, Span<const uint64>(nine, 1),
                                          Span<const uint64>(box, 1), {});
        REQUIRE(again);
        CHECK(again.Value().outcome == VmOutcome::Returned);
        CHECK(session.InstanceStorage(created.Value()).scalars[0] == 9);

        // instance를 떼면 유지 필드가 풀린다. 그 뒤 필드 import도 import다: 주인 모듈을 빼면
        // 거부한다(SparksReload LC7d — instance가 남으면 respawn 이유가 먼저다).
        REQUIRE(session.Detach(created.Value()));
        CHECK(host.released == SecondHeld);
        StringBuilder<256> why(allocator);
        const VmLinkedModule* removing[] = {&owner.linked};
        auto removal =
            session.CheckModuleRemoval(Span<const VmLinkedModule* const>(removing, 1), {}, why);
        CHECK(!removal && removal.Error() == ErrorCode::InvalidArgument);
        CHECK(why.View() == "module Game/Use imports removed module Game/Lib");
    }
}

TEST(SparksVmForeignField_NoticesBeforeWriting) {
    // SetWatchesFieldWrites를 켜면 값이 바뀌는 쓰기마다 옛 값이 남아 있을 때 OnFieldWriting을 한 번
    // 부른다(ScriptRuntime 55장 13b-D6): 같은 값 쓰기와 꺼진 host는 부르지 않는다. fault를
    // 돌려주면 저장소·쓰기 통지는 그대로이고 유지 자원 새 값은 멈춘다.
    SystemAllocator allocator;
    BoxHost host;
    Assembler owner(allocator);
    Assembler use(allocator);
    BuildOwner(owner);
    BuildUser(use, "Game/Lib:Box.Count", ">i64");
    StringBuilder<256> reason(allocator);
    REQUIRE(LinkModule(owner.module, &host, owner.linked, reason));
    REQUIRE(LinkModule(use.module, &host, use.linked, reason));
    REQUIRE(Resolve(use.linked, owner.linked, reason));
    VmLinkedModule* ownerOnly[] = {&owner.linked};
    REQUIRE(LinkImports(Span<VmLinkedModule* const>(ownerOnly, 1), reason));
    {
        VmSession session(allocator, &host);
        REQUIRE(session.AddModule(owner.linked));
        REQUIRE(session.AddModule(use.linked));
        VmCallResult init;
        auto created = session.CreateInstance(BoxHandle, owner.linked, 0, init);
        REQUIRE(created);
        host.watched = &session.InstanceStorage(created.Value()).scalars[0];
        const auto touch = [&](uint64 value) noexcept {
            const uint64 box[] = {BoxHandle};
            auto called = session.CallFunction(use.linked, 0, Span<const uint64>(&value, 1),
                                               Span<const uint64>(box, 1), {});
            return called ? called.Value().fault.kind : VmFaultKind::ContractViolation;
        };
        const auto hold = [&](uint64 value) noexcept {
            const uint64 refs[] = {BoxHandle, value};
            auto called = session.CallFunction(use.linked, 1, {}, Span<const uint64>(refs, 2), {});
            return called ? called.Value().fault.kind : VmFaultKind::ContractViolation;
        };

        CHECK(!host.WatchesFieldWrites());
        CHECK(touch(7) == VmFaultKind::None);
        CHECK(host.writings == 0);
        CHECK(host.written == 1);

        host.SetWatchesFieldWrites(true);
        CHECK(touch(9) == VmFaultKind::None);
        CHECK(host.writings == 1);
        CHECK(host.writingHandle == BoxHandle);
        CHECK(host.writingValue == 7);
        CHECK(host.written == 2);
        CHECK(touch(9) == VmFaultKind::None);
        CHECK(host.writings == 1);
        CHECK(host.written == 2);

        // 유지 자원 필드는 옛 자원을 놓기 전에 부른다.
        CHECK(hold(FirstHeld) == VmFaultKind::None);
        CHECK(hold(SecondHeld) == VmFaultKind::None);
        CHECK(host.writings == 3);
        CHECK(host.writingReleases == 0);
        CHECK(host.releases == 1);
        CHECK(host.released == FirstHeld);

        host.refusal = VmFaultKind::EditRefused;
        CHECK(touch(11) == VmFaultKind::EditRefused);
        CHECK(session.InstanceStorage(created.Value()).scalars[0] == 9);
        CHECK(host.written == 4);
        constexpr uint64 Refused = 0x300;
        CHECK(hold(Refused) == VmFaultKind::EditRefused);
        CHECK(host.releases == 2);
        CHECK(host.released == Refused);
        CHECK(session.InstanceStorage(created.Value()).refs[0] == SecondHeld);
        CHECK(host.written == 4);

        host.SetWatchesFieldWrites(false);
        CHECK(touch(11) == VmFaultKind::None);
        CHECK(session.InstanceStorage(created.Value()).scalars[0] == 11);
        host.watched = nullptr;
        session.DetachAll();
    }
}

TEST(SparksVmForeignField_DraftWritesUseOwner) {
    // 다른 모듈 component 클래스 필드의 생성 인자(초안 쓰기)는 주인 링크·주인 클래스로 풀리고
    // (ScriptRuntime 사슬 검사의 입력 — 설계 리뷰 M1) 주인 instance 저장소에 기본값으로 간다.
    // 유지 자원 필드는 기본값으로 둘 수 없고(Fits 거짓), 주인을 다시 링크하면 풀리지 않는다.
    SystemAllocator allocator;
    BoxHost host;
    Assembler owner(allocator);
    Assembler use(allocator);
    BuildOwner(owner);
    BuildUser(use, "Game/Lib:Box.Count", ">i64");
    StringBuilder<256> reason(allocator);
    REQUIRE(LinkModule(owner.module, &host, owner.linked, reason));
    REQUIRE(LinkModule(use.module, &host, use.linked, reason));
    REQUIRE(Resolve(use.linked, owner.linked, reason));
    VmLinkedModule* ownerOnly[] = {&owner.linked};
    REQUIRE(LinkImports(Span<VmLinkedModule* const>(ownerOnly, 1), reason));
    {
        VmSession session(allocator, &host);
        REQUIRE(session.AddModule(owner.linked));
        REQUIRE(session.AddModule(use.linked));
        VmCallResult init;
        auto created = session.CreateInstance(BoxHandle, owner.linked, 0, init);
        REQUIRE(created);
        VmInitialValues values(allocator);
        constexpr uint64 Nine = 9;
        AddDraftWrite(values, use.linked, UseCountRef, BytecodeBank::Scalar, Nine);
        AddDraftWrite(values, use.linked, UseHumRef, BytecodeBank::Ref, FirstHeld);
        constexpr uint32 CountWrite = 0;
        constexpr uint32 HumWrite = 1;

        const VmLinkedModule* fieldOwner = nullptr;
        uint32 fieldClass = NoBytecodeIndex;
        CHECK(session.LocalDraftWriteClass(values, CountWrite, fieldOwner, fieldClass));
        CHECK(fieldOwner == &owner.linked);
        CHECK(fieldClass == 0);
        CHECK(session.LocalDraftWriteFits(values, CountWrite));
        REQUIRE(session.ApplyLocalDraftWrite(values, CountWrite, BoxHandle));
        CHECK(session.InstanceStorage(created.Value()).scalars[0] == Nine);
        CHECK(session.FieldWritten(created.Value(), static_cast<uint32>(BytecodeBank::Scalar), 0));

        // 유지 자원 필드는 주인으로 풀리지만 기본값으로 둘 수 없다.
        CHECK(session.LocalDraftWriteClass(values, HumWrite, fieldOwner, fieldClass));
        CHECK(fieldOwner == &owner.linked);
        CHECK(!session.LocalDraftWriteFits(values, HumWrite));
        auto held = session.ApplyLocalDraftWrite(values, HumWrite, BoxHandle);
        CHECK(!held && held.Error() == ErrorCode::InvalidArgument);
        CHECK(session.InstanceStorage(created.Value()).refs[0] == 0);
        CHECK(host.releases == 0);

        // 주인을 다시 링크하면(세대) 초안 쓰기가 풀리지 않는다.
        REQUIRE(LinkModule(owner.module, &host, owner.linked, reason));
        REQUIRE(LinkImports(Span<VmLinkedModule* const>(ownerOnly, 1), reason));
        CHECK(!session.LocalDraftWriteClass(values, CountWrite, fieldOwner, fieldClass));
        CHECK(!session.LocalDraftWriteFits(values, CountWrite));
        auto stale = session.ApplyLocalDraftWrite(values, CountWrite, BoxHandle);
        CHECK(!stale && stale.Error() == ErrorCode::InvalidArgument);
        CHECK(session.InstanceStorage(created.Value()).scalars[0] == Nine);
        session.DetachAll();
    }
}

} // namespace sparks_vm_foreign_field_tests_file
