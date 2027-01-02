#include <EditorBackend/Commands/EditCommands.h>

#include "CommandDefaults.h"
#include "CommandValidation.h"

#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Object/InstancedStruct.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeLease.h>

// InstancedStruct 형 바꾸기 명령이다(Docs/Design/RocksStrata/18-SelectionAndCommands/ 18.6절 명령
// 표, 29장 ST6b3c 세부 2 — UE SInstancedStructPicker::StructPicked "Set Struct", InitializeAs).
namespace rocks::editor {

namespace {

// 명령이 여는 범위 이름이다(UE SInstancedStructPicker와 같다).
constexpr StringView SetStructTitle = "Set Struct";

// 대상 하나의 쓰기 문맥이다(EditObjects 쓰기 함수 — 대상마다 부른다). type이 0이면 비운다.
struct InstancedWrite {
    ObjectRegistry& registry;
    const ObjectAccessContext& access;
    PropertyPath path;
    TypeId type;
};

EditWrite WriteInstanced(void* user, ObjectHandle object, uint32 objectIndex) noexcept {
    (void)objectIndex;
    auto& write = *static_cast<InstancedWrite*>(user);
    if (write.type == TypeId{}) {
        return WrittenOf(PathClearInstanced(write.registry, write.access, object, write.path));
    }

    return WrittenOf(
        PathSetInstancedType(write.registry, write.access, object, write.path, write.type));
}

// 비우기만 쓴다: 담긴 값이 있는 대상만 바뀐다(읽지 못하면 쓰기에서 오류를 낸다).
bool InstancedHasValue(void* user, ObjectHandle object, uint32 objectIndex) noexcept {
    (void)objectIndex;
    auto& write = *static_cast<InstancedWrite*>(user);
    auto type = PathReadInstancedType(write.registry, write.access, object, write.path);
    return !type || type.Value().IsValid();
}

// 새 형을 쓰기 전에 본다(미등록 NotFound, struct가 아님·담을 수 없음·Base 파생이 아님
// InvalidArgument — 거부 원인 오류).
ErrorCode CheckInstancedType(TypeRegistry& types, TypeId type, TypeId base) noexcept {
    auto lease = types.AcquireValueType(type, TypeKind::Struct);
    if (!lease) {
        return lease.Error() == ErrorCode::NotFound ? ErrorCode::NotFound
                                                    : ErrorCode::InvalidArgument;
    }

    if (!rocks::detail::CheckInstancedStructContent(lease.Value().Struct())) {
        return ErrorCode::InvalidArgument;
    }

    if (base != TypeId{} && !lease.Value().IsA(base)) {
        return ErrorCode::InvalidArgument;
    }

    return ErrorCode::None;
}

} // namespace

CommandResult EditCommands::SetInstancedType(const CommandHeader& header,
                                             Span<const ObjectHandle> targets, PropertyPath path,
                                             TypeId type, StringView title) noexcept {
    CommandResult result = StartResult(header);
    DocumentEntry document;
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

    if (path.steps.IsEmpty() || path.steps.Size() > MaxPropertyPathSteps) {
        Reject(result, CommandIssue::UnknownField, NoTargetIndex, ErrorCode::InvalidArgument);
        return result;
    }

    // 필드 몫은 끝 선택자를 뗀 필드 경로로 본다(원소·Map 값이면 그 컨테이너 필드).
    PathStep fieldSteps[MaxPropertyPathSteps];
    const PathStep last = path.steps[path.steps.Size() - 1];
    const PropertyPath fieldPath = FieldPath(path, fieldSteps);
    if (!CheckField(*document, registry, access, allocator_, targets, fieldPath,
                    ToEditOrigin(header.origin), result)) {
        return result;
    }

    PathFieldChain chain;
    if (auto resolved = ResolvePathFields(registry, access, targets[0], fieldPath, chain);
        !resolved) {
        Reject(result, CommandIssue::UnknownField, 0, resolved.Error());
        return result;
    }

    // 값 형식은 끝 선택자가 없으면 필드, Index면 배열·정적 배열 원소, Key면 Map 값이다.
    const FieldSchema& field = *chain.fields[chain.count - 1];
    const ValueKind shape = field.value.kind;
    const bool fits =
        last.selector == PathSelector::None
            ? shape == ValueKind::InstancedStruct
            : field.element.kind == ValueKind::InstancedStruct &&
                  (last.selector == PathSelector::Index
                       ? shape == ValueKind::Array || shape == ValueKind::StaticArray
                       : last.selector == PathSelector::Key && shape == ValueKind::Map);
    if (!fits) {
        Reject(result, CommandIssue::TypeMismatch, NoTargetIndex, ErrorCode::TypeMismatch);
        return result;
    }

    if (type != TypeId{}) {
        const TypeId base =
            last.selector == PathSelector::None ? field.value.type : field.element.type;
        if (const ErrorCode error = CheckInstancedType(registry.Types(), type, base);
            error != ErrorCode::None) {
            Reject(result, CommandIssue::InvalidValue, NoTargetIndex, error);
            return result;
        }
    }

    // 원소 경로면 대상마다 원소 번호·키를 쓰기 전에 본다(18.6절 STD23).
    for (uint32 index = 0; index < targets.Size() && last.selector != PathSelector::None; ++index) {
        if (last.selector == PathSelector::Index) {
            auto count = PathCount(registry, access, targets[index], fieldPath);
            if (!count) {
                Reject(result, CommandIssue::InvalidValue, index, count.Error());
                return result;
            }

            if (last.index >= count.Value()) {
                Reject(result, CommandIssue::InvalidValue, index, ErrorCode::InvalidArgument);
                return result;
            }

            continue;
        }

        auto present = PathContains(registry, access, targets[index], path);
        if (!present || !present.Value()) {
            Reject(result, CommandIssue::InvalidValue, index,
                   present ? ErrorCode::NotFound : present.Error());
            return result;
        }
    }

    if (CheckRevision(header, *document, result)) {
        return result;
    }

    auto begun = history.Begin(title.IsEmpty() ? SetStructTitle : title);
    if (!begun) {
        Fail(result, begun.Error());
        result.revision = document->Revision();
        return result;
    }

    InstancedWrite write{.registry = registry, .access = access, .path = path, .type = type};
    const EditItem items[] = {{.path = path, .kind = EditChangeKind::Committed}};
    const EditRequest request{
        .objects = targets, .items = items, .origin = ToEditOrigin(header.origin)};
    auto edited = EditObjects(registry, access, request, WriteInstanced, &write,
                              type == TypeId{} ? InstancedHasValue : nullptr);
    if (!edited) {
        Fail(result, edited.Error());
    } else {
        result.outcome = edited.Value();
        if (result.outcome.failed + result.outcome.partial > 0) {
            Fail(result, result.outcome.firstError);
        }
    }

    CloseScope(history, begun.Value());
    result.revision = document->Revision();
    return result;
}

} // namespace rocks::editor
