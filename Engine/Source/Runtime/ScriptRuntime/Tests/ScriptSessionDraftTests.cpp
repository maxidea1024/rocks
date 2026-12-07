#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <SparksVm/Vm.h>
#include <SparksVm/VmSession.h>
#include <TestSupport/Test.h>
#include "ScriptRuntimeTestSupport.h"

// 소유 component 필드 초안 시험이다(Docs/Design/ScriptRuntime/08-EI2f9.ko.md f9-D3 — EI2f9b):
// 초기값 캡처 중 `NEWC`가 host의 초안 handle로 초안을 만들고, 초안 필드 쓰기(Scalar·Buf)는 host를
// 부르지 않고 기록되며, 초안이 놓인 instance Ref 자리는 비워진다. 기반 사슬 초안, 재생 호출 창,
// 거부 경우 (host가 초안을 주지 않음·비결정 handle·필드에 두지 않음·두 자리·초안 읽기·캡처 밖
// NEWC)는 NeedsInit 또는 fault다. 거부 경우는 `$init` 번호를 같은 모양의 함수로 바꿔 손으로 만든
// bytecode를 모사한다(SL 필드 초기값은 component 생성 그 자체만 허용한다).
using namespace rocks;
using namespace rocks::sparks;
using namespace rocks::test::script_runtime;
namespace script_session_draft_tests_file {

namespace {

constexpr StringView Schema = R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Thing", "id": "53534454000000000000000000000001", "kind": "object", "scriptExtensible": true },
{ "name": "Component", "id": "53534454000000000000000000000002", "kind": "object" },
{ "name": "Collider", "id": "53534454000000000000000000000003", "kind": "object", "base": "Component", "fields": [
  { "name": "Radius", "id": "53534454000000000000000000000301", "type": "float32", "access": "readWrite" },
  { "name": "Count", "id": "53534454000000000000000000000302", "type": "int32", "access": "readWrite" },
  { "name": "Label", "id": "53534454000000000000000000000303", "type": "string", "access": "readWrite" },
  { "name": "Target", "id": "53534454000000000000000000000304", "type": "Component?", "access": "readWrite" } ] }
] })";

constexpr StringView Program = R"(open class Owner : Thing {
    let Range = Collider(Radius: 200.0, Count: 3, Label: "r", Target: null);
    let Plain = Collider();
    var Score = 2;
}

class Child : Owner {
    let Extra = Collider(Count: 9);
}

class Spare : Thing {
    var First: Collider?;
    var Second: Collider?;
    var Pack: Array<Collider>;

    fn Twice() {
        let made = Collider(Count: 1);
        First = made;
        Second = made;
    }

    fn Once() {
        First = Collider(Count: 1);
    }

    fn Nest() {
        let inner = Collider();
        First = Collider(Target: inner);
    }

    fn Reread() {
        First = Collider();
        Second = First;
    }

    fn Listed() {
        let made = Collider();
        First = made;
        Pack = [made];
    }
}

fn DropInit(owner: Thing?) {
    let made = Collider(Count: 1);
    if (made == made && owner != null) {
        return;
    }
}

fn ReadInit(owner: Thing?) {
    let made = Collider(Count: 1);
    if (made.Count > 5 && owner != null) {
        return;
    }
}
)";

constexpr uint64 TypeBinding = 50;
constexpr uint64 RadiusBinding = 1;
constexpr uint64 CountBinding = 2;
constexpr uint64 LabelBinding = 3;
constexpr uint64 TargetBinding = 4;
constexpr uint64 DraftBase = uint64(1) << 62;

// 엔진 없이 session을 돌리는 host다: 초안 handle은 DraftBase + index(drift면 호출마다 늘어난다 —
// 비결정 모사, zero면 0 — 초안을 받지 않는 host)이고, SetField 호출을 센다.
class DraftHost final : public VmHost {
public:
    bool zero = false;
    bool drift = false;
    uint32 handed = 0;
    uint32 setFields = 0;
    uint32 aliveDrafts = 0;

    Result<VmHostBinding> Bind(const VmBindRequest& request,
                               StringBuilderBase& reason) noexcept override {
        VmHostBinding binding;
        if (request.kind == BytecodeRefKind::Type) {
            binding.id = TypeBinding;
            return Result<VmHostBinding>::Success(binding);
        }

        if (request.kind == BytecodeRefKind::Field) {
            binding.slots = 1;
            if (request.name == "Collider.Radius") {
                binding.id = RadiusBinding;
            } else if (request.name == "Collider.Count") {
                binding.id = CountBinding;
            } else if (request.name == "Collider.Label") {
                binding.id = LabelBinding;
                binding.bank = 2;
            } else if (request.name == "Collider.Target") {
                binding.id = TargetBinding;
                binding.bank = 1;
            } else {
                reason.AppendFormat("'{}' is not a fixture field", request.name);
                return Result<VmHostBinding>::Failure(ErrorCode::Unsupported);
            }

            return Result<VmHostBinding>::Success(binding);
        }

        reason.AppendFormat("'{}' is not bound by the draft host", request.name);
        return Result<VmHostBinding>::Failure(ErrorCode::Unsupported);
    }

    bool IsAlive(uint64 handle) noexcept override {
        // 초안 handle은 객체가 아니다(VM이 넘기지 않는다 — 넘기면 센다).
        aliveDrafts += handle >= DraftBase ? 1 : 0;
        return handle != 0 && handle < DraftBase;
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
        ++setFields;
        return VmFaultKind::ContractViolation;
    }

    VmFaultKind CallNative(VmHostCall&) noexcept override {
        return VmFaultKind::ContractViolation;
    }

    VmFaultKind MakeLiteral(VmHostCall&) noexcept override {
        return VmFaultKind::ContractViolation;
    }

    uint64 ComponentDraftHandle(uint32 index) noexcept override {
        if (zero) {
            return 0;
        }

        return DraftBase + (drift ? handed++ : index);
    }
};

// 클래스 className의 필드 fieldName의 instance Ref 자리다(없으면 NoBytecodeIndex).
uint32 RefSlotOf(VmSession& session, const VmLinkedModule& linked, StringView className,
                 StringView fieldName) noexcept {
    const BytecodeModule& module = linked.Module();
    const uint32 classIndex = ClassNamed(module, className);
    if (classIndex == NoBytecodeIndex) {
        return NoBytecodeIndex;
    }

    const BytecodeClass& entry = module.classes[classIndex];
    for (uint32 at = entry.firstField; at < entry.firstField + entry.fieldCount; ++at) {
        if (module.String(module.classFields[at].name) != fieldName) {
            continue;
        }

        VmFieldLocation location;
        if (!session.FieldLocation(linked, classIndex, at, location) || location.bank != 1) {
            return NoBytecodeIndex;
        }

        return location.at;
    }

    return NoBytecodeIndex;
}

struct Scene {
    explicit Scene(Allocator& allocator) noexcept
        : compiled(allocator), linked(allocator), session(allocator, &host), initial(allocator) {
    }

    ~Scene() {
        session.ReleaseInitialValues(initial);
        session.DetachAll();
    }

    Compiled compiled;
    DraftHost host;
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

    Result<VmCaptureOutcome> Capture(StringView className) noexcept {
        return session.CaptureInitialValues(linked, Class(className), initial);
    }

    void PatchInitializer(StringView className, StringView function) noexcept {
        auto& classes = const_cast<BytecodeModule*>(module)->classes;
        classes[Class(className)].initializer = FunctionNamed(*module, function);
    }

    // draft 초안의 binding 쓰기 번호다(없으면 NoBytecodeIndex).
    uint32 WriteOf(uint32 draft, uint64 binding) const noexcept {
        for (usize at = 0; at < initial.componentWrites.Size(); ++at) {
            const VmComponentWrite& write = initial.componentWrites[at];
            if (write.draft == draft && write.binding == binding) {
                return static_cast<uint32>(at);
            }
        }

        return NoBytecodeIndex;
    }
};

bool NeedsInit(const Result<VmCaptureOutcome>& captured) noexcept {
    return captured && captured.Value() == VmCaptureOutcome::NeedsInit;
}

} // namespace

// 초안 생성·쓰기 기록·Ref 자리 비우기, 재생 호출 창, 캡처로 붙인 instance의 자리는 0이다.
TEST(ScriptSession_ComponentDraftsAreCaptured) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Build(allocator));
    auto captured = scene.Capture("Owner");
    REQUIRE(captured);
    REQUIRE(captured.Value() == VmCaptureOutcome::Captured);
    REQUIRE(scene.initial.components.Size() == 2);
    CHECK(scene.host.setFields == 0);

    const uint32 range = RefSlotOf(scene.session, scene.linked, "Owner", "Range");
    const uint32 plain = RefSlotOf(scene.session, scene.linked, "Owner", "Plain");
    REQUIRE(range != NoBytecodeIndex && plain != NoBytecodeIndex);
    const VmComponentDraft& first = scene.initial.components[0];
    const VmComponentDraft& second = scene.initial.components[1];
    CHECK(first.module == &scene.linked);
    CHECK(first.typeBinding == TypeBinding);
    CHECK(first.handle == DraftBase);
    CHECK(first.refSlot == range);
    CHECK(second.handle == DraftBase + 1);
    CHECK(second.refSlot == plain);
    CHECK(scene.initial.refs[range] == 0);
    CHECK(scene.initial.refs[plain] == 0);

    // Range의 쓰기 넷(인자 순서 — Scalar·Buf·Ref), Plain은 쓰기 없음.
    CHECK(scene.initial.componentWrites.Size() == 4);
    const uint32 radius = scene.WriteOf(0, RadiusBinding);
    const uint32 count = scene.WriteOf(0, CountBinding);
    const uint32 label = scene.WriteOf(0, LabelBinding);
    REQUIRE(radius != NoBytecodeIndex && count != NoBytecodeIndex && label != NoBytecodeIndex);
    const uint32 target = scene.WriteOf(0, TargetBinding);
    REQUIRE(target != NoBytecodeIndex);
    CHECK(radius < count && count < label && label < target);
    CHECK(scene.initial.componentWrites[target].bank == 1);
    CHECK(scene.initial.componentValues[scene.initial.componentWrites[target].at] == 0);
    CHECK(!scene.initial.componentWrites[count].local);
    CHECK(scene.initial.componentWrites[count].bank == 0);
    CHECK(scene.initial.componentValues[scene.initial.componentWrites[count].at] == 3);
    CHECK(scene.initial.componentWrites[label].bank == 2);

    // 재생 호출 창: 묶음 번호와 그 쓰기의 값(Buf는 같은 버퍼).
    VmHostCall call;
    REQUIRE(scene.session.DraftWriteCall(scene.initial, count, call));
    CHECK(call.Binding() == CountBinding);
    REQUIRE(call.Scalars().Size() == 1);
    CHECK(call.Scalars()[0] == 3);
    CHECK(call.Refs().Size() == 0);
    REQUIRE(scene.session.DraftWriteCall(scene.initial, label, call));
    CHECK(call.Binding() == LabelBinding);
    REQUIRE(call.Buffers().Size() == 1);
    CHECK(VmStringOf(call.Buffers()[0]) == StringView("r"));
    REQUIRE(scene.session.DraftWriteCall(scene.initial, target, call));
    CHECK(call.Binding() == TargetBinding);
    REQUIRE(call.Refs().Size() == 1);
    CHECK(call.Refs()[0] == 0);
    CHECK(call.Scalars().Size() == 0);
    CHECK(!scene.session.DraftWriteCall(
        scene.initial, static_cast<uint32>(scene.initial.componentWrites.Size()), call));

    // 캡처로 붙인 instance: component 자리는 0(host hook이 채운다 — f9c), 다른 필드는 캡처 값.
    auto instance =
        scene.session.AttachInstance(101, scene.linked, scene.Class("Owner"), &scene.initial);
    REQUIRE(instance);
    const VmInstanceStorage storage = scene.session.InstanceStorage(instance.Value());
    CHECK(storage.refs[range] == 0);
    CHECK(storage.refs[plain] == 0);
}

// 기반 사슬: 파생 캡처는 기반 초안 먼저, 번호는 캡처 한 번 안에서 0부터다(다시 캡처해도 같다).
TEST(ScriptSession_ComponentDraftsFollowChain) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Build(allocator));
    auto captured = scene.Capture("Child");
    REQUIRE(captured);
    REQUIRE(captured.Value() == VmCaptureOutcome::Captured);
    REQUIRE(scene.initial.components.Size() == 3);
    CHECK(scene.initial.components[2].handle == DraftBase + 2);
    CHECK(scene.initial.components[2].refSlot ==
          RefSlotOf(scene.session, scene.linked, "Child", "Extra"));
    const uint32 extra = scene.WriteOf(2, CountBinding);
    REQUIRE(extra != NoBytecodeIndex);
    CHECK(scene.initial.componentValues[scene.initial.componentWrites[extra].at] == 9);

    auto again = scene.Capture("Child");
    REQUIRE(again);
    CHECK(again.Value() == VmCaptureOutcome::Captured);
    CHECK(scene.initial.components.Size() == 3);
    CHECK(scene.initial.components[0].handle == DraftBase);
}

// 초안을 받지 않는 host·비결정 handle은 NeedsInit이다(out은 비운다).
TEST(ScriptSession_ComponentDraftsNeedHost) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Build(allocator));
    scene.host.zero = true;
    CHECK(NeedsInit(scene.Capture("Owner")));
    CHECK(scene.initial.components.Size() == 0);
    scene.host.zero = false;
    scene.host.drift = true;
    CHECK(NeedsInit(scene.Capture("Owner")));
    CHECK(scene.initial.components.Size() == 0);
    CHECK(scene.initial.componentWrites.Size() == 0);
}

// 초안을 필드에 두지 않음·두 자리·초안 읽기는 NeedsInit이고, host SetField는 불리지 않는다.
TEST(ScriptSession_ComponentDraftContract) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Build(allocator));
    scene.PatchInitializer("Spare", "DropInit");
    CHECK(NeedsInit(scene.Capture("Spare")));
    // 초안 비교(Alive)는 host에 초안을 넘기지 않는다.
    CHECK(scene.host.aliveDrafts == 0);
    // 초안을 다른 초안의 값으로·임시 저장소에서 다시 읽기·배열 원소로 담기는 계약 위반이다.
    scene.PatchInitializer("Spare", "Spare.Nest");
    CHECK(NeedsInit(scene.Capture("Spare")));
    scene.PatchInitializer("Spare", "Spare.Reread");
    CHECK(NeedsInit(scene.Capture("Spare")));
    scene.PatchInitializer("Spare", "Spare.Listed");
    CHECK(NeedsInit(scene.Capture("Spare")));
    scene.PatchInitializer("Spare", "ReadInit");
    CHECK(NeedsInit(scene.Capture("Spare")));
    scene.PatchInitializer("Spare", "Spare.Twice");
    CHECK(NeedsInit(scene.Capture("Spare")));
    // 한 자리면 받는다(같은 모양의 메서드 — `var` 필드도 자리 하나면 초안이다).
    scene.PatchInitializer("Spare", "Spare.Once");
    auto once = scene.Capture("Spare");
    REQUIRE(once);
    CHECK(once.Value() == VmCaptureOutcome::Captured);
    CHECK(scene.initial.components.Size() == 1);
    CHECK(scene.host.setFields == 0);
}

// 캡처 밖 NEWC(`$init` 실행·메서드 호출)는 계약 위반 fault다.
TEST(ScriptSession_ComponentOutsideCaptureFaults) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Build(allocator));
    auto instance = scene.session.AttachInstance(101, scene.linked, scene.Class("Owner"), nullptr);
    REQUIRE(instance);
    auto init = scene.session.RunInit(instance.Value());
    REQUIRE(init);
    CHECK(init.Value().outcome == VmOutcome::Faulted);
    CHECK(init.Value().fault.kind == VmFaultKind::ContractViolation);

    auto spare = scene.session.AttachInstance(102, scene.linked, scene.Class("Spare"), nullptr);
    REQUIRE(spare);
    auto called = scene.session.Call(spare.Value(), scene.linked,
                                     FunctionNamed(*scene.module, "Spare.Once"), {}, {}, {});
    REQUIRE(called);
    CHECK(called.Value().outcome == VmOutcome::Faulted);
    CHECK(scene.host.setFields == 0);
}

} // namespace script_session_draft_tests_file
