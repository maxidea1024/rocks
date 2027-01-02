#include <EditorBackend/Commands/EditCommands.h>

#include "../WorldEditing/EntityMemberPaths.h"
#include "CommandValidation.h"

#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/EntityReferenceRead.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Object/DetachedPath.h>
#include <Object/ObjectRegistry.h>
#include <Object/PathTarget.h>
#include <Object/PropertyPath.h>
#include <World/EntityRef.h>
#include <World/SoftEntityId.generated.h>
#include <World/World.h>

// 엔티티 참조 쓰기 명령이다(Docs/Design/RocksStrata/18-SelectionAndCommands/ 18.6절 명령 표, 29장
// ST6d16).
namespace rocks::editor {

namespace {

// 명령이 여는 범위 이름이다.
constexpr StringView SetEntityReferenceTitle = "Set Reference";
constexpr StringView ClearEntityReferenceTitle = "Clear Reference";

// 쓰기 문맥이다(EditObjects 쓰기 함수 — 대상마다 부른다). values는 대상마다의 새 값이다. 같은
// 객체라도 대상의 Level에 따라 값이 다르다.
struct EntityReferenceWrite {
    ObjectRegistry& registry;
    const ObjectAccessContext& access;
    const EntityMemberPaths& paths;
    const Array<EntityRef>& values;
    Allocator& allocator;
    // 최상위 필드에 setter가 있는지다.
    bool hasSetter = false;
};

// 필드를 상자에 떼어 고친 뒤 setter를 한 번 부른다. 멤버마다 쓰면 setter가 두 번 불리고 그 사이에
// 두 값이 섞인 참조가 보인다.
Result<void> CommitEntityReference(EntityReferenceWrite& write, ObjectHandle object,
                                   const EntityRef& value) noexcept {
    auto stamp = write.registry.MutationStamp(write.access, object);
    if (!stamp) {
        return Result<void>::Failure(stamp.Error());
    }

    const PathStep top[] = {PathStep{.fieldId = write.paths.TopField()}};
    DetachedValue box(write.registry.ObjectAllocator());
    if (auto detached = PathDetach(write.registry, write.access, object,
                                   PropertyPath{Span<const PathStep>(top, 1)}, box);
        !detached) {
        return detached;
    }

    // 상자는 사본이다. setter가 있는 필드의 ReadOnly는 직접 쓰기를 막는 것이라 여기서는 풀어도
    // 된다.
    box.AcceptReadOnlyWrites();
    bool isPartial = false;
    if (auto written = write.paths.Write(write.registry, write.access, PathTarget::Value(box),
                                         value, isPartial);
        !written) {
        return written;
    }

    return PathCommitThroughSetter(write.registry, write.access, object, box, stamp.Value());
}

EditWrite WriteEntityReference(void* user, ObjectHandle object, uint32 objectIndex) noexcept {
    auto& write = *static_cast<EntityReferenceWrite*>(user);
    const EntityRef& value = write.values[objectIndex];
    if (write.hasSetter) {
        return WrittenOf(CommitEntityReference(write, object, value));
    }

    bool isPartial = false;
    auto written = write.paths.Write(write.registry, write.access, object, value, isPartial);
    if (!written && isPartial) {
        return EditWrite{
            .state = EditWriteState::Partial, .changed = true, .error = written.Error()};
    }

    return WrittenOf(Move(written));
}

// 이미 그 값인 대상은 쓰지 않는다(읽지 못하면 쓰기에서 오류를 낸다).
bool EntityReferenceDiffers(void* user, ObjectHandle object, uint32 objectIndex) noexcept {
    auto& write = *static_cast<EntityReferenceWrite*>(user);
    const EntityRef& value = write.values[objectIndex];
    EntityRef current(write.allocator);
    auto read = write.paths.Read(write.registry, write.access, object, current);
    return !read || current.entity != value.entity ||
           current.subPath.View() != value.subPath.View();
}

// path 끝의 값 형식이다(원소, Map 값, Optional이면 그 안쪽 형식).
ValueType EntityValueTypeOf(const FieldSchema& field, const PathStep& last) noexcept {
    const bool isInner =
        last.selector != PathSelector::None || field.value.kind == ValueKind::Optional;
    return isInner ? field.element : field.value;
}

// 검사를 마친 대상마다 values의 값을 쓰고 기록 하나로 남긴다.
void CommitEntityReferences(EditDocument& document, Span<const ObjectHandle> targets,
                            PropertyPath path, EntityReferenceWrite& write, EditOrigin origin,
                            StringView title, CommandResult& result) noexcept {
    TransactionHistory& history = document.History();
    auto begun = history.Begin(title);
    if (!begun) {
        Fail(result, begun.Error());
        result.revision = document.Revision();
        return;
    }

    const EditItem items[] = {{.path = path, .kind = EditChangeKind::Committed}};
    const EditRequest request{.objects = targets, .items = items, .origin = origin};
    auto edited = EditObjects(write.registry, write.access, request, WriteEntityReference, &write,
                              EntityReferenceDiffers);
    if (!edited) {
        Fail(result, edited.Error());
    } else {
        result.outcome = edited.Value();
        if (result.outcome.failed + result.outcome.partial > 0) {
            Fail(result, result.outcome.firstError);
        }
    }

    CloseScope(history, begun.Value());
    result.revision = document.Revision();
}

} // namespace

CommandResult EditCommands::SetEntityReference(const CommandHeader& header,
                                               Span<const ObjectHandle> targets, PropertyPath path,
                                               ObjectHandle object, StringView title) noexcept {
    CommandResult result = StartResult(header);
    EditDocument* document = nullptr;
    if (!CheckDocument(documents_, header, true, document, result)) {
        return result;
    }

    TransactionHistory& history = document->History();
    ObjectRegistry& registry = history.Registry();
    const ObjectAccessContext& access = history.Access();
    if (!CheckValueTargets(*document, registry, access, targets, path, ToEditOrigin(header.origin),
                           result)) {
        return result;
    }

    auto paths = EntityMemberPaths::Of(path);
    if (!paths) {
        Reject(result, CommandIssue::UnknownField, NoTargetIndex, paths.Error());
        return result;
    }

    if (!CheckField(*document, registry, access, allocator_, targets, path,
                    ToEditOrigin(header.origin), result)) {
        return result;
    }

    PathFieldChain chain;
    if (auto resolved = ResolvePathFields(registry, access, targets[0], path, chain); !resolved) {
        Reject(result, CommandIssue::UnknownField, 0, resolved.Error());
        return result;
    }

    const ValueType type = EntityValueTypeOf(*chain.fields[chain.count - 1], path.steps.Last());
    if (type.kind != ValueKind::Struct || type.type != GeneratedType<SoftEntityId>::Id()) {
        Reject(result, CommandIssue::TypeMismatch, NoTargetIndex, ErrorCode::TypeMismatch);
        return result;
    }

    // 에셋 문서에는 가리킬 World 객체가 없다.
    WorldDocument* const worldDocument = document->AsWorldDocument();
    if (worldDocument == nullptr) {
        Reject(result, CommandIssue::TypeMismatch, NoTargetIndex, ErrorCode::Unsupported);
        return result;
    }

    World& world = worldDocument->GetWorld();
    Array<EntityRef> values(allocator_);
    if (auto reserved = values.TryReserve(targets.Size()); !reserved) {
        Reject(result, CommandIssue::InvalidValue, NoTargetIndex, reserved.Error());
        return result;
    }

    for (uint32 index = 0; index < targets.Size(); ++index) {
        if (object.IsNull()) {
            (void)values.TryPushBack(EntityRef(allocator_));
            continue;
        }

        auto made = world.MakeEntityRef(allocator_, object, LevelOfReferrer(world, targets[index]));
        if (!made) {
            Reject(result, CommandIssue::InvalidValue, index, made.Error());
            return result;
        }

        (void)values.TryPushBack(Move(made.Value()));
    }

    if (CheckRevision(header, *document, result)) {
        return result;
    }

    EntityReferenceWrite write{.registry = registry,
                               .access = access,
                               .paths = paths.Value(),
                               .values = values,
                               .allocator = allocator_,
                               .hasSetter = chain.topSetter};
    CommitEntityReferences(*document, targets, path, write, ToEditOrigin(header.origin),
                           title.IsEmpty() ? SetEntityReferenceTitle : title, result);
    return result;
}

CommandResult EditCommands::ClearEntityReference(const CommandHeader& header, ObjectHandle target,
                                                 PropertyPath path, StringView title) noexcept {
    CommandResult result = StartResult(header);
    EditDocument* document = nullptr;
    if (!CheckDocument(documents_, header, true, document, result)) {
        return result;
    }

    ObjectRegistry& registry = document->History().Registry();
    const ObjectAccessContext& access = document->History().Access();
    const ObjectHandle targets[] = {target};
    if (!CheckTargets(*document, registry, access, targets, result, PlacedTargets::Allow)) {
        return result;
    }

    auto paths = EntityMemberPaths::Of(path);
    PathFieldChain chain;
    auto resolved = paths ? ResolvePathFields(registry, access, target, path, chain)
                          : Result<void>::Failure(paths.Error());
    if (!resolved) {
        Reject(result, CommandIssue::UnknownField, NoTargetIndex, resolved.Error());
        return result;
    }

    // InstancedStruct에 담긴 값은 필드의 형식으로 알 수 없으므로 두 멤버를 읽어 본다.
    EntityRef current(allocator_);
    if (auto read = paths.Value().Read(registry, access, target, current); !read) {
        Reject(result, CommandIssue::TypeMismatch, 0, read.Error());
        return result;
    }

    if (CheckRevision(header, *document, result)) {
        return result;
    }

    Array<EntityRef> values(allocator_);
    if (auto added = values.TryPushBack(EntityRef(allocator_)); !added) {
        Fail(result, added.Error());
        return result;
    }

    EntityReferenceWrite write{.registry = registry,
                               .access = access,
                               .paths = paths.Value(),
                               .values = values,
                               .allocator = allocator_,
                               .hasSetter = chain.topSetter};
    CommitEntityReferences(*document, targets, path, write, ToEditOrigin(header.origin),
                           title.IsEmpty() ? ClearEntityReferenceTitle : title, result);
    return result;
}

} // namespace rocks::editor
