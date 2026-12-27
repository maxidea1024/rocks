#include "RetargetStepCopy.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Object/FieldCodec.h>
#include <Object/Object.h>
#include <Object/PathTarget.h>
#include <Object/PropertyPath.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <ObjectSerialization/PartialRecord.h>
#include <ReflectionText/TextAssignments.h>
#include <ReflectionText/TextCodecOptions.h>
#include <ReflectionText/TextDiagnostics.h>
#include <ReflectionText/TextValue.h>

namespace rocks {

namespace {

using CopyProblem = RetargetStepCopy::Problem;

// 사슬마다 한 줄인 목록이다. 엔진의 모든 step이 이 자리에 둔다.
constexpr StringView ChainRowsPath = "settings.chains";
// settings, chains[i], chain이다.
constexpr usize ChainNameSteps = 3;
// 사본의 이름과 칸의 경로가 넉넉히 들어가는 크기다.
constexpr usize CopyNameBytes = 32;
constexpr usize OverridePathBytes = 128;

// 이어 갈 수 없는 실패다. 그 밖의 오류는 적은 값의 잘못이다.
bool IsCopyFailure(ErrorCode error) noexcept {
    return error == ErrorCode::OutOfMemory || error == ErrorCode::Busy;
}

// 글자 하나로 적을 수 있는 값이다. 목록과 구조체를 통째로 적으면 길이가 바뀐다.
bool IsOverridableKind(ValueKind kind) noexcept {
    switch (kind) {
    case ValueKind::Bool:
    case ValueKind::UInt8:
    case ValueKind::UInt16:
    case ValueKind::UInt32:
    case ValueKind::UInt64:
    case ValueKind::Int8:
    case ValueKind::Int16:
    case ValueKind::Int32:
    case ValueKind::Int64:
    case ValueKind::Float32:
    case ValueKind::Float64:
    case ValueKind::Utf8String:
    case ValueKind::Name:
    case ValueKind::Enum:
        return true;
    default:
        return false;
    }
}

bool IsFieldName(const FieldSchema& field, StringView name) noexcept {
    return StringView(field.name.Data(), field.name.Size()) == name;
}

// 프로필이 바꿀 수 있는 칸인지다.
bool IsOverridable(const reflection_text::TextPath& path) noexcept {
    const reflection_text::TextSlot& slot = path.slot;
    const bool isWhole = slot.part == reflection_text::TextSlotPart::Field;
    const ValueKind kind =
        isWhole ? slot.field->value.kind : reflection_text::SlotValueType(slot).type.kind;
    if (!IsOverridableKind(kind) || (slot.flags & static_cast<uint32>(FieldFlags::ReadOnly)) != 0) {
        return false;
    }

    // 이름은 프로필이 step을 찾는 열쇠이고, 줄의 chain은 줄을 찾는 열쇠다.
    const bool isStepName = path.path.count == 1 && IsFieldName(*slot.field, "name");
    const bool isRowChain = path.path.count == ChainNameSteps &&
                            path.path.steps[1].selector == PathSelector::Index &&
                            IsFieldName(*slot.field, "chain");
    return !isStepName && !isRowChain;
}

} // namespace

Result<void> RetargetStepCopy::Make(ObjectHandle asset, ObjectHandle step) noexcept {
    ObjectRegistry& assets = transaction_.Registry();
    const ObjectAccessContext& access = transaction_.Access();
    auto type = assets.AcquireType(access, step);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    // 참조는 목록에서의 번호로 옮긴다. 0은 빈 참조다.
    Array<ObjectHandle> targets(allocator_);
    ObjectRecordReferences numbers;
    numbers.user = &targets;
    numbers.number = [](ObjectHandle target, bool, void* user) noexcept {
        Array<ObjectHandle>& list = *static_cast<Array<ObjectHandle>*>(user);
        auto added = list.TryPushBack(target);
        return added ? Result<uint32>::Success(static_cast<uint32>(list.Size()))
                     : Result<uint32>::Failure(added.Error());
    };
    auto record = EncodeObjectRecord(allocator_, assets, access, step, numbers);
    if (!record) {
        return Result<void>::Failure(record.Error());
    }

    // 실패한 Create는 트랜잭션을 못 쓰게 하므로 빈 이름을 먼저 찾는다.
    StringBuilder<CopyNameBytes> name(allocator_);
    bool isTaken = true;
    for (uint32 number = 0; isTaken; ++number) {
        name.Clear();
        name.AppendFormat("ProfileStep_{}", number);
        auto taken = assets.IsNameTaken(access, asset, name.View());
        if (!taken) {
            return Result<void>::Failure(taken.Error());
        }

        isTaken = taken.Value();
    }

    type_ = Move(type.Value());
    auto made = transaction_.Create<Object>(type_.Schema().id, asset, name.View());
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    copy_ = made.Value();
    PartialRecordReferences handles;
    handles.user = &targets;
    handles.resolve = [](uint32 number, bool, void* user) noexcept {
        const Array<ObjectHandle>& list = *static_cast<const Array<ObjectHandle>*>(user);
        return number <= list.Size() ? Result<ObjectHandle>::Success(list[number - 1])
                                     : Result<ObjectHandle>::Failure(ErrorCode::CorruptData);
    };
    return ApplyPartialRecord(allocator_, transaction_, copy_, record.Value().View(), handles);
}

Result<RetargetStepCopy::Problem> RetargetStepCopy::Apply(const RetargetOverride& change) noexcept {
    if (change.chain == Name{}) {
        return Write(change.field.View(), change.value.View());
    }

    auto row = FindRow(change.chain);
    if (!row) {
        return Result<Problem>::Failure(row.Error());
    }

    if (row.Value() == IndexNone) {
        return Result<Problem>::Success(Problem::UnknownChain);
    }

    StringBuilder<OverridePathBytes> path(allocator_);
    if (auto written =
            path.TryAppendFormat("{}[{}].{}", ChainRowsPath, row.Value(), change.field.View());
        !written) {
        return Result<Problem>::Failure(written.Error());
    }

    return Write(path.View(), change.value.View());
}

Result<RetargetStepCopy::Problem> RetargetStepCopy::Write(StringView path,
                                                          StringView value) noexcept {
    using Written = Result<Problem>;
    ObjectRegistry& assets = transaction_.Registry();
    const ObjectAccessContext& access = transaction_.Access();
    reflection_text::TextCodecOptions options;
    options.names = assets.Names();
    reflection_text::TextDiagnostics diagnostics(allocator_);
    reflection_text::TextPath found;
    {
        reflection_text::TextCodecContext context(assets.Types(), options, diagnostics, allocator_);
        auto resolved = reflection_text::ResolveTextPath(
            context, type_, path, reflection_text::TextSource::Assignment(0), found);
        if (!resolved) {
            return Written::Failure(resolved.Error());
        }

        if (!resolved.Value()) {
            return Written::Success(Problem::UnknownField);
        }
    }

    if (!IsOverridable(found)) {
        return Written::Success(Problem::LockedField);
    }

    // 목록의 끝을 넘은 번호는 경로를 풀 때 드러나지 않는다.
    FieldValue before(allocator_);
    if (auto read = PathRead(assets, access, PathTarget::Staged(transaction_, copy_),
                             found.path.View(), before);
        !read) {
        return IsCopyFailure(read.Error()) ? Written::Failure(read.Error())
                                           : Written::Success(Problem::UnknownField);
    }

    const reflection_text::TextAssignment assignment{reflection_text::AssignmentKind::Set, path,
                                                     value, 0};
    auto prepared = reflection_text::PrepareAssignments(
        reflection_text::AssignmentTarget::Staged(transaction_, copy_),
        Span<const reflection_text::TextAssignment>(&assignment, 1), options, diagnostics);
    if (!prepared) {
        return IsCopyFailure(prepared.Error()) ? Written::Failure(prepared.Error())
                                               : Written::Success(Problem::InvalidValue);
    }

    // 구조체의 검증 hook은 게시할 때 돈다. 거절하면 아무것도 쓰지 않는다.
    auto published = prepared.Value().Publish();
    if (published) {
        return Written::Success(Problem::None);
    }

    return IsCopyFailure(published.Error()) ? Written::Failure(published.Error())
                                            : Written::Success(Problem::InvalidValue);
}

Result<usize> RetargetStepCopy::FindRow(Name chain) noexcept {
    using Found = Result<usize>;
    ObjectRegistry& assets = transaction_.Registry();
    const ObjectAccessContext& access = transaction_.Access();
    const PathTarget target = PathTarget::Staged(transaction_, copy_);
    PropertyPathBuffer path;
    auto count = Result<usize>::Success(0);
    if (ParsePropertyPath(type_, ChainRowsPath, path)) {
        count = PathCount(assets, access, target, path.View());
    }

    // 사슬의 목록이 없는 step이면 줄도 없다.
    for (usize index = 0; count && index < count.Value(); ++index) {
        StringBuilder<OverridePathBytes> text(allocator_);
        text.AppendFormat("{}[{}].chain", ChainRowsPath, index);
        FieldValue value(allocator_);
        if (!ParsePropertyPath(type_, text.View(), path)) {
            break;
        }

        if (auto read = PathRead(assets, access, target, path.View(), value); !read) {
            return Found::Failure(read.Error());
        }

        if (value.kind == ValueKind::Name && value.name == chain) {
            return Found::Success(index);
        }
    }

    return !count && IsCopyFailure(count.Error()) ? Move(count) : Found::Success(IndexNone);
}

} // namespace rocks
