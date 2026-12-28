#include "../../AiLog.h"
#include "../../ScriptNodeValues.h"
#include "BtScriptBinding.h"
#include "BtScriptKeys.h"

#include <Ai/BehaviorTree/BehaviorTreeTemplate.h>
#include <Core/Assert.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/ScriptOverridable.h>
#include <Object/ScriptProxy.h>
#include <Object/TypeRegistry.h>
#include <World/ScriptObjectPrepare.h>

// 스크립트 실행 노드의 공통 몫이다(Docs/Design/AiRuntime 14.4절·14.5절·14.12절).
namespace rocks {

namespace {

using MadeBinding = Result<BtScriptBinding>;

// template 때 거부다(로그는 부르는 쪽이 먼저 남긴다).
MadeBinding RejectBinding() noexcept {
    return MadeBinding::Failure(ErrorCode::InvalidArgument);
}

StringView BoundNodeName(const BtScriptCallState& call) noexcept {
    return call.node != nullptr ? call.node->NodeName() : StringView();
}

// 호출 상태를 채운다(Initialize·RestoreSubtree — UE SetOwner·InitializeFromAsset 자리).
void BindScriptInstance(BehaviorTreeComponent& owner, const BtRuntimeNode& node,
                        const uint8* memory, BtScriptCallState& call) noexcept {
    World& world = owner.GetWorld();
    call.world = &world;
    call.component = owner.Handle();
    call.node = &node;
    const int32 instance = owner.FindInstanceOwningMemory(memory);
    const BtInstance* info = instance >= 0 ? owner.Instance(static_cast<usize>(instance)) : nullptr;
    call.instanceIdIndex = info != nullptr ? info->instanceIdIndex : 0;
    if (info == nullptr) {
        // memory는 늘 stack instance 안이다(push 뒤 초기화) — 못 찾으면 상태 조회가 틀린다.
        Log::Error(LogBehaviorTree,
                   "Behavior tree {Tree} script node {Node} could not find its tree instance",
                   node.OwnerTemplate().AssetName(), node.NodeName());
    }

    call.ownerActor = owner.GetOwner();
    const bool controller =
        world.With<AiController>(call.ownerActor, [](AiController&) noexcept {}).IsOk();
    call.ownerController = controller ? call.ownerActor : ObjectHandle{};
    call.storeFinishResult = false;
    call.isAborting = false;
}

// 객체 하나에 노드별 값을 쓰는 단계의 문맥이다.
struct ScriptValueStep {
    const PropertyBag& values;
    const BtRuntimeNode& node;
};

// 만드는 중인 객체의 필드에 노드별 값을 쓰고 blackboard key를 푼다(`$init` 뒤·Awake 전 — 14.9절).
// 맞지 않는 값은 Error 뒤 건너뛰고 나머지는 쓴다(AID108).
Result<void> WriteScriptValues(void* context, World& world, ObjectHandle object) noexcept {
    const ScriptValueStep& step = *static_cast<const ScriptValueStep*>(context);
    ObjectRegistry& registry = world.Objects();
    const ObjectAccessContext access = world.Access();
    auto type = registry.AcquireType(access, object);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    WriteScriptNodeValues(
        registry, access, object, type.Value(), step.values,
        [&](const PropertyBagPropertyDesc& desc, ErrorCode error) noexcept {
            Log::Error(LogBehaviorTree,
                       "Behavior tree script node {Node} could not set {Member} ({Error})",
                       step.node.NodeName(), desc.name.View(), ErrorCodeName(error));
        });

    BtScriptKeys::Resolve(world, object, type.Value(), step.node);
    return Result<void>::Success();
}

} // namespace

BtScriptBinding::BtScriptBinding(const BtScriptBase& base, TypeId scriptClass) noexcept
    : base_(base), scriptClass_(scriptClass) {
}

Result<BtScriptBinding> BtScriptBinding::Make(BtBuildContext& context, const BtScriptBase& base,
                                              TypeId scriptClass,
                                              const PropertyBag& values) noexcept {
    ROCKS_ASSERT(base.functions.Size() <= MaxFunctions);
    if (scriptClass == TypeId{}) {
        Log::Error(LogBehaviorTree, "Behavior tree script node {Node} has no script class",
                   context.NodeName());
        return RejectBinding();
    }

    if (scriptClass == base.type) {
        Log::Error(LogBehaviorTree,
                   "Behavior tree script node {Node} must use a Sparks class derived from {Base}",
                   context.NodeName(), base.name);
        return RejectBinding();
    }

    // 함수 ID는 늘 등록된 C++ 기반에서 찾는다(14.4절 — 기반에 선언된 재정의 가능 함수인지 본다).
    BtScriptBinding made(base, scriptClass);
    for (usize index = 0; index < base.functions.Size(); ++index) {
        auto found = FindScriptOverridable(context.Types(), base.type, base.functions[index]);
        if (!found) {
            Log::Error(LogBehaviorTree,
                       "Behavior tree script node {Node} cannot find the overridable function "
                       "{Function} on {Base}",
                       context.NodeName(), base.functions[index], base.name);
            return RejectBinding();
        }

        made.functionIds_[index] = found.Value();
    }

    auto copied = values.TryClone(context.NodeAllocator());
    if (!copied) {
        return MadeBinding::Failure(copied.Error());
    }

    made.values_ = Move(copied.Value());
    return MadeBinding::Success(Move(made));
}

// --- 노드 객체 수명 ---

ObjectHandle BtScriptBinding::CreateInstance(BehaviorTreeComponent& owner,
                                             const BtRuntimeNode& node) const noexcept {
    auto failed = [&](ErrorCode error) noexcept {
        Log::Error(LogBehaviorTree,
                   "Behavior tree {Tree} could not create script node {Node} ({Error})",
                   node.OwnerTemplate().AssetName(), node.NodeName(), ErrorCodeName(error));
        return ObjectHandle{};
    };

    if (!owner.HasWorld()) {
        return failed(ErrorCode::NotReady);
    }

    World& world = owner.GetWorld();

    // 클래스는 instance 만들기 때 World 타입으로 푼다(AID90 — 등록·기반 파생 확인).
    {
        auto lease = world.Objects().Types().AcquireDerivedClass(scriptClass_, base_.type);
        if (!lease) {
            return failed(lease.Error());
        }
    }

    ScriptValueStep values{values_, node};
    ScriptObjectPrepare prepare;
    prepare.run = WriteScriptValues;
    prepare.context = &values;
    auto made = world.CreateScriptObject(scriptClass_, owner.Handle(), prepare);
    if (!made) {
        return failed(made.Error());
    }

    // 생성 루트를 쥔 채 강한 참조를 넣는다(넣기 실패면 되돌린다 — AID95).
    const ObjectHandle handle = made.Value().Handle();
    if (auto added = owner.AddScriptNodeObject(handle); !added) {
        world.DestroyScriptObject(handle);
        return failed(added.Error());
    }

    return handle;
}

void BtScriptBinding::InitializeInstance(BehaviorTreeComponent& owner, const BtRuntimeNode& node,
                                         const uint8* memory, BtScriptNodeMemory& state,
                                         BtMemoryInit reason) const noexcept {
    if (reason == BtMemoryInit::Initialize) {
        state.instance = CreateInstance(owner, node);
    }

    // 되살림은 보관한 같은 객체다(호출 상태는 다시 채운다 — 14.4절).
    static_cast<void>(With(owner, node, state, [&](BtScriptNode& script) noexcept {
        BindScriptInstance(owner, node, memory, script.CallState());
    }));
}

void BtScriptBinding::CleanupInstance(BehaviorTreeComponent& owner, BtScriptNodeMemory& state,
                                      BtMemoryClear reason) const noexcept {
    if (state.instance.IsNull() || !owner.HasWorld()) {
        return;
    }

    if (reason == BtMemoryClear::StoreSubtree) {
        // 객체는 남기고 대기 중 비동기만 끊는다(UE는 보관 때도 OnInstanceDestroyed).
        CancelPendingCalls(owner, state);
        return;
    }

    const ObjectHandle handle = state.instance;
    state.instance = ObjectHandle{};

    // 보관 사본·탐색 되돌림 사본이 같은 handle을 가질 수 있다 — 목록에 있던 것만 파괴한다(AID96).
    if (!owner.RemoveScriptNodeObject(handle)) {
        return;
    }

    // 미룬 파괴 동안 남은 호출이 template을 쓰지 않게 호출 상태를 먼저 비운다(AID93).
    World& world = owner.GetWorld();
    static_cast<void>(world.With<BtScriptNode>(
        handle, [](BtScriptNode& script) noexcept { script.CallState() = BtScriptCallState{}; }));
    world.DestroyScriptObject(handle);
}

void BtScriptBinding::CancelPendingCalls(BehaviorTreeComponent& owner,
                                         const BtScriptNodeMemory& state) noexcept {
    if (!state.instance.IsNull() && owner.HasWorld()) {
        owner.GetWorld().CancelPendingScriptCalls(state.instance);
    }
}

void BtScriptBinding::ReportMissingInstance(const BtRuntimeNode& node, BtScriptNodeMemory& state,
                                            ErrorCode error) noexcept {
    if (state.missingReported) {
        return;
    }

    state.missingReported = true;
    Log::Error(LogBehaviorTree, "Behavior tree {Tree} could not use script node {Node} ({Error})",
               node.OwnerTemplate().AssetName(), node.NodeName(), ErrorCodeName(error));
}

// --- 호출 ---

bool BtScriptBinding::Overrides(BtScriptNode& script, usize function) const noexcept {
    const ScriptOverrideCheck check = QueryScriptOverride(script, functionIds_[function]);
    if (check == ScriptOverrideCheck::Overridden) {
        return true;
    }

    BtScriptCallState& call = script.CallState();
    if (check == ScriptOverrideCheck::NotReady &&
        (call.warned & BtScriptCallState::WarnedNotReady) == 0) {
        call.warned |= BtScriptCallState::WarnedNotReady;
        Log::Warning(LogBehaviorTree,
                     "Behavior tree script node {Node} override check for {Function} is not "
                     "ready; it is treated as not implemented",
                     BoundNodeName(call), base_.functions[function]);
    }

    return false;
}

BtScriptPick BtScriptBinding::PickAt(BtScriptNode& script, usize generic) const noexcept {
    // AI 버전은 일반 버전 바로 뒤 번호다(BtScriptBase).
    const bool ai = Overrides(script, generic + 1);
    const bool plain = Overrides(script, generic);
    BtScriptCallState& call = script.CallState();
    if (ai && !call.ownerController.IsNull()) {
        return BtScriptPick::Ai;
    }

    if (plain) {
        return BtScriptPick::Generic;
    }

    if (!ai) {
        return BtScriptPick::None;
    }

    if ((call.warned & BtScriptCallState::WarnedAiOnly) == 0) {
        call.warned |= BtScriptCallState::WarnedAiOnly;
        Log::Warning(LogBehaviorTree,
                     "Behavior tree script node {Node} implements only the AI version of "
                     "{Function} but its owner is not an AI controller",
                     BoundNodeName(call), base_.functions[generic]);
    }

    return BtScriptPick::AiOnly;
}

void BtScriptBinding::WarnCallFailed(BtScriptNode& script, usize function,
                                     ErrorCode reason) const noexcept {
    BtScriptCallState& call = script.CallState();
    const uint32 bit = 1u << static_cast<uint32>(function);
    if ((call.callFailedWarned & bit) != 0) {
        return;
    }

    call.callFailedWarned |= bit;
    Log::Warning(LogBehaviorTree,
                 "Behavior tree script node {Node} could not run {Function} ({Error}); it is "
                 "treated as not implemented",
                 BoundNodeName(call), base_.functions[function], ErrorCodeName(reason));
}

WeakObjectRef<Pawn> BtScriptBinding::OwnerPawn(const BtScriptCallState& call) noexcept {
    if (call.world == nullptr || call.ownerController.IsNull()) {
        return WeakObjectRef<Pawn>();
    }

    auto pawn =
        call.world->With<AiController>(call.ownerController, [](AiController& controller) noexcept {
            return controller.PawnHandle();
        });
    return WeakObjectRef<Pawn>(pawn ? pawn.Value() : ObjectHandle{});
}

} // namespace rocks
