#include "RetargetFieldPath.h"
#include "RetargetStepCopy.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <Object/FieldCodec.h>
#include <Object/Object.h>
#include <Object/PathTarget.h>
#include <Object/PropertyPath.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <ObjectSerialization/PartialRecord.h>
#include <PoseRetarget/RetargetGameValue.h>
#include <ReflectionText/TextAssignments.h>
#include <ReflectionText/TextCodecOptions.h>
#include <ReflectionText/TextDiagnostics.h>
#include <ReflectionText/TextValue.h>

namespace rocks {

namespace {

using CopyProblem = RetargetStepCopy::Problem;

// 사슬마다 한 줄인 목록이다. 엔진의 모든 step이 이 자리에 둔다.
constexpr StringView ChainRowsPath = "settings.chains";
// step과 목표 step의 정의가 모두 갖는 칸이다.
constexpr StringView EnabledField = "isEnabled";
// settings, chains[i], chain이다.
constexpr usize ChainNameSteps = 3;
// 회전의 성분이 경로에 붙는 길이다. 예: .x.
constexpr usize ComponentBytes = 2;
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

// 이 칸에 이을 수 있는 게임 값의 종류다. 이을 수 없는 종류의 칸이면 비어 있다.
Optional<RetargetGameValueKind> SlotKind(const reflection_text::TextSlot& slot) noexcept {
    if (slot.part != reflection_text::TextSlotPart::Field) {
        return {};
    }

    switch (slot.field->value.kind) {
    case ValueKind::Bool:
        return RetargetGameValueKind::Bool;
    case ValueKind::Int32:
    case ValueKind::Float32:
    case ValueKind::Float64:
        return RetargetGameValueKind::Number;
    case ValueKind::Struct:
        break;
    default:
        return {};
    }

    const TypeId type = slot.structView.IsEmpty() ? TypeId{} : slot.structView.Schema().id;
    if (type == GeneratedType<Vec3>::Id() || type == GeneratedType<Vec3d>::Id()) {
        return RetargetGameValueKind::Vector;
    }

    return type == GeneratedType<Quatd>::Id()
               ? Optional<RetargetGameValueKind>(RetargetGameValueKind::Rotation)
               : Optional<RetargetGameValueKind>();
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

Result<void> RetargetStepCopy::Make(ObjectHandle asset, ObjectHandle step,
                                    const RetargetDrivenFieldList& drivable) noexcept {
    drivable_ = drivable;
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
    using Applied = Result<Problem>;
    StringBuilder<OverridePathBytes> path(allocator_);
    if (change.chain == Name{}) {
        path.Append(change.field.View());
    } else {
        auto row = FindRow(change.chain);
        if (!row) {
            return Applied::Failure(row.Error());
        }

        if (row.Value() == IndexNone) {
            return Applied::Success(Problem::UnknownChain);
        }

        path.AppendFormat("{}[{}].{}", ChainRowsPath, row.Value(), change.field.View());
    }

    if (auto written = path.Status(); !written) {
        return Applied::Failure(written.Error());
    }

    reflection_text::TextPath found;
    auto resolved = Resolve(path.View(), found);
    if (!resolved) {
        return Applied::Failure(resolved.Error());
    }

    if (!resolved.Value()) {
        return Applied::Success(Problem::UnknownField);
    }

    const bool isDriven = change.curve != Name{} || change.gameValue != Name{};
    if (!isDriven) {
        auto written = Write(found, path.View(), change.value.View());
        if (!written || written.Value() != Problem::None || drivers_.IsEmpty()) {
            return written;
        }
    }

    Place place(allocator_);
    auto located = Locate(found, place);
    if (!located) {
        return Applied::Failure(located.Error());
    }

    if (!located.Value()) {
        return Applied::Success(Problem::UnknownField);
    }

    RetargetGameValueKind kind = RetargetGameValueKind::Number;
    if (isDriven) {
        auto checked = CheckSource(change, found, place, kind);
        if (!checked || checked.Value() != Problem::None) {
            return checked;
        }
    }

    // 이은 칸은 값을 비워도 된다. 앞의 값을 쓴다.
    if (isDriven && !change.value.IsEmpty()) {
        auto written = Write(found, path.View(), change.value.View());
        if (!written || written.Value() != Problem::None) {
            return written;
        }
    }

    if (!place.isRead) {
        return Applied::Success(Problem::None);
    }

    auto done = isDriven ? AddDrivers(change, place, kind) : RemoveDrivers(place);
    return done ? Applied::Success(Problem::None) : Applied::Failure(done.Error());
}

Result<bool> RetargetStepCopy::Resolve(StringView path, reflection_text::TextPath& out) noexcept {
    ObjectRegistry& assets = transaction_.Registry();
    reflection_text::TextCodecOptions options;
    options.names = assets.Names();
    reflection_text::TextDiagnostics diagnostics(allocator_);
    reflection_text::TextCodecContext context(assets.Types(), options, diagnostics, allocator_);
    return reflection_text::ResolveTextPath(context, type_, path,
                                            reflection_text::TextSource::Assignment(0), out);
}

Result<RetargetStepCopy::Problem> RetargetStepCopy::Write(const reflection_text::TextPath& found,
                                                          StringView path,
                                                          StringView value) noexcept {
    using Written = Result<Problem>;
    ObjectRegistry& assets = transaction_.Registry();
    const ObjectAccessContext& access = transaction_.Access();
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

    reflection_text::TextCodecOptions options;
    options.names = assets.Names();
    reflection_text::TextDiagnostics diagnostics(allocator_);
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

Result<bool> RetargetStepCopy::Locate(const reflection_text::TextPath& found, Place& out) noexcept {
    using Located = Result<bool>;
    String text(allocator_);
    if (auto formatted = FormatPropertyPath(type_, found.path.View(), text); !formatted) {
        return Located::Failure(formatted.Error());
    }

    StringView field = text.View();
    const bool isRow = found.path.count >= ChainNameSteps &&
                       found.path.steps[1].selector == PathSelector::Index &&
                       field.StartsWith(ChainRowsPath, StringComparison::CaseSensitive) &&
                       field.Data()[ChainRowsPath.ByteCount()] == '[';
    if (isRow) {
        const usize index = found.path.steps[1].index;
        auto chain = RowChain(index);
        if (!chain) {
            return Located::Failure(chain.Error());
        }

        auto count = RowCount();
        if (!count || index >= count.Value()) {
            return count ? Located::Success(false) : Located::Failure(count.Error());
        }

        // 줄에 사슬이 없는 목록은 사슬의 줄이 아니다.
        out.isRow = chain.Value().HasValue();
        if (out.isRow) {
            out.chain = chain.Value().Value();
            auto first = FindRow(out.chain);
            if (!first) {
                return Located::Failure(first.Error());
            }

            out.isRead = out.chain != Name{} && first.Value() == index;
            StringView row;
            (void)field.Split("].", row, field);
        }
    }

    auto assigned = out.field.TryAssign(field);
    return assigned ? Located::Success(true) : Located::Failure(assigned.Error());
}

Result<bool> RetargetStepCopy::IsDrivable(const Place& place,
                                          const reflection_text::TextPath& found) noexcept {
    using Drivable = Result<bool>;
    if (!place.isRow && place.field.View() == EnabledField) {
        return Drivable::Success(true);
    }

    for (const StringView listed : place.isRow ? drivable_.row : drivable_.step) {
        const StringView field = place.field.View();
        if (field == listed) {
            return Drivable::Success(true);
        }

        // 벡터의 성분이다. 회전의 성분은 하나만 바꾸면 회전이 아니게 된다.
        const usize owner = listed.ByteCount();
        if (field.StartsWith(listed, StringComparison::CaseSensitive) &&
            field.Data()[owner] == '.' && found.path.count > 1) {
            reflection_text::TextPath whole = found;
            whole.path.count = found.path.count - 1;
            auto described =
                reflection_text::DescribeTextPath(type_, whole.path.View(), whole.slot);
            if (!described) {
                return Drivable::Failure(described.Error());
            }

            return Drivable::Success(SlotKind(whole.slot) == RetargetGameValueKind::Vector);
        }
    }

    return Drivable::Success(false);
}

Result<RetargetStepCopy::Problem>
RetargetStepCopy::CheckSource(const RetargetOverride& change,
                              const reflection_text::TextPath& found, const Place& place,
                              RetargetGameValueKind& kind) noexcept {
    using Checked = Result<Problem>;
    auto drivable = IsDrivable(place, found);
    if (!drivable) {
        return Checked::Failure(drivable.Error());
    }

    const Optional<RetargetGameValueKind> slot = SlotKind(found.slot);
    if (!drivable.Value() || !slot.HasValue()) {
        return Checked::Success(Problem::UndrivableField);
    }

    kind = slot.Value();
    const bool isWhole =
        kind == RetargetGameValueKind::Vector || kind == RetargetGameValueKind::Rotation;
    if (change.curve != Name{} && isWhole) {
        return Checked::Success(Problem::MismatchedCurve);
    }

    if (change.gameValue == Name{}) {
        return Checked::Success(Problem::None);
    }

    // 같은 이름이 둘이면 앞의 것이다.
    for (const RetargetGameValueInfo& info : gameValues_) {
        if (info.name == change.gameValue) {
            return Checked::Success(info.kind == kind ? Problem::None
                                                      : Problem::MismatchedGameValue);
        }
    }

    return Checked::Success(Problem::UnknownGameValue);
}

Result<void> RetargetStepCopy::AddDrivers(const RetargetOverride& change, const Place& place,
                                          RetargetGameValueKind kind) noexcept {
    RetargetDrivenSource source{change.curve, change.gameValue, kind};
    if (!place.isRow && place.field.View() == EnabledField) {
        drivers_.enabled = source;
        return Result<void>::Success();
    }

    if (auto removed = RemoveDrivers(place); !removed) {
        return removed;
    }

    constexpr StringView Components[] = {".x", ".y", ".z", ".w"};
    static_assert(sizeof(Components) / sizeof(Components[0]) == RetargetGameValue::MaxComponents);
    const usize count = kind == RetargetGameValueKind::Vector     ? 3
                        : kind == RetargetGameValueKind::Rotation ? RetargetGameValue::MaxComponents
                                                                  : 1;
    for (usize component = 0; component < count; ++component) {
        const StringView part = count > 1 ? Components[component] : StringView();
        StringBuilder<OverridePathBytes> field(allocator_);
        field.Append(place.field.View());
        field.Append(part);
        if (auto written = field.Status(); !written) {
            return written;
        }

        RetargetDrivenField driven(allocator_);
        driven.chain = place.chain;
        driven.source = source;
        driven.source.component = static_cast<uint32>(component);
        if (auto assigned = driven.field.TryAssign(field.View()); !assigned) {
            return assigned;
        }

        if (auto added = drivers_.fields.TryPushBack(Move(driven)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> RetargetStepCopy::RemoveDrivers(const Place& place) noexcept {
    if (!place.isRow && place.field.View() == EnabledField) {
        drivers_.enabled = {};
        return Result<void>::Success();
    }

    for (usize index = drivers_.fields.Size(); index > 0; --index) {
        const RetargetDrivenField& driven = drivers_.fields[index - 1];
        StringView field = driven.field.View();
        bool isSame = retarget_detail::IsInField(field, place.field.View());
        if (driven.source.kind == RetargetGameValueKind::Rotation) {
            field = field.SliceBytes(0, field.ByteCount() - ComponentBytes);
            isSame = isSame || retarget_detail::IsInField(place.field.View(), field);
        }

        if (driven.chain != place.chain || !isSame) {
            continue;
        }

        if (auto removed = drivers_.fields.TryRemoveAt(index - 1, 1); !removed) {
            return removed;
        }
    }

    return Result<void>::Success();
}

Result<Optional<Name>> RetargetStepCopy::RowChain(usize index) noexcept {
    using Read = Result<Optional<Name>>;
    StringBuilder<OverridePathBytes> text(allocator_);
    text.AppendFormat("{}[{}].chain", ChainRowsPath, index);
    PropertyPathBuffer path;
    if (!ParsePropertyPath(type_, text.View(), path)) {
        return Read::Success({});
    }

    FieldValue value(allocator_);
    if (auto read = PathRead(transaction_.Registry(), transaction_.Access(),
                             PathTarget::Staged(transaction_, copy_), path.View(), value);
        !read) {
        return IsCopyFailure(read.Error()) ? Read::Failure(read.Error()) : Read::Success({});
    }

    return Read::Success(value.kind == ValueKind::Name ? Optional<Name>(value.name)
                                                       : Optional<Name>());
}

Result<usize> RetargetStepCopy::RowCount() noexcept {
    using Counted = Result<usize>;
    PropertyPathBuffer path;
    if (!ParsePropertyPath(type_, ChainRowsPath, path)) {
        return Counted::Success(0);
    }

    auto count = PathCount(transaction_.Registry(), transaction_.Access(),
                           PathTarget::Staged(transaction_, copy_), path.View());
    return !count && !IsCopyFailure(count.Error()) ? Counted::Success(0) : Move(count);
}

Result<usize> RetargetStepCopy::FindRow(Name chain) noexcept {
    using Found = Result<usize>;
    auto count = RowCount();
    if (!count) {
        return count;
    }

    for (usize index = 0; index < count.Value(); ++index) {
        auto listed = RowChain(index);
        if (!listed) {
            return Found::Failure(listed.Error());
        }

        if (listed.Value().HasValue() && listed.Value().Value() == chain) {
            return Found::Success(index);
        }
    }

    return Found::Success(IndexNone);
}

} // namespace rocks
