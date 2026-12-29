#include "ControlRigModuleEdit.h"
#include "ControlRigModuleNames.h"

#include <ControlRig/ControlRigValue.h>
#include <ControlRig/ControlRigVariable.h>
#include <ControlRig/RigValueType.h>
#include <ControlRigTools/ControlRigModuleCommands.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks {
namespace control_rig_module_rename {

using Draft = ControlRigModuleDraft;
using Edited = Result<void>;

// 바탕의 변수에 든 이름 하나의 새 이름이다. 모듈의 목록을 넣은 뒤에 쓴다.
struct VariableName {
    uint32 variable = 0;
    uint32 index = 0;
    Name name;
};

// module의 요소면 새 이름이 붙은 키를 use에 준다. use는 Result<void>를 낸다.
template <typename Use>
Edited RenameKey(const Draft& draft, uint32 module, Name name, const RigElementKey& key,
                 Use&& use) noexcept {
    auto owner = draft.OwnerOf(key);
    if (!owner || owner.Value() != module) {
        return owner ? Edited::Success() : Edited::Failure(owner.Error());
    }

    auto renamed = WithModuleName(key, name, draft.Context().names, draft.GetAllocator());
    return renamed ? use(renamed.Value().name) : Edited::Failure(renamed.Error());
}

// 요소의 값마다 RenameKey를 부른다. use는 (이름의 번호, 새 이름)을 받는다.
template <typename Use>
Edited RenameValue(const Draft& draft, uint32 module, Name name, RigValueType type,
                   const ControlRigValue& value, Use&& use) noexcept {
    return VisitRigElements(type, value, [&](usize index, const RigElementKey& key) noexcept {
        return RenameKey(draft, module, name, key,
                         [&](Name changed) noexcept { return use(index, changed); });
    });
}

Edited RenameLinks(Draft& draft, uint32 module, Name name) noexcept {
    const Name old = draft.Entries()[module].name;
    for (ControlRigModuleDraftEntry& entry : draft.Entries()) {
        for (ControlRigModuleConnection& connection : entry.connections) {
            for (ControlRigTarget& target : connection.targets) {
                const auto set = [&](Name changed) noexcept {
                    target.name = changed;
                    return Edited::Success();
                };
                if (auto renamed = RenameKey(draft, module, name, target.Key(), set); !renamed) {
                    return renamed;
                }
            }
        }

        for (ControlRigModuleBinding& binding : entry.bindings) {
            if (binding.sourceModule == old) {
                binding.sourceModule = name;
            }
        }

        for (ControlRigModuleValue& value : entry.values) {
            const auto set = [&](usize index, Name changed) noexcept {
                value.value.names[index] = changed;
                return Edited::Success();
            };
            if (auto renamed = RenameValue(draft, module, name, value.type, value.value, set);
                !renamed) {
                return renamed;
            }
        }
    }

    // 위에서 요소를 가진 모듈을 옛 이름으로 찾으므로 모듈의 이름은 마지막에 바꾼다.
    for (ControlRigModuleDraftEntry& entry : draft.Entries()) {
        if (entry.parent == old) {
            entry.parent = name;
        }
    }

    draft.Entries()[module].name = name;
    return Edited::Success();
}

Edited CollectVariableNames(const Draft& draft, uint32 module, Name name,
                            Array<VariableName>& out) noexcept {
    const Array<ControlRigVariable>& variables = draft.Rig().variables;
    for (uint32 variable = 0; variable < variables.Size(); ++variable) {
        const auto add = [&](usize index, Name changed) noexcept {
            return out.TryPushBack(VariableName{variable, static_cast<uint32>(index), changed});
        };
        if (auto renamed = RenameValue(draft, module, name, variables[variable].type,
                                       variables[variable].defaultValue, add);
            !renamed) {
            return renamed;
        }
    }

    return Edited::Success();
}

} // namespace control_rig_module_rename

Result<void> RenameControlRigModule(const ControlRigModuleEditContext& context, ObjectHandle rig,
                                    Name module, Name name,
                                    ControlRigModuleEditResult& result) noexcept {
    using namespace control_rig_module_rename;
    // 바탕의 변수는 초안에 없으므로 목록을 넣는 데 성공한 뒤에 고친다. 이름을 쓰는 것은 실패하지
    // 않는다.
    auto borrowed = context.registry.ResolveForWrite<ControlRig>(context.access, rig);
    auto value = borrowed ? borrowed.Value().Get() : Result<ControlRig*>::Failure(borrowed.Error());
    if (!value) {
        result.module = Name();
        result.changes.Clear();
        return Result<void>::Failure(value.Error());
    }

    ControlRig& target = *value.Value();
    Array<VariableName> variables(target.elements.GetAllocator());
    auto edited = EditControlRigModule(
        context, rig, module, result, [&](Draft& draft, uint32 entry) noexcept {
            if (draft.Entries()[entry].name == name) {
                return Edited::Success();
            }

            if (auto collected = CollectVariableNames(draft, entry, name, variables); !collected) {
                return collected;
            }

            if (auto renamed = RenameLinks(draft, entry, name); !renamed) {
                return renamed;
            }

            result.module = name;
            return draft.DropBroken(result.changes);
        });
    if (edited) {
        for (const VariableName& each : variables) {
            target.variables[each.variable].defaultValue.names[each.index] = each.name;
        }
    }

    return edited;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
