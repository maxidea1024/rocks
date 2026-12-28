#include "StateTreeScriptNodeSetup.h"
#include "../GameplayStateTreeLog.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <GameplayStateTree/Script/StateTreeScriptReference.generated.h>
#include <GameplayStateTree/Script/StateTreeScriptReference.h>
#include <GameplayStateTree/Script/StateTreeScriptStateLink.h>
#include <GameplayStateTree/StateTreeWorldAccess.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyBag.h>
#include <Object/TypeRegistry.h>
#include <PropertyBinding/PropertyBagObjectLink.h>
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

// 이름이 있는 묶음 하나다. 로그에 kind를 쓴다.
struct NamedBag {
    StringView kind;
    const PropertyBag* bag;
};

// 한 필드를 두 방향으로 옮기면 어느 쪽 값이 남는지 알 수 없다.
Result<void> CheckOverlap(StateTreeBuildContext& context, const NamedBag& first,
                          const NamedBag& second) noexcept {
    if (first.bag == nullptr || second.bag == nullptr) {
        return Result<void>::Success();
    }

    for (const PropertyBagPropertyDesc& other : second.bag->Descs()) {
        for (const PropertyBagPropertyDesc& member : first.bag->Descs()) {
            if (member.name.View() == other.name.View()) {
                Log::Error(LogGameplayStateTree,
                           "State Tree ({Asset}) node ({Node}) has {Member} in both its {First} "
                           "and its {Second}",
                           context.TreeName(), context.NodeName(), member.name.View(), first.kind,
                           second.kind);
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }
    }

    return Result<void>::Success();
}

Result<void> CheckOverlaps(StateTreeBuildContext& context, const Request& request,
                           const PropertyBag& references) noexcept {
    const NamedBag inputs{"inputs", &request.inputs};
    const NamedBag outputs{"outputs", request.outputs};
    const NamedBag refs{"references", &references};
    if (auto checked = CheckOverlap(context, inputs, outputs); !checked) {
        return checked;
    }

    if (auto checked = CheckOverlap(context, refs, inputs); !checked) {
        return checked;
    }

    return CheckOverlap(context, refs, outputs);
}

// ref의 형식과 같은 묶음 멤버의 서술이다.
Result<void> Describe(const StateTreeScriptReference& entry,
                      PropertyBagPropertyDesc& desc) noexcept {
    // 두 목록은 값과 순서가 같다.
    static_assert(static_cast<uint8>(StateTreeRefValueType::Class) ==
                  static_cast<uint8>(PropertyBagPropertyType::Class));
    desc.valueType = static_cast<PropertyBagPropertyType>(entry.ref.valueType);
    desc.valueTypeId = entry.ref.typeId;
    desc.container =
        entry.ref.isArray ? PropertyBagContainerType::Array : PropertyBagContainerType::None;
    return desc.name.TryAssign(entry.name.View());
}

// StateTreeScriptReference::ref의 필드 id다.
Result<Guid> RefFieldId(StateTreeBuildContext& context) noexcept {
    constexpr StringView RefField = "ref";
    const auto type = context.Types().AcquireValueType(
        GeneratedType<StateTreeScriptReference>::Id(), TypeKind::Struct);
    if (!type) {
        return Result<Guid>::Failure(type.Error());
    }

    for (const FieldSchema& field : type.Value().Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == RefField) {
            return Result<Guid>::Success(field.id);
        }
    }

    return Result<Guid>::Failure(ErrorCode::NotFound);
}

// property ref의 이름·형식·묶임을 보고 형식마다 멤버 하나인 묶음을 만든다.
Result<void> MakeReferences(StateTreeBuildContext& context,
                            Span<const StateTreeScriptReference> references,
                            PropertyBag& out) noexcept {
    if (auto named = StateTreeScriptNodeSetup::CheckNames(context, "reference", references);
        !named) {
        return named;
    }

    const auto refField = RefFieldId(context);
    if (!refField) {
        return Result<void>::Failure(refField.Error());
    }

    uint32 boundCount = 0;
    for (usize index = 0; index < references.Size(); ++index) {
        const StateTreeScriptReference& entry = references[index];
        if (entry.ref.valueType == StateTreeRefValueType::None) {
            Log::Error(LogGameplayStateTree,
                       "State Tree ({Asset}) node ({Node}) has a reference {Name} without a type",
                       context.TreeName(), context.NodeName(), entry.name.View());
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // 컴파일러는 instance의 맨 위 멤버만 본다.
        const auto bound = context.HasBinding("references", index, refField.Value());
        if (!bound) {
            return Result<void>::Failure(bound.Error());
        }

        boundCount += bound.Value() ? 1 : 0;

        if (!bound.Value() && !entry.ref.optional) {
            Log::Error(LogGameplayStateTree,
                       "State Tree ({Asset}) node ({Node}) reference {Name} is expected to have a "
                       "binding",
                       context.TreeName(), context.NodeName(), entry.name.View());
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        PropertyBagPropertyDesc desc(context.NodeAllocator());
        if (auto described = Describe(entry, desc); !described) {
            return described;
        }

        // 묶음의 이름은 대소문자를 가리지 않는다. 그런 이름이 겹쳐도 오류다.
        if (auto added = out.AddProperties(context.Types(), context.NodeAllocator(),
                                           Span<const PropertyBagPropertyDesc>(&desc, 1), false);
            !added) {
            Log::Error(LogGameplayStateTree,
                       "State Tree ({Asset}) node ({Node}) can't hold a value for reference "
                       "{Name}: {Error}",
                       context.TreeName(), context.NodeName(), entry.name.View(),
                       ErrorCodeName(added.Error()));
            return added;
        }
    }

    // 이름과 형식은 컴파일할 때 정해진다. 실행하는 동안 바뀌게 묶을 수 없다.
    const auto all = context.CountBindings("references");
    if (!all) {
        return Result<void>::Failure(all.Error());
    }

    if (all.Value() != boundCount) {
        Log::Error(LogGameplayStateTree,
                   "State Tree ({Asset}) node ({Node}) has a binding to its references that does "
                   "not bind one reference",
                   context.TreeName(), context.NodeName());
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

// bag의 멤버가 모두 type의 필드와 맞는지다. 맞지 않는 것을 모두 알린다.
Result<void> CheckMembers(StateTreeBuildContext& context, const TypeLease& type,
                          const PropertyBag& bag, bool toObject) noexcept {
    Result<void> checked = Result<void>::Success();
    for (const PropertyBagPropertyDesc& desc : bag.Descs()) {
        auto link = toObject ? PropertyBagObjectLink::ToObject(context.Assets(), context.Access(),
                                                               type, bag, desc)
                             : PropertyBagObjectLink::FromObject(context.Assets(), context.Access(),
                                                                 type, bag, desc);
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
Result<void> CheckRegistered(StateTreeBuildContext& context, const Request& request,
                             const PropertyBag& references) noexcept {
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

    if (request.outputs != nullptr) {
        if (auto outputs = CheckMembers(context, type.Value(), *request.outputs, false); !outputs) {
            return outputs;
        }
    }

    // ref는 두 방향으로 옮긴다.
    for (const bool toObject : {true, false}) {
        if (auto checked = CheckMembers(context, type.Value(), references, toObject); !checked) {
            return checked;
        }
    }

    return Result<void>::Success();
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

    if (auto made = MakeReferences(context, request.references, setup.references); !made) {
        return Made::Failure(made.Error());
    }

    if (auto checked = CheckOverlaps(context, request, setup.references); !checked) {
        return Made::Failure(checked.Error());
    }

    if (auto checked = CheckRegistered(context, request, setup.references); !checked) {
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
