#include "ControlRigModuleEdit.h"
#include "ControlRigModuleNames.h"

#include <Base/Compiler.h>
#include <ControlRig/ControlRigElement.h>
#include <ControlRig/ControlRigMetadata.h>
#include <ControlRig/ControlRigValue.h>
#include <ControlRig/ControlRigVariable.h>
#include <ControlRig/RigValueType.h>
#include <ControlRigTools/ControlRigModuleCommands.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks {
namespace control_rig_module_rename {

using Draft = ControlRigModuleDraft;
using Edited = Result<void>;

// 바탕의 변수나 메타데이터에 든 이름 하나의 새 이름이다. 모듈의 목록을 넣은 뒤에 쓴다.
struct RenamedPlace {
    Name* place = nullptr;
    Name name;
};

// 대소문자까지 같은지다. Name의 ==는 대소문자를 보지 않는다.
bool HasSameText(Name left, Name right) noexcept {
    return left == right && left.displayId == right.displayId;
}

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

// 바탕의 변수와 바탕의 요소의 메타데이터에서 고칠 곳을 모은다.
Edited CollectPlaces(const Draft& draft, uint32 module, Name name,
                     Array<RenamedPlace>& out) noexcept {
    const auto collect = [&](RigValueType type, ControlRigValue& value) noexcept {
        return RenameValue(draft, module, name, type, value,
                           [&](usize index, Name changed) noexcept {
                               return out.TryPushBack(RenamedPlace{&value.names[index], changed});
                           });
    };
    for (ControlRigVariable& variable : draft.Rig().variables) {
        if (auto collected = collect(variable.type, variable.defaultValue); !collected) {
            return collected;
        }
    }

    for (ControlRigElement& element : draft.Rig().elements) {
        for (ControlRigMetadata& metadata : element.metadata) {
            if (auto collected = collect(metadata.type, metadata.value); !collected) {
                return collected;
            }
        }
    }

    return Edited::Success();
}

} // namespace control_rig_module_rename

Result<void> RenameControlRigModule(const ControlRigModuleEditContext& context, ObjectHandle rig,
                                    Name module, Name name,
                                    ControlRigModuleEditResult& result) noexcept {
    using namespace control_rig_module_rename;
    // 바탕의 변수와 요소는 초안에 없으므로 목록을 넣는 데 성공한 뒤에 고친다. 이름을 쓰는 것은
    // 실패하지 않는다.
    auto borrowed = context.registry.ResolveForWrite<ControlRig>(context.access, rig);
    auto value = borrowed ? borrowed.Value().Get() : Result<ControlRig*>::Failure(borrowed.Error());
    if (!value) {
        result.module = Name();
        result.changes.Clear();
        return Result<void>::Failure(value.Error());
    }

    ControlRig& target = *value.Value();
    Array<RenamedPlace> places(target.elements.GetAllocator());
    auto edited = EditControlRigModule(
        context, rig, module, result, [&](Draft& draft, uint32 entry) noexcept {
            if (HasSameText(draft.Entries()[entry].name, name)) {
                return Edited::Success();
            }

            if (auto collected = CollectPlaces(draft, entry, name, places); !collected) {
                return collected;
            }

            if (auto renamed = RenameLinks(draft, entry, name); !renamed) {
                return renamed;
            }

            using Kind = ControlRigModuleProblem::Kind;
            constexpr Kind Kinds[] = {Kind::NameTooLong, Kind::TakenName};
            draft.ForgetProblems(entry, Kinds);
            result.module = name;
            return draft.DropBroken(result.changes);
        });
    if (edited) {
        for (const RenamedPlace& each : places) {
            *each.place = each.name;
        }
    }

    return edited;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
