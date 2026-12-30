#include <Base/Compiler.h>
#include <ControlRigTools/ControlRigModuleCommands.h>

#include "ControlRigConnectorSearch.h"
#include "ControlRigModuleEdit.h"
#include "ControlRigModuleNames.h"

#include <Core/Move.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks {
namespace control_rig_module_commands {

using Change = ControlRigModuleChange;
using Draft = ControlRigModuleDraft;
using Edited = Result<void>;

bool IsEmptyName(Name name) noexcept {
    return !name.IsValid() || name.IsNone();
}

bool HasRepeats(Span<const RigElementKey> keys) noexcept {
    for (usize index = 0; index < keys.Size(); ++index) {
        for (usize earlier = 0; earlier < index; ++earlier) {
            if (keys[earlier] == keys[index]) {
                return true;
            }
        }
    }

    return false;
}

// 비운 이름을 기본 커넥터로 보지 않는다.
Result<ControlRigConnectorInfo> FindNamedConnector(const Draft& draft, uint32 module,
                                                   Name connector) noexcept {
    return IsEmptyName(connector) ? Result<ControlRigConnectorInfo>::Failure(ErrorCode::NotFound)
                                  : FindRigConnector(draft, module, connector);
}

// 바탕의 요소에 이은 모듈을 그 요소가 있는 자리로 옮긴다. 뒤에 도는 모듈이 Import Bones로 만드는
// 본이면 지금 자리에서는 이어지지 않는다. module은 옮긴 뒤의 번호가 된다.
Edited RunAfterTargets(Draft& draft, uint32& module, uint32 connector,
                       Draft::Changes& changes) noexcept {
    const auto last = static_cast<uint32>(draft.Entries().Size() - 1);
    if (module == last && IsEmptyName(draft.Entries()[module].parent)) {
        return Edited::Success();
    }

    auto built = AreTargetsBuilt(draft, module, connector);
    if (!built || built.Value()) {
        return built ? Edited::Success() : Edited::Failure(built.Error());
    }

    if (auto pushed = changes.TryPushBack(
            {Change::Kind::ModuleMoved, draft.Entries()[module].name, Name(), {}});
        !pushed) {
        return pushed;
    }

    // 이을 곳을 찾은 자리와 같다(SearchConnectorTargets).
    auto moved = draft.MoveToEnd(module);
    module = last;
    return moved;
}

Edited Connect(Draft& draft, uint32 module, const ControlRigConnectorInfo& connector,
               Span<const RigElementKey> targets, Draft::Changes& changes) noexcept {
    if (targets.IsEmpty() || (targets.Size() != 1 && !connector.isArray) || HasRepeats(targets)) {
        return Edited::Failure(ErrorCode::InvalidArgument);
    }

    ControlRigConnectorTargets found(draft.GetAllocator());
    if (auto searched = SearchConnectorTargets(draft, module, connector.index, found); !searched) {
        return searched;
    }

    for (const RigElementKey& target : targets) {
        if (!found.Allows(target)) {
            return Edited::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (auto connected = draft.SetConnection(module, connector.name, targets);
        !connected || !connector.isPrimary) {
        return connected;
    }

    auto owner = draft.OwnerOf(targets[0]);
    if (!owner) {
        return Edited::Failure(owner.Error());
    }

    if (owner.Value() != Draft::None) {
        draft.Entries()[module].parent = draft.Entries()[owner.Value()].name;
    } else if (auto placed = RunAfterTargets(draft, module, connector.index, changes); !placed) {
        return placed;
    }

    // 옮겨 가면서 뒤에 돌게 된 모듈의 것을 먼저 끊어야 다시 만들 수 있다.
    auto dropped = draft.DropBroken(changes);
    return dropped ? ConnectAutomatically(draft, module, changes) : Move(dropped);
}

// isRemoved인 모듈의 요소에 이은 연결과 그 변수에서 받는 것을 남는 모듈에서 끊는다.
Edited DropLinksTo(Draft& draft, Span<const bool> isRemoved, Draft::Changes& changes) noexcept {
    for (uint32 module = 0; module < draft.Entries().Size(); ++module) {
        if (isRemoved[module]) {
            continue;
        }

        ControlRigModuleDraftEntry& entry = draft.Entries()[module];
        for (usize item = entry.connections.Size(); item-- > 0;) {
            ControlRigModuleConnection& connection = entry.connections[item];
            for (usize index = 0; index < connection.targets.Size();) {
                const RigElementKey key = connection.targets[index].Key();
                auto owner = draft.OwnerOf(key);
                if (!owner) {
                    return Edited::Failure(owner.Error());
                }

                if (owner.Value() == Draft::None || !isRemoved[owner.Value()]) {
                    ++index;
                    continue;
                }

                if (auto pushed = changes.TryPushBack(
                        {Change::Kind::Disconnected, entry.name, connection.connector, key});
                    !pushed) {
                    return pushed;
                }

                (void)connection.targets.TryRemoveAt(index);
            }

            if (connection.targets.IsEmpty()) {
                (void)entry.connections.TryRemoveAt(item);
            }
        }

        for (usize item = 0; item < entry.bindings.Size();) {
            const uint32 source = draft.Find(entry.bindings[item].sourceModule);
            if (source == Draft::None || !isRemoved[source]) {
                ++item;
                continue;
            }

            if (auto pushed = changes.TryPushBack({Change::Kind::BindingRemoved, entry.name,
                                                   entry.bindings[item].variable, RigElementKey{}});
                !pushed) {
                return pushed;
            }

            (void)entry.bindings.TryRemoveAt(item);
        }
    }

    return Edited::Success();
}

} // namespace control_rig_module_commands

Result<void> AddControlRigModule(const ControlRigModuleEditContext& context, ObjectHandle rig,
                                 ObjectHandle moduleRig, Name name, const RigElementKey& target,
                                 ControlRigModuleEditResult& result) noexcept {
    using namespace control_rig_module_commands;
    return EditControlRigModules(context, rig, result, [&](Draft& draft) noexcept {
        auto wanted = context.names.Acquire(name);
        if (!wanted) {
            return Edited::Failure(wanted.Error());
        }

        auto chosen =
            ChooseModuleName(draft, IsEmptyName(name) ? StringView() : wanted.Value().View());
        if (!chosen) {
            return Edited::Failure(chosen.Error());
        }

        ControlRigModuleDraftEntry entry(draft.GetAllocator());
        entry.name = chosen.Value();
        entry.rig = moduleRig;
        result.module = chosen.Value();
        const auto module = static_cast<uint32>(draft.Entries().Size());
        if (auto pushed = draft.Entries().TryPushBack(Move(entry)); !pushed) {
            return pushed;
        }

        auto checked = draft.DropBroken(result.changes);
        if (!checked || IsEmptyName(target.name)) {
            return checked;
        }

        auto primary = FindRigConnector(draft, module, Name());
        return primary ? Connect(draft, module, primary.Value(),
                                 Span<const RigElementKey>(&target, 1), result.changes)
                       : Edited::Failure(primary.Error());
    });
}

Result<void> ConnectControlRigModule(const ControlRigModuleEditContext& context, ObjectHandle rig,
                                     Name module, Name connector, Span<const RigElementKey> targets,
                                     ControlRigModuleEditResult& result) noexcept {
    using namespace control_rig_module_commands;
    return EditControlRigModule(
        context, rig, module, result, [&](Draft& draft, uint32 entry) noexcept {
            auto found = FindNamedConnector(draft, entry, connector);
            return found ? Connect(draft, entry, found.Value(), targets, result.changes)
                         : Edited::Failure(found.Error());
        });
}

Result<void> AutoConnectControlRigModule(const ControlRigModuleEditContext& context,
                                         ObjectHandle rig, Name module,
                                         ControlRigModuleEditResult& result) noexcept {
    return EditControlRigModule(context, rig, module, result,
                                [&](ControlRigModuleDraft& draft, uint32 entry) noexcept {
                                    return ConnectAutomatically(draft, entry, result.changes);
                                });
}

Result<void> DisconnectControlRigModule(const ControlRigModuleEditContext& context,
                                        ObjectHandle rig, Name module, Name connector,
                                        ControlRigModuleEditResult& result) noexcept {
    using namespace control_rig_module_commands;
    return EditControlRigModule(
        context, rig, module, result, [&](Draft& draft, uint32 entry) noexcept {
            const ControlRigModuleDraftEntry& target = draft.Entries()[entry];
            auto found = FindNamedConnector(draft, entry, connector);
            // 모듈 rig에서 없어진 커넥터의 연결도 지울 수 있게 한다.
            if (!found && (found.Error() != ErrorCode::NotFound || !target.Mentions(connector))) {
                return Edited::Failure(found.Error());
            }

            const bool isConnected = target.FindConnection(connector) != target.connections.Size();
            auto cut = isConnected && found && found.Value().isPrimary
                           ? draft.Detach(entry, result.changes)
                           : draft.DisconnectAll(entry, connector, result.changes);
            return cut ? draft.DropBroken(result.changes) : Move(cut);
        });
}

Result<void> RemoveControlRigModule(const ControlRigModuleEditContext& context, ObjectHandle rig,
                                    Name module, ControlRigModuleEditResult& result) noexcept {
    using namespace control_rig_module_commands;
    return EditControlRigModule(
        context, rig, module, result, [&](Draft& draft, uint32 entry) noexcept {
            Array<bool> isRemoved(draft.GetAllocator());
            for (uint32 index = 0; index < draft.Entries().Size(); ++index) {
                if (auto pushed = isRemoved.TryPushBack(draft.IsUnder(index, entry)); !pushed) {
                    return pushed;
                }

                if (!isRemoved[index] || index == entry) {
                    continue;
                }

                if (auto pushed = result.changes.TryPushBack(
                        {Change::Kind::ModuleRemoved, draft.Entries()[index].name, Name(), {}});
                    !pushed) {
                    return pushed;
                }
            }

            if (auto dropped = DropLinksTo(draft, isRemoved.View(), result.changes); !dropped) {
                return dropped;
            }

            for (usize index = isRemoved.Size(); index-- > 0;) {
                if (isRemoved[index]) {
                    (void)draft.Entries().TryRemoveAt(index);
                }
            }

            return draft.DropBroken(result.changes);
        });
}

Result<void> MoveControlRigModule(const ControlRigModuleEditContext& context, ObjectHandle rig,
                                  Name module, Name parent, Name before,
                                  ControlRigModuleEditResult& result) noexcept {
    using namespace control_rig_module_commands;
    return EditControlRigModule(
        context, rig, module, result, [&](Draft& draft, uint32 entry) noexcept {
            const uint32 above = draft.Find(parent);
            uint32 next = draft.Find(before);
            if ((above == Draft::None && !IsEmptyName(parent)) ||
                (next == Draft::None && !IsEmptyName(before))) {
                return Edited::Failure(ErrorCode::NotFound);
            }

            if (above != Draft::None && draft.IsUnder(above, entry)) {
                return Edited::Failure(ErrorCode::CycleDetected);
            }

            if (next != Draft::None &&
                (next == entry || draft.Find(draft.Entries()[next].parent) != above)) {
                return Edited::Failure(ErrorCode::InvalidArgument);
            }

            ControlRigModuleDraftEntry moved(draft.GetAllocator());
            moved = Move(draft.Entries()[entry]);
            moved.parent = above != Draft::None ? draft.Entries()[above].name : Name();
            (void)draft.Entries().TryRemoveAt(entry);
            next = next == Draft::None ? static_cast<uint32>(draft.Entries().Size())
                                       : next - (next > entry ? 1 : 0);
            auto placed = draft.Entries().TryInsert(Move(moved), next);
            return placed ? draft.DropBroken(result.changes) : Move(placed);
        });
}

Result<void> ReplaceControlRigModule(const ControlRigModuleEditContext& context, ObjectHandle rig,
                                     Name module, ObjectHandle moduleRig,
                                     ControlRigModuleEditResult& result) noexcept {
    using namespace control_rig_module_commands;
    return EditControlRigModule(
        context, rig, module, result, [&](Draft& draft, uint32 entry) noexcept {
            draft.Entries()[entry].rig = moduleRig;
            // 앞의 rig도 쓸 수 없었다고 새 rig의 잘못까지 받지 않는다.
            using Kind = ControlRigModuleProblem::Kind;
            constexpr Kind Kinds[] = {Kind::MissingRig, Kind::SelfRig,     Kind::NotModuleRig,
                                      Kind::BrokenRig,  Kind::NameTooLong, Kind::TakenName};
            draft.ForgetProblems(entry, Kinds);
            if (auto dropped = draft.DropBroken(result.changes); !dropped) {
                return dropped;
            }

            auto checked = DropInvalidTargets(draft, entry, result.changes);
            if (!checked && checked.Error() != ErrorCode::NotReady) {
                return checked;
            }

            return draft.DropBroken(result.changes);
        });
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
