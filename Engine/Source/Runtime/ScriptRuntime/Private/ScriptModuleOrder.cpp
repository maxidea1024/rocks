#include "ScriptModuleOrder.h"

#include <Base/NumericLimits.h>
#include <Core/Containers/HashMap.h>
#include <Core/Guid.h>
#include <Core/Hash/TypeHash.h>

namespace rocks::detail {

namespace {

// 경로 없는 모듈의 표시다(다른 모듈이 경로 접두로 참조할 수 없다).
constexpr StringView NoModulePath = "(no path)";

// 모듈 쌍 키(dependent, needed)의 dependent 자리 이동 bit 수다.
constexpr uint32 GroupPairShift = 32;

// 묶음 모듈이 선언한 타입 하나다(클래스 또는 선언 표지 struct·enum).
struct GroupDeclaredType {
    uint32 module = 0;
    StringView name;
    bool isClass = false;
};

Guid GroupTypeGuid(const sparks::BytecodeStableId& id) noexcept {
    return Guid{id.high, id.low};
}

uint64 GroupPairKey(uint32 dependent, uint32 needed) noexcept {
    return (uint64{dependent} << GroupPairShift) | needed;
}

// 의존 증거를 모으는 작업이다(모듈 쌍마다 처음 본 증거 하나 — 쌍은 hash로 거른다).
struct GroupEdgeWork {
    const HashMap<Guid, GroupDeclaredType>* declared = nullptr;
    const HashMap<StringView, uint32>* paths = nullptr;
    HashMap<uint64, uint32>* pairs = nullptr;
    Array<ScriptModuleTypeEdge>* edges = nullptr;

    Result<void> Note(uint32 dependent, uint32 needed, StringView dependentType,
                      StringView neededType) const noexcept {
        if (dependent == needed) {
            return Result<void>::Success();
        }

        auto inserted =
            pairs->Insert(GroupPairKey(dependent, needed), static_cast<uint32>(edges->Size()));
        if (!inserted) {
            return Result<void>::Failure(inserted.Error());
        }

        if (inserted.Value() == InsertOutcome::AlreadyPresent) {
            return Result<void>::Success();
        }

        ScriptModuleTypeEdge edge;
        edge.dependent = dependent;
        edge.needed = needed;
        edge.dependentType = dependentType;
        edge.neededType = neededType;
        return edges->TryPushBack(edge);
    }

    // id가 다른 묶음 모듈의 선언이면 증거로 남긴다. classTarget이면 클래스만(소유 component),
    // 아니면 struct·enum만(값) 본다.
    Result<void> NoteTarget(uint32 dependent, const sparks::BytecodeStableId& id,
                            StringView dependentType, bool classTarget) const noexcept {
        if (id.IsZero()) {
            return Result<void>::Success();
        }

        const GroupDeclaredType* found = declared->Find(GroupTypeGuid(id));
        if (found == nullptr || found->isClass != classTarget) {
            return Result<void>::Success();
        }

        return Note(dependent, found->module, dependentType, found->name);
    }

    // 다른 모듈의 기반은 `<경로>:<클래스>`다. 모듈 경로에는 ':'가 없으므로 첫 ':'가 경계다(타입
    // 인자가 붙어도 그 안의 `<경로>:`에서 자르지 않는다).
    Result<void> NoteBase(uint32 dependent, StringView base,
                          StringView dependentType) const noexcept {
        usize colon = 0;
        while (colon < base.ByteCount() && base.Data()[colon] != ':') {
            ++colon;
        }

        if (colon == 0 || colon + 1 >= base.ByteCount()) {
            return Result<void>::Success();
        }

        const uint32* owner = paths->Find(StringView(base.Data(), colon));
        if (owner == nullptr) {
            return Result<void>::Success();
        }

        return Note(dependent, *owner, dependentType,
                    base.SliceBytes(colon + 1, base.ByteCount() - colon - 1));
    }

    Result<void> Collect(uint32 index, const sparks::BytecodeModule& module) const noexcept {
        for (const sparks::BytecodeClass& entry : module.classes) {
            const StringView name = module.String(entry.name);
            if (entry.baseName != sparks::NoBytecodeIndex) {
                if (auto noted = NoteBase(index, module.String(entry.baseName), name); !noted) {
                    return noted;
                }
            }

            for (uint32 at = 0; at < entry.fieldCount; ++at) {
                const sparks::BytecodeTypeField& field = module.classFields[entry.firstField + at];
                const bool owned = (field.attributes & sparks::BytecodeFieldSubobject) != 0;
                if (auto noted = NoteTarget(index, field.targetId, name, owned); !noted) {
                    return noted;
                }

                if (auto noted = NoteTarget(index, field.valueTargetId, name, false); !noted) {
                    return noted;
                }
            }
        }

        for (const sparks::BytecodeType& type : module.types) {
            if ((type.flags & sparks::BytecodeTypeDeclared) == 0 ||
                type.kind != sparks::BytecodeTypeKind::Struct) {
                continue;
            }

            const StringView name = module.String(type.name);
            for (uint32 at = 0; at < type.fieldCount; ++at) {
                const sparks::BytecodeTypeField& member = module.typeFields[type.firstField + at];
                if (auto noted = NoteTarget(index, member.targetId, name, false); !noted) {
                    return noted;
                }

                if (auto noted = NoteTarget(index, member.valueTargetId, name, false); !noted) {
                    return noted;
                }
            }
        }

        return Result<void>::Success();
    }
};

// 간선을 모듈마다 모은 인접 목록(CSR)이다: dependent마다, needed마다 간선 번호다.
struct GroupAdjacency {
    explicit GroupAdjacency(Allocator& allocator) noexcept
        : dependentStart(allocator), dependentEdges(allocator), neededStart(allocator),
          neededEdges(allocator) {
    }

    Array<uint32> dependentStart;
    Array<uint32> dependentEdges;
    Array<uint32> neededStart;
    Array<uint32> neededEdges;
};

// keyOf(edge)로 나눈 CSR을 채운다.
template <typename KeyOf>
Result<void> GroupFillCsr(usize count, const Array<ScriptModuleTypeEdge>& edges, KeyOf keyOf,
                          Array<uint32>& start, Array<uint32>& items) noexcept {
    Array<uint32> cursor(start.GetAllocator());
    if (!start.TryResize(count + 1) || !items.TryResize(edges.Size()) || !cursor.TryResize(count)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32& value : start) {
        value = 0;
    }

    for (const ScriptModuleTypeEdge& edge : edges) {
        ++start[keyOf(edge) + 1];
    }

    for (usize at = 0; at < count; ++at) {
        start[at + 1] += start[at];
        cursor[at] = start[at];
    }

    for (uint32 at = 0; at < edges.Size(); ++at) {
        items[cursor[keyOf(edges[at])]++] = at;
    }

    return Result<void>::Success();
}

Result<void> GroupBuildAdjacency(usize count, const Array<ScriptModuleTypeEdge>& edges,
                                 GroupAdjacency& adjacency) noexcept {
    if (auto filled = GroupFillCsr(
            count, edges, [](const ScriptModuleTypeEdge& edge) noexcept { return edge.dependent; },
            adjacency.dependentStart, adjacency.dependentEdges);
        !filled) {
        return filled;
    }

    return GroupFillCsr(
        count, edges, [](const ScriptModuleTypeEdge& edge) noexcept { return edge.needed; },
        adjacency.neededStart, adjacency.neededEdges);
}

// 준비된 모듈 번호의 최소 heap이다(안정 위상 정렬 — 목록 순서가 앞인 것 먼저).
void GroupHeapPush(Array<uint32>& heap, uint32 value) noexcept {
    static_cast<void>(heap.TryPushBack(value)); // 모듈 수만큼 예약했다
    usize at = heap.Size() - 1;
    while (at > 0) {
        const usize parent = (at - 1) / 2;
        if (heap[parent] <= heap[at]) {
            break;
        }

        const uint32 swapped = heap[parent];
        heap[parent] = heap[at];
        heap[at] = swapped;
        at = parent;
    }
}

uint32 GroupHeapPop(Array<uint32>& heap) noexcept {
    const uint32 top = heap[0];
    heap[0] = heap[heap.Size() - 1];
    static_cast<void>(heap.TryPopBack());
    usize at = 0;
    for (;;) {
        const usize left = at * 2 + 1;
        const usize right = left + 1;
        usize smallest = at;
        if (left < heap.Size() && heap[left] < heap[smallest]) {
            smallest = left;
        }

        if (right < heap.Size() && heap[right] < heap[smallest]) {
            smallest = right;
        }

        if (smallest == at) {
            return top;
        }

        const uint32 swapped = heap[smallest];
        heap[smallest] = heap[at];
        heap[at] = swapped;
        at = smallest;
    }
}

// 남은 모듈 사이의 순환 하나를 reason에 적는다(placed가 0인 모듈은 모두 남은 모듈 하나에 의존한다).
void AppendGroupCycle(Span<const sparks::BytecodeModule* const> modules,
                      const Array<ScriptModuleTypeEdge>& edges, const GroupAdjacency& adjacency,
                      const Array<uint8>& placed, StringBuilderBase& reason) noexcept {
    const usize count = modules.Size();
    constexpr uint32 NotVisited = NumericLimits<uint32>::Max();
    Array<uint32> visit(placed.GetAllocator());
    Array<uint32> path(placed.GetAllocator()); // 걸은 간선 번호
    reason.Append("Sparks modules depend on each other's types: ");
    if (!visit.TryResize(count) || !path.TryReserve(count)) {
        reason.Append("(the cycle could not be listed: out of memory); move the shared types into "
                      "one module");
        return;
    }

    for (usize at = 0; at < count; ++at) {
        visit[at] = NotVisited;
    }

    uint32 current = 0;
    while (placed[current] != 0) {
        ++current;
    }

    // 따라가면 순환에 닿는다(경로 예약 안이다).
    while (visit[current] == NotVisited) {
        visit[current] = static_cast<uint32>(path.Size());
        for (uint32 at = adjacency.dependentStart[current];
             at < adjacency.dependentStart[current + 1]; ++at) {
            const uint32 edge = adjacency.dependentEdges[at];
            if (placed[edges[edge].needed] == 0) {
                static_cast<void>(path.TryPushBack(edge));
                current = edges[edge].needed;
                break;
            }
        }
    }

    for (usize at = visit[current]; at < path.Size(); ++at) {
        const ScriptModuleTypeEdge& edge = edges[path[at]];
        if (at != visit[current]) {
            reason.Append("; ");
        }

        reason.AppendFormat("'{}' type '{}' needs '{}' type '{}'",
                            ScriptModuleOrderPath(*modules[edge.dependent]), edge.dependentType,
                            ScriptModuleOrderPath(*modules[edge.needed]), edge.neededType);
    }

    reason.Append("; move the shared types into one module");
}

// 모은 간선으로 안정 위상 정렬을 한다(OrderScriptModuleGroup 참고 — 모듈·간선 수에 n log n).
Result<void> GroupOrderEdges(Span<const sparks::BytecodeModule* const> modules,
                             const Array<ScriptModuleTypeEdge>& edges, Array<uint32>& order,
                             StringBuilderBase& reason) noexcept {
    const usize count = modules.Size();
    Allocator& allocator = order.GetAllocator();
    GroupAdjacency adjacency(allocator);
    if (auto built = GroupBuildAdjacency(count, edges, adjacency); !built) {
        return built;
    }

    Array<uint32> pending(allocator);
    Array<uint8> placed(allocator);
    Array<uint32> ready(allocator);
    order.Clear();
    if (!pending.TryResize(count) || !placed.TryResize(count) || !ready.TryReserve(count) ||
        !order.TryReserve(count)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32 at = 0; at < count; ++at) {
        pending[at] = adjacency.dependentStart[at + 1] - adjacency.dependentStart[at];
        placed[at] = 0;
        if (pending[at] == 0) {
            GroupHeapPush(ready, at);
        }
    }

    while (!ready.IsEmpty()) {
        const uint32 next = GroupHeapPop(ready);
        placed[next] = 1;
        static_cast<void>(order.TryPushBack(next)); // 예약했다
        for (uint32 at = adjacency.neededStart[next]; at < adjacency.neededStart[next + 1]; ++at) {
            const uint32 dependent = edges[adjacency.neededEdges[at]].dependent;
            if (--pending[dependent] == 0) {
                GroupHeapPush(ready, dependent);
            }
        }
    }

    if (order.Size() < count) {
        AppendGroupCycle(modules, edges, adjacency, placed, reason);
        order.Clear();
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    return Result<void>::Success();
}

} // namespace

StringView ScriptModuleOrderPath(const sparks::BytecodeModule& module) noexcept {
    return module.path == sparks::NoBytecodeIndex ? NoModulePath : module.String(module.path);
}

Result<void> CollectScriptModuleTypeEdges(Span<const sparks::BytecodeModule* const> modules,
                                          Array<ScriptModuleTypeEdge>& edges) noexcept {
    const usize count = modules.Size();
    Allocator& allocator = edges.GetAllocator();
    edges.Clear();
    usize total = 0;
    for (const sparks::BytecodeModule* module : modules) {
        total += module->classes.Size() + module->types.Size();
    }

    HashMap<Guid, GroupDeclaredType> declared(allocator);
    HashMap<StringView, uint32> paths(allocator);
    HashMap<uint64, uint32> pairs(allocator);
    if (!declared.Reserve(total) || !paths.Reserve(count)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32 index = 0; index < count; ++index) {
        const sparks::BytecodeModule& module = *modules[index];
        // 같은 경로가 둘이면 처음 것이다(session·runtime이 같은 경로를 따로 거부한다).
        if (module.path != sparks::NoBytecodeIndex &&
            !paths.Insert(module.String(module.path), index)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (const sparks::BytecodeClass& entry : module.classes) {
            if (entry.id.IsZero()) {
                continue;
            }

            // 같은 ID가 둘이면 처음 것이다(manifest가 ID를 하나씩 발급한다 — 순서를 정한 뒤 둘째
            // 클래스의 TypeRegistry 등록이 같은 TypeId를 거부하고 묶음 전체가 되돌려진다).
            if (!declared.Insert(GroupTypeGuid(entry.id),
                                 GroupDeclaredType{index, module.String(entry.name), true})) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        for (const sparks::BytecodeType& type : module.types) {
            if ((type.flags & sparks::BytecodeTypeDeclared) == 0 || type.id.IsZero()) {
                continue;
            }

            if (!declared.Insert(GroupTypeGuid(type.id),
                                 GroupDeclaredType{index, module.String(type.name), false})) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }
    }

    GroupEdgeWork work;
    work.declared = &declared;
    work.paths = &paths;
    work.pairs = &pairs;
    work.edges = &edges;
    for (uint32 index = 0; index < count; ++index) {
        if (auto collected = work.Collect(index, *modules[index]); !collected) {
            return collected;
        }
    }

    return Result<void>::Success();
}

Result<void> OrderScriptModuleGroup(Span<const sparks::BytecodeModule* const> modules,
                                    Array<uint32>& order, StringBuilderBase& reason) noexcept {
    Array<ScriptModuleTypeEdge> edges(order.GetAllocator());
    if (auto collected = CollectScriptModuleTypeEdges(modules, edges); !collected) {
        return collected;
    }

    return GroupOrderEdges(modules, edges, order, reason);
}

Result<void> OrderScriptReloadModules(Span<const sparks::BytecodeModule* const> table,
                                      Span<const sparks::BytecodeModule* const> added,
                                      Array<uint32>& addedOrder,
                                      StringBuilderBase& reason) noexcept {
    Allocator& allocator = addedOrder.GetAllocator();
    Array<const sparks::BytecodeModule*> all(allocator);
    addedOrder.Clear();
    if (!all.TryReserve(table.Size() + added.Size()) || !addedOrder.TryReserve(added.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const sparks::BytecodeModule* module : table) {
        static_cast<void>(all.TryPushBack(module)); // 예약했다
    }

    for (const sparks::BytecodeModule* module : added) {
        static_cast<void>(all.TryPushBack(module)); // 예약했다
    }

    // 간선은 한 번 모은다. 순환이 먼저다(순환이면 표 순서 문장보다 순환 문장이 원인이다).
    Array<ScriptModuleTypeEdge> edges(allocator);
    if (auto collected = CollectScriptModuleTypeEdges(all.View(), edges); !collected) {
        return collected;
    }

    Array<uint32> order(allocator);
    if (auto ordered = GroupOrderEdges(all.View(), edges, order, reason); !ordered) {
        return ordered;
    }

    // 표 모듈이 표 뒤 모듈(남는 모듈이나 추가 모듈)을 쓰는 간선 중 (앞, 뒤) 번호가 가장 작은 것을
    // 알린다(같은 입력이면 같은 문장).
    const ScriptModuleTypeEdge* forward = nullptr;
    for (const ScriptModuleTypeEdge& edge : edges) {
        if (edge.dependent >= table.Size() || edge.needed < edge.dependent) {
            continue;
        }

        if (forward == nullptr || edge.dependent < forward->dependent ||
            (edge.dependent == forward->dependent && edge.needed < forward->needed)) {
            forward = &edge;
        }
    }

    if (forward != nullptr) {
        reason.AppendFormat("the type dependency order of Sparks modules changed: '{}' type '{}' "
                            "now needs '{}' type '{}'; restart the script session to load the new "
                            "order",
                            ScriptModuleOrderPath(*all[forward->dependent]), forward->dependentType,
                            ScriptModuleOrderPath(*all[forward->needed]), forward->neededType);
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 남는 모듈은 추가 모듈에 의존하지 않으므로 전체 순서에서 추가 모듈만 고르면 그 사이 순서다.
    for (const uint32 index : order) {
        if (index >= table.Size()) {
            static_cast<void>(addedOrder.TryPushBack(static_cast<uint32>(index - table.Size())));
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::detail
