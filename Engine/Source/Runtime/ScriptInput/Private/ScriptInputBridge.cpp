#include <ScriptInput/ScriptInputBridge.h>

#include <Base/NumericLimits.h>
#include <Core/Error.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <InputActions/ActionNameDictionary.h>
#include <Platform/Memory.h>
#include <ScriptRuntime/ScriptHost.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <SparksVm/Vm.h>
#include <SparksVm/VmHost.h>
#include <World/World.h>
#include "ScriptInputLog.h"

// Sparks 입력 bridge 구현이다(Docs/Design/ScriptRuntime/20-EI5c.ko.md 24.5절 c2-D5).
namespace rocks {

namespace {

constexpr StringView ActionLiteralKind = "InputAction";
constexpr StringView ActionValueName = "InputAction.Value";
// `InputAction.Value`의 서술자다(SparksVm 6a절 — 수신자 `x` Ref 1, 결과 `v3` Scalar 3).
constexpr StringView ActionValueDescriptor = "x>v3";
constexpr usize ActionValueScalars = 3;
constexpr StringView NoActionDictionaryReason =
    "no action name dictionary is given to the script input bridge";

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

Result<uint64> BindActionValue(void* context, StringView name, StringView descriptor,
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

ScriptInputBridge::ScriptInputBridge(const input::ActionNameDictionary* actions) noexcept
    : actions_(actions) {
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

    const ScriptLiteralProvider literal{ActionLiteralKind, &bridge, &BindActionLiteral,
                                        &MakeActionLiteral};
    if (auto registered = runtime.RegisterLiteralProvider(literal); !registered) {
        reason.AppendFormat("the input action literal provider could not be registered ({})",
                            ErrorCodeName(registered.Error()));
        return registered;
    }

    const ScriptLanguageFunction value{ActionValueName, &bridge, &BindActionValue,
                                       &CallActionValue};
    if (auto registered = runtime.RegisterLanguageFunction(value); !registered) {
        reason.AppendFormat("the host function '{}' could not be registered ({})", ActionValueName,
                            ErrorCodeName(registered.Error()));
        return registered;
    }

    if (auto registered = runtime.RegisterHostValueKind(ScriptHostValueKind::InputAction,
                                                        &IsKnownAction, &bridge);
        !registered) {
        reason.AppendFormat("the input action host value kind could not be registered ({})",
                            ErrorCodeName(registered.Error()));
        return registered;
    }

    bridge.session_ = &session;
    return Result<void>::Success();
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
