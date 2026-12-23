#include "StateTreeScriptInstance.h"

#include "../GameplayStateTreeLog.h"

#include <GameplayStateTree/Script/StateTreeScriptNodeBase.generated.h>
#include <GameplayStateTree/StateTreeWorldAccess.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyBag.h>
#include <Object/TypeRegistry.h>
#include <StateTree/StateTreeTemplate.h>
#include <World/ScriptObjectPrepare.h>

// 스크립트 노드 객체의 수명과 값 옮기기다(Docs/Design/StateTree 13.4–13.6절).
namespace rocks {

namespace {

// bag 멤버의 이름이다(로그).
StringView MemberName(const PropertyBag& bag, const Guid& property) noexcept {
    const PropertyBagPropertyDesc* const desc = bag.FindDescById(property);
    return desc != nullptr ? desc->name.View() : StringView();
}

} // namespace

SharedPtr<StateTreeScriptInstance>
StateTreeScriptInstance::Make(const StateTreeExecutionContext& context,
                              const StateTreeRuntimeNode& node,
                              const StateTreeScriptNodeSetup& setup, const PropertyBag& inputs,
                              const PropertyBag* outputs, bool report) noexcept {
    World& world = StateTreeWorldAccess::Of(context).GetWorld();
    Allocator& allocator = world.Objects().ObjectAllocator();
    // 객체보다 먼저 만들어 두면 뒤가 실패해도 소멸자가 되돌린다.
    auto made = SharedPtr<StateTreeScriptInstance>::TryMake(allocator, world, allocator);
    const Result<void> created =
        made ? made.Value()->Create(context, node, setup, inputs, outputs, report)
             : Result<void>::Failure(made.Error());
    if (created) {
        return Move(made.Value());
    }

    if (report) {
        Log::Error(LogGameplayStateTree,
                   "State Tree ({Asset}) could not create script node {Node} ({Code})",
                   context.CurrentTemplate()->AssetName(), node.NodeName(),
                   ErrorCodeName(created.Error()));
    }

    return {};
}

uint32 StateTreeScriptInstance::ClassRevision(const StateTreeExecutionContext& context,
                                              TypeId type) noexcept {
    const auto lease = StateTreeWorldAccess::Of(context).GetWorld().Objects().Types().Acquire(type);
    return lease ? lease.Value().Revision() : 0;
}

StateTreeScriptInstance::StateTreeScriptInstance(World& world, Allocator& allocator) noexcept
    : world_(world), inputs_(allocator), outputs_(allocator) {
}

StateTreeScriptInstance::~StateTreeScriptInstance() {
    const ObjectHandle object = Handle();
    if (object.IsNull()) {
        return;
    }

    // 스크립트 호출 안이면 파괴가 미뤄진다. 그동안의 호출이 없어진 노드를 쓰지 않게 한다.
    static_cast<void>(world_.With<StateTreeScriptNodeBase>(
        object, [](StateTreeScriptNodeBase& value) noexcept { value.CallState() = {}; }));
    world_.DestroyScriptObject(object);
}

Result<void> StateTreeScriptInstance::Create(const StateTreeExecutionContext& context,
                                             const StateTreeRuntimeNode& node,
                                             const StateTreeScriptNodeSetup& setup,
                                             const PropertyBag& inputs, const PropertyBag* outputs,
                                             bool report) noexcept {
    auto type = world_.Objects().Types().Acquire(setup.scriptClass);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    if (type.Value().Kind() != TypeKind::Class || !type.Value().IsA(setup.base)) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    struct Prepare {
        StateTreeScriptInstance& self;
        const PropertyBag& inputs;
        StringView failed;
    };

    Prepare prepare{*this, inputs, {}};
    Result<void> created = Link(inputs_, type.Value(), inputs, true, prepare.failed);
    if (created && outputs != nullptr) {
        created = Link(outputs_, type.Value(), *outputs, false, prepare.failed);
    }

    if (created) {
        ScriptObjectPrepare step;
        step.run = [](void* target, World&, ObjectHandle object) noexcept {
            Prepare& values = *static_cast<Prepare*>(target);
            return values.self.WriteAll(object, values.inputs, nullptr, values.failed);
        };
        step.context = &prepare;
        auto object = world_.CreateScriptObject(setup.scriptClass,
                                                StateTreeWorldAccess::Of(context).Owner(), step);
        if (object) {
            root_ = Move(object.Value());
        } else {
            created = Result<void>::Failure(object.Error());
        }
    }

    if (!created && report && !prepare.failed.IsEmpty()) {
        Log::Error(LogGameplayStateTree,
                   "State Tree ({Asset}) node ({Node}) can't connect {Member} to the field of its "
                   "script class: {Error}",
                   context.CurrentTemplate()->AssetName(), node.NodeName(), prepare.failed,
                   ErrorCodeName(created.Error()));
    }

    return created;
}

Result<void> StateTreeScriptInstance::Link(Side& side, const TypeLease& type,
                                           const PropertyBag& bag, bool toObject,
                                           StringView& failed) noexcept {
    side.Clear();
    if (bag.Descs().IsEmpty()) {
        return Result<void>::Success();
    }

    auto layout = bag.StructType().Clone();
    if (!layout) {
        return Result<void>::Failure(layout.Error());
    }

    auto held = type.Clone();
    if (!held) {
        return Result<void>::Failure(held.Error());
    }

    ObjectRegistry& registry = world_.Objects();
    const ObjectAccessContext access = world_.Access();
    for (const PropertyBagPropertyDesc& desc : bag.Descs()) {
        auto link = toObject
                        ? StateTreeObjectValueLink::ToObject(registry, access, type, bag, desc)
                        : StateTreeObjectValueLink::FromObject(registry, access, type, bag, desc);
        if (!link) {
            // 나머지는 잇는다.
            if (side.unlinkedError == ErrorCode::None) {
                side.unlinked = desc.id;
                side.unlinkedError = link.Error();
            }

            continue;
        }

        if (auto added = side.links.TryPushBack(link.Value()); !added) {
            failed = desc.name.View();
            side.Clear();
            return added;
        }
    }

    side.layout = Move(layout.Value());
    side.type = Move(held.Value());
    return Unlinked(side, bag, failed);
}

Result<void> StateTreeScriptInstance::Unlinked(const Side& side, const PropertyBag& bag,
                                               StringView& failed) noexcept {
    if (side.unlinkedError == ErrorCode::None) {
        return Result<void>::Success();
    }

    failed = MemberName(bag, side.unlinked);
    return Result<void>::Failure(side.unlinkedError);
}

Result<void> StateTreeScriptInstance::Relink(Side& side, const PropertyBag& bag, bool toObject,
                                             StringView& failed) noexcept {
    if (bag.Descs().IsEmpty()) {
        return Result<void>::Success();
    }

    auto type = world_.Objects().AcquireType(world_.Access(), Handle());
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    // 할당에 실패했으면 side의 형식이 비어 있어 다시 잇는다.
    const bool current = side.type.IsValid() && side.type.Revision() == type.Value().Revision();
    return current ? Unlinked(side, bag, failed) : Link(side, type.Value(), bag, toObject, failed);
}

Result<void> StateTreeScriptInstance::WriteAll(ObjectHandle object, const PropertyBag& inputs,
                                               const StateTreeScriptNodeSetup* setup,
                                               StringView& failed) noexcept {
    ObjectRegistry& registry = world_.Objects();
    const ObjectAccessContext access = world_.Access();
    Result<void> first = Result<void>::Success();
    // 하나를 쓰지 못해도 나머지는 쓴다.
    for (const StateTreeObjectValueLink& link : inputs_.links) {
        if (setup != nullptr && !setup->IsBound(link.Property())) {
            continue;
        }

        const Result<void> written = link.Write(registry, access, object, inputs);
        if (!written && first) {
            failed = MemberName(inputs, link.Property());
            first = Result<void>::Failure(written.Error());
        }
    }

    return first;
}

bool StateTreeScriptInstance::WriteInputs(const StateTreeExecutionContext& context,
                                          const StateTreeRuntimeNode& node,
                                          const PropertyBag& inputs,
                                          const StateTreeScriptNodeSetup* setup) noexcept {
    if (setup != nullptr && setup->boundInputs.IsEmpty()) {
        return true;
    }

    StringView failed;
    Result<void> written = Relink(inputs_, inputs, true, failed);
    StringView unwritten;
    if (const auto all = WriteAll(Handle(), inputs, setup, unwritten); !all && written) {
        failed = unwritten;
        written = Result<void>::Failure(all.Error());
    }

    ReportMove(context, node, inputs_, failed, written);
    return written.IsOk();
}

void StateTreeScriptInstance::ReadOutputs(const StateTreeExecutionContext& context,
                                          const StateTreeRuntimeNode& node,
                                          PropertyBag& outputs) noexcept {
    StringView failed;
    Result<void> read = Relink(outputs_, outputs, false, failed);
    // 하나를 읽지 못해도 나머지는 읽는다.
    for (const StateTreeObjectValueLink& link : outputs_.links) {
        const Result<void> one = link.Read(world_.Objects(), world_.Access(), Handle(), outputs,
                                           context.InstanceAllocator());
        if (!one && read) {
            failed = MemberName(outputs, link.Property());
            read = Result<void>::Failure(one.Error());
        }
    }

    ReportMove(context, node, outputs_, failed, read);
}

void StateTreeScriptInstance::ReportMove(const StateTreeExecutionContext& context,
                                         const StateTreeRuntimeNode& node, Side& side,
                                         StringView member, const Result<void>& moved) noexcept {
    if (!moved && !side.reported) {
        Log::Warning(LogGameplayStateTree,
                     "State Tree ({Asset}) script node {Node} could not copy {Member}: {Error}",
                     context.CurrentTemplate()->AssetName(), node.NodeName(), member,
                     ErrorCodeName(moved.Error()));
    }

    side.reported = !moved;
}

void StateTreeScriptInstance::Bind(const StateTreeExecutionContext& context,
                                   const StateTreeRuntimeNode& node,
                                   const StateTreeScriptHost& host) noexcept {
    BindCall(context, nullptr, node, host);
}

void StateTreeScriptInstance::BindEvaluation(StateTreeExecutionContext& context,
                                             const StateTreeRuntimeNode& node,
                                             const StateTreeScriptHost& host) noexcept {
    BindCall(context, &context, node, host);
}

void StateTreeScriptInstance::BindCall(const StateTreeExecutionContext& context,
                                       StateTreeExecutionContext* evaluation,
                                       const StateTreeRuntimeNode& node,
                                       const StateTreeScriptHost& host) noexcept {
    static_cast<void>(world_.With<StateTreeScriptNodeBase>(
        Handle(), [&](StateTreeScriptNodeBase& object) noexcept {
            StateTreeScriptCallState& call = object.CallState();
            call.context = context.MakeWeakExecutionContext();
            call.evaluation = evaluation;
            call.node = &node;
            call.host = &host;
            // 앞에 들어갔을 때의 결과가 남아 있을 수 있다(UE EnterState).
            call.runStatus = StateTreeRunStatus::Running;
        }));
}

void StateTreeScriptInstance::Unbind() noexcept {
    static_cast<void>(world_.With<StateTreeScriptNodeBase>(
        Handle(), [](StateTreeScriptNodeBase& object) noexcept {
            object.CallState().context = StateTreeWeakExecutionContext();
            object.CallState().evaluation = nullptr;
        }));
}

void StateTreeScriptInstance::CancelPending() noexcept {
    world_.CancelPendingScriptCalls(Handle());
}

void StateTreeScriptInstance::ReportCall(const StateTreeExecutionContext& context,
                                         const StateTreeRuntimeNode& node, usize functionIndex,
                                         StringView name, StateTreeScriptCall result,
                                         ErrorCode reason) noexcept {
    const uint32 bit = 1u << functionIndex;
    if (result != StateTreeScriptCall::Failed) {
        failedCalls_ &= ~bit;
        return;
    }

    if ((failedCalls_ & bit) != 0) {
        return;
    }

    failedCalls_ |= bit;
    Log::Warning(LogGameplayStateTree,
                 "State Tree ({Asset}) script node {Node} could not run {Function} ({Error})",
                 context.CurrentTemplate()->AssetName(), node.NodeName(), name,
                 ErrorCodeName(reason));
}

void StateTreeScriptInstance::ReportResult(const StateTreeExecutionContext& context,
                                           const StateTreeRuntimeNode& node, StringView name,
                                           ErrorCode error) noexcept {
    const bool failed = error != ErrorCode::None;
    if (failed && !failedResult_) {
        Log::Error(LogGameplayStateTree,
                   "State Tree ({Asset}) script node {Node} returned an error from {Function} "
                   "({Error})",
                   context.CurrentTemplate()->AssetName(), node.NodeName(), name,
                   ErrorCodeName(error));
    }

    failedResult_ = failed;
}

} // namespace rocks
