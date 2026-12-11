#include "InspectorSource.h"

#include "InspectorBuilder.h"
#include "InspectorLog.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <Object/InstancedStruct.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>

// Optional·InstancedStruct 행의 원본 몫이다(Docs/Design/RocksStrata 29장 ST6b3c 세부 3·4 — 모양
// 질의·다시 읽기·SetOptional·SetInstancedType·struct 후보).
namespace rocks::editor {

namespace {

// InstancedStruct 후보 순서다(표시 이름 byte 순, 같으면 TypeId 순 — 결정적).
bool StructChoiceBefore(const InspectorStructChoice& left,
                        const InspectorStructChoice& right) noexcept {
    const int order = StringView::CompareBytes(left.displayName.View(), right.displayName.View());
    if (order != 0) {
        return order < 0;
    }

    return left.type.high != right.type.high ? left.type.high < right.type.high
                                             : left.type.low < right.type.low;
}

} // namespace

void InspectorSource::ReadShape(PropertyPath path, ValueKind kind, bool structInner,
                                InspectorShape& out, TypeLease& lease,
                                ErrorCode& error) const noexcept {
    ObjectRegistry& registry = Registry();
    const ObjectAccessContext& access = Access();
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
        for (usize index = 0; index < targets_.Size(); ++index) {
            auto read = PathReadInstancedType(registry, access, targets_[index], path);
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
    for (usize index = 0; index < targets_.Size(); ++index) {
        bool set = false;
        if (structInner) {
            auto read = PathIsOptionalSet(registry, access, targets_[index], path);
            if (!read) {
                unreadable(read.Error());
                return;
            }

            set = read.Value();
        } else {
            if (auto read = PathRead(registry, access, targets_[index], path, value); !read) {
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
    const bool instanced = node.kind == InspectorNodeKind::Instanced;
    ReadShape(table_.PathOf(node), instanced ? ValueKind::InstancedStruct : ValueKind::Optional,
              !instanced && node.value.kind == ValueKind::Struct, shape, lease, error);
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

    if (commands_ == nullptr || node->readOnly || node->unreadable) {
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

    const CommandResult result =
        commands_->SetOptional(Header(readRevision_, 0), targets_.View(), table_.PathOf(node), set);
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
        Header(readRevision_, 0), targets_.View(), table_.PathOf(node), type);
    AfterCommand(node, result, type == TypeId{} ? "clear" : "change the struct type of");
    return Result<CommandResult>::Success(result);
}

Result<void> InspectorSource::StructChoices(uint64 key,
                                            Array<InspectorStructChoice>& out) const noexcept {
    const InspectorNode* node = table_.Find(key);
    if (node == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (node->kind != InspectorNodeKind::Instanced) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    out.Clear();
    TypeRegistry& types = Registry().Types();
    Array<TypeVersionEntry> listed(allocator_);
    if (auto got = types.ListTypeVersions(listed); !got) {
        return got;
    }

    // 담을 수 있고(CheckInstancedStructContent) Base 자신이나 파생인 struct만이다(UE
    // SInstancedStructPicker 고르기 목록 — Base가 없으면 담을 수 있는 struct 모두).
    const TypeId base = node->value.type;
    for (const TypeVersionEntry& entry : listed) {
        if (entry.kind != TypeKind::Struct) {
            continue;
        }

        auto lease = types.AcquireValueType(entry.type, TypeKind::Struct);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        if (!rocks::detail::CheckInstancedStructContent(lease.Value().Struct()) ||
            (base != TypeId{} && !lease.Value().IsA(base))) {
            continue;
        }

        InspectorStructChoice choice(out.GetAllocator());
        choice.type = entry.type;
        if (auto named = TypeDisplayName(lease.Value().Schema(), choice.displayName); !named) {
            return named;
        }

        if (auto pushed = out.TryPushBack(Move(choice)); !pushed) {
            return pushed;
        }
    }

    out.Sort(&StructChoiceBefore);
    return Result<void>::Success();
}

} // namespace rocks::editor
