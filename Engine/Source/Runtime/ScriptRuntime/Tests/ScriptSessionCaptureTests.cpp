#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <SparksVm/Vm.h>
#include <SparksVm/VmSession.h>
#include <TestSupport/Test.h>
#include "ScriptRuntimeTestSupport.h"

// ScriptRuntime EI2d1(Docs/Design/ScriptRuntime/README.ko.md 9절 — VM host API)의 시험이다: 초기값
// 캡처 (상수·문자열·배열, 기반 사슬 값), NeedsInit 사유(엔진 함수 호출·난수·로그·fault·instance
// 메모리 예산 — SL 필드 초기값은 상수식이라 금지 사유는 `$init` 번호를 같은 모양의 최상위 함수로
// 바꿔 손으로 만든 bytecode를 모사한다), 캡처로 붙인 instance와 COW 격리, 다른 클래스 캡처 거부,
// null 캡처 뒤 RunInit, OnFieldWritten(바뀐 SETF에만, 같은 값·`$init`·host 저장소 쓰기는 없음).
using namespace rocks;
using namespace rocks::sparks;
using namespace rocks::test::script_runtime;
namespace script_session_capture_tests_file {

namespace {

constexpr StringView Schema = R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Thing", "id": "53534354000000000000000000000001", "kind": "object", "scriptExtensible": true, "functions": [
  { "name": "Ping", "id": "53534354000000000000000000000101", "static": true, "returns": "int32", "pure": true },
  { "name": "Open", "id": "53534354000000000000000000000102", "static": true, "returns": "Lease?", "effects": [ "acquire" ] } ] },
{ "name": "Lease", "id": "53534354000000000000000000000002", "kind": "object", "held": true }
] })";

constexpr StringView Program = R"(open class Plain : Thing {
    var Count: int = 7;
    var Label = "hi";
    var Items = [1, 2, 3];

    fn Bump() {
        Count = Count + 1;
    }

    fn Keep() {
        Count = Count;
        Label = "hi";
    }

    fn Grow() {
        Items.Add(4);
        Label = "${Label}!";
    }
}

class Derived : Plain {
    var Extra = 3;
}

class Holder : Thing {
    var Res: Lease?;

    fn Take() {
        Res = Thing.Open();
    }

    fn Drop() {
        Res = null;
    }
}

class Effects : Thing {
    var Value = 1;
}

fn PingInit(owner: Thing?) {
    if (Thing.Ping() > 100 && owner == null) {
        return;
    }
}

fn RollInit(owner: Thing?) {
    if (Random.Int(0, 10) > 100 && owner == null) {
        return;
    }
}

fn LogInit(owner: Thing?) {
    if (owner == null || owner != null) {
        Log.Info("init");
    }
}

fn FaultInit(owner: Thing?) {
    Assert(owner == null && owner != null, "broken initializer");
}
)";

// 엔진 없이 session을 돌리는 host다: 0이 아닌 handle은 살아 있고, native 함수는 5를 돌려주며,
// OnFieldWritten을 기록한다.
class RecordingHost final : public VmHost {
public:
    struct Write {
        uint64 handle;
        uint32 field;
    };

    Write writes[16] = {};
    uint32 writeCount = 0;
    uint32 nativeCalls = 0;
    uint32 released = 0;

    Result<VmHostBinding> Bind(const VmBindRequest& request,
                               StringBuilderBase& reason) noexcept override {
        if (request.kind == BytecodeRefKind::NativeFunction ||
            request.kind == BytecodeRefKind::Type) {
            return Result<VmHostBinding>::Success(VmHostBinding{});
        }

        reason.AppendFormat("'{}' is not bound by the recording host", request.name);
        return Result<VmHostBinding>::Failure(ErrorCode::Unsupported);
    }

    bool IsAlive(uint64 handle) noexcept override {
        return handle != 0;
    }

    void ReleaseHeld(uint64) noexcept override {
        ++released;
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
        ++nativeCalls;
        // 결과는 Scalar(Ping — 5)거나 Ref(Open — 살아 있는 handle 777)다. 창 밖은 쓰지 않는다.
        if (call.Scalars().Size() == 0 && call.Refs().Size() == 0) {
            return VmFaultKind::ContractViolation;
        }

        if (call.Scalars().Size() != 0) {
            call.Scalars()[0] = 5;
        }

        if (call.Refs().Size() != 0) {
            call.Refs()[0] = 777;
        }

        return VmFaultKind::None;
    }

    VmFaultKind MakeLiteral(VmHostCall&) noexcept override {
        return VmFaultKind::ContractViolation;
    }

    void OnFieldWritten(uint64 handle, const VmLinkedModule&, uint32,
                        uint32 field) noexcept override {
        if (writeCount < 16) {
            writes[writeCount] = Write{handle, field};
        }

        ++writeCount;
    }
};

// 클래스 className의 필드 fieldName의 CLAS 절대 번호다(없으면 NoBytecodeIndex).
uint32 FieldNamed(const BytecodeModule& module, StringView className,
                  StringView fieldName) noexcept {
    const uint32 classIndex = ClassNamed(module, className);
    if (classIndex == NoBytecodeIndex) {
        return NoBytecodeIndex;
    }

    const BytecodeClass& entry = module.classes[classIndex];
    for (uint32 at = entry.firstField; at < entry.firstField + entry.fieldCount; ++at) {
        if (module.String(module.classFields[at].name) == fieldName) {
            return at;
        }
    }

    return NoBytecodeIndex;
}

// 링크·session 묶음이다.
struct Scene {
    explicit Scene(Allocator& allocator) noexcept
        : compiled(allocator), linked(allocator), session(allocator, &host), initial(allocator) {
    }

    ~Scene() {
        session.ReleaseInitialValues(initial);
        session.DetachAll();
    }

    Compiled compiled;
    RecordingHost host;
    VmLinkedModule linked;
    VmSession session;
    VmInitialValues initial;
    const BytecodeModule* module = nullptr;

    bool Build(Allocator& allocator) noexcept {
        module = compiled.Build(Schema, Program);
        if (module == nullptr) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        StringBuilder<256> reason(allocator);
        if (!LinkModule(*module, &host, linked, reason)) {
            return FailWith("link", reason.View());
        }

        return session.AddModule(linked).IsOk();
    }

    uint32 Class(StringView name) const noexcept {
        return ClassNamed(*module, name);
    }

    // instance의 필드 Scalar 값이다.
    uint64 Scalar(uint32 instance, StringView className, StringView field) noexcept {
        VmFieldLocation location;
        const uint32 index = FieldNamed(*module, className, field);
        if (!session.FieldLocation(linked, Class(className), index, location)) {
            return ~uint64(0);
        }

        return session.InstanceStorage(instance).scalars[location.at];
    }

    // instance(또는 values)의 Buf 필드다.
    const VmBuffer* Buffer(Span<VmBuffer*> buffers, StringView className,
                           StringView field) noexcept {
        VmFieldLocation location;
        const uint32 index = FieldNamed(*module, className, field);
        if (!session.FieldLocation(linked, Class(className), index, location) ||
            location.at >= buffers.Size()) {
            return nullptr;
        }

        return buffers[location.at];
    }

    // className의 `$init`을 function으로 바꾼다(손으로 만든 bytecode 모사 — 같은 모양 this 하나,
    // 반환 없음. initializer는 실행 때 읽는다).
    void PatchInitializer(StringView className, StringView function) noexcept {
        auto& classes = const_cast<BytecodeModule*>(module)->classes;
        classes[Class(className)].initializer = FunctionNamed(*module, function);
    }

    bool Call(uint32 instance, StringView method) noexcept {
        auto called = session.Call(instance, linked, FunctionNamed(*module, method), {}, {}, {});
        return called && called.Value().outcome == VmOutcome::Returned;
    }
};

} // namespace

// 캡처(상수·문자열·배열·기반 사슬)와 캡처로 붙인 instance, COW 격리, OnFieldWritten.
TEST(ScriptSession_CapturesAndAttachesWithoutInit) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Build(allocator));
    CHECK(scene.compiled.FirstDiagnostic() == StringView());
    const uint32 plain = scene.Class("Plain");
    REQUIRE(plain != NoBytecodeIndex);

    auto captured = scene.session.CaptureInitialValues(scene.linked, plain, scene.initial);
    REQUIRE(captured);
    CHECK(captured.Value() == VmCaptureOutcome::Captured);
    CHECK(scene.initial.module == &scene.linked);
    const Span<VmBuffer*> initialBuffers(scene.initial.buffers.Data(),
                                         scene.initial.buffers.Size());
    const VmBuffer* label = scene.Buffer(initialBuffers, "Plain", "Label");
    REQUIRE(label != nullptr);
    CHECK(VmStringOf(label) == StringView("hi"));
    const VmBuffer* items = scene.Buffer(initialBuffers, "Plain", "Items");
    REQUIRE(items != nullptr);
    CHECK(items->count == 3);

    // 캡처로 붙인 두 instance: `$init`은 돌지 않고 값은 캡처와 같다.
    auto first = scene.session.AttachInstance(101, scene.linked, plain, &scene.initial);
    auto second = scene.session.AttachInstance(102, scene.linked, plain, &scene.initial);
    REQUIRE(first);
    REQUIRE(second);
    CHECK(scene.Scalar(first.Value(), "Plain", "Count") == 7);
    CHECK(scene.host.writeCount == 0);

    // OnFieldWritten: 바뀐 SETF에만 한 번, 같은 값(문자열 값 비교 포함)은 없다.
    REQUIRE(scene.Call(first.Value(), "Plain.Bump"));
    CHECK(scene.Scalar(first.Value(), "Plain", "Count") == 8);
    REQUIRE(scene.host.writeCount == 1);
    CHECK(scene.host.writes[0].handle == 101);
    CHECK(scene.host.writes[0].field == FieldNamed(*scene.module, "Plain", "Count"));
    REQUIRE(scene.Call(first.Value(), "Plain.Keep"));
    CHECK(scene.host.writeCount == 1);

    // COW 격리: A의 배열·문자열을 바꿔도 B와 캡처는 그대로다.
    REQUIRE(scene.Call(first.Value(), "Plain.Grow"));
    CHECK(scene.host.writeCount == 3);
    VmInstanceStorage a = scene.session.InstanceStorage(first.Value());
    VmInstanceStorage b = scene.session.InstanceStorage(second.Value());
    CHECK(scene.Buffer(a.buffers, "Plain", "Items")->count == 4);
    CHECK(VmStringOf(scene.Buffer(a.buffers, "Plain", "Label")) == StringView("hi!"));
    CHECK(scene.Buffer(b.buffers, "Plain", "Items")->count == 3);
    CHECK(VmStringOf(scene.Buffer(b.buffers, "Plain", "Label")) == StringView("hi"));
    CHECK(items->count == 3);
    CHECK(VmStringOf(label) == StringView("hi"));

    // host의 저장소 쓰기는 hook을 내지 않는다.
    VmFieldLocation count;
    REQUIRE(scene.session.FieldLocation(scene.linked, plain,
                                        FieldNamed(*scene.module, "Plain", "Count"), count));
    b.scalars[count.at] = 42;
    CHECK(scene.Scalar(second.Value(), "Plain", "Count") == 42);
    CHECK(scene.host.writeCount == 3);

    // 다른 클래스의 캡처로는 붙이지 않는다.
    const uint32 derived = scene.Class("Derived");
    CHECK(scene.session.AttachInstance(103, scene.linked, derived, &scene.initial).Error() ==
          ErrorCode::InvalidArgument);

    // 파생 클래스 캡처는 기반 사슬 전체다(기반 `$init` 먼저 — 기반 구역의 Count와 자기 Extra).
    VmInitialValues derivedValues(allocator);
    auto derivedCapture = scene.session.CaptureInitialValues(scene.linked, derived, derivedValues);
    REQUIRE(derivedCapture);
    CHECK(derivedCapture.Value() == VmCaptureOutcome::Captured);
    VmFieldLocation extra;
    REQUIRE(scene.session.FieldLocation(scene.linked, derived,
                                        FieldNamed(*scene.module, "Derived", "Extra"), extra));
    CHECK(derivedValues.scalars[extra.at] == 3);
    CHECK(derivedValues.scalars[count.at] == 7);
    CHECK(extra.at != count.at);
    scene.session.ReleaseInitialValues(derivedValues);

    // 유지 자원 필드: 획득 저장과 null로 비우는 쓰기 모두 바뀜이다(비교는 해제 전 — 리뷰 반영).
    const uint32 holder = scene.Class("Holder");
    VmInitialValues holderValues(allocator);
    auto holderCapture = scene.session.CaptureInitialValues(scene.linked, holder, holderValues);
    REQUIRE(holderCapture);
    auto held = scene.session.AttachInstance(
        105, scene.linked, holder,
        holderCapture.Value() == VmCaptureOutcome::Captured ? &holderValues : nullptr);
    REQUIRE(held);
    const uint32 before = scene.host.writeCount;
    REQUIRE(scene.Call(held.Value(), "Holder.Take"));
    CHECK(scene.host.writeCount == before + 1);
    REQUIRE(scene.Call(held.Value(), "Holder.Drop"));
    CHECK(scene.host.writeCount == before + 2);
    CHECK(scene.host.writes[before + 1].field == FieldNamed(*scene.module, "Holder", "Res"));
    CHECK(scene.host.released == 1);
    scene.session.ReleaseInitialValues(holderValues);

    // `$init`을 도는 기존 생성은 그대로다(캡처와 같은 값, hook 없음).
    VmCallResult init;
    auto created = scene.session.CreateInstance(104, scene.linked, plain, init);
    REQUIRE(created);
    CHECK(scene.Scalar(created.Value(), "Plain", "Count") == 7);
    CHECK(scene.host.writeCount == before + 2);
}

// NeedsInit 사유와 null 캡처 뒤 RunInit.
TEST(ScriptSession_NeedsInitForEffectsAndFaults) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Build(allocator));
    CHECK(scene.compiled.FirstDiagnostic() == StringView());

    // 엔진 함수(native)·난수·로그·fault는 캡처하지 않는다(부작용·비결정 — 9절).
    const uint32 effects = scene.Class("Effects");
    REQUIRE(effects != NoBytecodeIndex);
    const StringView initializers[] = {"PingInit", "RollInit", "LogInit", "FaultInit"};
    for (const StringView initializer : initializers) {
        scene.PatchInitializer("Effects", initializer);
        VmInitialValues values(allocator);
        auto captured = scene.session.CaptureInitialValues(scene.linked, effects, values);
        REQUIRE(captured);
        CHECK(captured.Value() == VmCaptureOutcome::NeedsInit);
        CHECK(values.module == nullptr);
        CHECK(values.scalars.IsEmpty());
    }

    CHECK(scene.host.nativeCalls == 0);

    // null 캡처로 붙이면 0이고, RunInit이 `$init`을 한 번 돌린다(엔진 호출 포함, hook 없음).
    scene.PatchInitializer("Effects", "PingInit");
    auto attached = scene.session.AttachInstance(201, scene.linked, effects, nullptr);
    REQUIRE(attached);
    CHECK(scene.Scalar(attached.Value(), "Effects", "Value") == 0);
    auto ran = scene.session.RunInit(attached.Value());
    REQUIRE(ran);
    CHECK(ran.Value().outcome == VmOutcome::Returned);
    CHECK(scene.host.nativeCalls == 1);
    CHECK(scene.host.writeCount == 0);

    // fault는 결과로 알리고 기록하며(32.110절 f3c-D3) instance는 남는다.
    const usize faultsBefore = scene.session.Faults().Size();
    scene.PatchInitializer("Effects", "FaultInit");
    auto broken = scene.session.AttachInstance(202, scene.linked, effects, nullptr);
    REQUIRE(broken);
    auto faulted = scene.session.RunInit(broken.Value());
    REQUIRE(faulted);
    CHECK(faulted.Value().outcome == VmOutcome::Faulted);
    REQUIRE(scene.session.Faults().Size() == faultsBefore + 1);
    CHECK(scene.session.Faults()[faultsBefore].instance == 202);
    CHECK(scene.session.Find(202) == broken.Value());
    CHECK(scene.session.RunInit(999).Error() == ErrorCode::InvalidArgument);

    // instance 메모리 예산을 넘는 캡처는 NeedsInit이다.
    VmSessionBudgets tight = scene.session.Budgets();
    tight.instanceMemory = 4;
    REQUIRE(scene.session.SetBudgets(tight));
    VmInitialValues big(allocator);
    auto overBudget = scene.session.CaptureInitialValues(scene.linked, scene.Class("Plain"), big);
    REQUIRE(overBudget);
    CHECK(overBudget.Value() == VmCaptureOutcome::NeedsInit);
}

} // namespace script_session_capture_tests_file
