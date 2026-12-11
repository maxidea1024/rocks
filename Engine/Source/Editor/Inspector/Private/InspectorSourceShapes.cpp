#include "InspectorSource.h"

#include "InspectorBuilder.h"
#include "InspectorLog.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <Object/PropertyPath.h>

// Optional·InstancedStruct 행의 원본 몫이다(Docs/Design/RocksStrata 29장 ST6b3c 세부 3·4 — 모양
// 질의· 다시 읽기·SetOptional).
namespace rocks::editor {

void InspectorSource::ReadShape(PropertyPath path, ValueKind kind, bool structInner,
                                InspectorShape& out, TypeLease& lease,
                                ErrorCode& error) const noexcept {
    (void)lease;
    ObjectRegistry& registry = Registry();
    const ObjectAccessContext& access = Access();
    out = InspectorShape{.state = InspectorShapeState::Same};
    error = ErrorCode::None;
    if (kind != ValueKind::Optional) {
        // InstancedStruct 모양은 ST6b3c3이다.
        out.state = InspectorShapeState::Unreadable;
        error = ErrorCode::Unsupported;
        return;
    }

    // Optional<값 struct>는 set 조회, 단일 값은 PathRead의 present다.
    FieldValue value(allocator_);
    for (usize index = 0; index < targets_.Size(); ++index) {
        bool set = false;
        if (structInner) {
            auto read = PathIsOptionalSet(registry, access, targets_[index], path);
            if (!read) {
                out.state = InspectorShapeState::Unreadable;
                error = read.Error();
                return;
            }

            set = read.Value();
        } else {
            if (auto read = PathRead(registry, access, targets_[index], path, value); !read) {
                out.state = InspectorShapeState::Unreadable;
                error = read.Error();
                return;
            }

            set = value.present;
        }

        if (index == 0) {
            out.set = set;
        } else if (set != out.set) {
            out.state = InspectorShapeState::Different;
        }
    }

    if (out.state == InspectorShapeState::Different) {
        out.set = false;
    }
}

void InspectorSource::QueryShape(void* user, PropertyPath path, ValueKind kind, bool structInner,
                                 InspectorShape& out, TypeLease& lease) noexcept {
    const auto& source = *static_cast<const InspectorSource*>(user);
    ErrorCode error = ErrorCode::None;
    source.ReadShape(path, kind, structInner, out, lease, error);
}

void InspectorSource::ReadShapeNode(InspectorNode& node) noexcept {
    InspectorShape shape;
    TypeLease lease;
    ErrorCode error = ErrorCode::None;
    ReadShape(table_.PathOf(node), ValueKind::Optional, node.value.kind == ValueKind::Struct, shape,
              lease, error);
    // 모양이 지을 때와 다르면(set·unset이 바뀜 — 자식·값 행이 바뀐다) 다시 짓는다(STD113).
    if (shape.state != node.shape.state || shape.set != node.shape.set ||
        shape.type != node.shape.type) {
        structureChanged_ = true;
    }

    // 값 행이 아닌 Optional의 다름은 칸이 보인다("Multiple States") — 값 행은 값 읽기가 고친다.
    node.unreadable = shape.state == InspectorShapeState::Unreadable;
    node.undetermined = false;
    if (node.unreadable && !structureChanged_) {
        WarnReadFailure(node, error, 1);
    }
}

Result<InspectorShape> InspectorSource::ShapeOf(uint64 key) const noexcept {
    const InspectorNode* node = table_.Find(key);
    if (node == nullptr) {
        return Result<InspectorShape>::Failure(ErrorCode::NotFound);
    }

    if (node->kind != InspectorNodeKind::Optional) {
        return Result<InspectorShape>::Failure(ErrorCode::Unsupported);
    }

    return Result<InspectorShape>::Success(node->shape);
}

Result<CommandResult> InspectorSource::SetOptional(uint64 key, bool set) noexcept {
    InspectorNode* node = table_.Find(key);
    if (node == nullptr) {
        return Result<CommandResult>::Failure(ErrorCode::NotFound);
    }

    if (node->kind != InspectorNodeKind::Optional) {
        return Result<CommandResult>::Failure(ErrorCode::Unsupported);
    }

    if (commands_ == nullptr || node->readOnly || node->unreadable) {
        return Result<CommandResult>::Failure(ErrorCode::PermissionDenied);
    }

    if (dragKey_ != 0) {
        return Result<CommandResult>::Failure(ErrorCode::Busy);
    }

    // 모두 이미 unset이면 지우기는 할 일이 없다(빈 undo가 쌓이지 않게).
    if (!set && node->shape.state == InspectorShapeState::Same && !node->shape.set) {
        return Result<CommandResult>::Success(
            CommandResult{.status = CommandStatus::Success, .revision = readRevision_});
    }

    const CommandResult result = commands_->SetOptional(Header(readRevision_, 0), targets_.View(),
                                                        table_.PathOf(*node), set);
    AfterCommand(*node, result, set ? "set" : "clear");
    return Result<CommandResult>::Success(result);
}

} // namespace rocks::editor
