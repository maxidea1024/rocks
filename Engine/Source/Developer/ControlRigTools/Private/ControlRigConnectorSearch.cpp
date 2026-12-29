#include "ControlRigConnectorSearch.h"

#include "ControlRigConnectorRules.h"

#include <Base/Compiler.h>
#include <ControlRig/ControlRig.generated.h>
#include <ControlRig/ControlRig.h>
#include <ControlRig/ControlRigModuleRigs.h>
#include <ControlRig/RigConnectorCandidates.h>
#include <Core/Move.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks {
namespace control_rig_connector_search {

using Change = ControlRigModuleChange;
using Draft = ControlRigModuleDraft;

Result<void> ErrorOf(const RigExecuteResult& result) noexcept {
    if (result.isOutOfMemory) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return result.isComplete ? Result<void>::Success()
                             : Result<void>::Failure(ErrorCode::CapacityExceeded);
}

// module의 rig를 열어 use에 준다. use는 Result<void>를 낸다. 오류: NotFound(rig를 찾지 못했다),
// OutOfMemory, use의 오류.
template <typename Use>
Result<void> WithRig(const Draft& draft, uint32 module, Use&& use) noexcept {
    ControlRigModuleRigs rigs(draft.GetAllocator());
    const ControlRigModuleDraftEntry& entry = draft.Entries()[module];
    const ControlRigModuleEditContext& context = draft.Context();
    if (auto added =
            rigs.Add(context.registry, context.access, draft.Rig(), entry.rig, entry.View());
        !added) {
        return added;
    }

    const ControlRig* const rig = rigs.Views()[0].rig;
    return rig != nullptr ? use(*rig) : Result<void>::Failure(ErrorCode::NotFound);
}

const ControlRigConnector* FindPrimary(const ControlRig& rig) noexcept {
    for (const ControlRigConnector& connector : rig.connectors) {
        if (connector.isPrimary) {
            return &connector;
        }
    }

    return nullptr;
}

// 커넥터 하나를 찾은 것이다.
struct SearchResult {
    explicit SearchResult(Allocator& allocator) noexcept : targets(allocator), unbuilt(allocator) {
    }

    // key에 이은 것을 두는지다. 만들어지지 않은 요소는 이을 수 있는지 알 수 없다. 본을 만들 메시가
    // 없거나 앞의 모듈을 아직 잇지 않았을 뿐일 수 있다.
    bool Keeps(const RigElementKey& key) const noexcept {
        return !isPrimaryBuilt || unbuilt.Contains(key) || targets.Allows(key);
    }

    ControlRigConnectorTargets targets;
    // 이 커넥터가 이은 것 가운데 만들어지지 않은 것이다.
    Array<RigElementKey> unbuilt;
    // 거짓이면 기본 커넥터가 이은 요소가 만들어지지 않아 ChildOfPrimary의 답을 믿을 수 없다.
    bool isPrimaryBuilt = true;
};

// 연결의 대상이다. 잇지 않았으면 비어 있다.
Span<const ControlRigTarget> TargetsOf(const ControlRigModuleDraftEntry& entry,
                                       Name connector) noexcept {
    const usize found = entry.FindConnection(connector);
    return found < entry.connections.Size() ? entry.connections[found].targets.View()
                                            : Span<const ControlRigTarget>();
}

// 커넥터가 이어지는 자리까지 만든다. dataModule은 module의 도는 차례의 번호다.
Result<void> Build(const Draft& draft, uint32 module, const ControlRigConnector& connector,
                   ControlRigInstance& instance, uint32& dataModule) noexcept {
    if (auto bound = BindDraft(draft, module, instance, dataModule); !bound) {
        return bound;
    }

    const RigEvent event =
        connector.isAfterConstruction ? RigEvent::PostConstruction : RigEvent::Construction;
    return ErrorOf(instance.ConstructUntil(dataModule, event, RigExecuteInput{}));
}

Result<void> Search(const Draft& draft, uint32 module, const ControlRig& rig,
                    const ControlRigConnector& connector, SearchResult& result) noexcept {
    Allocator& allocator = draft.GetAllocator();
    ControlRigInstance instance(allocator);
    uint32 dataModule = 0;
    if (auto built = Build(draft, module, connector, instance, dataModule); !built) {
        return built;
    }

    const RigHierarchy& hierarchy = instance.Hierarchy();
    const ControlRigModuleDraftEntry& entry = draft.Entries()[module];
    for (const ControlRigTarget& target : TargetsOf(entry, connector.name)) {
        if (hierarchy.Find(target.Key()) != RigHierarchy::NoElement) {
            continue;
        }

        if (auto pushed = result.unbuilt.TryPushBack(target.Key()); !pushed) {
            return pushed;
        }
    }

    // 기본 커넥터가 이은 요소다. 잇지 않았거나 계층에 없으면 NoElement다.
    uint32 primaryElement = RigHierarchy::NoElement;
    if (const ControlRigConnector* const primary = FindPrimary(rig); primary != nullptr) {
        const Span<const ControlRigTarget> connected = TargetsOf(entry, primary->name);
        primaryElement =
            connected.IsEmpty() ? RigHierarchy::NoElement : hierarchy.Find(connected[0].Key());
        result.isPrimaryBuilt =
            connector.isPrimary || connected.IsEmpty() || primaryElement != RigHierarchy::NoElement;
    }

    ControlRigConnectorTargets& out = result.targets;
    ControlRigConnectorRules rules(allocator);
    if (auto begun = rules.Begin(connector.rules.View(), hierarchy, primaryElement); !begun) {
        return begun;
    }

    RigConnectorCandidates candidates(allocator);
    candidates.Begin(connector.name);
    for (uint32 element = 0; element < hierarchy.ElementCount(); ++element) {
        if (!hierarchy.AllowsChildren(element) || hierarchy.ModuleOf(element) == dataModule ||
            !rules.Accepts(hierarchy, element)) {
            continue;
        }

        if (auto added = candidates.Add(element); !added) {
            return added;
        }
    }

    if (auto ran = ErrorOf(instance.Connect(candidates, RigExecuteInput{})); !ran) {
        return ran;
    }

    for (const RigConnectorCandidates::Candidate& candidate : candidates.All()) {
        if (auto pushed =
                out.candidates.TryPushBack({hierarchy.Key(candidate.element), candidate.message,
                                            candidate.isDiscarded, candidate.isDefault});
            !pushed) {
            return pushed;
        }
    }

    for (const uint32 element : candidates.Defaults()) {
        if (auto pushed = out.defaults.TryPushBack(hierarchy.Key(element)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// 연결에서 둘 수 없는 것을 끊는다. 참이면 남은 것이 있다.
Result<bool> KeepCandidates(Draft& draft, uint32 module, Name connector, const SearchResult& found,
                            Draft::Changes& changes) noexcept {
    using Kept = Result<bool>;
    ControlRigModuleDraftEntry& entry = draft.Entries()[module];
    const usize connection = entry.FindConnection(connector);
    if (connection == entry.connections.Size()) {
        return Kept::Success(false);
    }

    Array<ControlRigTarget>& targets = entry.connections[connection].targets;
    for (usize index = 0; index < targets.Size();) {
        const RigElementKey key = targets[index].Key();
        if (found.Keeps(key)) {
            ++index;
            continue;
        }

        if (auto pushed =
                changes.TryPushBack({Change::Kind::Disconnected, entry.name, connector, key});
            !pushed) {
            return Kept::Failure(pushed.Error());
        }

        (void)targets.TryRemoveAt(index);
    }

    if (!targets.IsEmpty()) {
        return Kept::Success(true);
    }

    (void)entry.connections.TryRemoveAt(connection);
    return Kept::Success(false);
}

// 저절로 이을 대상을 고른다. 고를 것이 없으면 비운다.
Result<void> Choose(const ControlRigConnector& connector, const ControlRigConnectorTargets& found,
                    Array<RigElementKey>& out) noexcept {
    out.Clear();
    if (!found.defaults.IsEmpty()) {
        return out.TryAppend(connector.isArray ? found.defaults.View()
                                               : found.defaults.View().Left(1));
    }

    // 남은 소켓 하나가 관계없는 선택 커넥터에 붙지 않게 한다.
    if (connector.isOptional) {
        return Result<void>::Success();
    }

    for (const ControlRigConnectorTargets::Candidate& candidate : found.candidates) {
        if (candidate.isDiscarded) {
            continue;
        }

        if (!out.IsEmpty()) {
            out.Clear();
            return Result<void>::Success();
        }

        if (auto pushed = out.TryPushBack(candidate.key); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> ConnectOne(Draft& draft, uint32 module, const ControlRig& rig,
                        const ControlRigConnector& connector, Draft::Changes& changes) noexcept {
    SearchResult found(draft.GetAllocator());
    if (auto searched = Search(draft, module, rig, connector, found); !searched) {
        return searched;
    }

    auto kept = KeepCandidates(draft, module, connector.name, found, changes);
    if (!kept || kept.Value()) {
        return kept ? Result<void>::Success() : Result<void>::Failure(kept.Error());
    }

    Array<RigElementKey> chosen(draft.GetAllocator());
    if (auto picked = Choose(connector, found.targets, chosen); !picked) {
        return picked;
    }

    for (const RigElementKey& key : chosen) {
        if (auto pushed = changes.TryPushBack(
                {Change::Kind::Connected, draft.Entries()[module].name, connector.name, key});
            !pushed) {
            return pushed;
        }
    }

    return chosen.IsEmpty() ? Result<void>::Success()
                            : draft.SetConnection(module, connector.name, chosen.View());
}

// 기본 커넥터가 아닌 것을 만들기 앞에 잇는 것부터 본다. 뒤의 것은 앞의 것을 이은 뒤에 만든 요소에
// 이을 수 있다.
template <typename Visit>
Result<void> VisitOthers(const ControlRig& rig, Visit&& visit) noexcept {
    constexpr bool Orders[] = {false, true};
    for (const bool isAfter : Orders) {
        for (const ControlRigConnector& connector : rig.connectors) {
            if (connector.isPrimary || connector.isAfterConstruction != isAfter) {
                continue;
            }

            if (auto visited = visit(connector); !visited) {
                return visited;
            }
        }
    }

    return Result<void>::Success();
}

// 기본 커넥터는 자리를 옮긴 사본에서 찾는다. 이으면 모듈이 옮겨 가므로, 지금 뒤에 도는 모듈의
// 요소에도 이을 수 있다.
Result<void> SearchAnywhere(const Draft& draft, uint32 module, const ControlRig& rig,
                            const ControlRigConnector& connector, SearchResult& out) noexcept {
    if (!connector.isPrimary) {
        return Search(draft, module, rig, connector, out);
    }

    Draft moved(draft.Context(), draft.Rig());
    if (auto copied = moved.CopyFrom(draft); !copied) {
        return copied;
    }

    if (auto placed = moved.MoveToEnd(module); !placed) {
        return placed;
    }

    Draft::Changes ignored(draft.GetAllocator());
    if (auto dropped = moved.DropBroken(ignored); !dropped) {
        return dropped;
    }

    const auto last = static_cast<uint32>(moved.Entries().Size() - 1);
    return Search(moved, last, rig, connector, out);
}

} // namespace control_rig_connector_search

bool ControlRigConnectorTargets::Allows(const RigElementKey& key) const noexcept {
    for (const Candidate& candidate : candidates) {
        if (candidate.key == key) {
            return !candidate.isDiscarded;
        }
    }

    return false;
}

Result<ControlRigConnectorInfo> FindRigConnector(const ControlRigModuleDraft& draft, uint32 module,
                                                 Name connector) noexcept {
    using Found = Result<ControlRigConnectorInfo>;
    const bool isPrimary = !connector.IsValid() || connector.IsNone();
    ControlRigConnectorInfo info;
    auto looked =
        control_rig_connector_search::WithRig(draft, module, [&](const ControlRig& rig) noexcept {
            for (uint32 index = 0; index < rig.connectors.Size(); ++index) {
                const ControlRigConnector& each = rig.connectors[index];
                if (isPrimary ? each.isPrimary : each.name == connector) {
                    info = {index, each.name, each.isPrimary, each.isArray};
                    return Result<void>::Success();
                }
            }

            return Result<void>::Failure(ErrorCode::NotFound);
        });
    return looked ? Found::Success(info) : Found::Failure(looked.Error());
}

Result<void> BindDraft(const ControlRigModuleDraft& draft, uint32 module,
                       ControlRigInstance& instance, uint32& dataModule) noexcept {
    Allocator& allocator = draft.GetAllocator();
    const ControlRigModuleEditContext& context = draft.Context();
    ControlRigModuleRigs rigs(allocator);
    if (auto opened = draft.OpenRigs(rigs); !opened) {
        return opened;
    }

    auto data = SharedPtr<ControlRigData>::TryMake(allocator, allocator);
    if (!data) {
        return Result<void>::Failure(data.Error());
    }

    Array<ControlRigModuleProblem> problems(allocator);
    if (auto read = ReadControlRigData(draft.Rig(), context.names, *data.Value(), context.nodes,
                                       &rigs, &problems);
        !read) {
        return Result<void>::Failure(read.Error() == ErrorCode::OutOfMemory ? read.Error()
                                                                            : ErrorCode::NotReady);
    }

    const Array<ControlRigModuleData>& modules = data.Value()->modules;
    for (uint32 index = 0; index < modules.Size(); ++index) {
        if (modules[index].entry == module) {
            dataModule = index;
        }
    }

    return instance.Bind(SharedPtr<const ControlRigData>(Move(data.Value())), context.bones);
}

Result<void> SearchConnectorTargets(const ControlRigModuleDraft& draft, uint32 module,
                                    uint32 connector, ControlRigConnectorTargets& out) noexcept {
    using namespace control_rig_connector_search;
    out.Clear();
    SearchResult result(draft.GetAllocator());
    auto found = WithRig(draft, module, [&](const ControlRig& rig) noexcept {
        return SearchAnywhere(draft, module, rig, rig.connectors[connector], result);
    });
    if (!found) {
        return found;
    }

    // out은 다른 할당자를 쓸 수 있다.
    auto copied = out.candidates.TryAppend(result.targets.candidates.View());
    if (copied) {
        copied = out.defaults.TryAppend(result.targets.defaults.View());
    }

    if (!copied) {
        out.Clear();
    }

    return copied;
}

Result<bool> AreTargetsBuilt(const ControlRigModuleDraft& draft, uint32 module,
                             uint32 connector) noexcept {
    using namespace control_rig_connector_search;
    bool isBuilt = true;
    auto found = WithRig(draft, module, [&](const ControlRig& rig) noexcept {
        ControlRigInstance instance(draft.GetAllocator());
        uint32 dataModule = 0;
        const ControlRigConnector& each = rig.connectors[connector];
        if (auto built = Build(draft, module, each, instance, dataModule); !built) {
            return built;
        }

        for (const ControlRigTarget& target : TargetsOf(draft.Entries()[module], each.name)) {
            isBuilt = isBuilt && instance.Hierarchy().Find(target.Key()) != RigHierarchy::NoElement;
        }

        return Result<void>::Success();
    });
    return found ? Result<bool>::Success(isBuilt) : Result<bool>::Failure(found.Error());
}

Result<void> ConnectAutomatically(ControlRigModuleDraft& draft, uint32 module,
                                  ControlRigModuleDraft::Changes& changes) noexcept {
    using namespace control_rig_connector_search;
    return WithRig(draft, module, [&](const ControlRig& rig) noexcept {
        const ControlRigConnector* const primary = FindPrimary(rig);
        const ControlRigModuleDraftEntry& entry = draft.Entries()[module];
        if (primary == nullptr || entry.FindConnection(primary->name) == entry.connections.Size()) {
            return Result<void>::Success();
        }

        return VisitOthers(rig, [&](const ControlRigConnector& connector) noexcept {
            return ConnectOne(draft, module, rig, connector, changes);
        });
    });
}

Result<void> DropInvalidTargets(ControlRigModuleDraft& draft, uint32 module,
                                ControlRigModuleDraft::Changes& changes) noexcept {
    using namespace control_rig_connector_search;
    return WithRig(draft, module, [&](const ControlRig& rig) noexcept {
        const auto check = [&](const ControlRigConnector& connector) noexcept {
            const ControlRigModuleDraftEntry& entry = draft.Entries()[module];
            const usize connection = entry.FindConnection(connector.name);
            if (connection == entry.connections.Size()) {
                return Result<void>::Success();
            }

            SearchResult found(draft.GetAllocator());
            if (auto searched = SearchAnywhere(draft, module, rig, connector, found); !searched) {
                return searched;
            }

            if (connector.isPrimary) {
                for (const ControlRigTarget& target : entry.connections[connection].targets) {
                    if (!found.Keeps(target.Key())) {
                        return draft.Detach(module, changes);
                    }
                }

                return Result<void>::Success();
            }

            auto kept = KeepCandidates(draft, module, connector.name, found, changes);
            return kept ? Result<void>::Success() : Result<void>::Failure(kept.Error());
        };
        if (const ControlRigConnector* const primary = FindPrimary(rig); primary != nullptr) {
            if (auto checked = check(*primary); !checked) {
                return checked;
            }
        }

        return VisitOthers(rig, check);
    });
}

Result<void> FindControlRigConnectorTargets(const ControlRigModuleEditContext& context,
                                            ObjectHandle rig, Name module, Name connector,
                                            ControlRigConnectorTargets& out) noexcept {
    out.Clear();
    auto borrowed = context.registry.Resolve<ControlRig>(context.access, rig);
    auto value = borrowed ? borrowed.Value().Get() : Result<ControlRig*>::Failure(borrowed.Error());
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    ControlRigModuleDraft draft(context, *value.Value());
    if (auto loaded = draft.Load(); !loaded) {
        return loaded;
    }

    const uint32 entry = draft.Find(module);
    if (entry == ControlRigModuleDraft::None || !connector.IsValid() || connector.IsNone()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto info = FindRigConnector(draft, entry, connector);
    return info ? SearchConnectorTargets(draft, entry, info.Value().index, out)
                : Result<void>::Failure(info.Error());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
