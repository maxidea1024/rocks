#include <ScriptInput/ScriptInputBridge.h>

#include <AssetRuntime/AssetManager.h>
#include <Base/NumericLimits.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Gameplay/Components/InputComponent.generated.h>
#include <Gameplay/Components/InputComponent.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <InputActions/ActionNameDictionary.h>
#include <InputActions/InputActionBindings.h>
#include <Platform/Memory.h>
#include <ScriptAssets/ScriptAssetBridge.h>
#include <ScriptRuntime/ScriptHost.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptWorld/ScriptInputSystem.generated.h>
#include <ScriptWorld/ScriptInputSystem.h>
#include <SparksVm/Vm.h>
#include <SparksVm/VmBuffer.h>
#include <SparksVm/VmHost.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>
#include "ScriptInputAllocator.h"
#include "ScriptInputLog.h"

// Sparks 입력 bridge 구현이다(Docs/Design/ScriptRuntime/20-EI5c.ko.md 24.5절 c2-D5·24.8절 c3-D4·
// 24.11절 c4-D2·24.13절 c4b-D2–D4).
namespace rocks {

namespace {

constexpr StringView ActionLiteralKind = "InputAction";
constexpr StringView ActionValueName = "InputAction.Value";
// `InputAction.Value`의 서술자다(SparksVm 6a절 — 수신자 `x` Ref 1, 결과 `v3` Scalar 3).
constexpr StringView ActionValueDescriptor = "x>v3";
constexpr usize ActionValueScalars = 3;
constexpr StringView ActionFindName = "InputAction.Find";
// `InputAction.Find(s): InputAction?`의 서술자다(인자 string Buf 1, 결과 `?<x>` Ref 1 — null은
// 없음).
constexpr StringView ActionFindDescriptor = "s>?<x>";
constexpr StringView NoActionDictionaryReason =
    "no action name dictionary is given to the script input bridge";
// phase 언어 이벤트의 서술자다(수신자 `x` Ref 1, 인자·결과 없음 — c3-D4).
constexpr StringView PhaseEventDescriptor = "x>void";
constexpr StringView StartContextName = "Input.StartContext";
// `Input.StartContext(context, priority)`의 서술자다(수신자 Input Ref, context 에셋 값 Ref,
// priority Scalar i64 — 결과 `?<x>` Ref 1, null은 획득 실패, c4b-D2).
constexpr StringView StartContextDescriptor = "x,x,i64>?<x>";
// 창 자리다: Ref 0 수신자, 1 context. Scalar 0 priority.
constexpr usize StartContextAssetRef = 1;
constexpr usize StartContextRefs = 2;
// 유지 자원 칸 번호의 칸 bit 수다(번호 = 세대 << 칸 bit | 칸 — ScriptInputMaxContextHolds가
// 들어간다).
constexpr uint32 HoldSlotBits = 16;
constexpr uint64 HoldSlotMask = (uint64(1) << HoldSlotBits) - 1;
// 칸 세대의 폭이다(24비트 — 0을 건너뛴다).
constexpr uint32 HoldGenerationMask = (uint32(1) << 24) - 1;
static_assert(ScriptInputMaxContextHolds <= (uint32(1) << HoldSlotBits),
              "context hold slots must fit their bit field");

uint32 NextHoldGeneration(uint32 generation) noexcept {
    const uint32 next = (generation + 1) & HoldGenerationMask;
    return next == 0 ? 1 : next;
}

// phase 언어 이벤트 이름과 그 ActionEvent bit다(c3-D4 — 값 = bit).
struct InputPhaseEvent {
    StringView name;
    input::ActionEvent event;
};

constexpr InputPhaseEvent InputPhaseEvents[] = {
    {"InputAction.Started", input::ActionEvent::Started},
    {"InputAction.Triggered", input::ActionEvent::Triggered},
    {"InputAction.Ongoing", input::ActionEvent::Ongoing},
    {"InputAction.Completed", input::ActionEvent::Completed},
    {"InputAction.Cancelled", input::ActionEvent::Canceled},
};

const ScriptInputBridge& BridgeOf(void* context) noexcept {
    return *static_cast<const ScriptInputBridge*>(context);
}

// host 값 번호가 사전 안 액션 번호면 그 번호, 아니면 NoActionName이다.
uint32 ActionIndexOf(const input::ActionNameDictionary& actions, uint64 index) noexcept {
    if (index > NumericLimits<uint32>::Max() ||
        !actions.Contains(static_cast<input::ActionNameIndex>(index))) {
        return input::NoActionName;
    }

    return static_cast<uint32>(index);
}

Result<ScriptLiteralValue> BindActionLiteral(void* context, const ScriptLiteralRequest& request,
                                             StringBuilderBase& reason) noexcept {
    using Out = Result<ScriptLiteralValue>;
    const input::ActionNameDictionary* actions = BridgeOf(context).Actions();
    if (actions == nullptr) {
        reason.Append(NoActionDictionaryReason);
        return Out::Failure(ErrorCode::WrongContext);
    }

    if (!request.namedArguments.IsEmpty()) {
        reason.Append("an input action literal takes no named arguments");
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    const input::ActionNameIndex index = actions->Find(request.text);
    if (index == input::NoActionName) {
        reason.AppendFormat("unknown input action '{}' (not in the action name dictionary)",
                            request.text);
        return Out::Failure(ErrorCode::NotFound);
    }

    ScriptLiteralValue value;
    value.value = index;
    value.bank = static_cast<uint8>(sparks::BytecodeBank::Ref);
    value.slots = 1;
    return Out::Success(value);
}

sparks::VmFaultKind MakeActionLiteral(void* context, uint64 value,
                                      sparks::VmHostCall& call) noexcept {
    const input::ActionNameDictionary* actions = BridgeOf(context).Actions();
    if (call.Refs().Size() < 1 || actions == nullptr ||
        ActionIndexOf(*actions, value) == input::NoActionName) {
        return sparks::VmFaultKind::ContractViolation; // bind가 정한 번호다 — 계약 위반
    }

    call.Refs()[0] = MakeScriptHostValue(ScriptHostValueKind::InputAction, value);
    return sparks::VmFaultKind::None;
}

bool IsKnownAction(void* context, uint64 index) noexcept {
    const input::ActionNameDictionary* actions = BridgeOf(context).Actions();
    return actions != nullptr && ActionIndexOf(*actions, index) != input::NoActionName;
}

// 사전 번호 → 액션 실효 id다(스크립트 InputAction 필드의 엔진 칸 — ScriptRuntime 23장 27.13절
// g5-D2).
bool ActionIdOf(void* context, uint64 index, Guid& out) noexcept {
    const input::ActionNameDictionary* actions = BridgeOf(context).Actions();
    if (actions == nullptr) {
        return false;
    }

    const input::ActionNameIndex action = ActionIndexOf(*actions, index);
    if (action == input::NoActionName) {
        return false;
    }

    out = actions->IdOf(action);
    return true;
}

// 액션 실효 id → 사전 번호다(사전에 없는 id는 거짓).
bool ActionOfId(void* context, const Guid& id, TypeId, uint64& index) noexcept {
    const input::ActionNameDictionary* actions = BridgeOf(context).Actions();
    if (actions == nullptr) {
        return false;
    }

    const input::ActionNameIndex action = actions->FindById(id);
    if (action == input::NoActionName) {
        return false;
    }

    index = action;
    return true;
}

Result<uint64> BindActionValue(void* context, StringView name, StringView descriptor, TypeId,
                               StringBuilderBase& reason) noexcept {
    if (name != ActionValueName) {
        reason.Append("the script input bridge has no host function with this name");
        return Result<uint64>::Failure(ErrorCode::NotFound);
    }

    if (descriptor != ActionValueDescriptor) {
        reason.AppendFormat("descriptor '{}' does not match the host signature '{}'", descriptor,
                            ActionValueDescriptor);
        return Result<uint64>::Failure(ErrorCode::InvalidArgument);
    }

    if (BridgeOf(context).Actions() == nullptr) {
        reason.Append(NoActionDictionaryReason);
        return Result<uint64>::Failure(ErrorCode::WrongContext);
    }

    return Result<uint64>::Success(0);
}

Result<uint64> BindActionFind(void* context, StringView name, StringView descriptor, TypeId,
                              StringBuilderBase& reason) noexcept {
    if (name != ActionFindName) {
        reason.Append("the script input bridge has no host function with this name");
        return Result<uint64>::Failure(ErrorCode::NotFound);
    }

    if (descriptor != ActionFindDescriptor) {
        reason.AppendFormat("descriptor '{}' does not match the host signature '{}'", descriptor,
                            ActionFindDescriptor);
        return Result<uint64>::Failure(ErrorCode::InvalidArgument);
    }

    if (BridgeOf(context).Actions() == nullptr) {
        reason.Append(NoActionDictionaryReason);
        return Result<uint64>::Failure(ErrorCode::WrongContext);
    }

    return Result<uint64>::Success(0);
}

// `InputAction.Find(s)` — 사전에 있으면 리터럴과 같은 host 값, 없거나 빈 문자열이면 null(fault가
// 아니다, c4-D2).
sparks::VmFaultKind CallActionFind(void* context, uint64, sparks::VmHostCall& call) noexcept {
    const input::ActionNameDictionary* actions = BridgeOf(context).Actions();
    if (actions == nullptr || call.Buffers().Size() < 1 || call.Refs().Size() < 1) {
        return sparks::VmFaultKind::ContractViolation; // 묶을 때 맞췄다 — 계약 위반
    }

    const input::ActionNameIndex index = actions->Find(sparks::VmStringOf(call.Buffers()[0]));
    call.Refs()[0] = index == input::NoActionName
                         ? 0
                         : MakeScriptHostValue(ScriptHostValueKind::InputAction, index);
    return sparks::VmFaultKind::None;
}

sparks::VmFaultKind CallActionValue(void* context, uint64, sparks::VmHostCall& call) noexcept {
    const ScriptInputBridge& bridge = BridgeOf(context);
    const input::ActionNameDictionary* actions = bridge.Actions();
    if (actions == nullptr || call.Refs().Size() < 1 ||
        call.Scalars().Size() < ActionValueScalars) {
        return sparks::VmFaultKind::ContractViolation; // 묶을 때 맞췄다 — 계약 위반
    }

    const uint64 receiver = call.Refs()[0];
    const uint32 action = ScriptHostValueKindOf(receiver) == ScriptHostValueKind::InputAction
                              ? ActionIndexOf(*actions, ScriptHostValueIndexOf(receiver))
                              : input::NoActionName;
    if (action == input::NoActionName) {
        Log::Error(LogScriptInput,
                   "InputAction.Value got a receiver ({Value}) that is not an input action of the "
                   "action name dictionary",
                   receiver);
        return sparks::VmFaultKind::ContractViolation;
    }

    const Vec3d value = bridge.ActionValue(action, call.Viewer());
    call.Scalars()[0] = platform::BitCast<uint64>(value.x);
    call.Scalars()[1] = platform::BitCast<uint64>(value.y);
    call.Scalars()[2] = platform::BitCast<uint64>(value.z);
    return sparks::VmFaultKind::None;
}

Result<uint64> BindPhaseEvent(void* context, StringView name, StringView descriptor,
                              StringBuilderBase& reason) noexcept {
    const InputPhaseEvent* found = nullptr;
    for (const InputPhaseEvent& phase : InputPhaseEvents) {
        if (phase.name == name) {
            found = &phase;
            break;
        }
    }

    if (found == nullptr) {
        reason.Append("the script input bridge has no input phase event with this name");
        return Result<uint64>::Failure(ErrorCode::NotFound);
    }

    if (descriptor != PhaseEventDescriptor) {
        reason.AppendFormat("descriptor '{}' does not match the input phase event signature '{}'",
                            descriptor, PhaseEventDescriptor);
        return Result<uint64>::Failure(ErrorCode::InvalidArgument);
    }

    if (BridgeOf(context).Actions() == nullptr) {
        reason.Append(NoActionDictionaryReason);
        return Result<uint64>::Failure(ErrorCode::WrongContext);
    }

    return Result<uint64>::Success(static_cast<uint64>(found->event));
}

bool IsPhaseEventValue(uint64 phase) noexcept {
    for (const InputPhaseEvent& event : InputPhaseEvents) {
        if (static_cast<uint64>(event.event) == phase) {
            return true;
        }
    }

    return false;
}

// 입력 phase 전달이다(c3-D4 — 그 구독자에게만, 인자 없음). session이 닫혔으면 끊기 통지가 묶음을
// 지우기 전이라 받을 instance가 없다. 붙지 않은 구독자는 묶음이 끊기 통지를 놓쳤다는 뜻이라 크게
// 알린다. 상한·할당 실패는 VM이 버림 수에 센다.
void PostInputPhase(const ScriptInputBridge& bridge, uint64 subscriber, uint64 publisher,
                    const sparks::VmEventKey& key) noexcept {
    ScriptSession* session = bridge.Session();
    ScriptRuntime* runtime = session != nullptr ? session->Runtime() : nullptr;
    if (runtime == nullptr) {
        return;
    }

    auto posted = runtime->Session().PostNativeTo(subscriber, publisher, key, {}, {}, {});
    if (!posted && posted.Error() == ErrorCode::NotFound) {
        Log::Error(LogScriptInput,
                   "Input phase event '{Name}' has a binding for a script instance ({Value}) that "
                   "is not attached (the disconnect notice was missed)",
                   key.name, subscriber);
    }
}

// actor의 스크립트 입력 컴포넌트다(c3-D4): Pawn 플레이어 입력 컴포넌트가 아닌 첫 살아 있는
// InputComponent, 없으면 새로 만든다. 할당 실패는 OutOfMemory, 만들기 실패는 그 오류다.
Result<ObjectHandle> ScriptInputComponentOf(World& world, ObjectHandle actor) noexcept {
    auto playerInput =
        world.With<Pawn>(actor, [](Pawn& pawn) noexcept { return pawn.PlayerInputComponent(); });
    const ObjectHandle excluded = playerInput ? playerInput.Value() : ObjectHandle{};

    Array<ObjectHandle> components(detail::ScriptInputAllocator());
    bool complete = true;
    auto copied = world.With<Actor>(actor, [&](Actor& value) noexcept {
        const Span<const ObjectHandle> owned = value.Components();
        if (!components.TryEnsureCapacity(owned.Size())) {
            complete = false;
            return;
        }

        for (const ObjectHandle component : owned) {
            (void)components.TryPushBack(component);
        }
    });
    if (!copied) {
        return Result<ObjectHandle>::Failure(copied.Error());
    }

    if (!complete) {
        return Result<ObjectHandle>::Failure(ErrorCode::OutOfMemory);
    }

    for (const ObjectHandle component : components) {
        if (component == excluded) {
            continue;
        }

        auto state = world.GetComponentState(component);
        if (!state || state.Value() == ComponentState::PendingDestroy) {
            continue;
        }

        if (world.With<InputComponent>(component, [](InputComponent&) noexcept {})) {
            return Result<ObjectHandle>::Success(component);
        }
    }

    return world.AddComponent<InputComponent>(actor);
}

// actor가 PlayerController면 그 자신, PlayerController가 조종하는 Pawn이면 그 Controller다. 아니면
// null이다.
ObjectHandle PlayerControllerFor(World& world, ObjectHandle actor) noexcept {
    if (world.With<PlayerController>(actor, [](PlayerController&) noexcept {})) {
        return actor;
    }

    auto controller =
        world.With<Pawn>(actor, [](Pawn& pawn) noexcept { return pawn.ControllerHandle(); });
    if (!controller || controller.Value().IsNull() ||
        !world.With<PlayerController>(controller.Value(), [](PlayerController&) noexcept {})) {
        return ObjectHandle{};
    }

    return controller.Value();
}

} // namespace

ScriptInputBridge::ScriptInputBridge(const input::ActionNameDictionary* actions,
                                     ScriptAssetBridge* assets) noexcept
    : actions_(actions), assets_(assets), bindings_(detail::ScriptInputAllocator()),
      holds_(detail::ScriptInputAllocator()) {
}

ScriptInputBridge::ScriptInputBridge(WindowActionsTag, ScriptAssetBridge* assets) noexcept
    : assets_(assets), windowActions_(true), bindings_(detail::ScriptInputAllocator()),
      holds_(detail::ScriptInputAllocator()) {
}

ScriptSessionExtension ScriptInputBridge::Extension() noexcept {
    return ScriptSessionExtension{ExtensionName, this, &ScriptInputBridge::Install};
}

Result<void> ScriptInputBridge::Install(void* context, ScriptSession& session,
                                        ScriptRuntime& runtime,
                                        StringBuilderBase& reason) noexcept {
    ScriptInputBridge& bridge = *static_cast<ScriptInputBridge*>(context);
    if (bridge.session_ != nullptr && bridge.session_ != &session) {
        Log::Error(LogScriptInput,
                   "Script input bridge refused a second script session (one bridge serves one "
                   "session)");
        reason.Append("the script input bridge already serves another script session");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 에셋 값의 lease는 에셋 bridge가 쥔다(c4b-D6 — 같은 session에 먼저 install).
    if (bridge.assets_ != nullptr && bridge.assets_->Session() != &session) {
        reason.Append("the script input bridge needs the script asset bridge installed first in "
                      "the same session");
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    // 창 사전 방식은 묶는 World의 바깥 창에서 사전을 찾는다(e-D3·e3-D8 — runtime을 새로 만드는
    // 묶기마다). 조용히 사전 없는 runtime을 만들지 않는다.
    if (bridge.windowActions_) {
        // 앞 runtime 때 찾은 사전은 이 묶기의 창 것이 아닐 수 있다(실패해도 남기지 않는다).
        bridge.actions_ = nullptr;
        const World* world = session.SettingsWorld();
        void* found = world != nullptr
                          ? world->FindOuterSubsystem(SubsystemKeyOf<input::ActionNameDictionary>())
                          : nullptr;
        if (found == nullptr) {
            reason.Append("the World's outer window has no input action dictionary; open Game "
                          "Worlds through a GameInstance");
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        bridge.actions_ = static_cast<const input::ActionNameDictionary*>(found);
    }

    const ScriptLiteralProvider literal{ActionLiteralKind, &bridge, &BindActionLiteral,
                                        &MakeActionLiteral};
    if (auto registered = runtime.RegisterLiteralProvider(literal); !registered) {
        reason.AppendFormat("the input action literal provider could not be registered ({})",
                            ErrorCodeName(registered.Error()));
        return registered;
    }

    const ScriptLanguageFunction value{ActionValueName, &bridge, &BindActionValue, &CallActionValue,
                                       ScriptAccess::World};
    if (auto registered = runtime.RegisterLanguageFunction(value); !registered) {
        reason.AppendFormat("the host function '{}' could not be registered ({})", ActionValueName,
                            ErrorCodeName(registered.Error()));
        return registered;
    }

    const ScriptLanguageFunction find{ActionFindName, &bridge, &BindActionFind, &CallActionFind,
                                      ScriptAccess::World};
    if (auto registered = runtime.RegisterLanguageFunction(find); !registered) {
        reason.AppendFormat("the host function '{}' could not be registered ({})", ActionFindName,
                            ErrorCodeName(registered.Error()));
        return registered;
    }

    for (const InputPhaseEvent& phase : InputPhaseEvents) {
        const ScriptLanguageEvent event{phase.name,
                                        &bridge,
                                        &BindPhaseEvent,
                                        &ScriptInputBridge::ConnectPhase,
                                        &ScriptInputBridge::DisconnectPhase,
                                        ScriptAccess::World};
        if (auto registered = runtime.RegisterLanguageEvent(event); !registered) {
            reason.AppendFormat("the language event '{}' could not be registered ({})", phase.name,
                                ErrorCodeName(registered.Error()));
            return registered;
        }
    }

    ScriptHostValueOps ops;
    ops.toId = &ActionIdOf;
    ops.fromId = &ActionOfId;
    if (auto registered = runtime.RegisterHostValueKind(ScriptHostValueKind::InputAction,
                                                        &IsKnownAction, &bridge, ops);
        !registered) {
        reason.AppendFormat("the input action host value kind could not be registered ({})",
                            ErrorCodeName(registered.Error()));
        return registered;
    }

    // 입력 context 유지 자원(c4b-D2·D4): host 정의 함수와 유지 자원 host 값 종류다.
    ScriptHostFunctionDesc start;
    start.owner = TypeIdOf<ScriptInputSystem>();
    start.id = ScriptInputStartContextFunctionId;
    start.name = StartContextName;
    start.context = &bridge;
    start.bind = &ScriptInputBridge::BindStartContext;
    start.call = &ScriptInputBridge::CallStartContext;
    start.access = ScriptAccess::World;
    if (auto defined = runtime.DefineHostFunction(start); !defined) {
        reason.AppendFormat("the host function '{}' could not be defined ({})", StartContextName,
                            ErrorCodeName(defined.Error()));
        return defined;
    }

    ScriptHostValueOps holdOps;
    holdOps.release = &ScriptInputBridge::ReleaseHold;
    if (auto registered =
            runtime.RegisterHostValueKind(ScriptHostValueKind::InputContextHold,
                                          &ScriptInputBridge::IsHoldAlive, &bridge, holdOps);
        !registered) {
        reason.AppendFormat("the input context host value kind could not be registered ({})",
                            ErrorCodeName(registered.Error()));
        return registered;
    }

    // 다시 묶기(같은 session의 다음 World)는 옛 World의 칸을 버린다 — VM이 끝난 session의 유지
    // 자원을 이미 놓았다.
    bridge.holds_.Clear();
    bridge.liveHolds_ = 0;
    bridge.session_ = &session;
    return Result<void>::Success();
}

Result<uint64> ScriptInputBridge::BindStartContext(void* context, StringView, StringView descriptor,
                                                   TypeId typeArgument,
                                                   StringBuilderBase& reason) noexcept {
    if (typeArgument != TypeId{}) {
        reason.AppendFormat("'{}' takes no type argument", StartContextName);
        return Result<uint64>::Failure(ErrorCode::InvalidArgument);
    }

    if (descriptor != StartContextDescriptor) {
        reason.AppendFormat("'{}' is declared as '{}', but the bridge implements '{}' "
                            "(context: InputContext, priority: int -> InputContextHold?)",
                            StartContextName, descriptor, StartContextDescriptor);
        return Result<uint64>::Failure(ErrorCode::TypeMismatch);
    }

    if (static_cast<ScriptInputBridge*>(context)->assets_ == nullptr) {
        reason.Append("the script input bridge has no script asset bridge (Input.StartContext "
                      "takes an InputContext asset value)");
        return Result<uint64>::Failure(ErrorCode::WrongContext);
    }

    return Result<uint64>::Success(0);
}

sparks::VmFaultKind ScriptInputBridge::CallStartContext(void* context, uint64,
                                                        sparks::VmHostCall& call) noexcept {
    ScriptInputBridge& bridge = *static_cast<ScriptInputBridge*>(context);
    if (bridge.assets_ == nullptr || bridge.session_ == nullptr ||
        call.Refs().Size() < StartContextRefs || call.Scalars().Size() < 1) {
        return sparks::VmFaultKind::ContractViolation; // 묶을 때 맞췄다 — 계약 위반
    }

    // 결과 창이 인자 창과 겹치므로 인자를 먼저 읽는다.
    const uint64 value = call.Refs()[StartContextAssetRef];
    const int64 priority = static_cast<int64>(call.Scalars()[0]);
    if (value == 0) {
        // 비 Optional 매개변수라 컴파일러가 막는다.
        Log::Error(LogScriptInput,
                   "Sparks '{Function}' received a null input context; the call faults",
                   StartContextName);
        return sparks::VmFaultKind::ContractViolation;
    }

    const AssetLease* lease = bridge.assets_->LeaseOf(value);
    const AssetId asset = bridge.assets_->AssetOf(value);
    if (lease == nullptr && asset.IsNull()) {
        Log::Error(LogScriptInput,
                   "Sparks '{Function}' received a value the script asset bridge does not hold; "
                   "the call faults",
                   StartContextName);
        return sparks::VmFaultKind::ContractViolation;
    }

    if (lease == nullptr) {
        // 하드 리터럴의 해석 실패다(원인은 에셋 bridge의 Error 로그 — 25장 29.32절 c4-D5).
        return bridge.FailStartContext(call, "the input context asset is not resident");
    }

    if (priority < NumericLimits<int32>::Min() || priority > NumericLimits<int32>::Max()) {
        return bridge.FailStartContext(call, "the priority is outside the 32-bit integer range");
    }

    World* world = bridge.session_->BoundWorld();
    ScriptRuntime* runtime = bridge.session_->Runtime();
    AssetManager* manager = bridge.assets_->Assets();
    if (world == nullptr || runtime == nullptr || manager == nullptr) {
        return bridge.FailStartContext(
            call, "the script session is not bound to a World with an AssetManager");
    }

    const ObjectHandle self =
        call.Viewer() != 0 ? runtime->Host().FromVm(call.Viewer()) : ObjectHandle{};
    const ObjectHandle actor = self.IsNull() ? ObjectHandle{} : world->GetOwningActor(self);
    const ObjectHandle controller =
        actor.IsNull() ? ObjectHandle{} : PlayerControllerFor(*world, actor);
    if (controller.IsNull()) {
        return bridge.FailStartContext(
            call, "the calling script instance has no player (it is not on a PlayerController "
                  "or on a Pawn that a PlayerController possesses)");
    }

    auto copy = manager->DuplicateLease(*lease);
    if (!copy) {
        StringBuilder<96> why(detail::ScriptInputAllocator());
        why.AppendFormat("the input context lease could not be duplicated ({})",
                         ErrorCodeName(copy.Error()));
        return bridge.FailStartContext(call, why.View());
    }

    // 칸을 먼저 잡는다(넣은 뒤 기록을 못 하면 뺄 길이 없다).
    auto taken = bridge.TakeHold(controller, asset);
    if (!taken) {
        return bridge.FailStartContext(call, taken.Error() == ErrorCode::CapacityExceeded
                                                 ? StringView("too many input contexts are held "
                                                              "by scripts")
                                                 : StringView("out of memory"));
    }

    const int32 order = static_cast<int32>(priority);
    auto added = world->With<PlayerController>(controller, [&](PlayerController& player) noexcept {
        return player.AddInputContext(*manager, Move(copy.Value()), order);
    });
    if (!added) {
        ContextHold* hold = bridge.FindHold(taken.Value());
        hold->live = false;
        hold->generation = NextHoldGeneration(hold->generation);
        --bridge.liveHolds_;
        StringBuilder<96> why(detail::ScriptInputAllocator());
        why.AppendFormat("the player controller refused it ({})", ErrorCodeName(added.Error()));
        return bridge.FailStartContext(call, why.View());
    }

    call.Refs()[0] = MakeScriptHostValue(ScriptHostValueKind::InputContextHold, taken.Value());
    return sparks::VmFaultKind::None;
}

sparks::VmFaultKind ScriptInputBridge::FailStartContext(sparks::VmHostCall& call,
                                                        StringView why) noexcept {
    Log::Warning(LogScriptInput,
                 "Sparks '{Function}' could not start an input context: {Reason}; it returns null",
                 StartContextName, why);
    ++contextFailures_;
    call.Refs()[0] = 0;
    return sparks::VmFaultKind::None;
}

Result<uint64> ScriptInputBridge::TakeHold(ObjectHandle controller, AssetId asset) noexcept {
    usize slot = holds_.Size();
    for (usize at = 0; at < holds_.Size(); ++at) {
        if (!holds_[at].live) {
            slot = at;
            break;
        }
    }

    if (slot == holds_.Size()) {
        if (holds_.Size() >= ScriptInputMaxContextHolds) {
            return Result<uint64>::Failure(ErrorCode::CapacityExceeded);
        }

        if (auto pushed = holds_.TryPushBack(ContextHold{}); !pushed) {
            return Result<uint64>::Failure(pushed.Error());
        }
    }

    ContextHold& hold = holds_[slot];
    hold.controller = controller;
    hold.asset = asset;
    hold.live = true;
    ++liveHolds_;
    return Result<uint64>::Success((uint64(hold.generation) << HoldSlotBits) | slot);
}

ScriptInputBridge::ContextHold* ScriptInputBridge::FindHold(uint64 index) noexcept {
    const usize slot = static_cast<usize>(index & HoldSlotMask);
    const uint64 generation = index >> HoldSlotBits;
    if (slot >= holds_.Size() || !holds_[slot].live || holds_[slot].generation != generation) {
        return nullptr;
    }

    return &holds_[slot];
}

bool ScriptInputBridge::IsHoldAlive(void* context, uint64 index) noexcept {
    return static_cast<ScriptInputBridge*>(context)->FindHold(index) != nullptr;
}

void ScriptInputBridge::ReleaseHold(void* context, uint64 index) noexcept {
    ScriptInputBridge& bridge = *static_cast<ScriptInputBridge*>(context);
    ContextHold* hold = bridge.FindHold(index);
    if (hold == nullptr) {
        return; // 이미 놓은 번호(계약 — 받는다)
    }

    const ObjectHandle controller = hold->controller;
    const AssetId asset = hold->asset;
    hold->live = false;
    hold->generation = NextHoldGeneration(hold->generation);
    --bridge.liveHolds_;
    World* world = bridge.session_ != nullptr ? bridge.session_->BoundWorld() : nullptr;
    if (world == nullptr) {
        return;
    }

    // 컨트롤러가 이미 끝났거나(Destroyed·StaleHandle — 그 컨텍스트도 함께 없다) 다른 원천이 이미
    // 뺐으면(NotFound) 조용하다 — UE RemoveMappingContext와 같다(c4b-D4).
    auto removed =
        world->With<PlayerController>(controller, [&](PlayerController& player) noexcept {
            return player.RemoveInputContext(asset);
        });
    const bool ended = !removed && (removed.Error() == ErrorCode::Destroyed ||
                                    removed.Error() == ErrorCode::StaleHandle ||
                                    removed.Error() == ErrorCode::NotFound);
    if (!removed && !ended) {
        Log::Warning(LogScriptInput,
                     "Sparks input context {Asset} could not be removed from its player "
                     "controller ({Error})",
                     asset.value, ErrorCodeName(removed.Error()));
    }
}

usize ScriptInputBridge::FindBinding(uint64 subscriber, uint64 publisher,
                                     uint64 phase) const noexcept {
    for (usize index = 0; index < bindings_.Size(); ++index) {
        const PhaseBinding& binding = bindings_[index];
        if (binding.subscriber == subscriber && binding.publisher == publisher &&
            binding.phase == phase) {
            return index;
        }
    }

    return bindings_.Size();
}

void ScriptInputBridge::RemoveInputBinding(const PhaseBinding& binding) noexcept {
    World* world = session_ != nullptr ? session_->BoundWorld() : nullptr;
    if (world == nullptr) {
        return;
    }

    // 대상이 이미 없으면(파괴) 그 바인딩도 함께 없어졌다.
    if (binding.controllerLayer) {
        (void)world->With<PlayerController>(binding.target, [&](PlayerController& player) noexcept {
            player.ActionBindings().RemoveBinding(binding.handle);
        });
        return;
    }

    (void)world->With<InputComponent>(binding.target, [&](InputComponent& input) noexcept {
        input.Bindings().RemoveBinding(binding.handle);
    });
}

Result<void> ScriptInputBridge::ConnectPhase(void* context, uint64 phase, uint64 publisher,
                                             uint64 subscriber,
                                             const sparks::VmEventKey& key) noexcept {
    ScriptInputBridge& bridge = *static_cast<ScriptInputBridge*>(context);
    const usize existing = bridge.FindBinding(subscriber, publisher, phase);
    if (existing < bridge.bindings_.Size()) {
        ++bridge.bindings_[existing].count;
        return Result<void>::Success();
    }

    const input::ActionNameDictionary* actions = bridge.actions_;
    const uint32 action =
        actions != nullptr && ScriptHostValueKindOf(publisher) == ScriptHostValueKind::InputAction
            ? ActionIndexOf(*actions, ScriptHostValueIndexOf(publisher))
            : input::NoActionName;
    if (action == input::NoActionName || !IsPhaseEventValue(phase)) {
        // 계약 위반이다(묶을 때 사전·서술자를 맞췄다) — 묶지 않는다.
        Log::Error(LogScriptInput,
                   "Input phase event '{Name}' got a publisher ({Value}) that is not an input "
                   "action of the action name dictionary; the handler is not bound",
                   key.name, publisher);
        return Result<void>::Success();
    }

    // 받을 플레이어가 없다(World 없음·소유 Actor 없음 — Value 0과 같은 규칙).
    ScriptSession* session = bridge.session_;
    World* world = session != nullptr ? session->BoundWorld() : nullptr;
    ScriptRuntime* runtime = session != nullptr ? session->Runtime() : nullptr;
    if (world == nullptr || runtime == nullptr) {
        return Result<void>::Success();
    }

    const ObjectHandle self = runtime->Host().FromVm(subscriber);
    const ObjectHandle actor = self.IsNull() ? ObjectHandle{} : world->GetOwningActor(self);
    if (actor.IsNull()) {
        return Result<void>::Success();
    }

    if (auto reserved = bridge.bindings_.TryEnsureCapacity(bridge.bindings_.Size() + 1);
        !reserved) {
        return reserved;
    }

    const ScriptInputBridge* owner = &bridge;
    auto callback = input::InputActionBindings::Callback::TryCreate(
        detail::ScriptInputAllocator(),
        [owner, subscriber, publisher, key](const input::ActionEventData&) noexcept {
            PostInputPhase(*owner, subscriber, publisher, key);
        });
    if (!callback) {
        return Result<void>::Failure(callback.Error());
    }

    const Guid id = actions->IdOf(action);
    const input::ActionEvent event = static_cast<input::ActionEvent>(phase);
    PhaseBinding binding;
    binding.subscriber = subscriber;
    binding.publisher = publisher;
    binding.phase = phase;
    binding.count = 1;

    Result<input::ActionBindingHandle> bound =
        Result<input::ActionBindingHandle>::Failure(ErrorCode::NotFound);
    const bool isController = static_cast<bool>(
        world->With<PlayerController>(actor, [&](PlayerController& player) noexcept {
            bound = player.ActionBindings().BindAction(id, event, Move(callback.Value()));
        }));
    if (isController) {
        binding.target = actor;
        binding.controllerLayer = true;
    } else {
        auto component = ScriptInputComponentOf(*world, actor);
        if (!component) {
            if (component.Error() == ErrorCode::OutOfMemory) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            Log::Error(LogScriptInput,
                       "Input phase event '{Name}' could not get a script input component on the "
                       "owning actor: {Code}; the handler is not bound",
                       key.name, ErrorCodeName(component.Error()));
            return Result<void>::Success();
        }

        binding.target = component.Value();
        auto with =
            world->With<InputComponent>(binding.target, [&](InputComponent& input) noexcept {
                bound = input.Bindings().BindAction(id, event, Move(callback.Value()));
            });
        if (!with) {
            Log::Error(LogScriptInput,
                       "Input phase event '{Name}' could not reach the script input component: "
                       "{Code}; the handler is not bound",
                       key.name, ErrorCodeName(with.Error()));
            return Result<void>::Success();
        }
    }

    if (!bound) {
        return Result<void>::Failure(bound.Error()); // 할당 실패만 남는다(이벤트·ID는 맞췄다)
    }

    binding.handle = bound.Value();
    (void)bridge.bindings_.TryPushBack(binding); // 자리는 위에서 잡았다
    return Result<void>::Success();
}

void ScriptInputBridge::DisconnectPhase(void* context, uint64 phase, uint64 publisher,
                                        uint64 subscriber) noexcept {
    ScriptInputBridge& bridge = *static_cast<ScriptInputBridge*>(context);
    const usize index = bridge.FindBinding(subscriber, publisher, phase);
    if (index == bridge.bindings_.Size()) {
        return; // 묶지 않은 연결(받을 플레이어 없음·계약 위반 — 연결 때 정했다)
    }

    PhaseBinding& binding = bridge.bindings_[index];
    if (--binding.count > 0) {
        return;
    }

    bridge.RemoveInputBinding(binding);
    (void)bridge.bindings_.TryRemoveAtSwap(index);
}

Vec3d ScriptInputBridge::ActionValue(uint32 action, uint64 viewer) const noexcept {
    if (actions_ == nullptr || session_ == nullptr ||
        ActionIndexOf(*actions_, action) == input::NoActionName) {
        return Vec3d();
    }

    World* world = session_->BoundWorld();
    ScriptRuntime* runtime = session_->Runtime();
    if (world == nullptr || runtime == nullptr || viewer == 0) {
        return Vec3d();
    }

    const ObjectHandle self = runtime->Host().FromVm(viewer);
    const ObjectHandle actor = self.IsNull() ? ObjectHandle{} : world->GetOwningActor(self);
    const ObjectHandle controller =
        actor.IsNull() ? ObjectHandle{} : PlayerControllerFor(*world, actor);
    if (controller.IsNull()) {
        return Vec3d();
    }

    const Guid id = actions_->IdOf(action);
    Vec3d value;
    auto read = world->With<PlayerController>(controller, [&](PlayerController& player) noexcept {
        value = player.ActionInput().ActionState(id).value.value;
    });
    return read ? value : Vec3d();
}

} // namespace rocks
