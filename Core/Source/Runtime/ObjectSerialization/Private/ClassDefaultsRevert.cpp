#include "GraphInternal.h"
#include "RevertValue.h"

#include <Base/Compiler.h>

#include <Core/Text/NamePool.h>
#include <Object/ClassRef.h>
#include <Object/DetachedPath.h>
#include <Object/FieldValueParse.h>
#include <Object/NameField.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <ObjectSerialization/ClassDefaults.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <Platform/Memory.h>
#include <Serialization/OptionalWire.h>
#include <Serialization/Record.h>

// 클래스 기본값으로 되돌리기다(Docs/Design/RuntimeClassMetadata.ko.md 'A5b2 decode 명세'). 레코드의
// 그 경로 payload를 연산으로 재생한다: 사전 단계(PlanRevert)가 연산 목록을 만들고 검사한 뒤
// (ReadOnly·경로·범위 — 어떤 쓰기보다 먼저) 적용 단계(ApplyRevert)가 쓴다. 단일 값은 경로 쓰기
// API로, 컨테이너 값은 payload를 통째로 읽어(RevertValue.h) 쓴다. 값은 binary로 해석한다(텍스트
// 왕복 없음 — NaN payload·-0.0이 비트 그대로).
namespace rocks {
namespace {

using namespace graph_detail;

// 재생 전용 decode 문맥이다(복원 2단계처럼 기록하지 않음, hook 없음). 1단계 기록을 꺼내는 대신
// ClassRef는 대상 TypeRegistry로, Name은 대상 Registry 풀로 바로 판정한다(교차 검증 필수 1 — 한
// 번에 해석). 단일 값과 key 단위의 Map 값만 이 문맥으로 해석한다(struct·Optional<struct>는 재생이
// Record를 직접 열고, 컨테이너 통째는 RevertValue.cpp가 읽는다). 참조 번호는 resolver로 푼다(없으면
// 0만 받는다 — 클래스 기본값).
class RevertDecodeContext final : public FieldDecodeContext {
public:
    RevertDecodeContext(Allocator& allocator, TypeRegistry& types, NamePool* names, TypeId type,
                        RevertReferenceResolver resolve = nullptr, void* user = nullptr) noexcept
        : FieldDecodeContext(FieldDecodePolicy{}, nullptr, ReferenceWire), allocator_(allocator),
          types_(types), names_(names), resolve_(resolve), user_(user) {
        SetObject(type, 0);
        SetRecording(false);
    }

    Result<RecordScope> OpenRecord(const FieldView&, TypeId, uint32, uint32) noexcept override {
        return Result<RecordScope>::Failure(ErrorCode::Unsupported);
    }

    Result<RecordScope> OpenMigratedRecord(Span<const uint8>, TypeId, uint32) noexcept override {
        return Result<RecordScope>::Failure(ErrorCode::Unsupported);
    }

    Result<RecordListReader> OpenRecordList(const FieldView&, TypeId) noexcept override {
        return Result<RecordListReader>::Failure(ErrorCode::Unsupported);
    }

    Result<RecordScope> OpenListItem(RecordListReader&, usize) noexcept override {
        return Result<RecordScope>::Failure(ErrorCode::Unsupported);
    }

    Result<Span<const uint8>> MigrateStruct(TypeId, uint32, uint32,
                                            Span<const uint8>) noexcept override {
        return Result<Span<const uint8>>::Failure(ErrorCode::Unsupported);
    }

    // 참조 번호 0은 null, 그 밖은 resolver가 푼다(클래스 기본값 레코드는 0만 — A5a).
    Result<DecodedReference> ReadReference(ArchiveReader& reader,
                                           const ReferenceExpectation&) noexcept override {
        return ReadNumber(reader);
    }

    Result<DecodedReference> ReadWeakReference(ArchiveReader& reader,
                                               const ReferenceExpectation&) noexcept override {
        return ReadNumber(reader);
    }

    // Name은 대상 풀에 바로 intern한다(None은 기본 Name, 풀이 없으면 그 밖은 Unsupported).
    Result<Name> TakeName(StringView text) noexcept override {
        if (IsNoneNameText(text)) {
            return Result<Name>::Success(Name{});
        }

        if (names_ == nullptr) {
            return Result<Name>::Failure(ErrorCode::Unsupported);
        }

        return names_->TryIntern(text);
    }

    // ClassRef는 지금 등록에서 다시 판정한다(레코드를 만든 뒤 해제·재등록이 있을 수 있다): 등록된
    // 클래스이고 스키마 Base의 파생이어야 한다(경로 쓰기도 같은 판정을 한다).
    Result<TypeId> TakeClassReference(TypeId stored) noexcept override {
        const FieldCodecFrame* frame = Current();
        if (frame == nullptr || frame->field == nullptr) {
            return Result<TypeId>::Failure(ErrorCode::InvalidArgument);
        }

        const FieldSchema& field = *frame->field;
        const TypeId base =
            field.value.kind == ValueKind::Optional ? field.element.type : field.value.type;
        auto checked = detail::CheckClassReferenceLease(types_.Acquire(stored), base, nullptr);
        if (!checked) {
            return Result<TypeId>::Failure(checked.Error());
        }

        return Result<TypeId>::Success(stored);
    }

    Result<void> Spend(uint64) noexcept override {
        return Result<void>::Success();
    }

    Result<void> ReserveApply(uint64) noexcept override {
        return Result<void>::Success();
    }

    Allocator& Scratch() noexcept override {
        return allocator_;
    }

    Allocator& ObservationScratch() noexcept override {
        return allocator_;
    }

    Result<void> AddFields(usize) noexcept override {
        return Result<void>::Success();
    }

    Result<void> AddElements(usize) noexcept override {
        return Result<void>::Success();
    }

protected:
    // 단일 값 payload는 레코드 byte 안의 독립 범위다.
    Result<ArchiveReader> OpenTopLevelValue(const FieldView& field) noexcept override {
        return ArchiveReader::Create(field.payload, UnlimitedRecordLimits().archive);
    }

private:
    Result<DecodedReference> ReadNumber(ArchiveReader& reader) noexcept {
        auto local = reader.ReadU32();
        if (!local) {
            return Result<DecodedReference>::Failure(local.Error());
        }

        DecodedReference decoded;
        decoded.isNull = true;
        if (local.Value() == 0) {
            return Result<DecodedReference>::Success(decoded);
        }

        if (resolve_ == nullptr) {
            return Result<DecodedReference>::Failure(ErrorCode::InvalidArgument);
        }

        auto handle = resolve_(user_, local.Value());
        if (!handle) {
            return Result<DecodedReference>::Failure(handle.Error());
        }

        decoded.isNull = handle.Value().IsNull();
        decoded.handle = handle.Value();
        return Result<DecodedReference>::Success(decoded);
    }

    Allocator& allocator_;
    TypeRegistry& types_;
    NamePool* names_;
    RevertReferenceResolver resolve_;
    void* user_;
};

// 재생 위치 하나의 스키마 정보다.
struct RevertPosition {
    const FieldSchema* field = nullptr;
    TypeId declaringType{};
    const EnumSchema* enumeration = nullptr;
    StructView structure{};
    const EnumSchema* keyEnumeration = nullptr;
    uint32 flags = 0;
};

// 재생 중인 경로다(필드 단계 — 원소·key 단계는 연산을 만들 때 마지막 단계로만 붙인다).
struct RevertSteps {
    PathStep steps[MaxPropertyPathSteps]{};
    usize count = 0;
    // 상자에 담을 자리까지의 단계 수다(없으면 0 — RevertOperation::boxSteps).
    usize boxSteps = 0;
};

// 경로에 필드 단계 하나를 더한 사본이다(최대 단계 수를 넘으면 InvalidArgument — 등록이 깊이를
// 묶으므로 정상 입력에서는 일어나지 않는다).
Result<RevertSteps> ChildRevertSteps(const RevertSteps& path, Guid field) noexcept {
    if (path.count >= MaxPropertyPathSteps) {
        return Result<RevertSteps>::Failure(ErrorCode::InvalidArgument);
    }

    RevertSteps child = path;
    child.steps[child.count] = PathStep{field};
    ++child.count;
    return Result<RevertSteps>::Success(child);
}

// 여러 연산으로 나뉘는 Optional<struct>를 상자 하나에 모을 수 있는지다. 강한 참조나 복사할 수 없는
// 멤버를 담은 struct는 상자에 담지 못하므로 연산마다 쓴다.
bool BoxesOptionalStruct(StructView view) noexcept {
    return !view.ContainsStrongReference() && !view.ContainsReferenceArray() &&
           view.StructOps().copy != nullptr && view.StructOps().swap != nullptr;
}

// 경로의 마지막 단계(at)가 검증 hook 있는 struct 자리(struct·Optional<struct>)나 Optional<struct>면
// 상자 자리로 적는다(바깥 자리가 이미 있으면 그대로). hook 자리는 경로 실행기가 hook 상자를 정하는
// 규칙과 같다(원소·key 선택자는 struct 값에 붙지 않는다). Optional<struct>는 값 만들기만 게시되고
// 뒤의 멤버 쓰기가 실패해 반쯤 채운 값이 남지 않게 묶는다. 최상위 필드의 저장 방식이 정하는 자리는
// ResolveRevertPosition이 먼저 적는다.
void NoteRevertBox(RevertSteps& path, const RevertPosition& at) noexcept {
    const bool optional = at.field->value.kind == ValueKind::Optional;
    const ValueKind kind = optional ? at.field->element.kind : at.field->value.kind;
    if (path.boxSteps != 0 || kind != ValueKind::Struct || at.structure.IsEmpty()) {
        return;
    }

    if (at.structure.StructOps().validate || (optional && BoxesOptionalStruct(at.structure))) {
        path.boxSteps = path.count;
    }
}

// key 단위 재생이 받는 원소·key·값 종류인지다(단일 값 —
// struct·InstancedStruct·PropertyBag·Optional· 참조는 아니다, Docs/Design/Prefab 13.8.2절).
bool IsRevertibleElement(ValueKind kind) noexcept {
    switch (kind) {
    case ValueKind::Struct:
    case ValueKind::InstancedStruct:
    case ValueKind::PropertyBag:
    case ValueKind::Optional:
    case ValueKind::ObjectReference:
    case ValueKind::WeakObjectReference:
    case ValueKind::Opaque:
        return false;
    default:
        return true;
    }
}

// 계획 하나를 만드는 재생기다. type은 대상 객체의 타입이고 source는 컨테이너 값을 통째로 읽을 때
// 쓴다(RevertValue.h). inspect는 검사 모드다(CheckEditDefaults — ReadOnly도 읽고 컨테이너와 스키마
// 모르는 struct는 건너뛴다).
class RevertEmitter {
public:
    RevertEmitter(Allocator& allocator, RevertDecodeContext& context,
                  const RevertValueSource& source, const TypeLease& type, RevertPlan& plan,
                  bool inspect) noexcept
        : allocator_(allocator), context_(context), source_(source), type_(type), plan_(plan),
          inspect_(inspect) {
    }

    Result<void> Value(const RevertSteps& path, const RevertPosition& at, uint32 wire,
                       Span<const uint8> payload) noexcept;
    // key 단계로 끝나는 경로다(at은 컨테이너 필드, wire·payload는 기준 컨테이너 값).
    Result<void> Key(const RevertSteps& path, const RevertPosition& at, const PathKey& key,
                     uint32 wire, Span<const uint8> payload) noexcept;

private:
    Result<void> Members(const RevertSteps& path, StructView view, uint32 flags,
                         Span<const uint8> record) noexcept;
    // 컨테이너 값 통째다(연산 하나 — payload를 복사하고 쓰기 전에 전부 검증한다).
    Result<void> Whole(const RevertSteps& path, uint32 wire, Span<const uint8> payload) noexcept;
    // Map 값 하나(key 항목의 payload)를 그 위치의 값으로 해석한다.
    Result<void> ParseMapValue(const RevertPosition& at, Span<const uint8> payload,
                               FieldValue& out) noexcept;
    // 연산 하나를 더한다(경로 사본 + 마지막에 key 단계, 값은 옮긴다).
    Result<void> Append(RevertOperation::Kind kind, const RevertSteps& path, FieldValue* value,
                        const PathStep* last = nullptr, const PathKey* key = nullptr) noexcept;

    Allocator& allocator_;
    RevertDecodeContext& context_;
    const RevertValueSource& source_;
    const TypeLease& type_;
    RevertPlan& plan_;
    bool inspect_;
};

Result<void> RevertEmitter::Append(RevertOperation::Kind kind, const RevertSteps& path,
                                   FieldValue* value, const PathStep* last,
                                   const PathKey* key) noexcept {
    RevertOperation operation(allocator_);
    operation.kind = kind;
    for (usize index = 0; index < path.count; ++index) {
        operation.steps[index] = path.steps[index];
    }

    operation.stepCount = path.count;
    operation.boxSteps = path.boxSteps;
    // key 단계는 마지막 필드 단계를 바꾼다(단계 수를 늘리지 않는다).
    if (last != nullptr) {
        operation.steps[path.count - 1] = *last;
    }

    if (key != nullptr) {
        operation.keyed = true;
        operation.keyKind = key->kind;
        if (!operation.keyWire.TryAppend(key->wire)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    if (value != nullptr) {
        operation.value = Move(*value);
    }

    if (!plan_.operations.TryPushBack(Move(operation))) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

// struct Record(전체 envelope byte)의 스키마 멤버마다 재생한다. Editor 레코드·기준 단위 Record는
// Transient 말고 모든 멤버를 담는다.
Result<void> RevertEmitter::Members(const RevertSteps& path, StructView view, uint32 flags,
                                    Span<const uint8> record) noexcept {
    const TypeSchema& schema = view.Schema();
    auto reader = RecordReader::Open(allocator_, record, schema.id, schema.version, schema.version,
                                     UnlimitedRecordLimits());
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    for (usize index = 0; index < schema.fields.Size(); ++index) {
        const FieldSchema& member = schema.fields[index];
        if (HasFlag(member.flags, FieldFlags::Transient)) {
            continue;
        }

        auto found = reader.Value().Find(member.id);
        if (!found) {
            // Transient 말고 모든 멤버가 있어야 한다 — 없으면 레코드와 등록이 어긋났다.
            return Result<void>::Failure(found.Error());
        }

        auto child = ChildRevertSteps(path, member.id);
        if (!child) {
            return Result<void>::Failure(child.Error());
        }

        RevertPosition position;
        position.field = &member;
        position.declaringType = schema.id;
        position.enumeration = view.FieldEnum(index);
        position.structure = view.FieldStruct(index);
        position.keyEnumeration = view.FieldKeyEnum(index);
        position.flags = PropagateFieldFlags(flags, member.flags);
        NoteRevertBox(child.Value(), position);
        if (auto emitted =
                Value(child.Value(), position, found.Value().wireType, found.Value().payload);
            !emitted) {
            return emitted;
        }
    }

    return Result<void>::Success();
}

Result<void> RevertEmitter::Value(const RevertSteps& path, const RevertPosition& at, uint32 wire,
                                  Span<const uint8> payload) noexcept {
    const FieldSchema& field = *at.field;
    // ReadOnly 위치가 하나라도 있으면 되돌리기 전체를 거부한다(사전 단계 — 아무것도 쓰지 않는다).
    // 기본값 읽기(CheckEditDefaults)는 ReadOnly도 읽는다.
    if (!inspect_ && HasFlag(at.flags, FieldFlags::ReadOnly)) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    switch (field.value.kind) {
    case ValueKind::Struct:
        if (at.structure.IsEmpty()) {
            // 검사 모드(CheckEditDefaults)는 스키마를 모르는 값을 건너뛴다(볼 범위도 없다).
            return inspect_ ? Result<void>::Success()
                            : Result<void>::Failure(ErrorCode::Unsupported);
        }

        if (wire != static_cast<uint32>(WireType::Record)) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        // Atomic struct도 멤버마다 쓴다(모든 멤버를 쓰므로 결과는 통째 쓰기와 같다).
        return Members(path, at.structure, at.flags, payload);
    case ValueKind::Array:
    case ValueKind::StaticArray:
    case ValueKind::Set:
    case ValueKind::Map:
    case ValueKind::InstancedStruct:
    case ValueKind::PropertyBag:
        // 검사 모드는 컨테이너와 그 내용을 보지 않는다.
        return inspect_ ? Result<void>::Success() : Whole(path, wire, payload);
    case ValueKind::Optional:
        if (FieldIsAggregate(field)) {
            if (at.structure.IsEmpty()) {
                return Result<void>::Failure(ErrorCode::Unsupported);
            }

            auto archive = ArchiveReader::Create(payload, UnlimitedRecordLimits().archive);
            if (!archive) {
                return Result<void>::Failure(archive.Error());
            }

            auto optional = OptionalWireReader::Open(Move(archive.Value()), WireType::Record);
            if (!optional) {
                return Result<void>::Failure(optional.Error());
            }

            if (!optional.Value().IsSet()) {
                return Append(RevertOperation::Kind::ResetOptional, path, nullptr);
            }

            // set이면 기본 값을 만든 뒤(이미 set이어도 기본 값으로 바꾼다) 멤버를 쓴다.
            if (auto emplaced = Append(RevertOperation::Kind::EmplaceOptional, path, nullptr);
                !emplaced) {
                return emplaced;
            }

            return Members(path, at.structure, at.flags, optional.Value().RecordBytes());
        }

        break;
    default:
        break;
    }

    // 단일 값(bool·정수·실수·enum·String·Text·Name·Guid·AssetId·Digest·Soft·ClassRef·참조)·
    // bitfield·Optional 단일 값: 그 위치의 FieldScope로 FieldValue를 만든다.
    FieldScope scope(context_, field, at.declaringType, at.enumeration, at.structure,
                     FieldCodecFrame::NoIndex, at.keyEnumeration);
    FieldValue value(allocator_);
    if (auto parsed =
            detail::ParseFieldValue(FieldView{field.id, wire, payload}, context_, nullptr, &value);
        !parsed) {
        return parsed;
    }

    return Append(RevertOperation::Kind::Write, path, &value);
}

Result<void> RevertEmitter::Whole(const RevertSteps& path, uint32 wire,
                                  Span<const uint8> payload) noexcept {
    if (auto appended = Append(RevertOperation::Kind::DecodeValue, path, nullptr); !appended) {
        return appended;
    }

    RevertOperation& operation = plan_.operations.Last();
    operation.wire = wire;
    // 계획은 기준 Record보다 오래 살 수 있다.
    if (auto copied = operation.payload.TryAppend(payload); !copied) {
        return copied;
    }

    return PlanRevertValue(allocator_, source_, type_, operation);
}

Result<void> RevertEmitter::ParseMapValue(const RevertPosition& at, Span<const uint8> payload,
                                          FieldValue& out) noexcept {
    const FieldSchema& field = *at.field;
    FieldScope scope(context_, field, at.declaringType, at.enumeration, at.structure,
                     FieldCodecFrame::NoIndex, at.keyEnumeration);
    auto archive = ArchiveReader::Create(payload, UnlimitedRecordLimits().archive);
    if (!archive) {
        return Result<void>::Failure(archive.Error());
    }

    return detail::ParseValuePayload(archive.Value(), context_, field.element, nullptr, &out);
}

// key 종류다(Map은 key 형식, Set은 원소 형식 — PathKey).
ValueKind RevertKeyKind(const FieldSchema& field) noexcept {
    return field.value.kind == ValueKind::Map ? field.key.kind : field.element.kind;
}

// key 하나를 되돌릴 수 있는 Set·Map인지다(단일 값만 — 참조 원소·struct 값·ObjectRefMap은 필드
// 통째가 되돌리기 단위다).
bool IsRevertibleKeyed(const FieldSchema& field) noexcept {
    return field.value.kind == ValueKind::Set
               ? IsRevertibleElement(field.element.kind)
               : IsRevertibleElement(field.element.kind) && IsRevertibleElement(field.key.kind);
}

Result<void> RevertEmitter::Key(const RevertSteps& path, const RevertPosition& at,
                                const PathKey& key, uint32 wire,
                                Span<const uint8> payload) noexcept {
    const FieldSchema& field = *at.field;
    if (field.value.kind != ValueKind::Set && field.value.kind != ValueKind::Map) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (HasFlag(at.flags, FieldFlags::ReadOnly) || !IsRevertibleKeyed(field)) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (key.kind != RevertKeyKind(field)) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    const bool map = field.value.kind == ValueKind::Map;
    const WireType expected = map ? WireType::Map : WireType::Set;
    if (wire != static_cast<uint32>(expected)) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    KeyedEntries entries(allocator_);
    if (auto read = ReadKeyedEntries(wire, payload, entries); !read) {
        return read;
    }

    // key는 컨테이너와 같은 동등 규칙으로 찾는다(SamePathKey — Name은 대소문자 무시). 기준에 있으면
    // 기준 key byte로 넣는다: Name key는 대소문자 변형 항목이 남지 않게 먼저 지우고 넣는다(있는
    // key 교체는 key 텍스트를 바꾸지 않는다 — 그 항목은 Map·Set 끝으로 간다, key 단위라 순서는
    // override가 아니다).
    const PathStep last{field.id, 0, PathSelector::Key};
    for (const KeyedEntry& entry : entries.entries) {
        const PathKey baseline{key.kind, entry.key};
        if (!detail::SamePathKey(baseline, key)) {
            continue;
        }

        if (key.kind == ValueKind::Name) {
            if (auto erased = Append(RevertOperation::Kind::EraseKey, path, nullptr, &last, &key);
                !erased) {
                return erased;
            }
        }

        if (!map) {
            return Append(RevertOperation::Kind::InsertKey, path, nullptr, &last, &baseline);
        }

        FieldValue value(allocator_);
        if (auto parsed = ParseMapValue(at, entry.value, value); !parsed) {
            return parsed;
        }

        return Append(RevertOperation::Kind::Write, path, &value, &last, &baseline);
    }

    // 기준에 없는 key는 지운다.
    return Append(RevertOperation::Kind::EraseKey, path, nullptr, &last, &key);
}

// steps(필드 단계)의 끝 위치 스키마·유효 플래그(바깥 플래그 누적 — PropagateFieldFlags)를 찾는다.
// 중간 단계는 struct 값이어야 한다. 최상위 setter 필드면 throughSetter이고 ReadOnly를 막지 않는다
// (CN-D14). inspect도 ReadOnly를 지운다.
Result<void> ResolveRevertPosition(const TypeLease& type, Span<const PathStep> steps, bool inspect,
                                   RevertPosition& position, RevertSteps& out,
                                   bool& throughSetter) noexcept {
    StructView view{};
    uint32 flags = 0;
    throughSetter = false;
    for (usize step = 0; step < steps.Size(); ++step) {
        const bool top = step == 0;
        if (!top && (position.field->value.kind != ValueKind::Struct || view.IsEmpty())) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        const Guid id = steps[step].fieldId;
        const usize index = top ? type.FieldIndex(id) : view.FieldIndex(id);
        if (index == TypeLease::NoField) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        const TypeSchema& owner = top ? type.Schema() : view.Schema();
        const FieldSchema& field = owner.fields[index];
        flags = PropagateFieldFlags(flags, field.flags);
        if (top) {
            const RuntimeFieldOps* ops = type.FieldOps(index);
            throughSetter = ops && ops->setter;
            // 객체 밖 필드(XF-D7)와 setter 없는 getter 필드(CN-D25)는 경로 실행기가 최상위 값째로만
            // 상자에 분리하고 붙인다.
            if (ops && (ops->external || (ops->getter && !ops->setter))) {
                out.boxSteps = 1;
            }
        }

        if (throughSetter || inspect) {
            flags &= ~static_cast<uint32>(FieldFlags::ReadOnly);
        }

        position.field = &field;
        position.declaringType = owner.id;
        position.enumeration = top ? type.FieldEnum(index) : view.FieldEnum(index);
        position.structure = top ? type.FieldStruct(index) : view.FieldStruct(index);
        position.keyEnumeration = top ? type.FieldKeyEnum(index) : view.FieldKeyEnum(index);
        position.flags = flags;
        view = position.structure;
        out.steps[step] = PathStep{id};
        out.count = step + 1;
        NoteRevertBox(out, position);
    }

    return Result<void>::Success();
}

} // namespace

Result<void> PlanRevert(ObjectRegistry& registry, const ObjectAccessContext& access,
                        ObjectHandle object, const PropertyPathBuffer& path, Allocator& scratch,
                        RevertPlan& out, ClassDefaultsDiagnostic* diagnostic) noexcept {
    out.operations.Clear();
    out.object = object;
    if (path.count == 0 || path.count > MaxPropertyPathSteps) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 원소·key 단계는 기준 위치가 없다(A5a 경로 조회와 같다).
    for (usize index = 0; index < path.count; ++index) {
        if (path.steps[index].selector != PathSelector::None) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }
    }

    auto lease = registry.AcquireType(access, object);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    return detail::PlanDefaultValues(registry.Types(), registry.Names(), lease.Value(), path,
                                     scratch, out, diagnostic, false);
}

Result<void> PlanRevertTo(ObjectRegistry& registry, const ObjectAccessContext& access,
                          ObjectHandle object, PropertyPath path, const RevertBaseline& baseline,
                          Allocator& scratch, RevertPlan& out) noexcept {
    out.operations.Clear();
    out.object = object;
    out.throughSetter = false;
    const usize count = path.steps.Size();
    if (count == 0 || count > MaxPropertyPathSteps) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 필드 단계만, 마지막 단계만 Key(keys 하나)일 수 있다.
    const bool keyed = path.steps[count - 1].selector == PathSelector::Key;
    if (path.keys.Size() != (keyed ? 1u : 0u) || (keyed && path.steps[count - 1].index != 0)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize index = 0; index + 1 < count || (!keyed && index < count); ++index) {
        if (path.steps[index].selector != PathSelector::None || path.steps[index].index != 0) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    auto lease = registry.AcquireType(access, object);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    RevertPosition position;
    RevertSteps steps;
    if (auto resolved = ResolveRevertPosition(lease.Value(), path.steps, false, position, steps,
                                              out.throughSetter);
        !resolved) {
        return resolved;
    }

    RevertDecodeContext context(scratch, registry.Types(), registry.Names(), lease.Value().Id(),
                                baseline.resolve, baseline.user);
    const RevertValueSource source{registry.Types(), registry.Names(), &registry,
                                   &access,          baseline.resolve, baseline.user};
    RevertEmitter emitter(scratch, context, source, lease.Value(), out, false);
    auto emitted = keyed
                       ? emitter.Key(steps, position, path.keys[0], baseline.wire, baseline.payload)
                       : emitter.Value(steps, position, baseline.wire, baseline.payload);
    if (!emitted) {
        out.operations.Clear();
    }

    return emitted;
}

namespace detail {

Result<void> PlanDefaultValues(TypeRegistry& types, NamePool* names, const TypeLease& type,
                               const PropertyPathBuffer& path, Allocator& scratch, RevertPlan& out,
                               ClassDefaultsDiagnostic* diagnostic, bool inspect) noexcept {
    out.operations.Clear();
    if (path.count == 0 || path.count > MaxPropertyPathSteps) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize index = 0; index < path.count; ++index) {
        if (path.steps[index].selector != PathSelector::None) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }
    }

    auto defaults = AcquireClassDefaults(type, scratch, diagnostic);
    if (!defaults) {
        return Result<void>::Failure(defaults.Error());
    }

    auto payload = FindDefaultPayload(type, *defaults.Value(), path,
                                      ClassDefaultsConfiguration::Editor, scratch);
    if (!payload) {
        return Result<void>::Failure(payload.Error());
    }

    // FindDefaultPayload가 경로 모양(필드 → 비Atomic struct 멤버)을 이미 검사했다.
    RevertPosition position;
    RevertSteps steps;
    if (auto resolved = ResolveRevertPosition(type, Span<const PathStep>(path.steps, path.count),
                                              inspect, position, steps, out.throughSetter);
        !resolved) {
        return resolved;
    }

    RevertDecodeContext context(scratch, types, names, type.Id());
    // 기준의 참조는 늘 null이라 대상을 찾을 Registry가 없다.
    const RevertValueSource source{types, names};
    RevertEmitter emitter(scratch, context, source, type, out, inspect);
    auto emitted = emitter.Value(steps, position, payload.Value().wire, payload.Value().bytes);
    if (!emitted) {
        out.operations.Clear();
    }

    return emitted;
}

} // namespace detail

namespace {

// 상자 box(operation 경로의 앞부분에서 분리한 값)의 path 자리를 통째로 읽은 값으로 바꾼다. path는
// 상자에 담은 필드에서 시작한다. 상자 자신의 자리면 바로 읽고, 더 안쪽이면 그 자리를 다시 분리해
// 읽은 뒤 맞바꾼다. struct 검증 hook은 바깥 상자를 객체에 붙일 때 한 번 부른다.
Result<void> ApplyBoxedValue(ObjectRegistry& registry, const ObjectAccessContext& access,
                             ObjectHandle object, DetachedValue& box,
                             const RevertOperation& operation, PropertyPath path,
                             PropertyPathFailure* failure) noexcept {
    auto type = registry.AcquireType(access, object);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    if (path.steps.Size() == 1) {
        return ApplyRevertValue(registry, access, type.Value(), operation, box);
    }

    const PathTarget target = PathTarget::Value(box);
    DetachedValue inner(box.GetAllocator());
    if (auto detached = PathDetach(registry, access, target, path, inner, failure); !detached) {
        return detached;
    }

    if (auto read = ApplyRevertValue(registry, access, type.Value(), operation, inner); !read) {
        return read;
    }

    PreparedAttach prepared;
    if (auto located =
            PathPrepareAttach(registry, access, target, path, inner, prepared, failure, false);
        !located) {
        return located;
    }

    return prepared.Publish();
}

// 되돌리기 연산 하나를 target의 path에 적용한다(path는 연산 경로 — 상자 위면 상자 필드에서 시작하는
// 뒤 부분). 컨테이너 통째 연산은 늘 상자 위에서 한다(target이 box의 값이다).
Result<void> ApplyRevertOperation(ObjectRegistry& registry, const ObjectAccessContext& access,
                                  ObjectHandle object, const PathTarget& target, DetachedValue* box,
                                  const RevertOperation& operation, PropertyPath path,
                                  PropertyPathFailure* failure) noexcept {
    Result<void> step = Result<void>::Success();
    switch (operation.kind) {
    case RevertOperation::Kind::Write:
        step = PathWrite(registry, access, target, path, operation.value, nullptr, failure);
        break;
    case RevertOperation::Kind::ResetOptional:
        step = PathResetOptional(registry, access, target, path, failure);
        break;
    case RevertOperation::Kind::EmplaceOptional:
        step = PathEmplaceOptional(registry, access, target, path, failure);
        break;
    case RevertOperation::Kind::DecodeValue:
        step = box != nullptr
                   ? ApplyBoxedValue(registry, access, object, *box, operation, path, failure)
                   : Result<void>::Failure(ErrorCode::InvalidArgument);
        break;
    case RevertOperation::Kind::InsertKey: {
        auto inserted = PathInsertKey(registry, access, target, path, failure);
        step = inserted ? Result<void>::Success() : Result<void>::Failure(inserted.Error());
        break;
    }
    case RevertOperation::Kind::EraseKey:
        // 이미 없으면 되돌린 것과 같다.
        step = PathEraseKey(registry, access, target, path, nullptr, failure);
        if (!step && step.Error() == ErrorCode::NotFound) {
            step = Result<void>::Success();
            if (failure != nullptr) {
                *failure = PropertyPathFailure{};
            }
        }

        break;
    }

    return step;
}

// 되돌리기 연산 전부를 최상위 필드의 상자에 차례로 적용한다(첫 실패에서 멈춘다).
Result<void> ApplyRevertOperations(ObjectRegistry& registry, const ObjectAccessContext& access,
                                   ObjectHandle object, DetachedValue& box, const RevertPlan& plan,
                                   PropertyPathFailure* failure) noexcept {
    for (const RevertOperation& operation : plan.operations) {
        if (auto step = ApplyRevertOperation(registry, access, object, PathTarget::Value(box), &box,
                                             operation, operation.Path(), failure);
            !step) {
            return step;
        }
    }

    return Result<void>::Success();
}

// 두 경로의 앞 count 단계 필드 ID가 같은지다(둘 다 그만큼 단계가 있어야 한다).
bool SameRevertPrefix(const RevertOperation& left, const RevertOperation& right,
                      usize count) noexcept {
    if (left.stepCount < count || right.stepCount < count) {
        return false;
    }

    for (usize step = 0; step < count; ++step) {
        if (!(left.steps[step].fieldId == right.steps[step].fieldId)) {
            return false;
        }
    }

    return true;
}

// 상자 하나에 재생해 한 번 게시할 이어진 연산이다.
struct RevertGroup {
    // 끝(제외)이다.
    usize end = 0;
    // 상자에 분리할 자리의 단계 수다.
    usize depth = 0;
};

// first에서 시작하는 묶음이다. 계획이 상자 자리를 적었으면(boxSteps — 검증 hook struct,
// Optional<struct>, 객체 밖 필드, getter 필드) 그 자리의 연산이 이어지는 동안이고, 상자도 그
// 자리다(안쪽 컨테이너를 함께 담는다). key 지우기(EraseKey)는 Name key 대소문자 변형 뒤에 원형
// key를 넣는 연산까지 묶는다(단계 수와 필드 ID가 같다). 묶음이 아니면 연산 하나다.
RevertGroup FindRevertGroup(const RevertPlan& plan, usize first) noexcept {
    const RevertOperation& head = plan.operations[first];
    const bool boxed = head.boxSteps != 0;
    RevertGroup group;
    group.end = first + 1;
    group.depth = boxed ? head.boxSteps : head.stepCount;
    if (!boxed && head.kind != RevertOperation::Kind::EraseKey) {
        return group;
    }

    for (; group.end < plan.operations.Size(); ++group.end) {
        const RevertOperation& next = plan.operations[group.end];
        const bool belongs =
            boxed ? next.boxSteps == head.boxSteps : next.stepCount == head.stepCount;
        if (!belongs || !SameRevertPrefix(head, next, group.depth)) {
            break;
        }
    }

    return group;
}

// 묶음(plan.operations[first, group.end) — FindRevertGroup)을 group.depth 단계 자리의 상자에 재생한
// 뒤 묶음 게시 구간에서 원래 자리와 맞바꾸고 최상위 필드를 한 번 알린다. 원자적이다: 상자 값 트리의
// 검증 hook은 붙일 때 한 번 부르고(중간 값은 보지 않는다), 실패하면 지우기·앞 멤버도 게시되지
// 않는다. 분리 전 변경 표지를 읽어 게시 구간이 대조한다(분리 뒤 변경은 Busy).
//
// 상자는 그 자리 하나라 둘레 struct의 다른 멤버(강한 참조 등)는 복사하지 않는다. 재생하는 값에 강한
// 참조가 없어 간선 변경도 없다(강한 참조를 담은 컨테이너는 계획이 Unsupported, PropertyBag의
// Object는 weak, hook struct는 강한 참조를 담지 못한다 — RMC2309).
Result<void> ApplyRevertGroup(ObjectRegistry& registry, const ObjectAccessContext& access,
                              ObjectHandle object, const RevertPlan& plan, usize first,
                              const RevertGroup& group, PropertyPathFailure* failure) noexcept {
    const usize depth = group.depth;
    const PropertyPath head = plan.operations[first].Path();
    PathStep steps[MaxPropertyPathSteps]{};
    for (usize step = 0; step < depth; ++step) {
        steps[step] = PathStep{head.steps[step].fieldId, 0, PathSelector::None};
    }

    const PropertyPath container{Span<const PathStep>(steps, depth), {}};
    auto stamp = registry.MutationStamp(access, object);
    if (!stamp) {
        return Result<void>::Failure(stamp.Error());
    }

    DetachedValue box(registry.ObjectAllocator());
    if (auto detached = PathDetach(registry, access, object, container, box, failure); !detached) {
        return detached;
    }

    // 상자 위 경로는 상자 필드(분리한 자리의 단계)에서 시작한다. 실패 위치는 원래 경로의 단계로
    // 옮긴다.
    for (usize index = first; index < group.end; ++index) {
        const RevertOperation& operation = plan.operations[index];
        const PropertyPath path = operation.Path();
        const PropertyPath relative{path.steps.Slice(depth - 1, path.steps.Size() - (depth - 1)),
                                    path.keys};
        if (auto step = ApplyRevertOperation(registry, access, object, PathTarget::Value(box), &box,
                                             operation, relative, failure);
            !step) {
            if (failure != nullptr) {
                failure->step += depth - 1;
            }

            return step;
        }
    }

    PreparedAttach prepared;
    if (auto located =
            PathPrepareAttach(registry, access, object, container, box, prepared, failure);
        !located) {
        return located;
    }

    {
        // 묶음 게시는 호출자가 owner Borrow를 쥐어야 한다(구간을 닫은 뒤 놓는다).
        auto owner = registry.Resolve(access, object);
        if (!owner) {
            return Result<void>::Failure(owner.Error());
        }

        auto batch = registry.BeginBatchPublish(access, object, stamp.Value(), {}, {});
        if (!batch) {
            return Result<void>::Failure(batch.Error());
        }

        prepared.Publish(batch.Value());
        batch.Value().End();
    }

    // 옛 값은 상자에 있다 — 구간을 닫은 뒤 반환한다.
    box.Reset();
    (void)registry.NotifyIfTarget(access, object, steps[0].fieldId);
    return Result<void>::Success();
}

// setter 없는 계획이다(ApplyRevertCounted): 묶음과 컨테이너 통째 연산은 상자 게시로(원자), 그 밖의
// 연산은 하나씩 적용한다.
Result<void> ApplyRevertDirect(ObjectRegistry& registry, const ObjectAccessContext& access,
                               ObjectHandle object, const RevertPlan& plan,
                               PropertyPathFailure* failure, usize& applied) noexcept {
    applied = 0;
    usize index = 0;
    while (index < plan.operations.Size()) {
        const RevertGroup group = FindRevertGroup(plan, index);
        const RevertOperation& operation = plan.operations[index];
        const bool grouped =
            group.end - index > 1 || operation.kind == RevertOperation::Kind::DecodeValue;
        auto step = grouped
                        ? ApplyRevertGroup(registry, access, object, plan, index, group, failure)
                        : ApplyRevertOperation(registry, access, object, object, nullptr, operation,
                                               operation.Path(), failure);
        if (!step) {
            return step;
        }

        applied += group.end - index;
        index = group.end;
    }

    return Result<void>::Success();
}

} // namespace

Result<void> ApplyRevert(ObjectRegistry& registry, const ObjectAccessContext& access,
                         const RevertPlan& plan, PropertyPathFailure* failure) noexcept {
    usize applied = 0;
    return detail::ApplyRevertCounted(registry, access, plan.object, plan, failure, applied);
}

Result<void> ApplyRevert(ObjectRegistry& registry, const ObjectAccessContext& access,
                         ObjectHandle object, const RevertPlan& plan,
                         PropertyPathFailure* failure) noexcept {
    usize applied = 0;
    return detail::ApplyRevertCounted(registry, access, object, plan, failure, applied);
}

namespace detail {

Result<void> ApplyRevertCounted(ObjectRegistry& registry, const ObjectAccessContext& access,
                                ObjectHandle object, const RevertPlan& plan,
                                PropertyPathFailure* failure, usize& applied) noexcept {
    applied = 0;
    if (plan.operations.IsEmpty()) {
        return Result<void>::Success();
    }

    if (!plan.throughSetter) {
        // 검증 hook struct·Optional<struct>·컨테이너는 그 자리 상자에 재생한 뒤 한 번에
        // 게시한다(FindRevertGroup — 앞 멤버나 key 지우기만 게시되지 않게).
        return ApplyRevertDirect(registry, access, object, plan, failure, applied);
    }

    // 최상위 setter 필드(CN-D14 — CN2b2): 연산 전부를 그 필드의 상자 하나에 적용하고 setter를 한 번
    // 부른다(멤버마다 Apply하지 않는다). 분리 전에 변경 표지를 읽어 넣기 직전에 대조한다(분리 뒤의
    // 변경을 덮지 않는다 — Busy).
    auto stamp = registry.MutationStamp(access, object);
    if (!stamp) {
        return Result<void>::Failure(stamp.Error());
    }

    // 계획은 경로 하나에서 만든다 — 모든 연산이 같은 최상위 필드다(계약 위반이면 InvalidArgument).
    const Guid topField = plan.operations[0].Path().steps[0].fieldId;
    for (const RevertOperation& operation : plan.operations) {
        if (operation.Path().steps.IsEmpty() || !(operation.Path().steps[0].fieldId == topField)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    const PathStep top{topField, 0, PathSelector::None};
    const PropertyPath unit{Span<const PathStep>(&top, 1), {}};
    DetachedValue box(registry.ObjectAllocator());
    if (auto detached = PathDetach(registry, access, object, unit, box, failure); !detached) {
        return detached;
    }

    box.AcceptReadOnlyWrites();
    // 상자 위 연산은 객체를 바꾸지 않는다 — setter가 넣을 때 전부 바뀐다(원자).
    if (auto replayed = ApplyRevertOperations(registry, access, object, box, plan, failure);
        !replayed) {
        return replayed;
    }

    if (auto committed =
            PathCommitThroughSetter(registry, access, object, box, stamp.Value(), failure);
        !committed) {
        return committed;
    }

    applied = plan.operations.Size();
    return Result<void>::Success();
}

#if ROCKS_WITH_EDITOR_DATA

namespace {

// 계획의 최상위 필드에 getter가 있는지다(비교는 메모리 값만 보므로 getter 값이 다른 것을 놓친다).
bool RevertsGetterField(ObjectRegistry& registry, const ObjectAccessContext& access,
                        ObjectHandle object, const RevertOperation& operation) noexcept {
    auto type = registry.AcquireType(access, object);
    if (!type) {
        return true;
    }

    const usize index = type.Value().FieldIndex(operation.steps[0].fieldId);
    const RuntimeFieldOps* ops =
        index != TypeLease::NoField ? type.Value().FieldOps(index) : nullptr;
    return ops == nullptr || ops->getter;
}

} // namespace

bool RevertWouldChange(ObjectRegistry& registry, const ObjectAccessContext& access,
                       ObjectHandle object, const RevertPlan& plan) noexcept {
    // 클래스 기본값과 다른 위치다(컨테이너 통째 연산이 처음 나올 때 한 번 찾는다).
    Array<PropertyPathBuffer> changed(plan.operations.GetAllocator());
    bool compared = false;
    for (const RevertOperation& operation : plan.operations) {
        const PropertyPath path = operation.Path();
        switch (operation.kind) {
        case RevertOperation::Kind::Write:
            // getter 필드면 메모리 값도 본다(EditField와 같은 같은 값 — CN-D25).
            if (EditValueDiffers(registry, access, object, path, operation.value)) {
                return true;
            }

            break;
        case RevertOperation::Kind::ResetOptional: {
            auto set = PathIsOptionalSet(registry, access, object, path);
            if (!set || set.Value()) {
                return true;
            }

            break;
        }
        case RevertOperation::Kind::EmplaceOptional: {
            // set이면 뒤 멤버 Write가 판정한다.
            auto set = PathIsOptionalSet(registry, access, object, path);
            if (!set || !set.Value()) {
                return true;
            }

            break;
        }
        case RevertOperation::Kind::DecodeValue:
            if (!compared) {
                if (RevertsGetterField(registry, access, object, operation)) {
                    return true;
                }

                if (!FindChangedFields(registry, access, object, plan.operations.GetAllocator(),
                                       changed)) {
                    return true;
                }

                compared = true;
            }

            if (ChangedFieldsTouch(changed.View(), path)) {
                return true;
            }

            break;
        case RevertOperation::Kind::InsertKey:
        case RevertOperation::Kind::EraseKey:
            // key 연산은 판정하지 않는다(클래스 기본값 계획은 만들지 않는다).
            return true;
        }
    }

    return false;
}

#endif

} // namespace detail

Result<void> RevertToDefault(ObjectRegistry& registry, const ObjectAccessContext& access,
                             ObjectHandle object, const PropertyPathBuffer& path,
                             Allocator& scratch, PropertyPathFailure* failure,
                             ClassDefaultsDiagnostic* diagnostic) noexcept {
    RevertPlan plan(scratch);
    if (auto planned = PlanRevert(registry, access, object, path, scratch, plan, diagnostic);
        !planned) {
        return planned;
    }

    return ApplyRevert(registry, access, plan, failure);
}

} // namespace rocks
