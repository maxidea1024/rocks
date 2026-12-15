#include "ScriptModuleOrder.h"

#include <Core/Containers/HashMap.h>
#include <Core/Guid.h>
#include <Core/Hash/TypeHash.h>

namespace rocks::detail {

namespace {

// 경로 없는 모듈의 표시다(다른 모듈이 경로 접두로 참조할 수 없다).
constexpr StringView NoModulePath = "(no path)";

// 묶음 모듈이 선언한 타입 하나다(클래스 또는 선언 표지 struct·enum).
struct GroupDeclaredType {
    uint32 module = 0;
    StringView name;
    bool isClass = false;
};

Guid GroupTypeGuid(const sparks::BytecodeStableId& id) noexcept {
    return Guid{id.high, id.low};
}

// 의존 증거를 모으는 작업이다(모듈 쌍마다 처음 본 증거 하나).
struct GroupEdgeWork {
    Span<const sparks::BytecodeModule* const> modules;
    const HashMap<Guid, GroupDeclaredType>* declared = nullptr;
    Array<ScriptModuleTypeEdge>* edges = nullptr;
    Array<uint32>* matrix = nullptr;

    Result<void> Note(uint32 dependent, uint32 needed, StringView dependentType,
                      StringView neededType) const noexcept {
        if (dependent == needed) {
            return Result<void>::Success();
        }

        uint32& slot = (*matrix)[dependent * modules.Size() + needed];
        if (slot != 0) {
            return Result<void>::Success();
        }

        ScriptModuleTypeEdge edge;
        edge.dependent = dependent;
        edge.needed = needed;
        edge.dependentType = dependentType;
        edge.neededType = neededType;
        if (auto pushed = edges->TryPushBack(edge); !pushed) {
            return pushed;
        }

        slot = static_cast<uint32>(edges->Size());
        return Result<void>::Success();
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

    Result<void> NoteBase(uint32 dependent, StringView base,
                          StringView dependentType) const noexcept {
        for (uint32 other = 0; other < modules.Size(); ++other) {
            const sparks::BytecodeModule& module = *modules[other];
            if (module.path == sparks::NoBytecodeIndex) {
                continue;
            }

            const StringView path = module.String(module.path);
            if (base.ByteCount() > path.ByteCount() + 1 && base.StartsWith(path) &&
                base.Data()[path.ByteCount()] == ':') {
                const usize offset = path.ByteCount() + 1;
                return Note(dependent, other, dependentType,
                            base.SliceBytes(offset, base.ByteCount() - offset));
            }
        }

        return Result<void>::Success();
    }

    Result<void> Collect(uint32 index) const noexcept {
        const sparks::BytecodeModule& module = *modules[index];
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

// 남은 모듈 사이의 순환 하나를 reason에 적는다(remaining[at] != 0인 모듈만 — 모두 남은 의존이
// 있다).
void AppendGroupCycle(Span<const sparks::BytecodeModule* const> modules,
                      const Array<ScriptModuleTypeEdge>& edges, const Array<uint32>& matrix,
                      const Array<uint8>& placed, StringBuilderBase& reason) noexcept {
    const usize count = modules.Size();
    constexpr uint32 NotVisited = ~uint32(0);
    Array<uint32> visit(matrix.GetAllocator());
    Array<uint32> path(matrix.GetAllocator());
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

    // 남은 모듈은 늘 남은 모듈 하나에 의존하므로 따라가면 순환에 닿는다(경로 예약 안이다).
    while (visit[current] == NotVisited) {
        visit[current] = static_cast<uint32>(path.Size());
        static_cast<void>(path.TryPushBack(current));
        for (uint32 other = 0; other < count; ++other) {
            if (placed[other] == 0 && matrix[current * count + other] != 0) {
                current = other;
                break;
            }
        }
    }

    for (usize at = visit[current]; at < path.Size(); ++at) {
        const uint32 from = path[at];
        const uint32 to = at + 1 < path.Size() ? path[at + 1] : current;
        const ScriptModuleTypeEdge& edge = edges[matrix[from * count + to] - 1];
        if (at != visit[current]) {
            reason.Append("; ");
        }

        reason.AppendFormat("'{}' type '{}' needs '{}' type '{}'",
                            ScriptModuleOrderPath(*modules[from]), edge.dependentType,
                            ScriptModuleOrderPath(*modules[to]), edge.neededType);
    }

    reason.Append("; move the shared types into one module");
}

} // namespace

StringView ScriptModuleOrderPath(const sparks::BytecodeModule& module) noexcept {
    return module.path == sparks::NoBytecodeIndex ? NoModulePath : module.String(module.path);
}

Result<void> CollectScriptModuleTypeEdges(Span<const sparks::BytecodeModule* const> modules,
                                          Array<ScriptModuleTypeEdge>& edges,
                                          Array<uint32>& matrix) noexcept {
    const usize count = modules.Size();
    edges.Clear();
    if (!matrix.TryResize(count * count)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize at = 0; at < matrix.Size(); ++at) {
        matrix[at] = 0;
    }

    usize total = 0;
    for (const sparks::BytecodeModule* module : modules) {
        total += module->classes.Size() + module->types.Size();
    }

    HashMap<Guid, GroupDeclaredType> declared(matrix.GetAllocator());
    if (!declared.Reserve(total)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32 index = 0; index < count; ++index) {
        const sparks::BytecodeModule& module = *modules[index];
        for (const sparks::BytecodeClass& entry : module.classes) {
            if (entry.id.IsZero()) {
                continue;
            }

            // 같은 ID가 둘이면 처음 것이다(manifest가 ID를 하나씩 발급한다 — 링크가 따로 거부한다).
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
    work.modules = modules;
    work.declared = &declared;
    work.edges = &edges;
    work.matrix = &matrix;
    for (uint32 index = 0; index < count; ++index) {
        if (auto collected = work.Collect(index); !collected) {
            return collected;
        }
    }

    return Result<void>::Success();
}

Result<void> OrderScriptModuleGroup(Span<const sparks::BytecodeModule* const> modules,
                                    Array<uint32>& order, StringBuilderBase& reason) noexcept {
    const usize count = modules.Size();
    Array<ScriptModuleTypeEdge> edges(order.GetAllocator());
    Array<uint32> matrix(order.GetAllocator());
    if (auto collected = CollectScriptModuleTypeEdges(modules, edges, matrix); !collected) {
        return collected;
    }

    // 남은 의존 수가 0인 모듈 중 목록 순서가 가장 앞인 것을 둔다(안정 위상 정렬).
    Array<uint32> pending(order.GetAllocator());
    Array<uint8> placed(order.GetAllocator());
    order.Clear();
    if (!pending.TryResize(count) || !placed.TryResize(count) || !order.TryReserve(count)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize at = 0; at < count; ++at) {
        pending[at] = 0;
        placed[at] = 0;
    }

    for (const ScriptModuleTypeEdge& edge : edges) {
        ++pending[edge.dependent];
    }

    while (order.Size() < count) {
        uint32 ready = static_cast<uint32>(count);
        for (uint32 at = 0; at < count && ready == count; ++at) {
            if (placed[at] == 0 && pending[at] == 0) {
                ready = at;
            }
        }

        if (ready == count) {
            AppendGroupCycle(modules, edges, matrix, placed, reason);
            order.Clear();
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        placed[ready] = 1;
        static_cast<void>(order.TryPushBack(ready)); // 예약했다
        for (uint32 other = 0; other < count; ++other) {
            if (matrix[other * count + ready] != 0) {
                --pending[other];
            }
        }
    }

    return Result<void>::Success();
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

    // 순환이 먼저다(순환이면 표 순서 문장보다 순환 문장이 원인이다).
    Array<uint32> order(allocator);
    if (auto ordered = OrderScriptModuleGroup(all.View(), order, reason); !ordered) {
        return ordered;
    }

    Array<ScriptModuleTypeEdge> edges(allocator);
    Array<uint32> matrix(allocator);
    if (auto collected = CollectScriptModuleTypeEdges(all.View(), edges, matrix); !collected) {
        return collected;
    }

    const usize count = all.Size();
    for (usize at = 0; at < table.Size(); ++at) {
        for (usize later = at + 1; later < count; ++later) {
            const uint32 slot = matrix[at * count + later];
            if (slot == 0) {
                continue;
            }

            const ScriptModuleTypeEdge& edge = edges[slot - 1];
            reason.AppendFormat("the type dependency order of Sparks modules changed: '{}' type "
                                "'{}' now needs '{}' type '{}'; restart the script session to "
                                "load the new order",
                                ScriptModuleOrderPath(*all[at]), edge.dependentType,
                                ScriptModuleOrderPath(*all[later]), edge.neededType);
            return Result<void>::Failure(ErrorCode::Unsupported);
        }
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
