#include <ScriptRuntime/ScriptHost.h>

#include "ScriptTagValues.h"

#include <Base/NumericLimits.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Text/StringBuilder.h>
#include <Object/FunctionCall.h>
#include <Object/ObjectRegistry.h>
#include <Object/PathTarget.h>
#include <Object/PropertyPath.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/TypeRegistry.h>
#include <SparksVm/Vm.h>
#include <SparksVm/VmBuffer.h>
#include <Tags/Tag.generated.h>
#include <Tags/TagDictionary.h>
#include <Tags/TagValues.h>

// ScriptHost의 엔진 태그 값 변환이다(Docs/Design/ScriptRuntime/18-EI5a.ko.md 22.5절 EI5a2): 엔진
// tags::Tag(저장 id Guid)·tags::TagSet ↔ VM `Tag?`(있음 표지·이름 번호)·`TagSet`(명시 태그 번호
// 오름차순 버퍼). 엔진 값은 경로로 읽고 쓴다(필드·native 인자·결과 칸이 같은 길).
namespace rocks {

namespace script_tags {

TagValueKind TagValueOf(const ValueType& type) noexcept {
    if (type.kind != ValueKind::Struct) {
        return TagValueKind::None;
    }

    if (type.type == TypeIdOf<tags::Tag>()) {
        return TagValueKind::Tag;
    }

    return type.type == TypeIdOf<tags::TagSet>() ? TagValueKind::TagSet : TagValueKind::None;
}

StringView MemberLabel(Guid field, Span<char> storage) noexcept {
    FixedStringBuilder label{storage};
    // 잘림 모드라 실패해도 앞부분은 남는다(로그 이름일 뿐이다).
    static_cast<void>(label.TryAppendFormat("struct member {}", field));
    return label.View();
}

} // namespace script_tags

namespace {

constexpr LogCategory LogScriptHostTagValues{"ScriptHost"};
constexpr const char* NoTagDictionary = "no tag dictionary is bound to the script runtime";

// 저장 struct의 멤버 이름이다(Tags/Tag.h).
constexpr StringView TagIdMember = "id";
constexpr StringView TagSetTagsMember = "tags";

// 경로 뒤에 붙이는 멤버 단계 수다(TagSet 원소 + Tag::id).
constexpr usize TagMemberSteps = 2;

uint64 NumberOfTag(tags::TagId tag) noexcept {
    return ScriptTagNumberBase + tag.value;
}

// VM 번호의 TagId다(Tag 범위가 아니거나 사전에 없으면 0).
tags::TagId TagIdOfNumber(const tags::TagDictionary& dictionary, uint64 number) noexcept {
    if (number <= ScriptTagNumberBase ||
        number - ScriptTagNumberBase > NumericLimits<uint32>::Max()) {
        return tags::TagId{};
    }

    const tags::TagId tag{static_cast<uint32>(number - ScriptTagNumberBase)};
    return dictionary.Contains(tag) ? tag : tags::TagId{};
}

// 저장 id의 Tag 값이다.
tags::Tag StoredTag(Guid id) noexcept {
    tags::Tag tag;
    tag.id = id;
    return tag;
}

// fields에서 이름이 name인 필드의 FieldId다(없으면 빈 Guid).
Guid FieldIdNamed(Span<const FieldSchema> fields, StringView name) noexcept {
    for (const FieldSchema& field : fields) {
        if (StringView(field.name.Data(), field.name.Size()) == name) {
            return field.id;
        }
    }

    return Guid{};
}

} // namespace

Result<void> ScriptHost::PrepareTagValues(const char*& why) noexcept {
    if (tags_ == nullptr) {
        why = NoTagDictionary;
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    if (!(tagIdField_ == Guid{}) && !(tagSetTagsField_ == Guid{})) {
        return Result<void>::Success();
    }

    TypeRegistry& types = registry_->Types();
    auto tag = types.AcquireValueType(TypeIdOf<tags::Tag>(), TypeKind::Struct);
    auto set = types.AcquireValueType(TypeIdOf<tags::TagSet>(), TypeKind::Struct);
    if (!tag || !set) {
        why = "the tag value types (rocks::tags::Tag, TagSet) are not registered";
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const Guid id = FieldIdNamed(tag.Value().Schema().fields, TagIdMember);
    const Guid list = FieldIdNamed(set.Value().Schema().fields, TagSetTagsMember);
    if (id == Guid{} || list == Guid{}) {
        why = "the registered tag value types lack their members";
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    tagIdField_ = id;
    tagSetTagsField_ = list;
    return Result<void>::Success();
}

void ScriptHost::TagSlotsOf(Guid id, StringView member, uint64* slots) const noexcept {
    slots[0] = 0;
    slots[1] = 0;
    if (id == Guid{}) {
        return;
    }

    const tags::TagId tag = tags::Resolve(*tags_, StoredTag(id));
    if (!tag.IsValid()) {
        // 지운 태그·다른 프로젝트의 데이터다 — 없음으로 읽되 알린다(스크립트가 다시 쓰면 사라진다).
        Log::Warning(LogScriptHostTagValues,
                     "Engine member '{Member}' holds the unknown tag id {Id}; the script reads no "
                     "tag",
                     member, id);
        return;
    }

    slots[0] = 1;
    slots[1] = NumberOfTag(tag);
}

uint64 ScriptHost::TagNumberOf(Guid id) const noexcept {
    if (id == Guid{}) {
        return 0;
    }

    const tags::TagId tag = tags::Resolve(*tags_, StoredTag(id));
    return tag.IsValid() ? NumberOfTag(tag) : 0;
}

Result<sparks::VmBuffer*> ScriptHost::TagSetOf(sparks::VmExecution& execution, Span<const Guid> ids,
                                               StringView member) noexcept {
    using Out = Result<sparks::VmBuffer*>;
    Array<uint64> numbers(*allocator_);
    if (auto made = TagNumbersOf(ids, member, numbers); !made) {
        return Out::Failure(made.Error());
    }

    if (numbers.IsEmpty()) {
        return Out::Success(nullptr);
    }

    return execution.NewTagSet(numbers.View());
}

Result<void> ScriptHost::TagNumbersOf(Span<const Guid> ids, StringView member,
                                      Array<uint64>& numbers) noexcept {
    numbers.Clear();
    if (auto reserved = numbers.TryReserve(ids.Size()); !reserved) {
        return reserved;
    }

    usize dropped = 0;
    for (const Guid& id : ids) {
        const tags::TagId tag = tags::Resolve(*tags_, StoredTag(id));
        if (!tag.IsValid()) {
            ++dropped;
            continue;
        }

        static_cast<void>(numbers.TryPushBack(NumberOfTag(tag))); // 예약 안
    }

    if (dropped != 0) {
        Log::Warning(LogScriptHostTagValues,
                     "Engine member '{Member}' holds {Count} empty or unknown tag ids; the script "
                     "set leaves them out",
                     member, dropped);
    }

    numbers.Sort();
    usize kept = 0;
    for (usize index = 0; index < numbers.Size(); ++index) {
        if (kept == 0 || numbers[kept - 1] != numbers[index]) {
            numbers[kept++] = numbers[index];
        }
    }

    // 끝 구간 제거는 실패하지 않는다(범위 안).
    static_cast<void>(numbers.TryRemoveAt(kept, numbers.Size() - kept));
    return Result<void>::Success();
}

bool ScriptHost::GuidOfTagSlots(const uint64* slots, StringView member, Guid& out) const noexcept {
    if (slots[0] == 0) {
        out = Guid{};
        return true;
    }

    const tags::TagId tag = TagIdOfNumber(*tags_, slots[1]);
    if (slots[0] != 1 || !tag.IsValid()) {
        Log::Error(LogScriptHostTagValues,
                   "Script value for engine member '{Member}' is not a tag of the bound dictionary",
                   member);
        return false;
    }

    out = tags::FromTagId(*tags_, tag).id;
    return true;
}

Result<void> ScriptHost::GuidsOfTagSet(const sparks::VmBuffer* buffer, StringView member,
                                       Array<Guid>& out) noexcept {
    out.Clear();
    if (buffer != nullptr && buffer->kind != sparks::VmBufferKind::TagSet) {
        Log::Error(LogScriptHostTagValues,
                   "Script value for engine member '{Member}' is not a TagSet buffer", member);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const Span<const uint64> numbers = sparks::VmTagSetTags(buffer);
    if (auto reserved = out.TryReserve(numbers.Size()); !reserved) {
        return reserved;
    }

    for (const uint64 number : numbers) {
        const tags::TagId tag = TagIdOfNumber(*tags_, number);
        if (!tag.IsValid()) {
            Log::Error(LogScriptHostTagValues,
                       "Script TagSet for engine member '{Member}' holds a tag outside the bound "
                       "dictionary",
                       member);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        static_cast<void>(out.TryPushBack(tags::FromTagId(*tags_, tag).id)); // 예약 안
    }

    return Result<void>::Success();
}

Result<Guid> ScriptHost::ReadTagAt(const PathTarget& source, PathStep* steps,
                                   usize count) noexcept {
    if (count + 1 > MaxPropertyPathSteps) {
        return Result<Guid>::Failure(ErrorCode::CapacityExceeded);
    }

    steps[count] = PathStep{tagIdField_};
    FieldValue value(*allocator_);
    auto read = PathRead(*registry_, access_, source,
                         PropertyPath{Span<const PathStep>(steps, count + 1)}, value);
    if (!read) {
        return Result<Guid>::Failure(read.Error());
    }

    if (value.kind != ValueKind::Guid) {
        return Result<Guid>::Failure(ErrorCode::TypeMismatch);
    }

    return Result<Guid>::Success(value.guid);
}

Result<void> ScriptHost::ReadTagSetAt(const PathTarget& source, PathStep* steps, usize count,
                                      Array<Guid>& out) noexcept {
    out.Clear();
    if (count + TagMemberSteps > MaxPropertyPathSteps) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    steps[count] = PathStep{tagSetTagsField_};
    auto size = PathCount(*registry_, access_, source,
                          PropertyPath{Span<const PathStep>(steps, count + 1)});
    if (!size) {
        return Result<void>::Failure(size.Error());
    }

    if (auto reserved = out.TryReserve(size.Value()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < size.Value(); ++index) {
        steps[count] = PathStep{tagSetTagsField_, static_cast<uint32>(index), PathSelector::Index};
        auto id = ReadTagAt(source, steps, count + 1);
        if (!id) {
            return Result<void>::Failure(id.Error());
        }

        static_cast<void>(out.TryPushBack(id.Value())); // 예약 안
    }

    return Result<void>::Success();
}

Result<void> ScriptHost::WriteTagAt(const PathTarget& target, PathStep* steps, usize count,
                                    Guid id) noexcept {
    if (count + 1 > MaxPropertyPathSteps) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    steps[count] = PathStep{tagIdField_};
    FieldValue value(*allocator_);
    value.kind = ValueKind::Guid;
    value.guid = id;
    return PathWrite(*registry_, access_, target,
                     PropertyPath{Span<const PathStep>(steps, count + 1)}, value);
}

Result<void> ScriptHost::WriteTagSetAt(const PathTarget& target, PathStep* steps, usize count,
                                       Span<const Guid> ids) noexcept {
    if (count + TagMemberSteps > MaxPropertyPathSteps) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    // 배열을 비운 뒤 원소마다 기본 원소를 넣고 id를 쓴다(struct 원소 — 컨테이너 필드와 같다).
    steps[count] = PathStep{tagSetTagsField_};
    if (auto cleared = PathClear(*registry_, access_, target,
                                 PropertyPath{Span<const PathStep>(steps, count + 1)});
        !cleared) {
        return cleared;
    }

    for (usize index = 0; index < ids.Size(); ++index) {
        steps[count] = PathStep{tagSetTagsField_, static_cast<uint32>(index), PathSelector::Index};
        if (auto inserted =
                PathInsertElement(*registry_, access_, target,
                                  PropertyPath{Span<const PathStep>(steps, count + 1)}, nullptr);
            !inserted) {
            return inserted;
        }

        if (auto written = WriteTagAt(target, steps, count + 1, ids[index]); !written) {
            return written;
        }
    }

    return Result<void>::Success();
}

Result<void> ScriptHost::ReadTagElement(const PathTarget& source, PropertyPath path,
                                        uint64& slot) noexcept {
    if (path.steps.Size() + 1 > MaxPropertyPathSteps) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    PathStep steps[MaxPropertyPathSteps];
    for (usize index = 0; index < path.steps.Size(); ++index) {
        steps[index] = path.steps[index];
    }

    steps[path.steps.Size()] = PathStep{tagIdField_};
    FieldValue value(*allocator_);
    if (auto read = PathRead(
            *registry_, access_, source,
            PropertyPath{Span<const PathStep>(steps, path.steps.Size() + 1), path.keys}, value);
        !read) {
        return read;
    }

    const tags::TagId tag = value.kind == ValueKind::Guid
                                ? tags::Resolve(*tags_, StoredTag(value.guid))
                                : tags::TagId{};
    if (!tag.IsValid()) {
        // 원소 `Tag`에는 없음이 없다(22.5절 a2-D3 — Hidden enum 값과 같은 결정).
        Log::Error(LogScriptHostTagValues,
                   "An engine tag element holds the empty or unknown tag id {Id}; a Sparks Tag "
                   "element cannot hold it",
                   value.guid);
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    slot = NumberOfTag(tag);
    return Result<void>::Success();
}

Result<void> ScriptHost::WriteTagElement(const PathTarget& target, PropertyPath path,
                                         uint64 slot) noexcept {
    const tags::TagId tag = TagIdOfNumber(*tags_, slot);
    if (!tag.IsValid()) {
        Log::Error(LogScriptHostTagValues,
                   "Script Tag element is not a tag of the bound dictionary");
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    if (path.steps.Size() + 1 > MaxPropertyPathSteps) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    PathStep steps[MaxPropertyPathSteps];
    for (usize index = 0; index < path.steps.Size(); ++index) {
        steps[index] = path.steps[index];
    }

    steps[path.steps.Size()] = PathStep{tagIdField_};
    FieldValue value(*allocator_);
    value.kind = ValueKind::Guid;
    value.guid = tags::FromTagId(*tags_, tag).id;
    return PathWrite(*registry_, access_, target,
                     PropertyPath{Span<const PathStep>(steps, path.steps.Size() + 1), path.keys},
                     value);
}

sparks::VmFaultKind ScriptHost::GetTagField(sparks::VmHostCall& call, const Binding& binding,
                                            ObjectHandle object) noexcept {
    PathStep steps[MaxPropertyPathSteps];
    steps[0] = PathStep{binding.member};
    if (binding.tagValue == static_cast<uint8>(script_tags::TagValueKind::Tag)) {
        auto id = ReadTagAt(object, steps, 1);
        if (!id) {
            return Fault(call, binding, "read the field", id.Error());
        }

        if (call.Scalars().Size() < script_tags::TagSlots) {
            return Fault(call, binding, "convert the field value", ErrorCode::InvalidArgument);
        }

        TagSlotsOf(id.Value(), binding.name, call.Scalars().Data());
        return sparks::VmFaultKind::None;
    }

    Array<Guid> ids(*allocator_);
    if (auto read = ReadTagSetAt(object, steps, 1, ids); !read) {
        return Fault(call, binding, "read the field", read.Error());
    }

    auto made = TagSetOf(call.Execution(), ids.View(), binding.name);
    if (!made) {
        call.Fail(made.Error());
        return sparks::VmFaultKind::None;
    }

    return call.PutBuffer(0, made.Value()) ? sparks::VmFaultKind::None
                                           : sparks::VmFaultKind::ContractViolation;
}

sparks::VmFaultKind ScriptHost::WriteTagField(sparks::VmHostCall& call, const Binding& binding,
                                              const PathTarget& target) noexcept {
    const bool single = binding.tagValue == static_cast<uint8>(script_tags::TagValueKind::Tag);
    Guid singleId{};
    Array<Guid> ids(*allocator_);
    if (single) {
        if (call.Scalars().Size() < script_tags::TagSlots ||
            !GuidOfTagSlots(call.Scalars().Data(), binding.name, singleId)) {
            return Fault(call, binding, "convert a script value", ErrorCode::InvalidArgument);
        }
    } else {
        if (call.Buffers().Size() < 1) {
            return Fault(call, binding, "read the script value window", ErrorCode::InvalidArgument);
        }

        if (auto converted = GuidsOfTagSet(call.Buffers()[0], binding.name, ids); !converted) {
            return Fault(call, binding, "convert a script value", converted.Error());
        }
    }

    const Span<const Guid> value = single ? Span<const Guid>(&singleId, 1) : ids.View();
    auto kind = FieldWriteKind(target, binding.member);
    if (!kind) {
        return Fault(call, binding, "write the field", kind.Error());
    }

    // 일반 필드는 같은 값이면 쓰지 않는다(통지 없음 — 수학 미러와 같은 규칙). setter·getter 필드와
    // staged 객체는 늘 쓴다.
    if (kind.Value() == 0 && target.GetKind() == PathTarget::Kind::Object) {
        PathStep steps[MaxPropertyPathSteps];
        steps[0] = PathStep{binding.member};
        bool same = false;
        if (single) {
            auto current = ReadTagAt(target, steps, 1);
            same = current && current.Value() == singleId;
        } else {
            Array<Guid> current(*allocator_);
            same = ReadTagSetAt(target, steps, 1, current) && current.Size() == ids.Size();
            for (usize index = 0; same && index < ids.Size(); ++index) {
                same = current[index] == ids[index];
            }
        }

        if (same) {
            return sparks::VmFaultKind::None;
        }
    }

    AggregateSource source;
    source.tagWrite = binding.tagValue;
    source.tags = value;
    return CommitAggregate(call, binding, target, (kind.Value() & SetterField) != 0, source);
}

sparks::VmFaultKind ScriptHost::SetTagArgument(sparks::VmHostCall& call, const Binding& binding,
                                               FunctionCall& invocation, usize index,
                                               WindowCursor& cursor) noexcept {
    const ValueType& type = invocation.Function().Schema().parameters[index].value;
    const script_tags::TagValueKind kind = script_tags::TagValueOf(type);
    Guid single{};
    Array<Guid> ids(*allocator_);
    if (kind == script_tags::TagValueKind::Tag) {
        if (cursor.scalar > call.Scalars().Size() ||
            call.Scalars().Size() - cursor.scalar < script_tags::TagSlots) {
            return Fault(call, binding, "read the script value window", ErrorCode::InvalidArgument);
        }

        if (!GuidOfTagSlots(call.Scalars().Data() + cursor.scalar, binding.name, single)) {
            return Fault(call, binding, "convert a script value", ErrorCode::InvalidArgument);
        }

        cursor.scalar += script_tags::TagSlots;
    } else {
        if (cursor.buf >= call.Buffers().Size()) {
            return Fault(call, binding, "read the script value window", ErrorCode::InvalidArgument);
        }

        if (auto converted = GuidsOfTagSet(call.Buffers()[cursor.buf++], binding.name, ids);
            !converted) {
            return Fault(call, binding, "convert a script value", converted.Error());
        }
    }

    auto lease = registry_->Types().AcquireValueType(type.type, TypeKind::Struct);
    if (!lease) {
        return Fault(call, binding, "acquire a tag argument type", lease.Error());
    }

    void* slot = invocation.StructArgument(index, lease.Value());
    if (slot == nullptr) {
        return Fault(call, binding, "set an argument", ErrorCode::TypeMismatch);
    }

    // 칸은 Prepare가 기본값(빈 Tag·빈 집합)으로 만들어 두었다.
    const PathTarget target =
        PathTarget::Value(lease.Value(), lease.Value().Struct(), slot, *allocator_);
    PathStep steps[MaxPropertyPathSteps];
    auto written = kind == script_tags::TagValueKind::Tag
                       ? WriteTagAt(target, steps, 0, single)
                       : WriteTagSetAt(target, steps, 0, ids.View());
    if (!written) {
        return Fault(call, binding, "set an argument", written.Error());
    }

    return sparks::VmFaultKind::None;
}

sparks::VmFaultKind ScriptHost::WriteTagResult(sparks::VmHostCall& call, const Binding& binding,
                                               const FunctionCall& invocation) noexcept {
    const ValueType& type = invocation.Function().Schema().result.value;
    auto lease = registry_->Types().AcquireValueType(type.type, TypeKind::Struct);
    const void* slot = lease ? invocation.StructResult(lease.Value()) : nullptr;
    if (slot == nullptr) {
        return Fault(call, binding, "read the result", ErrorCode::TypeMismatch);
    }

    // 결과 칸은 읽기만 한다(경로 읽기 — PathTarget::Value는 쓰기 가능한 주소를 받는다).
    const PathTarget source = PathTarget::Value(lease.Value(), lease.Value().Struct(),
                                                const_cast<void*>(slot), *allocator_);
    PathStep steps[MaxPropertyPathSteps];
    if (script_tags::TagValueOf(type) == script_tags::TagValueKind::Tag) {
        auto id = ReadTagAt(source, steps, 0);
        if (!id) {
            return Fault(call, binding, "read the result", id.Error());
        }

        if (call.Scalars().Size() < script_tags::TagSlots) {
            return Fault(call, binding, "convert the result", ErrorCode::InvalidArgument);
        }

        TagSlotsOf(id.Value(), binding.name, call.Scalars().Data());
        return sparks::VmFaultKind::None;
    }

    Array<Guid> ids(*allocator_);
    if (auto read = ReadTagSetAt(source, steps, 0, ids); !read) {
        return Fault(call, binding, "read the result", read.Error());
    }

    auto made = TagSetOf(call.Execution(), ids.View(), binding.name);
    if (!made) {
        call.Fail(made.Error());
        return sparks::VmFaultKind::None;
    }

    return call.PutBuffer(0, made.Value()) ? sparks::VmFaultKind::None
                                           : sparks::VmFaultKind::ContractViolation;
}

} // namespace rocks
