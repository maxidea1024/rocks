#include "InspectorFieldLookup.h"
#include "InspectorSource.h"

#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <Object/DetachedPath.h>
#include <Object/ObjectBatchPublish.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>

// struct 행의 멤버를 C++ 값으로 읽고 고치는 길이다(Docs/Design/RocksStrata 29장 ST6d23, STD415).
// 읽기와 쓰기 모두 멤버의 깊은 사본(PathDetach)을 지난다. 쓰기는 명령 EditFields 안에서 사본을
// 제자리 값과 맞바꾼다. 되돌리기 기록은 최상위 필드 값이다.
namespace rocks::editor {

Result<void> InspectorSource::MemberPath(uint64 key, StringView member, TypeId type,
                                         MemberLocation& out) const noexcept {
    const InspectorNode* node = table_.Find(key);
    if (node == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (!HasMemberNodes(*node)) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 형이 찬 InstancedStruct 행의 멤버는 그 형의 것이다.
    const TypeId owner =
        node->kind == InspectorNodeKind::Instanced ? node->shape.type : node->value.type;
    auto lease = Registry().Types().AcquireValueType(owner, TypeKind::Struct);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    const TypeSchema& schema = lease.Value().Schema();
    const usize index = FindFieldByToolName(schema, member);
    if (index == TypeLease::NoField) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const FieldSchema& field = schema.fields[index];
    if (field.value.kind != ValueKind::Struct || field.value.type != type) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    const PropertyPath row = table_.PathOf(*node);
    if (row.steps.Size() >= MaxPropertyPathSteps) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize step = 0; step < row.steps.Size(); ++step) {
        out.steps[step] = row.steps[step];
    }

    out.steps[row.steps.Size()] = PathStep{.fieldId = field.id};
    out.count = row.steps.Size() + 1;
    out.keys = row.keys;
    return Result<void>::Success();
}

Result<void> InspectorSource::VisitMember(uint64 key, StringView member, TypeId type,
                                          const InspectorMemberVisitor& visitor) const noexcept {
    if (!visitor.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    MemberLocation path;
    if (auto found = MemberPath(key, member, type, path); !found) {
        return found;
    }

    ObjectRegistry& registry = Registry();
    const ObjectAccessContext& access = Access();
    const Span<const ObjectHandle> targets = TargetsOf(*table_.Find(key));
    for (usize index = 0; index < targets.Size(); ++index) {
        DetachedValue box(registry.ObjectAllocator());
        if (auto detached = PathDetach(registry, access, targets[index], path.View(), box);
            !detached) {
            return detached;
        }

        visitor.Execute(box.Value(), static_cast<uint32>(index));
    }

    return Result<void>::Success();
}

Result<bool> InspectorSource::EditMemberOf(ObjectHandle target, uint32 index, PropertyPath path,
                                           const InspectorMemberEditor& editor) const noexcept {
    ObjectRegistry& registry = Registry();
    const ObjectAccessContext& access = Access();
    // 사본을 뜬 뒤의 변경은 게시가 Busy로 알아챈다.
    auto stamp = registry.MutationStamp(access, target);
    if (!stamp) {
        return Result<bool>::Failure(stamp.Error());
    }

    DetachedValue box(registry.ObjectAllocator());
    if (auto detached = PathDetach(registry, access, target, path, box); !detached) {
        return Result<bool>::Failure(detached.Error());
    }

    auto edited = editor.Execute(box.Value(), index);
    if (!edited || !edited.Value()) {
        return edited;
    }

    PreparedAttach prepared;
    if (auto located = PathPrepareAttach(registry, access, target, path, box, prepared); !located) {
        return Result<bool>::Failure(located.Error());
    }

    // 게시하는 동안 대상을 빌려 둔다(BeginBatchPublish의 조건).
    auto borrowed = registry.Resolve(access, target);
    if (!borrowed) {
        return Result<bool>::Failure(borrowed.Error());
    }

    auto batch = registry.BeginBatchPublish(access, target, stamp.Value(), {}, {});
    if (!batch) {
        return Result<bool>::Failure(batch.Error());
    }

    prepared.Publish(batch.Value());
    batch.Value().End();
    return Result<bool>::Success(true);
}

Result<CommandResult> InspectorSource::EditMember(uint64 key, StringView member, TypeId type,
                                                  const InspectorMemberEditor& editor,
                                                  StringView title) noexcept {
    if (!editor.IsBound()) {
        return Result<CommandResult>::Failure(ErrorCode::InvalidArgument);
    }

    MemberLocation path;
    if (auto found = MemberPath(key, member, type, path); !found) {
        return Result<CommandResult>::Failure(found.Error());
    }

    const InspectorNode& node = *table_.Find(key);
    if (!CanEdit() || RefusesWrite(node)) {
        return Result<CommandResult>::Failure(ErrorCode::PermissionDenied);
    }

    const bool dragging = dragKey_ != 0;
    if (dragging && (dragKey_ != key || dragKind_ != DragKind::Member)) {
        return Result<CommandResult>::Failure(ErrorCode::Busy);
    }

    String text(allocator_);
    if (auto titled = title.IsEmpty() ? EditTitle(node, text) : text.TryAssign(title); !titled) {
        return Result<CommandResult>::Failure(titled.Error());
    }

    // delegate는 주소 하나만 담는다(안쪽 저장소 크기 안).
    struct Write {
        const InspectorSource& source;
        const InspectorMemberEditor& editor;
        PropertyPath path;
        bool changed = false;
    };

    Write write{.source = *this, .editor = editor, .path = path.View()};
    const Guid fields[] = {path.steps[0].fieldId};
    const CommandResult result = commands_->EditFields(
        dragging ? Header(AnyRevision, dragTransaction_) : Header(readRevision_, 0),
        TargetsOf(node), fields,
        Delegate<Result<bool>(ObjectHandle, uint32)>::CreateLambda(
            [&write](ObjectHandle object, uint32 index) noexcept {
                auto edited = write.source.EditMemberOf(object, index, write.path, write.editor);
                write.changed = write.changed || (edited && edited.Value());
                return edited;
            }),
        text.View());
    if (dragging) {
        memberWritten_ = memberWritten_ || write.changed;
        memberFailed_ = memberFailed_ || !result.IsSuccess();
        if (result.IsSuccess()) {
            // 끌기 중에는 이 행의 자식만 다시 읽는다(StepDrag와 같다).
            for (const uint32 child : node.children) {
                ReadOne(table_.nodes[child]);
            }

            return Result<CommandResult>::Success(result);
        }
    }

    AfterCommand(node, result, "edit");
    return Result<CommandResult>::Success(result);
}

Result<CommandResult> InspectorSource::BeginMemberEdit(uint64 key, StringView title) noexcept {
    const InspectorNode* node = table_.Find(key);
    if (node == nullptr) {
        return Result<CommandResult>::Failure(ErrorCode::NotFound);
    }

    if (!HasMemberNodes(*node)) {
        return Result<CommandResult>::Failure(ErrorCode::Unsupported);
    }

    if (!CanEdit() || RefusesWrite(*node)) {
        return Result<CommandResult>::Failure(ErrorCode::PermissionDenied);
    }

    if (dragKey_ != 0) {
        return Result<CommandResult>::Failure(ErrorCode::Busy);
    }

    String text(allocator_);
    if (auto titled = title.IsEmpty() ? EditTitle(*node, text) : text.TryAssign(title); !titled) {
        return Result<CommandResult>::Failure(titled.Error());
    }

    const CommandResult begun = commands_->BeginTransaction(Header(readRevision_, 0), text.View());
    if (!begun.IsSuccess()) {
        AfterCommand(*node, begun, "start editing");
        return Result<CommandResult>::Success(begun);
    }

    dragKey_ = key;
    dragTransaction_ = begun.transactionId;
    dragKind_ = DragKind::Member;
    return Result<CommandResult>::Success(begun);
}

Result<CommandResult> InspectorSource::EndMemberEdit(uint64 key, bool keep) noexcept {
    if (key == 0 || dragKey_ != key || dragKind_ != DragKind::Member) {
        return Result<CommandResult>::Failure(ErrorCode::WrongContext);
    }

    // 쓴 것이 없는 묶음은 빈 되돌리기를 남기지 않는다.
    if (!keep || memberFailed_ || !memberWritten_) {
        return CancelDrag(key);
    }

    const CommandResult ended = commands_->EndTransaction(Header(AnyRevision, dragTransaction_));
    if (!ended.IsSuccess()) {
        if (const InspectorNode* node = table_.Find(key); node != nullptr) {
            AfterCommand(*node, ended, "finish editing");
        }

        DropFailedDrag();
        return Result<CommandResult>::Success(ended);
    }

    ClearDrag();
    ReadValues();
    return Result<CommandResult>::Success(ended);
}

} // namespace rocks::editor
