#include "InspectorSource.h"

#include "InspectorBuilder.h"
#include "InspectorLog.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Object/PathKey.h>
#include <Object/PropertyPath.h>

// 원본의 컨테이너 몫이다(Docs/Design/RocksStrata 29장 ST6b3b 세부 3·4 — 배열·정적 배열·Set·Map
// 머리와 원소 행, 원소 수·키 다시 읽기·다시 짓기, 격자 머리 단추·원소 메뉴 → 18장 EditContainer).
namespace rocks::editor {

namespace {

// 명령 결과 Warning의 동작 글자다(InspectorSource::AfterCommand "could not {Action} {Field}").
StringView ContainerAction(ContainerOp op) noexcept {
    switch (op) {
    case ContainerOp::Add:
        return "add an element to";
    case ContainerOp::Clear:
        return "clear";
    case ContainerOp::Insert:
        return "insert an element before";
    case ContainerOp::Delete:
        return "delete";
    case ContainerOp::Duplicate:
        return "duplicate";
    }

    return "change";
}

// op가 머리 행(Add·Clear)의 것인지다(아니면 원소 행 — Insert·Delete·Duplicate).
bool IsHeaderOp(ContainerOp op) noexcept {
    return op == ContainerOp::Add || op == ContainerOp::Clear;
}

// Set·Map 필드인지다(원소 행은 Delete만 — 29장 ST6b3b 세부 4).
bool IsKeyedContainer(const FieldSchema& field) noexcept {
    return field.value.kind == ValueKind::Set || field.value.kind == ValueKind::Map;
}

// 두 키 wire가 byte까지 같은지다.
bool SameKeyWire(Span<const uint8> left, Span<const uint8> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

} // namespace

ValueType InspectorSource::TypeOf(uint64 key) const noexcept {
    const InspectorNode* node = table_.Find(key);
    return node != nullptr ? node->value : ValueType{};
}

Result<void> InspectorSource::ReadElements(uint32 group, PropertyPath path, bool keyed,
                                           InspectorElements& out, bool& same) const noexcept {
    same = true;
    out.count = 0;
    out.wires.Clear();
    ObjectRegistry& registry = Registry();
    Array<FieldValue> keys(allocator_);
    const Span<const ObjectHandle> targets = TargetsOf(group);
    for (usize index = 0; index < targets.Size(); ++index) {
        auto read = PathCount(registry, Access(), targets[index], path);
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        const auto current = static_cast<uint32>(read.Value());
        if (index == 0) {
            out.count = current;
        } else if (current != out.count) {
            same = false;
        }

        // Set·Map은 키 목록(삽입 순서)도 byte까지 같아야 같은 원소 행이다.
        if (!keyed || !same) {
            continue;
        }

        if (auto listed = PathReadKeys(registry, Access(), targets[index], path, keys); !listed) {
            return listed;
        }

        for (usize at = 0; at < keys.Size(); ++at) {
            Array<uint8> wire(allocator_);
            if (auto made = AppendValuePathKey(registry.Names(), allocator_, keys[at], wire);
                !made) {
                return made;
            }

            if (index == 0) {
                if (auto kept = out.wires.TryPushBack(Move(wire)); !kept) {
                    return kept;
                }
            } else if (!SameKeyWire(out.wires[at].View(), wire.View())) {
                same = false;
                break;
            }
        }
    }

    return Result<void>::Success();
}

bool InspectorSource::CountElements(void* user, uint32 group, PropertyPath path, bool keyed,
                                    InspectorElements& out) noexcept {
    const auto& source = *static_cast<const InspectorSource*>(user);
    bool same = true;
    return source.ReadElements(group, path, keyed, out, same) && same;
}

void InspectorSource::ReadContainer(InspectorNode& node) noexcept {
    // 정적 배열은 원소 수가 고정이다.
    if (node.field->value.kind == ValueKind::StaticArray) {
        node.undetermined = false;
        node.unreadable = false;
        return;
    }

    // 담은 struct가 바뀌어 곧 다시 지을 표의 배열은 없을 수 있다. 다시 짓기가 고치므로 알리지
    // 않는다.
    const bool rebuilding = structureChanged_;
    const ValueKind kind = node.field->value.kind;
    const bool keyed = kind == ValueKind::Set || kind == ValueKind::Map;
    InspectorElements elements(allocator_);
    bool same = true;
    auto read = ReadElements(node.group, table_.PathOf(node), keyed, elements, same);
    node.unreadable = !read;
    node.undetermined = read && !same;
    const bool known = read && same;
    if (known != node.countKnown || (known && elements.count != node.count)) {
        structureChanged_ = true;
    } else if (known && keyed) {
        // 같은 수라도 보이는 원소 행의 키가 바뀌었으면(지우고 다른 키를 넣음 — undo·다른 쪽 편집)
        // 다시 짓는다.
        uint32 at = 0;
        for (const uint32 child : node.children) {
            const InspectorNode& element = table_.nodes[child];
            if (element.element == InspectorNoElement) {
                continue;
            }

            if (at >= elements.wires.Size() ||
                !SameKeyWire(table_.LastKey(element).wire, elements.wires[at].View())) {
                structureChanged_ = true;
                break;
            }

            ++at;
        }
    }

    if (!read && !rebuilding) {
        WarnReadFailure(node, read.Error(), 1);
    }
}

const InspectorNode* InspectorSource::ContainerOf(const InspectorNode& node) const noexcept {
    if (node.element == InspectorNoElement || node.parent == InspectorNoNode) {
        return nullptr;
    }

    const InspectorNode& head = table_.nodes[node.parent];
    return head.kind == InspectorNodeKind::Container ? &head : nullptr;
}

Result<void> InspectorSource::Rebuild() noexcept {
    Array<ObjectHandle> kept(allocator_);
    if (auto copied = kept.TryAppend(targets_.View()); !copied) {
        return copied;
    }

    const InspectorTargets targets{.document = document_,
                                   .commands = commands_,
                                   .objects = kept.View(),
                                   .defaults = targetDefaults_};
    return SetTargets(targets);
}

Result<CommandResult> InspectorSource::EditContainer(uint64 key, ContainerOp op) noexcept {
    const InspectorNode* node = table_.Find(key);
    if (node == nullptr) {
        return Result<CommandResult>::Failure(ErrorCode::NotFound);
    }

    // 머리 행은 Add·Clear, 원소 행은 Insert·Delete·Duplicate다(Set·Map 원소는 Delete만).
    const bool header = node->kind == InspectorNodeKind::Container;
    const InspectorNode* container = header ? node : ContainerOf(*node);
    if (container == nullptr || header != IsHeaderOp(op) ||
        (!header && IsKeyedContainer(*container->field) && op != ContainerOp::Delete)) {
        return Result<CommandResult>::Failure(ErrorCode::Unsupported);
    }

    if (!CanEdit() || RefusesWrite(*container) || container->unreadable ||
        container->field->value.kind == ValueKind::StaticArray) {
        return Result<CommandResult>::Failure(ErrorCode::PermissionDenied);
    }

    if (dragKey_ != 0) {
        return Result<CommandResult>::Failure(ErrorCode::Busy);
    }

    // 명령은 표를 다시 짓지 않으므로(ReadValues는 바뀜만 표시한다) node는 이 호출 동안 유효하다.
    const CommandResult result = commands_->EditContainer(
        Header(readRevision_, 0), TargetsOf(*node), table_.FieldPathOf(*node), op);
    AfterCommand(*node, result, ContainerAction(op));
    return Result<CommandResult>::Success(result);
}

void InspectorSource::ContainerHook(uint64 key, ContainerOp op) noexcept {
    auto edited = EditContainer(key, op);
    if (!edited) {
        Log::Warning(LogInspector, "The Inspector could not {Action} a container row ({Error})",
                     ContainerAction(op), ErrorCodeName(edited.Error()));
        return;
    }

    // 격자가 hook 뒤 Refresh하므로 표를 바로 맞춘다.
    if (structureChanged_) {
        if (auto rebuilt = Rebuild(); !rebuilt) {
            Log::Warning(LogInspector, "The Inspector could not rebuild its rows ({Error})",
                         ErrorCodeName(rebuilt.Error()));
        }
    }
}

void InspectorSource::OnArrayAdd(uint64 key) noexcept {
    ContainerHook(key, ContainerOp::Add);
}

void InspectorSource::OnArrayClear(uint64 key) noexcept {
    ContainerHook(key, ContainerOp::Clear);
}

void InspectorSource::OnArrayInsert(uint64 key) noexcept {
    ContainerHook(key, ContainerOp::Insert);
}

void InspectorSource::OnArrayDelete(uint64 key) noexcept {
    ContainerHook(key, ContainerOp::Delete);
}

void InspectorSource::OnArrayDuplicate(uint64 key) noexcept {
    ContainerHook(key, ContainerOp::Duplicate);
}

bool InspectorSource::CanGrow(uint64 key) const noexcept {
    const InspectorNode* node = table_.Find(key);
    const InspectorNode* container = node != nullptr ? ContainerOf(*node) : nullptr;
    if (container == nullptr || !CanEdit() || RefusesWrite(*container) || container->unreadable ||
        container->field->value.kind == ValueKind::StaticArray ||
        IsKeyedContainer(*container->field)) {
        return false;
    }

    const uint32 limit = container->field->maxElements;
    return limit == 0 || container->count < limit;
}

bool InspectorSource::CanArrayInsert(uint64 key) const noexcept {
    return CanGrow(key);
}

bool InspectorSource::CanArrayDuplicate(uint64 key) const noexcept {
    // StructRefArray 원소와 복사 함수가 없는 struct 원소는 복제하지 않는다(ST6b3b4 — 명령이
    // NotEditable로 거부한다).
    const InspectorNode* node = table_.Find(key);
    const InspectorNode* container = node != nullptr ? ContainerOf(*node) : nullptr;
    if (container == nullptr || !CanGrow(key)) {
        return false;
    }

    auto duplicable = PathElementDuplicable(Registry().Types(), *container->field);
    return duplicable && duplicable.Value();
}

} // namespace rocks::editor
