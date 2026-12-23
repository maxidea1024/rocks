#include "StateTreeScriptNodeSetup.h"

#include "../GameplayStateTreeLog.h"

#include <GameplayStateTree/Script/StateTreeScriptStateLink.h>
#include <GameplayStateTree/StateTreeWorldAccess.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyBag.h>
#include <Object/TypeRegistry.h>
#include <StateTree/Execution/StateTreeObjectValueLink.h>
#include <StateTree/StateTreeBuildContext.h>

// 스크립트 노드의 컴파일이다(Docs/Design/StateTree 13.7절).
namespace rocks {

namespace {

using Request = StateTreeScriptNodeSetup::Request;

Result<void> CheckClass(StateTreeBuildContext& context, const Request& request) noexcept {
    if (request.scriptClass == TypeId{}) {
        Log::Error(LogGameplayStateTree, "State Tree ({Asset}) node ({Node}) has no script class",
                   context.TreeName(), context.NodeName());
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (request.scriptClass == request.base) {
        Log::Error(LogGameplayStateTree,
                   "State Tree ({Asset}) node ({Node}) must use a Sparks class derived from {Base}",
                   context.TreeName(), context.NodeName(), request.baseName);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

// 함수 ID는 늘 등록된 C++ 기반에서 찾는다. 스크립트 클래스는 아직 없을 수 있다.
Result<void> FindFunctions(StateTreeBuildContext& context, const Request& request,
                           Guid* out) noexcept {
    for (usize index = 0; index < request.functions.Size(); ++index) {
        auto found = context.Types().FindFunctionByName(request.base, request.functions[index]);
        if (!found) {
            Log::Error(
                LogGameplayStateTree,
                "State Tree ({Asset}) node ({Node}) can't find {Function} on {Base}: {Error}",
                context.TreeName(), context.NodeName(), request.functions[index], request.baseName,
                ErrorCodeName(found.Error()));
            return Result<void>::Failure(found.Error());
        }

        out[index] = found.Value().Schema().id;
    }

    return Result<void>::Success();
}

// 한 필드를 두 방향으로 옮기면 어느 쪽 값이 남는지 알 수 없다.
Result<void> CheckOverlap(StateTreeBuildContext& context, const Request& request) noexcept {
    if (request.outputs == nullptr) {
        return Result<void>::Success();
    }

    for (const PropertyBagPropertyDesc& output : request.outputs->Descs()) {
        for (const PropertyBagPropertyDesc& input : request.inputs.Descs()) {
            if (input.name.View() == output.name.View()) {
                Log::Error(LogGameplayStateTree,
                           "State Tree ({Asset}) node ({Node}) has {Member} in both its inputs and "
                           "its outputs",
                           context.TreeName(), context.NodeName(), input.name.View());
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }
    }

    return Result<void>::Success();
}

// bag의 멤버가 모두 type의 필드와 맞는지다. 맞지 않는 것을 모두 알린다.
Result<void> CheckMembers(StateTreeBuildContext& context, const TypeLease& type,
                          const PropertyBag& bag, bool toObject) noexcept {
    Result<void> checked = Result<void>::Success();
    for (const PropertyBagPropertyDesc& desc : bag.Descs()) {
        auto link = toObject ? StateTreeObjectValueLink::ToObject(context.Assets(),
                                                                  context.Access(), type, bag, desc)
                             : StateTreeObjectValueLink::FromObject(
                                   context.Assets(), context.Access(), type, bag, desc);
        if (!link) {
            Log::Error(LogGameplayStateTree,
                       "State Tree ({Asset}) node ({Node}) can't connect {Member} to the field of "
                       "its script class: {Error}",
                       context.TreeName(), context.NodeName(), desc.name.View(),
                       ErrorCodeName(link.Error()));
            checked = Result<void>::Failure(link.Error());
        }
    }

    return checked;
}

// 스크립트 클래스가 등록돼 있으면 확인한다. 없으면 객체를 만들 때 한다.
Result<void> CheckRegistered(StateTreeBuildContext& context, const Request& request) noexcept {
    auto type = context.Types().Acquire(request.scriptClass);
    if (!type) {
        return type.Error() == ErrorCode::NotFound ? Result<void>::Success()
                                                   : Result<void>::Failure(type.Error());
    }

    if (type.Value().Kind() != TypeKind::Class || !type.Value().IsA(request.base)) {
        Log::Error(LogGameplayStateTree,
                   "State Tree ({Asset}) node ({Node}) must use a Sparks class derived from {Base}",
                   context.TreeName(), context.NodeName(), request.baseName);
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    if (auto inputs = CheckMembers(context, type.Value(), request.inputs, true); !inputs) {
        return inputs;
    }

    return request.outputs != nullptr ? CheckMembers(context, type.Value(), *request.outputs, false)
                                      : Result<void>::Success();
}

Result<void> ResolveLinks(StateTreeBuildContext& context,
                          Span<const StateTreeScriptStateLink> links,
                          Array<StateTreeScriptNodeSetup::Link>& out) noexcept {
    if (auto named = StateTreeScriptNodeSetup::CheckNames(context, "state link", links); !named) {
        return named;
    }

    for (const StateTreeScriptStateLink& link : links) {
        auto target = context.ResolveStateLink(link.link);
        if (!target) {
            return Result<void>::Failure(target.Error());
        }

        StateTreeScriptNodeSetup::Link resolved{String(context.NodeAllocator()), target.Value()};
        if (auto named = resolved.name.TryAppend(link.name.View()); !named) {
            return named;
        }

        if (auto added = out.TryPushBack(Move(resolved)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<StateTreeScriptNodeSetup> StateTreeScriptNodeSetup::Make(StateTreeBuildContext& context,
                                                                const Request& request) noexcept {
    using Made = Result<StateTreeScriptNodeSetup>;
    if (auto needed = StateTreeWorldAccess::Require(context); !needed) {
        return Made::Failure(needed.Error());
    }

    StateTreeScriptNodeSetup setup(context.NodeAllocator());
    setup.scriptClass = request.scriptClass;
    setup.base = request.base;
    if (auto checked = CheckClass(context, request); !checked) {
        return Made::Failure(checked.Error());
    }

    if (auto found = FindFunctions(context, request, setup.functions); !found) {
        return Made::Failure(found.Error());
    }

    if (auto checked = CheckOverlap(context, request); !checked) {
        return Made::Failure(checked.Error());
    }

    if (auto checked = CheckRegistered(context, request); !checked) {
        return Made::Failure(checked.Error());
    }

    for (const PropertyBagPropertyDesc& desc : request.inputs.Descs()) {
        auto bound = context.HasBinding("inputs", desc.id);
        if (!bound) {
            return Made::Failure(bound.Error());
        }

        if (bound.Value()) {
            if (auto added = setup.boundInputs.TryPushBack(desc.id); !added) {
                return Made::Failure(added.Error());
            }
        }
    }

    if (auto resolved = ResolveLinks(context, request.stateLinks, setup.links); !resolved) {
        return Made::Failure(resolved.Error());
    }

    return Made::Success(Move(setup));
}

void StateTreeScriptNodeSetup::ReportName(StateTreeBuildContext& context, StringView table,
                                          StringView name) noexcept {
    if (name.IsEmpty()) {
        Log::Error(LogGameplayStateTree,
                   "State Tree ({Asset}) node ({Node}) has a {Table} without a name",
                   context.TreeName(), context.NodeName(), table);
        return;
    }

    Log::Error(LogGameplayStateTree,
               "State Tree ({Asset}) node ({Node}) has more than one {Table} named {Name}",
               context.TreeName(), context.NodeName(), table, name);
}

const StateTreeScriptNodeSetup::Link*
StateTreeScriptNodeSetup::FindLink(StringView name) const noexcept {
    for (const Link& link : links) {
        if (link.name.View() == name) {
            return &link;
        }
    }

    return nullptr;
}

bool StateTreeScriptNodeSetup::IsBound(const Guid& property) const noexcept {
    for (const Guid& bound : boundInputs) {
        if (bound == property) {
            return true;
        }
    }

    return false;
}

} // namespace rocks
