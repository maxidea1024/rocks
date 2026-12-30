#include <Core/Memory/SystemAllocator.h>
#include <SparksVm/VmSession.h>
#include <TestSupport/Test.h>

#include "VmTestSupport.h"

// 무시한 요청의 위치별 기록 시험이다(Docs/Design/ScriptRuntime/42-LS3.ko.md 34.3절 ls3-D1): host가
// VmHostCall::Ignore로 알린 요청은 fault가 아니다. session은 (모듈·세대·함수·주소·reason)마다 한
// 항목에 수만 세고 처음에만 VmHost::OnIgnored를 부른다. 다시 링크하면 새 위치다. session 없는 실행
// 문맥은 요청마다 알린다. host 언어 함수(CALLL)·native 함수(CALLN)·가상 native(CALLV) 세 길이
// 같다. 실패·fault로 끝난 호출의 Ignore는 기록하지 않는다.
using namespace rocks;
using namespace rocks::sparks;
namespace sparks_vm_ignored_tests_file {

using namespace rocks::sparks::vm_test_support;

namespace {

constexpr uint64 RefuseBinding = 9;
constexpr uint64 KillBinding = 10;
constexpr uint64 SpeakBinding = 11;
constexpr uint32 RefusedReason = 7;
constexpr uint32 EarlierReason = 8;
constexpr uint32 SiteCount = 2;
constexpr uint32 Repeats = 3;
constexpr uint64 ThingHandle = (uint64(1) << 32) | 1;

// host가 요청을 어떻게 끝내는지다.
enum class Refusal : uint8 {
    Ignore,          // Ignore(RefusedReason) 뒤 성공
    IgnoreTwice,     // Ignore(EarlierReason)·Ignore(RefusedReason) 뒤 성공 — 마지막 값
    IgnoreThenFault, // Ignore 뒤 ContractViolation
    IgnoreThenFail   // Ignore 뒤 할당 실패
};

// host 언어 함수 하나(`Time.SetDilation` 모양 — 이름은 링크의 host 위임 테이블에 있는 것), native
// 함수 `Thing.Kill`, 가상 함수 `Thing.Speak`(늘 native `Thing.Kill`로 푼다)를 묶고, 부르면 효과
// 없이 무시했다고 알리는 host다.
class RefusingHost final : public VmHost {
public:
    Result<VmHostBinding> Bind(const VmBindRequest& request,
                               StringBuilderBase& reason) noexcept override {
        VmHostBinding binding;
        if (request.kind == BytecodeRefKind::LanguageFunction &&
            request.name == "Time.SetDilation" && request.descriptor == "f64>f64") {
            binding.id = RefuseBinding;
            return Result<VmHostBinding>::Success(binding);
        }

        if (request.kind == BytecodeRefKind::NativeFunction && request.name == "Thing.Kill") {
            binding.id = KillBinding;
            return Result<VmHostBinding>::Success(binding);
        }

        if (request.kind == BytecodeRefKind::VirtualFunction && request.name == "Thing.Speak") {
            binding.id = SpeakBinding;
            return Result<VmHostBinding>::Success(binding);
        }

        reason.AppendFormat("no host function '{}'", request.name);
        return Result<VmHostBinding>::Failure(ErrorCode::NotFound);
    }

    bool IsAlive(uint64 handle) noexcept override {
        return handle == ThingHandle;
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

    VmFaultKind CallNative(VmHostCall& call) noexcept override {
        if (call.Binding() != RefuseBinding && call.Binding() != KillBinding) {
            return VmFaultKind::ContractViolation;
        }

        ++calls;
        switch (refusal) {
        case Refusal::Ignore:
            call.Ignore(RefusedReason);
            return VmFaultKind::None;
        case Refusal::IgnoreTwice:
            call.Ignore(EarlierReason);
            call.Ignore(RefusedReason);
            return VmFaultKind::None;
        case Refusal::IgnoreThenFault:
            call.Ignore(RefusedReason);
            return VmFaultKind::ContractViolation;
        case Refusal::IgnoreThenFail:
            call.Ignore(RefusedReason);
            call.Fail(ErrorCode::OutOfMemory);
            return VmFaultKind::None;
        }

        return VmFaultKind::ContractViolation;
    }

    VmFaultKind ResolveVirtual(VmHostCall&, uint64 receiver,
                               VmVirtualTarget& target) noexcept override {
        if (receiver == ThingHandle) {
            target.native = true;
            target.binding = KillBinding;
        }

        return VmFaultKind::None;
    }

    VmFaultKind MakeLiteral(VmHostCall&) noexcept override {
        return VmFaultKind::ContractViolation;
    }

    void OnIgnored(const VmIgnoredSite& site) noexcept override {
        ++reports;
        last = site;
    }

    Refusal refusal = Refusal::Ignore;
    uint32 calls = 0;
    uint32 reports = 0;
    VmIgnoredSite last;
};

// 0 Twice(): 언어 함수를 두 위치에서 부른다(인자·결과는 Scalar 창 0번).
void EmitTwice(Assembler& assembler, uint32 refuse) noexcept {
    Shape shape;
    shape.frame[0] = 1;
    assembler.Begin("Twice", shape);
    assembler.Emit(EncodeABx(Opcode::CallL, 0, refuse));
    assembler.Emit(EncodeABx(Opcode::CallL, 0, refuse));
    assembler.Emit(EncodeABC(Opcode::Ret, 0, 0, 0));
    assembler.End();
}

uint32 RefuseRef(Assembler& assembler) noexcept {
    const uint32 ref = assembler.Ref(BytecodeRefKind::LanguageFunction, "Time.SetDilation");
    assembler.module.refs[ref].arguments = assembler.String("f64>f64");
    return ref;
}

uint32 DescribedRef(Assembler& assembler, BytecodeRefKind kind, StringView name,
                    StringView descriptor) noexcept {
    const uint32 ref = assembler.Ref(kind, name);
    assembler.module.refs[ref].arguments = assembler.String(descriptor);
    return ref;
}

// Probe 클래스(필드 없음)와 그 메서드를 둔 모듈이다(함수 번호는 아래 상수).
// 0 Twice(): 위와 같다. 1 Probe.Poke(this): CALLN Thing.Kill(this). 2 Probe.Speak(this): CALLV
// Thing.Speak(this). 3 Abs(): CALLL Math.Abs(0) — VM 언어 함수(host 호출 아님).
constexpr uint32 PokeFunction = 1;
constexpr uint32 SpeakFunction = 2;
constexpr uint32 AbsFunction = 3;

void BuildProbe(Assembler& assembler) noexcept {
    const uint32 refuse = RefuseRef(assembler);
    const uint32 kill =
        DescribedRef(assembler, BytecodeRefKind::NativeFunction, "Thing.Kill", "x>void");
    const uint32 speak =
        DescribedRef(assembler, BytecodeRefKind::VirtualFunction, "Thing.Speak", "x>void");
    const uint32 abs =
        DescribedRef(assembler, BytecodeRefKind::LanguageFunction, "Math.Abs", "i64>i64");
    BytecodeClass probe;
    probe.name = assembler.String("Probe");
    CHECK(assembler.module.classes.TryPushBack(probe));
    EmitTwice(assembler, refuse);
    // 메서드 창: 할당 4칸 위 4칸(Ref 창 0번 = r4).
    Shape method;
    for (uint32 bank = 0; bank < BytecodeBankCount; ++bank) {
        method.registers[bank] = 4;
        method.frame[bank] = 8;
    }

    method.parameters[1] = 1;
    assembler.Begin("Probe.Poke", method);
    assembler.Emit(EncodeABC(Opcode::MovR, 4, 0, 0));
    assembler.Emit(EncodeABx(Opcode::CallN, 0, kill));
    assembler.Emit(EncodeABC(Opcode::Ret, 0, 0, 0));
    assembler.End();
    assembler.Begin("Probe.Speak", method);
    assembler.Emit(EncodeABC(Opcode::MovR, 4, 0, 0));
    assembler.Emit(EncodeABx(Opcode::CallV, 0, speak));
    assembler.Emit(EncodeABC(Opcode::Ret, 0, 0, 0));
    assembler.End();
    Shape plain;
    plain.frame[0] = 1;
    assembler.Begin("Abs", plain);
    assembler.Emit(EncodeABx(Opcode::CallL, 0, abs));
    assembler.Emit(EncodeABC(Opcode::Ret, 0, 0, 0));
    assembler.End();
}

} // namespace

// 같은 위치는 수만 세고, 위치가 다르면 새 항목이며, 알림은 위치마다 한 번이다. fault가 아니다.
TEST(SparksVmIgnored_RecordsOncePerSite) {
    SystemAllocator allocator;
    RefusingHost host;
    Assembler assembler(allocator);
    EmitTwice(assembler, RefuseRef(assembler));
    REQUIRE(assembler.Verified());
    const VmLinkedModule& linked = assembler.Linked(&host);
    {
        VmSession session(allocator, &host);
        REQUIRE(session.AddModule(linked));
        for (uint32 round = 0; round < Repeats; ++round) {
            auto ran = session.CallFunction(linked, 0, {}, {}, {});
            REQUIRE(ran);
            CHECK(ran.Value().outcome == VmOutcome::Returned);
        }

        CHECK(host.calls == SiteCount * Repeats);
        CHECK(host.reports == SiteCount);
        REQUIRE(session.IgnoredSites().Size() == SiteCount);
        const VmIgnoredSite& first = session.IgnoredSites()[0];
        const VmIgnoredSite& second = session.IgnoredSites()[1];
        CHECK(first.module == &linked);
        CHECK(first.function == 0);
        CHECK(first.address == 0);
        CHECK(second.address == 1);
        CHECK(first.reason == RefusedReason);
        CHECK(first.count == Repeats);
        CHECK(second.count == Repeats);
        CHECK(host.last.address == 1);
        CHECK(host.last.count == 1); // 알림은 첫 기록 때다
        CHECK(session.Faults().IsEmpty());
        REQUIRE(session.CloseSession());
        CHECK(session.IgnoredSites().IsEmpty());
    }
}

// 다시 링크한 모듈(새 세대)의 같은 주소는 새 위치다.
TEST(SparksVmIgnored_RelinkIsNewSite) {
    SystemAllocator allocator;
    RefusingHost host;
    Assembler assembler(allocator);
    EmitTwice(assembler, RefuseRef(assembler));
    REQUIRE(assembler.Verified());
    const VmLinkedModule& linked = assembler.Linked(&host);
    StringBuilder<256> reason(allocator);
    {
        VmSession session(allocator, &host);
        REQUIRE(session.AddModule(linked));
        REQUIRE(session.CallFunction(linked, 0, {}, {}, {}));
        REQUIRE(LinkModule(assembler.module, &host, assembler.linked, reason));
        REQUIRE(session.CallFunction(linked, 0, {}, {}, {}));
        CHECK(host.reports == SiteCount * 2);
        REQUIRE(session.IgnoredSites().Size() == SiteCount * 2);
        CHECK(session.IgnoredSites()[0].generation != session.IgnoredSites()[2].generation);
        CHECK(session.IgnoredSites()[2].count == 1);
        REQUIRE(session.CloseSession());
    }
}

// session 없는 실행 문맥은 테이블이 없어 요청마다 알린다(count 1).
TEST(SparksVmIgnored_WithoutSessionReportsEachRequest) {
    SystemAllocator allocator;
    RefusingHost host;
    Assembler assembler(allocator);
    EmitTwice(assembler, RefuseRef(assembler));
    REQUIRE(assembler.Verified());
    const VmLinkedModule& linked = assembler.Linked(&host);
    VmExecution execution(allocator);
    for (uint32 round = 0; round < Repeats; ++round) {
        auto ran = execution.Call(linked, 0, {}, {}, {});
        REQUIRE(ran);
        CHECK(ran.Value().outcome == VmOutcome::Returned);
    }

    CHECK(host.reports == SiteCount * Repeats);
    CHECK(host.last.count == 1);
    CHECK(host.last.reason == RefusedReason);
}

// native 함수(CALLN)·가상 native(CALLV) 호출도 같은 기록이다. instance 메서드에서 부르면 위치에
// 그 instance handle이 남는다. 무시는 fault가 아니라 격리·Tick 중지 상태도 바꾸지 않는다.
TEST(SparksVmIgnored_NativeAndVirtualCallsRecordInstance) {
    SystemAllocator allocator;
    RefusingHost host;
    Assembler assembler(allocator);
    BuildProbe(assembler);
    REQUIRE(assembler.Verified());
    const VmLinkedModule& linked = assembler.Linked(&host);
    {
        VmSession session(allocator, &host);
        REQUIRE(session.AddModule(linked));
        VmCallResult init;
        auto created = session.CreateInstance(ThingHandle, linked, 0, init);
        REQUIRE(created);
        for (uint32 round = 0; round < Repeats; ++round) {
            auto poked = session.Call(created.Value(), linked, PokeFunction, {}, {}, {});
            REQUIRE(poked);
            CHECK(poked.Value().outcome == VmOutcome::Returned);
            auto spoke = session.Call(created.Value(), linked, SpeakFunction, {}, {}, {});
            REQUIRE(spoke);
            CHECK(spoke.Value().outcome == VmOutcome::Returned);
        }

        CHECK(host.calls == SiteCount * Repeats);
        CHECK(host.reports == SiteCount);
        REQUIRE(session.IgnoredSites().Size() == SiteCount);
        const VmIgnoredSite& poke = session.IgnoredSites()[0];
        const VmIgnoredSite& speak = session.IgnoredSites()[1];
        CHECK(poke.function == PokeFunction);
        CHECK(poke.address == 1);
        CHECK(speak.function == SpeakFunction);
        CHECK(speak.address == 1);
        CHECK(poke.instance == ThingHandle);
        CHECK(speak.instance == ThingHandle);
        CHECK(poke.count == Repeats);
        CHECK(speak.count == Repeats);
        CHECK(session.Faults().IsEmpty());
        CHECK(session.StateOf(created.Value()) == VmSession::InstanceState::Normal);
        REQUIRE(session.CloseSession());
    }
}

// 두 번 부른 Ignore는 마지막 값이 위치의 reason이다.
TEST(SparksVmIgnored_LastReasonWins) {
    SystemAllocator allocator;
    RefusingHost host;
    host.refusal = Refusal::IgnoreTwice;
    Assembler assembler(allocator);
    EmitTwice(assembler, RefuseRef(assembler));
    REQUIRE(assembler.Verified());
    const VmLinkedModule& linked = assembler.Linked(&host);
    {
        VmSession session(allocator, &host);
        REQUIRE(session.AddModule(linked));
        REQUIRE(session.CallFunction(linked, 0, {}, {}, {}));
        REQUIRE(session.IgnoredSites().Size() == SiteCount);
        CHECK(session.IgnoredSites()[0].reason == RefusedReason);
        CHECK(session.IgnoredSites()[1].reason == RefusedReason);
        REQUIRE(session.CloseSession());
    }
}

// fault·실패로 끝난 호출의 Ignore는 기록하지 않고, 그 값이 남아 다음 실행의 다른 호출(VM 언어
// 함수)에 붙지도 않는다(LS3a 리뷰 M1).
TEST(SparksVmIgnored_FailedCallLeavesNoSite) {
    SystemAllocator allocator;
    RefusingHost host;
    Assembler assembler(allocator);
    BuildProbe(assembler);
    REQUIRE(assembler.Verified());
    const VmLinkedModule& linked = assembler.Linked(&host);
    {
        VmSession session(allocator, &host);
        REQUIRE(session.AddModule(linked));
        VmCallResult init;
        auto created = session.CreateInstance(ThingHandle, linked, 0, init);
        REQUIRE(created);
        host.refusal = Refusal::IgnoreThenFault;
        auto faulted = session.Call(created.Value(), linked, PokeFunction, {}, {}, {});
        REQUIRE(faulted);
        CHECK(faulted.Value().outcome == VmOutcome::Faulted);
        auto absAfterFault = session.CallFunction(linked, AbsFunction, {}, {}, {});
        REQUIRE(absAfterFault);
        CHECK(absAfterFault.Value().outcome == VmOutcome::Returned);

        host.refusal = Refusal::IgnoreThenFail;
        auto failed = session.Call(created.Value(), linked, SpeakFunction, {}, {}, {});
        CHECK(failed.Error() == ErrorCode::OutOfMemory);
        auto absAfterFail = session.CallFunction(linked, AbsFunction, {}, {}, {});
        REQUIRE(absAfterFail);
        CHECK(absAfterFail.Value().outcome == VmOutcome::Returned);

        CHECK(host.calls == 2);
        CHECK(host.reports == 0);
        CHECK(session.IgnoredSites().IsEmpty());
        REQUIRE(session.CloseSession());
    }
}

} // namespace sparks_vm_ignored_tests_file
