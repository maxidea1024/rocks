#include "InspectorSource.h"

#include "InspectorBuilder.h"
#include "InspectorLog.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <Object/PropertyPath.h>

// Optional·InstancedStruct 행의 원본 몫이다(Docs/Design/RocksStrata 29장 ST6b3c 세부 3·4 — 모양
// 질의·다시 읽기·SetOptional·SetInstancedType).
namespace rocks::editor {

void InspectorSource::ReadShape(uint32 group, PropertyPath path, ValueKind kind, bool structInner,
                                InspectorShape& out, TypeLease& lease,
                                ErrorCode& error) const noexcept {
    ObjectRegistry& registry = Registry();
    const ObjectAccessContext& access = Access();
    const Span<const ObjectHandle> targets = TargetsOf(group);
    out = InspectorShape{.state = InspectorShapeState::Same};
    lease = TypeLease{};
    error = ErrorCode::None;
    const auto unreadable = [&](ErrorCode failed) noexcept {
        out = InspectorShape{.state = InspectorShapeState::Unreadable};
        lease = TypeLease{};
        error = failed;
    };

    if (kind == ValueKind::InstancedStruct) {
        // 담긴 형이 모두 같으면 Same(set은 차 있음, type은 그 형 — 첫 대상 lease를 준다).
        for (usize index = 0; index < targets.Size(); ++index) {
            auto read = PathReadInstancedType(registry, access, targets[index], path);
            if (!read) {
                unreadable(read.Error());
                return;
            }

            const TypeId type = read.Value().IsValid() ? read.Value().Id() : TypeId{};
            if (index == 0) {
                out.set = type != TypeId{};
                out.type = type;
                lease = Move(read.Value());
            } else if (type != out.type) {
                out.state = InspectorShapeState::Different;
            }
        }

        if (out.state == InspectorShapeState::Different) {
            out.set = false;
            out.type = TypeId{};
            lease = TypeLease{};
        }

        return;
    }

    if (kind != ValueKind::Optional) {
        unreadable(ErrorCode::Unsupported);
        return;
    }

    // Optional<값 struct>는 set 조회, 단일 값은 PathRead의 present다.
    FieldValue value(allocator_);
    for (usize index = 0; index < targets.Size(); ++index) {
        bool set = false;
        if (structInner) {
            auto read = PathIsOptionalSet(registry, access, targets[index], path);
            if (!read) {
                unreadable(read.Error());
                return;
            }

            set = read.Value();
        } else {
            if (auto read = PathRead(registry, access, targets[index], path, value); !read) {
                unreadable(read.Error());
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

void InspectorSource::QueryShape(void* user, uint32 group, PropertyPath path, ValueKind kind,
                                 bool structInner, InspectorShape& out, TypeLease& lease) noexcept {
    const auto& source = *static_cast<const InspectorSource*>(user);
    ErrorCode error = ErrorCode::None;
    source.ReadShape(group, path, kind, structInner, out, lease, error);
}

void InspectorSource::ReadShapeNode(InspectorNode& node) noexcept {
    InspectorShape shape;
    TypeLease lease;
    ErrorCode error = ErrorCode::None;
    const bool instanced = node.kind == InspectorNodeKind::Instanced;
    // 플랫폼별 값이 든 Optional은 값 형식이 기본값이지만 안쪽은 struct다(29장 ST6d8).
    const bool structInner = node.value.kind == ValueKind::Struct || node.platformHeader;
    ReadShape(node.group, table_.FieldPathOf(node),
              instanced ? ValueKind::InstancedStruct : ValueKind::Optional,
              !instanced && structInner, shape, lease, error);
    // 모양이 지을 때와 다르면(set·unset·담긴 형이 바뀜 — 자식·값 행이 바뀐다) 다시 짓는다(STD113).
    if (shape.state != node.shape.state || shape.set != node.shape.set ||
        shape.type != node.shape.type) {
        structureChanged_ = true;
    }

    // 값 행이 아닌 모양 다름은 칸이 보인다("Multiple States"·고름 없는 형 콤보) — 값 행은 값
    // 읽기가 고친다.
    node.unreadable = shape.state == InspectorShapeState::Unreadable;
    node.undetermined = false;
    if (node.unreadable && !structureChanged_) {
        WarnReadFailure(node, error, 1);
    }
}

void InspectorSource::ReadFlatShapes() noexcept {
    for (const InspectorFlatShape& flat : table_.flatShapes) {
        InspectorShape shape;
        TypeLease lease;
        ErrorCode error = ErrorCode::None;
        ReadShape(flat.group, table_.PathOf(flat), ValueKind::InstancedStruct, false, shape, lease,
                  error);
        // 읽기 실패도 지을 때와 다르면 다시 짓는다(다시 지은 표는 멤버 행이 없다).
        if (shape.state != flat.shape.state || shape.set != flat.shape.set ||
            shape.type != flat.shape.type) {
            structureChanged_ = true;
            return;
        }
    }
}

Result<InspectorShape> InspectorSource::ShapeOf(uint64 key) const noexcept {
    const InspectorNode* node = table_.Find(key);
    if (node == nullptr) {
        return Result<InspectorShape>::Failure(ErrorCode::NotFound);
    }

    if (node->kind != InspectorNodeKind::Optional && node->kind != InspectorNodeKind::Instanced) {
        return Result<InspectorShape>::Failure(ErrorCode::Unsupported);
    }

    return Result<InspectorShape>::Success(node->shape);
}

Result<InspectorNode*> InspectorSource::ShapeCommandNode(uint64 key,
                                                         InspectorNodeKind kind) noexcept {
    InspectorNode* node = table_.Find(key);
    if (node == nullptr) {
        return Result<InspectorNode*>::Failure(ErrorCode::NotFound);
    }

    if (node->kind != kind) {
        return Result<InspectorNode*>::Failure(ErrorCode::Unsupported);
    }

    if (!CanEdit() || RefusesWrite(*node) || node->unreadable) {
        return Result<InspectorNode*>::Failure(ErrorCode::PermissionDenied);
    }

    if (dragKey_ != 0) {
        return Result<InspectorNode*>::Failure(ErrorCode::Busy);
    }

    return Result<InspectorNode*>::Success(node);
}

Result<CommandResult> InspectorSource::SetOptional(uint64 key, bool set) noexcept {
    auto found = ShapeCommandNode(key, InspectorNodeKind::Optional);
    if (!found) {
        return Result<CommandResult>::Failure(found.Error());
    }

    InspectorNode& node = *found.Value();
    // 모두 이미 unset이면 지우기는 할 일이 없다(빈 undo가 쌓이지 않게).
    if (!set && node.shape.state == InspectorShapeState::Same && !node.shape.set) {
        return Result<CommandResult>::Success(
            CommandResult{.status = CommandStatus::Success, .revision = readRevision_});
    }

    const CommandResult result = commands_->SetOptional(Header(readRevision_, 0), TargetsOf(node),
                                                        table_.FieldPathOf(node), set);
    AfterCommand(node, result, set ? "set" : "clear");
    return Result<CommandResult>::Success(result);
}

Result<CommandResult> InspectorSource::SetInstancedType(uint64 key, TypeId type) noexcept {
    auto found = ShapeCommandNode(key, InspectorNodeKind::Instanced);
    if (!found) {
        return Result<CommandResult>::Failure(found.Error());
    }

    InspectorNode& node = *found.Value();
    // 모두 이미 비어 있으면 비우기는 할 일이 없다(같은 형 다시 고르기는 기본 값으로 다시 만든다 —
    // UE InitializeAs와 같다).
    if (type == TypeId{} && node.shape.state == InspectorShapeState::Same && !node.shape.set) {
        return Result<CommandResult>::Success(
            CommandResult{.status = CommandStatus::Success, .revision = readRevision_});
    }

    const CommandResult result = commands_->SetInstancedType(
        Header(readRevision_, 0), TargetsOf(node), table_.PathOf(node), type);
    AfterCommand(node, result, type == TypeId{} ? "clear" : "change the struct type of");
    return Result<CommandResult>::Success(result);
}

} // namespace rocks::editor
