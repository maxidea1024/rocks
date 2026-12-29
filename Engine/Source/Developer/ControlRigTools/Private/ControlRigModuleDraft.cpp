#include "ControlRigModuleDraft.h"

#include <Base/Compiler.h>
#include <ControlRig/ControlRig.h>
#include <ControlRig/ControlRigHierarchy.h>
#include <ControlRig/ControlRigModuleOrder.h>
#include <ControlRig/ControlRigModuleRigs.h>
#include <ControlRig/ControlRigModules.h>
#include <Core/Move.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks {
namespace control_rig_module_draft {

using Change = ControlRigModuleChange;
using Problem = ControlRigModuleProblem;

// 뺄 수 없는 새 잘못을 알리는 오류다.
ErrorCode ErrorOf(Problem::Kind kind) noexcept {
    switch (kind) {
    case Problem::Kind::RepeatedName:
    case Problem::Kind::TakenName:
        return ErrorCode::AlreadyExists;
    case Problem::Kind::ParentCycle:
        return ErrorCode::CycleDetected;
    case Problem::Kind::TooManyModules:
    case Problem::Kind::NameTooLong:
        return ErrorCode::CapacityExceeded;
    case Problem::Kind::MissingRig:
        return ErrorCode::NotFound;
    default:
        return ErrorCode::InvalidArgument;
    }
}

// 어느 모듈에서 알리는지가 목록의 차례에 달린 잘못이다.
bool DependsOnOrder(Problem::Kind kind) noexcept {
    return kind == Problem::Kind::RepeatedName || kind == Problem::Kind::ParentCycle;
}

// problem과 같은 잘못의 수다. 서로를 부모로 삼은 것은 이름을 보지 않는다.
usize CountLike(const Problem& problem, Span<const Problem> problems) noexcept {
    usize count = 0;
    for (const Problem& each : problems) {
        const bool isSame =
            each.kind == problem.kind &&
            (problem.kind == Problem::Kind::ParentCycle || each.name == problem.name);
        count += isSame ? 1 : 0;
    }

    return count;
}

} // namespace control_rig_module_draft

ControlRigModuleDraft::ControlRigModuleDraft(const ControlRigModuleEditContext& context,
                                             ControlRig& rig) noexcept
    : context_(context), rig_(rig), entries_(rig.elements.GetAllocator()),
      base_(entries_.GetAllocator()), variables_(entries_.GetAllocator()),
      known_(entries_.GetAllocator()) {
}

Result<void> ControlRigModuleDraft::Load() noexcept {
    entries_.Clear();
    known_.Clear();
    variables_.Clear();
    if (auto built = BuildRigHierarchy(rig_, base_); !built) {
        return built;
    }

    for (const ControlRigVariable& variable : rig_.variables) {
        const ControlRigModuleRig::Variable added{variable.name, variable.type, variable.isArray,
                                                  variable.isPublic, variable.enumType};
        if (auto pushed = variables_.TryPushBack(added); !pushed) {
            return pushed;
        }
    }

    for (usize index = 0; index < rig_.modules.Size(); ++index) {
        const ControlRigModuleEntry& source = rig_.modules[index];
        Entry entry(GetAllocator());
        const ControlRigModuleView view{
            source.name,          source.parent,          nullptr,
            source.values.View(), source.bindings.View(), source.connections.View()};
        if (auto copied = entry.CopyFrom(view, source.rig.Handle(), GetAllocator()); !copied) {
            return copied;
        }

        entry.original = static_cast<uint32>(index);
        if (auto pushed = entries_.TryPushBack(Move(entry)); !pushed) {
            return pushed;
        }
    }

    return ReadProblems(known_);
}

Result<void> ControlRigModuleDraft::CopyFrom(const ControlRigModuleDraft& source) noexcept {
    ROCKS_ASSERT(&rig_ == &source.rig_);
    entries_.Clear();
    known_.Clear();
    variables_.Clear();
    if (auto copied = base_.CopyFrom(source.base_); !copied) {
        return copied;
    }

    if (auto copied = variables_.TryAppend(source.variables_.View()); !copied) {
        return copied;
    }

    for (const Entry& each : source.entries_) {
        Entry entry(GetAllocator());
        if (auto copied = entry.CopyFrom(each.View(), each.rig, GetAllocator()); !copied) {
            return copied;
        }

        entry.original = each.original;
        if (auto pushed = entries_.TryPushBack(Move(entry)); !pushed) {
            return pushed;
        }
    }

    return known_.TryAppend(source.known_.View());
}

uint32 ControlRigModuleDraft::Find(Name module) const noexcept {
    // 이름을 비운 모듈이 뿌리의 부모가 되지 않게 한다.
    if (!module.IsValid() || module.IsNone()) {
        return None;
    }

    for (uint32 index = 0; index < entries_.Size(); ++index) {
        if (entries_[index].name == module) {
            return index;
        }
    }

    return None;
}

bool ControlRigModuleDraft::IsUnder(uint32 module, uint32 ancestor) const noexcept {
    uint32 current = module;
    for (usize step = 0; step < entries_.Size() && current != None; ++step) {
        if (current == ancestor) {
            return true;
        }

        current = Find(entries_[current].parent);
    }

    return false;
}

Result<uint32> ControlRigModuleDraft::OwnerOf(const RigElementKey& key) const noexcept {
    using Found = Result<uint32>;
    // 메시의 본에는 '/'가 든 이름이 있을 수 있다.
    if (base_.Find(key) != RigHierarchy::NoElement) {
        return Found::Success(uint32(None));
    }

    auto lease = context_.names.Acquire(key.name);
    if (!lease) {
        return Found::Failure(lease.Error());
    }

    const StringView module = RigModuleNameOf(lease.Value().View());
    if (module.IsEmpty()) {
        return Found::Success(uint32(None));
    }

    auto name = context_.names.TryFind(module);
    if (!name) {
        return name.Error() == ErrorCode::NotFound ? Found::Success(uint32(None))
                                                   : Found::Failure(name.Error());
    }

    return Found::Success(Find(name.Value()));
}

Result<void> ControlRigModuleDraft::OpenRigs(ControlRigModuleRigs& out) const noexcept {
    out.Clear();
    for (const Entry& entry : entries_) {
        if (auto added = out.Add(context_.registry, context_.access, rig_, entry.rig, entry.View());
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void>
ControlRigModuleDraft::ReadProblems(Array<ControlRigModuleProblem>& out) const noexcept {
    ControlRigModuleRigs rigs(GetAllocator());
    if (auto opened = OpenRigs(rigs); !opened) {
        return opened;
    }

    // 모듈 rig를 고치고 아직 컴파일하지 않았어도 되도록 프로그램은 보지 않는다.
    Array<ControlRigModuleData> modules(GetAllocator());
    auto read =
        ReadControlRigModules({rig_, rigs, base_, variables_.View(), context_.names}, modules, out);
    return read || read.Error() == ErrorCode::InvalidArgument ? Result<void>::Success()
                                                              : Move(read);
}

bool ControlRigModuleDraft::IsKnown(const ControlRigModuleProblem& problem,
                                    Span<const ControlRigModuleProblem> problems) const noexcept {
    using namespace control_rig_module_draft;
    if (DependsOnOrder(problem.kind)) {
        return CountLike(problem, problems) <= CountLike(problem, known_.View());
    }

    const uint32 original =
        problem.module != None ? entries_[problem.module].original : problem.module;
    if (problem.module != None && original == Entry::NotInAsset) {
        return false;
    }

    // 항목을 빼면 번호가 바뀌므로 item은 견주지 않는다.
    for (const ControlRigModuleProblem& known : known_) {
        if (known.kind == problem.kind && known.module == original && known.name == problem.name) {
            return true;
        }
    }

    return false;
}

Result<void> ControlRigModuleDraft::FindPlaces(Array<uint32>& places) const noexcept {
    Array<uint32> parents(GetAllocator());
    if (auto reserved = parents.TryReserve(entries_.Size()); !reserved) {
        return reserved;
    }

    for (const Entry& entry : entries_) {
        const uint32 parent = Find(entry.parent);
        (void)parents.TryPushBack(parent != None ? parent : RigHierarchy::NoModule);
    }

    Array<uint32> order(GetAllocator());
    Array<uint32> cycles(GetAllocator());
    if (auto ordered = OrderControlRigModules(parents.View(), order, cycles); !ordered) {
        return ordered;
    }

    if (auto resized = places.TryResize(order.Size()); !resized) {
        return resized;
    }

    for (uint32 place = 0; place < order.Size(); ++place) {
        places[order[place]] = place;
    }

    return Result<void>::Success();
}

Result<void> ControlRigModuleDraft::SetConnection(uint32 module, Name connector,
                                                  Span<const RigElementKey> targets) noexcept {
    // 같은 커넥터를 두 번 적었거나 끊은 자리를 남긴 목록이었을 수 있다. 처음 것의 자리에 하나만
    // 남긴다.
    Array<ControlRigModuleConnection>& connections = entries_[module].connections;
    usize place = connections.Size();
    for (usize index = connections.Size(); index-- > 0;) {
        if (connections[index].connector == connector) {
            (void)connections.TryRemoveAt(index);
            place = index;
        }
    }

    if (targets.IsEmpty()) {
        return Result<void>::Success();
    }

    ControlRigModuleConnection connection(GetAllocator());
    connection.connector = connector;
    for (const RigElementKey& key : targets) {
        ControlRigTarget target;
        target.kind = key.kind;
        target.name = key.name;
        if (auto pushed = connection.targets.TryPushBack(target); !pushed) {
            return pushed;
        }
    }

    return connections.TryInsert(Move(connection), place);
}

Result<void> ControlRigModuleDraft::Disconnect(uint32 module, usize connection,
                                               Changes& changes) noexcept {
    Entry& entry = entries_[module];
    const ControlRigModuleConnection& removed = entry.connections[connection];
    for (const ControlRigTarget& target : removed.targets) {
        if (auto pushed = changes.TryPushBack({ControlRigModuleChange::Kind::Disconnected,
                                               entry.name, removed.connector, target.Key()});
            !pushed) {
            return pushed;
        }
    }

    return entry.connections.TryRemoveAt(connection);
}

Result<void> ControlRigModuleDraft::DisconnectAll(uint32 module, Name connector,
                                                  Changes& changes) noexcept {
    const Array<ControlRigModuleConnection>& connections = entries_[module].connections;
    for (usize index = 0; index < connections.Size();) {
        if (connections[index].connector != connector) {
            ++index;
            continue;
        }

        if (auto disconnected = Disconnect(module, index, changes); !disconnected) {
            return disconnected;
        }
    }

    return Result<void>::Success();
}

Result<void> ControlRigModuleDraft::MoveToEnd(uint32 module) noexcept {
    Entry moved(GetAllocator());
    moved = Move(entries_[module]);
    moved.parent = Name();
    (void)entries_.TryRemoveAt(module);
    return entries_.TryPushBack(Move(moved));
}

void ControlRigModuleDraft::ForgetProblems(
    uint32 module, Span<const ControlRigModuleProblem::Kind> kinds) noexcept {
    for (usize index = known_.Size(); index-- > 0;) {
        if (known_[index].module != entries_[module].original) {
            continue;
        }

        for (const ControlRigModuleProblem::Kind kind : kinds) {
            if (known_[index].kind == kind) {
                (void)known_.TryRemoveAt(index);
                break;
            }
        }
    }
}

Result<void> ControlRigModuleDraft::Detach(uint32 module, Changes& changes) noexcept {
    entries_[module].parent = Name();
    while (!entries_[module].connections.IsEmpty()) {
        if (auto disconnected = Disconnect(module, 0, changes); !disconnected) {
            return disconnected;
        }
    }

    return Result<void>::Success();
}

Result<void> ControlRigModuleDraft::DropInvalidTargets(uint32 module, usize connection,
                                                       Changes& changes) noexcept {
    Entry& entry = entries_[module];
    Array<ControlRigTarget>& targets = entry.connections[connection].targets;
    for (usize index = 0; index < targets.Size();) {
        const RigElementKey key = targets[index].Key();
        if (static_cast<uint32>(key.kind) < RigElementKindCount && key.name.IsValid() &&
            !key.name.IsNone()) {
            ++index;
            continue;
        }

        if (auto pushed =
                changes.TryPushBack({ControlRigModuleChange::Kind::Disconnected, entry.name,
                                     entry.connections[connection].connector, key});
            !pushed) {
            return pushed;
        }

        (void)targets.TryRemoveAt(index);
    }

    return targets.IsEmpty() ? entry.connections.TryRemoveAt(connection) : Result<void>::Success();
}

Result<void> ControlRigModuleDraft::DropLateTargets(uint32 module, usize connection,
                                                    Changes& changes) noexcept {
    Array<uint32> places(GetAllocator());
    if (auto found = FindPlaces(places); !found) {
        return found;
    }

    Entry& entry = entries_[module];
    Array<ControlRigTarget>& targets = entry.connections[connection].targets;
    const usize count = targets.Size();
    for (usize index = 0; index < targets.Size();) {
        const RigElementKey key = targets[index].Key();
        auto owner = OwnerOf(key);
        if (!owner) {
            return Result<void>::Failure(owner.Error());
        }

        if (owner.Value() == None || places[owner.Value()] < places[module]) {
            ++index;
            continue;
        }

        if (auto pushed =
                changes.TryPushBack({ControlRigModuleChange::Kind::Disconnected, entry.name,
                                     entry.connections[connection].connector, key});
            !pushed) {
            return pushed;
        }

        (void)targets.TryRemoveAt(index);
    }

    if (targets.Size() == count) {
        // 이름이 틀린 모듈의 차례를 다르게 본 것이다.
        return Disconnect(module, connection, changes);
    }

    return targets.IsEmpty() ? entry.connections.TryRemoveAt(connection) : Result<void>::Success();
}

Result<bool> ControlRigModuleDraft::Drop(const ControlRigModuleProblem& problem,
                                         Changes& changes) noexcept {
    using Kind = ControlRigModuleProblem::Kind;
    using ChangeKind = ControlRigModuleChange::Kind;
    const auto finish = [](Result<void> done) noexcept {
        return done ? Result<bool>::Success(true) : Result<bool>::Failure(done.Error());
    };
    const auto note = [&](ChangeKind kind, Name item) noexcept {
        return changes.TryPushBack({kind, entries_[problem.module].name, item, RigElementKey{}});
    };
    switch (problem.kind) {
    case Kind::InvalidTarget:
        return finish(DropInvalidTargets(problem.module, problem.item, changes));
    case Kind::LaterTarget:
        return finish(DropLateTargets(problem.module, problem.item, changes));
    case Kind::UnknownConnector:
    case Kind::RepeatedConnection:
    case Kind::TooManyTargets:
        return finish(Disconnect(problem.module, problem.item, changes));
    case Kind::UnknownValue:
    case Kind::RepeatedValue:
    case Kind::WrongValue: {
        Array<ControlRigModuleValue>& values = entries_[problem.module].values;
        auto noted = note(ChangeKind::ValueRemoved, values[problem.item].variable);
        return finish(noted ? values.TryRemoveAt(problem.item) : Move(noted));
    }

    case Kind::UnknownBinding:
    case Kind::RepeatedBinding:
    case Kind::UnknownSource:
    case Kind::WrongBinding:
    case Kind::BindingCycle: {
        Array<ControlRigModuleBinding>& bindings = entries_[problem.module].bindings;
        auto noted = note(ChangeKind::BindingRemoved, bindings[problem.item].variable);
        return finish(noted ? bindings.TryRemoveAt(problem.item) : Move(noted));
    }

    default:
        return Result<bool>::Success(false);
    }
}

Result<void> ControlRigModuleDraft::DropBroken(Changes& changes) noexcept {
    Array<ControlRigModuleProblem> problems(GetAllocator());
    // 뺄 때마다 남은 잘못이 줄어들므로 끝난다.
    while (true) {
        if (auto read = ReadProblems(problems); !read) {
            return read;
        }

        const usize first = changes.Size();
        bool isDropped = false;
        ErrorCode rejection = ErrorCode::None;
        // 돌고 도는 변수 잇기는 하나만 끊으면 풀린다. 나머지를 다 뺀 뒤에 다시 보고 뺀다.
        const ControlRigModuleProblem* cycle = nullptr;
        // 한 목록의 잘못은 번호가 커지는 차례이므로, 뒤에서부터 빼면 앞의 번호가 맞다.
        for (usize index = problems.Size(); index-- > 0;) {
            const ControlRigModuleProblem& problem = problems[index];
            if (IsKnown(problem, problems.View())) {
                continue;
            }

            if (problem.kind == ControlRigModuleProblem::Kind::BindingCycle) {
                cycle = cycle != nullptr ? cycle : &problem;
                continue;
            }

            auto dropped = Drop(problem, changes);
            if (!dropped) {
                return Result<void>::Failure(dropped.Error());
            }

            isDropped = isDropped || dropped.Value();
            if (!dropped.Value() && problem.IsError()) {
                rejection = control_rig_module_draft::ErrorOf(problem.kind);
            }
        }

        if (!isDropped && cycle != nullptr) {
            auto dropped = Drop(*cycle, changes);
            if (!dropped) {
                return Result<void>::Failure(dropped.Error());
            }

            isDropped = true;
        }

        // 알리는 차례는 목록의 차례다.
        for (usize left = first, right = changes.Size(); left + 1 < right; ++left) {
            const ControlRigModuleChange change = changes[left];
            changes[left] = changes[--right];
            changes[right] = change;
        }

        if (!isDropped) {
            return rejection == ErrorCode::None ? Result<void>::Success()
                                                : Result<void>::Failure(rejection);
        }
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
