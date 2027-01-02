#include <EditorBackend/Commands/EditCommands.h>

#include "CommandDefaults.h"
#include "CommandValidation.h"

#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>

// Optional 켜기·끄기 명령이다(Docs/Design/RocksStrata/18-SelectionAndCommands/ 18.6절 명령 표, 29장
// ST6b3c 세부 2 — UE IPropertyHandleOptional SetOptionalValue·ClearOptionalValue).
namespace rocks::editor {

namespace {

// 명령이 여는 범위 이름이다(UE PropertyHandleImpl "Set Optional"·"Clear Optional"과 같다).
constexpr StringView SetOptionalTitle = "Set Optional";
constexpr StringView ClearOptionalTitle = "Clear Optional";

// 대상 하나의 쓰기 문맥이다(EditObjects 쓰기 함수 — 대상마다 부른다). value는 단일 값 Optional에
// 쓸 값(set이면 기본 값, 아니면 present = false)이고 값 struct Optional이면 null이다.
struct OptionalWrite {
    ObjectRegistry& registry;
    const ObjectAccessContext& access;
    Allocator& allocator;
    PropertyPath path;
    bool set;
    const FieldValue* value;
};

EditWrite WriteOptional(void* user, ObjectHandle object, uint32 objectIndex) noexcept {
    (void)objectIndex;
    auto& write = *static_cast<OptionalWrite*>(user);
    if (write.value != nullptr) {
        return WrittenOf(PathWrite(write.registry, write.access, object, write.path, *write.value));
    }

    return WrittenOf(write.set
                         ? PathEmplaceOptional(write.registry, write.access, object, write.path)
                         : PathResetOptional(write.registry, write.access, object, write.path));
}

// 지우기만 쓴다: set인 대상만 바뀐다(읽지 못하면 쓰기에서 오류를 낸다).
bool OptionalIsSet(void* user, ObjectHandle object, uint32 objectIndex) noexcept {
    (void)objectIndex;
    auto& write = *static_cast<OptionalWrite*>(user);
    if (write.value == nullptr) {
        auto set = PathIsOptionalSet(write.registry, write.access, object, write.path);
        return !set || set.Value();
    }

    FieldValue current(write.allocator);
    auto read = PathRead(write.registry, write.access, object, write.path, current);
    return !read || current.present;
}

} // namespace

CommandResult EditCommands::SetOptional(const CommandHeader& header,
                                        Span<const ObjectHandle> targets, PropertyPath path,
                                        bool set, StringView title) noexcept {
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

    if (!CheckField(*document, registry, access, allocator_, targets, path,
                    ToEditOrigin(header.origin), result)) {
        return result;
    }

    PathFieldChain chain;
    if (auto resolved = ResolvePathFields(registry, access, targets[0], path, chain); !resolved) {
        Reject(result, CommandIssue::UnknownField, 0, resolved.Error());
        return result;
    }

    // Optional은 필드·멤버 자리에만 있으므로 끝 선택자가 있으면 Optional 값이 아니다.
    const FieldSchema& field = *chain.fields[chain.count - 1];
    if (field.value.kind != ValueKind::Optional ||
        path.steps[path.steps.Size() - 1].selector != PathSelector::None) {
        Reject(result, CommandIssue::TypeMismatch, NoTargetIndex, ErrorCode::TypeMismatch);
        return result;
    }

    // 단일 값 Optional은 값 쓰기(set이면 기본 값, 아니면 present = false), 값 struct는 연산이다.
    FieldValue value(allocator_);
    const FieldValue* single = nullptr;
    if (field.element.kind != ValueKind::Struct) {
        if (set) {
            if (auto made = MakeDefaultValue(registry.Types(), field.element, value); !made) {
                Reject(result, CommandIssue::InvalidValue, NoTargetIndex, made.Error());
                return result;
            }
        } else {
            value.kind = field.element.kind;
            value.type = field.element.type;
            value.present = false;
        }

        single = &value;
    }

    if (CheckRevision(header, *document, result)) {
        return result;
    }

    auto begun =
        history.Begin(title.IsEmpty() ? (set ? SetOptionalTitle : ClearOptionalTitle) : title);
    if (!begun) {
        Fail(result, begun.Error());
        result.revision = document->Revision();
        return result;
    }

    OptionalWrite write{.registry = registry,
                        .access = access,
                        .allocator = allocator_,
                        .path = path,
                        .set = set,
                        .value = single};
    const EditItem items[] = {{.path = path, .kind = EditChangeKind::Committed}};
    const EditRequest request{
        .objects = targets, .items = items, .origin = ToEditOrigin(header.origin)};
    auto edited = EditObjects(registry, access, request, WriteOptional, &write,
                              set ? nullptr : OptionalIsSet);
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
