#include "InspectorSource.h"

#include "InspectorLog.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Object/PropertyPath.h>

// 원본의 컨테이너 몫이다(Docs/Design/RocksStrata 29장 ST6b3b 세부 3 — 배열·정적 배열 머리와 원소
// 행, 원소 수 다시 읽기·다시 짓기, 격자 머리 단추·원소 메뉴 → 18장 EditContainer).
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

} // namespace

ValueType InspectorSource::TypeOf(uint64 key) const noexcept {
    const InspectorNode* node = table_.Find(key);
    return node != nullptr ? node->value : ValueType{};
}

Result<void> InspectorSource::ReadCount(PropertyPath path, uint32& count,
                                        bool& same) const noexcept {
    same = true;
    count = 0;
    for (usize index = 0; index < targets_.Size(); ++index) {
        auto read = PathCount(Registry(), Access(), targets_[index], path);
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        const auto current = static_cast<uint32>(read.Value());
        if (index == 0) {
            count = current;
        } else if (current != count) {
            same = false;
        }
    }

    return Result<void>::Success();
}

Optional<uint32> InspectorSource::CountElements(void* user, PropertyPath path) noexcept {
    const auto& source = *static_cast<const InspectorSource*>(user);
    uint32 count = 0;
    bool same = true;
    if (!source.ReadCount(path, count, same) || !same) {
        return {};
    }

    return count;
}

void InspectorSource::ReadContainer(InspectorNode& node) noexcept {
    // 정적 배열은 원소 수가 고정이다.
    if (node.field->value.kind == ValueKind::StaticArray) {
        node.undetermined = false;
        node.unreadable = false;
        return;
    }

    uint32 count = 0;
    bool same = true;
    auto read = ReadCount(table_.PathOf(node), count, same);
    node.unreadable = !read;
    node.undetermined = read && !same;
    const bool known = read && same;
    if (known != node.countKnown || (known && count != node.count)) {
        structureChanged_ = true;
    }

    if (!read) {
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

    const InspectorTargets targets{
        .document = document_, .commands = commands_, .objects = kept.View()};
    return SetTargets(targets);
}

Result<CommandResult> InspectorSource::EditContainer(uint64 key, ContainerOp op) noexcept {
    const InspectorNode* node = table_.Find(key);
    if (node == nullptr) {
        return Result<CommandResult>::Failure(ErrorCode::NotFound);
    }

    // 머리 행은 Add·Clear, 원소 행은 Insert·Delete·Duplicate다.
    const bool header = node->kind == InspectorNodeKind::Container;
    const InspectorNode* container = header ? node : ContainerOf(*node);
    if (container == nullptr || header != IsHeaderOp(op)) {
        return Result<CommandResult>::Failure(ErrorCode::Unsupported);
    }

    if (commands_ == nullptr || container->readOnly || container->unreadable ||
        container->field->value.kind == ValueKind::StaticArray) {
        return Result<CommandResult>::Failure(ErrorCode::PermissionDenied);
    }

    if (dragKey_ != 0) {
        return Result<CommandResult>::Failure(ErrorCode::Busy);
    }

    // 명령은 표를 다시 짓지 않으므로(ReadValues는 바뀜만 표시한다) node는 이 호출 동안 유효하다.
    const CommandResult result = commands_->EditContainer(Header(readRevision_, 0), targets_.View(),
                                                          table_.PathOf(*node), op);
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
    if (container == nullptr || commands_ == nullptr || container->readOnly ||
        container->unreadable || container->field->value.kind == ValueKind::StaticArray) {
        return false;
    }

    const uint32 limit = container->field->maxElements;
    return limit == 0 || container->count < limit;
}

bool InspectorSource::CanArrayInsert(uint64 key) const noexcept {
    return CanGrow(key);
}

bool InspectorSource::CanArrayDuplicate(uint64 key) const noexcept {
    // struct 원소 복사는 ST6b3b4다(명령이 NotEditable로 거부한다).
    const InspectorNode* node = table_.Find(key);
    return node != nullptr && node->value.kind != ValueKind::Struct && CanGrow(key);
}

} // namespace rocks::editor
