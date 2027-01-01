#include "TypeRegistryInterfaces.h"
#include "TypeRegistryRegisterInternal.h"
#include "TypeRegistrySubobjects.h"
#include "TypeRegistryInternal.h"

#include <Object/TypeRegistry.h>
#include <Base/Checked.h>
#include <Platform/Atomics.h>
#include <Platform/Clock.h>
#include <Platform/Fatal.h>
#include <Platform/Memory.h>
#include <Platform/Sync.h>

// TypeLease·StructView(TypeLease.h)의 레코드 접근이다. 스키마·함수표·enum·struct 필드 대상, 필드
// ID 정렬 색인 조회, 상속 사슬 판정(IsA·IsNativeA)을 둔다.
namespace rocks {

TypeLease::TypeLease(TypeLease&& other) noexcept : owner_(other.owner_), record_(other.record_) {
    other.owner_ = nullptr;
    other.record_ = nullptr;
}

TypeLease& TypeLease::operator=(TypeLease&& other) noexcept {
    if (this != &other) {
        Reset();
        owner_ = other.owner_;
        record_ = other.record_;
        other.owner_ = nullptr;
        other.record_ = nullptr;
    }

    return *this;
}

TypeLease::~TypeLease() {
    Reset();
}

void TypeLease::Reset() noexcept {
    if (owner_) {
        owner_->Release(record_);
        owner_ = nullptr;
        record_ = nullptr;
    }
}

Result<TypeLease> TypeLease::Clone() const noexcept {
    if (!owner_) {
        return Result<TypeLease>::Failure(ErrorCode::InvalidArgument);
    }

    return owner_->Clone(record_);
}

const TypeSchema& TypeLease::Schema() const& noexcept {
    if (!record_) {
        platform::Fatal("Access to an empty TypeLease");
    }

    return static_cast<TypeRegistry::Record*>(record_)->schema;
}

TypeId TypeLease::Id() const noexcept {
    return Schema().id;
}

TypeKind TypeLease::Kind() const noexcept {
    if (!record_) {
        platform::Fatal("Access to an empty TypeLease");
    }

    return static_cast<TypeRegistry::Record*>(record_)->kind;
}

const EnumSchema& TypeLease::Enum() const& noexcept {
    if (Kind() != TypeKind::Enum) {
        platform::Fatal("TypeLease::Enum called on a non-enum lease");
    }

    return static_cast<TypeRegistry::Record*>(record_)->enumSchema;
}

const EnumSchema* TypeLease::FieldEnum(usize fieldIndex) const& noexcept {
    const auto* record = static_cast<TypeRegistry::Record*>(record_);
    if (!record || fieldIndex >= record->schema.fields.Size()) {
        platform::Fatal("TypeLease::FieldEnum called on an empty lease or out of range");
    }

    if (!record->fieldTypes || !record->fieldTypes[fieldIndex] ||
        record->fieldTypes[fieldIndex]->kind != TypeKind::Enum) {
        return nullptr;
    }

    return &record->fieldTypes[fieldIndex]->enumSchema;
}

const EnumSchema* TypeLease::FieldKeyEnum(usize fieldIndex) const& noexcept {
    const auto* record = static_cast<TypeRegistry::Record*>(record_);
    if (!record || fieldIndex >= record->schema.fields.Size()) {
        platform::Fatal("TypeLease::FieldKeyEnum called on an empty lease or out of range");
    }

    if (!record->fieldKeyTypes || !record->fieldKeyTypes[fieldIndex] ||
        record->fieldKeyTypes[fieldIndex]->kind != TypeKind::Enum) {
        return nullptr;
    }

    return &record->fieldKeyTypes[fieldIndex]->enumSchema;
}

StructView TypeLease::FieldStruct(usize fieldIndex) const& noexcept {
    const auto* record = static_cast<TypeRegistry::Record*>(record_);
    if (!record || fieldIndex >= record->schema.fields.Size()) {
        platform::Fatal("TypeLease::FieldStruct called on an empty lease or out of range");
    }

    if (!record->fieldTypes || !record->fieldTypes[fieldIndex] ||
        record->fieldTypes[fieldIndex]->kind != TypeKind::Struct) {
        return StructView();
    }

    return StructView(record->fieldTypes[fieldIndex]);
}

StructView TypeLease::Struct() const& noexcept {
    if (Kind() != TypeKind::Struct) {
        platform::Fatal("TypeLease::Struct called on a non-struct lease");
    }

    return StructView(record_);
}

const RuntimeStructOps& TypeLease::StructOps() const& noexcept {
    if (Kind() != TypeKind::Struct) {
        platform::Fatal("TypeLease::StructOps called on a non-struct lease");
    }

    return static_cast<TypeRegistry::Record*>(record_)->structOps;
}

namespace {

// 레코드 타입 이름(private)은 호출하는 StructView 멤버(TypeRegistry의 friend)에서 접근 검사된다.
template <class Record>
const Record& ViewAs(const void* record) noexcept {
    if (!record) {
        platform::Fatal("Access to an empty StructView");
    }

    return *static_cast<const Record*>(record);
}

} // namespace

const TypeSchema& StructView::Schema() const noexcept {
    return ViewAs<TypeRegistry::Record>(record_).schema;
}

const RuntimeStructOps& StructView::StructOps() const noexcept {
    return ViewAs<TypeRegistry::Record>(record_).structOps;
}

const RuntimeStructFieldOps& StructView::FieldOps(usize schemaIndex) const noexcept {
    const auto& record = ViewAs<TypeRegistry::Record>(record_);
    if (schemaIndex >= record.structOps.fields.Size()) {
        platform::Fatal("StructView::FieldOps out of range");
    }

    return record.structOps.fields[schemaIndex];
}

namespace {

// 필드 ID 정렬 색인(fieldOrder)의 이진 탐색이다. 없으면(색인이 없는 enum 레코드 포함) IndexNone
// (TypeLease::NoField·StructView::NoField와 같다).
template <class Record>
usize SortedFieldIndex(const Record& record, Guid fieldId) noexcept {
    if (!record.fieldOrder) {
        return IndexNone;
    }

    usize low = 0;
    usize high = record.schema.fields.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        const Guid id = record.schema.fields[record.fieldOrder[middle]].id;
        if (id == fieldId) {
            return record.fieldOrder[middle];
        }

        if (id.high < fieldId.high || (id.high == fieldId.high && id.low < fieldId.low)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return IndexNone;
}

} // namespace

usize StructView::FieldIndex(Guid fieldId) const noexcept {
    return SortedFieldIndex(ViewAs<TypeRegistry::Record>(record_), fieldId);
}

const RuntimeFieldOps* TypeLease::FieldOps(usize schemaIndex) const& noexcept {
    const auto* record = static_cast<TypeRegistry::Record*>(record_);
    if (!record || record->kind != TypeKind::Class || schemaIndex >= record->schema.fields.Size()) {
        platform::Fatal("TypeLease::FieldOps called on a non-class lease or out of range");
    }

    const uint32 position = record->opsIndex[schemaIndex];
    return position == TypeRegistry::Record::NoOps ? nullptr : &record->ops.fields[position];
}

bool TypeLease::IsExternalField(usize schemaIndex) const noexcept {
    const RuntimeFieldOps* ops = FieldOps(schemaIndex);
    return ops != nullptr && ops->external != nullptr;
}

uint32 TypeLease::NotifyCount() const noexcept {
    const auto* record = static_cast<TypeRegistry::Record*>(record_);
    if (!record) {
        platform::Fatal("TypeLease::NotifyCount called on an empty lease");
    }

    return record->notifyCount;
}

uint32 TypeLease::NotifyIndex(Guid targetId) const noexcept {
    const auto* record = static_cast<TypeRegistry::Record*>(record_);
    if (!record) {
        platform::Fatal("TypeLease::NotifyIndex called on an empty lease");
    }

    usize low = 0;
    usize high = record->notifyCount;
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        const uint32 index = record->notifyOrder[middle];
        const Guid id = record->notifyIds[index];
        if (id == targetId) {
            return index;
        }

        if (id.high < targetId.high || (id.high == targetId.high && id.low < targetId.low)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return NotifyIndexNone;
}

Guid TypeLease::NotifyTarget(uint32 index) const noexcept {
    const auto* record = static_cast<TypeRegistry::Record*>(record_);
    if (!record || index >= record->notifyCount) {
        platform::Fatal("TypeLease::NotifyTarget called on an empty lease or out of range");
    }

    return record->notifyIds[index];
}

uint32 TypeLease::NetFieldCount() const noexcept {
    const auto* record = static_cast<TypeRegistry::Record*>(record_);
    if (!record) {
        platform::Fatal("TypeLease::NetFieldCount called on an empty lease");
    }

    return record->netFieldCount;
}

uint32 TypeLease::NetFieldIndex(Guid fieldId) const noexcept {
    const auto* record = static_cast<TypeRegistry::Record*>(record_);
    if (!record) {
        platform::Fatal("TypeLease::NetFieldIndex called on an empty lease");
    }

    if (record->netFieldCount == 0) {
        return NetFieldIndexNone;
    }

    const usize index = SortedFieldIndex(*record, fieldId);
    return index != NoField ? record->netNumbers[index] : NetFieldIndexNone;
}

usize TypeLease::NetFieldAt(uint32 number) const noexcept {
    const auto* record = static_cast<TypeRegistry::Record*>(record_);
    if (!record || number >= record->netFieldCount) {
        platform::Fatal("TypeLease::NetFieldAt called on an empty lease or out of range");
    }

    return record->netFields[number];
}

uint32 TypeLease::NetRpcCount() const noexcept {
    const auto* record = static_cast<TypeRegistry::Record*>(record_);
    if (!record) {
        platform::Fatal("TypeLease::NetRpcCount called on an empty lease");
    }

    return record->netRpcCount;
}

uint32 TypeLease::NetRpcIndex(Guid functionId) const noexcept {
    const auto* record = static_cast<TypeRegistry::Record*>(record_);
    if (!record) {
        platform::Fatal("TypeLease::NetRpcIndex called on an empty lease");
    }

    usize low = 0;
    usize high = record->netRpcCount;
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        const uint32 number = record->netRpcOrder[middle];
        const Guid id = record->netRpcs[number]->id;
        if (id == functionId) {
            return number;
        }

        if (id.high < functionId.high || (id.high == functionId.high && id.low < functionId.low)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return NetRpcIndexNone;
}

const FunctionSchema& TypeLease::NetRpcAt(uint32 number) const& noexcept {
    const auto* record = static_cast<TypeRegistry::Record*>(record_);
    if (!record || number >= record->netRpcCount) {
        platform::Fatal("TypeLease::NetRpcAt called on an empty lease or out of range");
    }

    return *record->netRpcs[number];
}

const RuntimeFunctionOps& TypeLease::NetRpcOps(uint32 number) const& noexcept {
    const FunctionSchema* wanted = &NetRpcAt(number);
    for (const auto* record = static_cast<TypeRegistry::Record*>(record_); record != nullptr;
         record = record->base) {
        const Span<const FunctionSchema> functions = record->schema.functions;
        for (usize index = 0; index < functions.Size(); ++index) {
            if (&functions[index] == wanted) {
                return record->ops.functions[index];
            }
        }
    }

    platform::Fatal("TypeLease::NetRpcOps found no type that declares the RPC");
}

const TypeSchema& TypeLease::NetRpcOwner(uint32 number) const& noexcept {
    const FunctionSchema* wanted = &NetRpcAt(number);
    for (const auto* record = static_cast<TypeRegistry::Record*>(record_); record != nullptr;
         record = record->base) {
        for (const FunctionSchema& function : record->schema.functions) {
            if (&function == wanted) {
                return record->schema;
            }
        }
    }

    platform::Fatal("TypeLease::NetRpcOwner found no type that declares the RPC");
}

Result<TypeLease> TypeLease::AcquireValueType(TypeId type, TypeKind kind) const noexcept {
    return owner_ != nullptr ? owner_->AcquireValueType(type, kind)
                             : Result<TypeLease>::Failure(ErrorCode::InvalidArgument);
}

const RuntimeEventOps* TypeLease::EventOps(usize schemaIndex) const& noexcept {
    const auto* record = static_cast<TypeRegistry::Record*>(record_);
    if (!record || record->kind != TypeKind::Class || schemaIndex >= record->schema.fields.Size()) {
        platform::Fatal("TypeLease::EventOps called on a non-class lease or out of range");
    }

    const FieldSchema& field = record->schema.fields[schemaIndex];
    if (!IsEventField(field)) {
        return nullptr;
    }

    for (const RuntimeEventOps& event : record->ops.events) {
        if (event.fieldId == field.id) {
            return &event;
        }
    }

    return nullptr;
}

usize TypeLease::FieldIndex(Guid fieldId) const noexcept {
    if (!record_) {
        platform::Fatal("TypeLease::FieldIndex called on an empty lease");
    }

    return SortedFieldIndex(*static_cast<const TypeRegistry::Record*>(record_), fieldId);
}

const EnumSchema* StructView::FieldEnum(usize schemaIndex) const noexcept {
    const auto& record = ViewAs<TypeRegistry::Record>(record_);
    if (schemaIndex >= record.schema.fields.Size()) {
        platform::Fatal("StructView::FieldEnum out of range");
    }

    const auto* target = record.fieldTypes[schemaIndex];
    return target && target->kind == TypeKind::Enum ? &target->enumSchema : nullptr;
}

const EnumSchema* StructView::FieldKeyEnum(usize schemaIndex) const noexcept {
    const auto& record = ViewAs<TypeRegistry::Record>(record_);
    if (schemaIndex >= record.schema.fields.Size()) {
        platform::Fatal("StructView::FieldKeyEnum out of range");
    }

    const auto* target = record.fieldKeyTypes ? record.fieldKeyTypes[schemaIndex] : nullptr;
    return target && target->kind == TypeKind::Enum ? &target->enumSchema : nullptr;
}

StructView StructView::FieldStruct(usize schemaIndex) const noexcept {
    const auto& record = ViewAs<TypeRegistry::Record>(record_);
    if (schemaIndex >= record.schema.fields.Size()) {
        platform::Fatal("StructView::FieldStruct out of range");
    }

    const auto* target = record.fieldTypes[schemaIndex];
    return target && target->kind == TypeKind::Struct ? StructView(target) : StructView();
}

uint32 StructView::Depth() const noexcept {
    return ViewAs<TypeRegistry::Record>(record_).depth;
}

bool StructView::ContainsStrongReference() const noexcept {
    return ViewAs<TypeRegistry::Record>(record_).containsStrongReference;
}

bool StructView::ContainsRequired() const noexcept {
    return ViewAs<TypeRegistry::Record>(record_).containsRequired;
}

bool StructView::RequiresWorldOnlyOwner() const noexcept {
    return ViewAs<TypeRegistry::Record>(record_).requiresWorldOnlyOwner;
}

bool StructView::ContainsReferenceArray() const noexcept {
    return ViewAs<TypeRegistry::Record>(record_).containsReferenceArray;
}

bool StructView::ContainsName() const noexcept {
    return ViewAs<TypeRegistry::Record>(record_).containsName;
}

bool StructView::ContainsWeakReference() const noexcept {
    return ViewAs<TypeRegistry::Record>(record_).containsWeakReference;
}

bool StructView::ContainsInstancedStruct() const noexcept {
    return ViewAs<TypeRegistry::Record>(record_).containsInstancedStruct;
}

bool StructView::ContainsSelfReference() const noexcept {
    return ViewAs<TypeRegistry::Record>(record_).containsSelfReference;
}

bool StructView::IsAtomic() const noexcept {
    return HasFlag(ViewAs<TypeRegistry::Record>(record_).schema.flags, TypeFlags::Atomic);
}

StringView TypeLease::Name() const& noexcept {
    const auto& name = Schema().name;
    return StringView(name.Data(), name.Size());
}

const RuntimeTypeOps& TypeLease::Ops() const& noexcept {
    if (!record_) {
        platform::Fatal("Access to an empty TypeLease");
    }

    return static_cast<TypeRegistry::Record*>(record_)->ops;
}

usize TypeLease::ObjectOffset() const noexcept {
    if (!record_) {
        platform::Fatal("Access to an empty TypeLease");
    }

    return platform::AtomicLoad<platform::MemoryOrder::Relaxed>(
        &static_cast<TypeRegistry::Record*>(record_)->objectOffset);
}

Result<const ClassDefaults*>
TypeLease::ResolveClassDefaults(ClassDefaultsBuilder builder, void* user,
                                ClassDefaultsDiagnostic* diagnostic) const noexcept {
    using Out = Result<const ClassDefaults*>;
    if (!record_) {
        platform::Fatal("Access to an empty TypeLease");
    }

    auto* record = static_cast<TypeRegistry::Record*>(record_);
    if (record->kind != TypeKind::Class || builder == nullptr) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    // 게시된 상태(성공·실패 기억)를 돌려준다.
    auto settled = [&](const ClassDefaultsState& state) noexcept {
        if (!state.failed) {
            return Out::Success(&state.defaults);
        }

        if (diagnostic != nullptr) {
            *diagnostic = state.diagnostic;
        }

        return Out::Failure(state.diagnostic.error);
    };
    if (const ClassDefaultsState* state =
            platform::AtomicLoad<platform::MemoryOrder::Acquire>(&record->defaults)) {
        return settled(*state);
    }

    TypeRegistry& owner = *owner_;
    const uint64 self = platform::CurrentThreadId();
    if (platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&owner.defaultsBuilder_) == self) {
        platform::Fatal("Class defaults builder re-entered on the same thread");
    }

    platform::LockGuard lock(owner.defaultsGate_);
    // 잠금을 기다리는 동안 다른 스레드가 게시했을 수 있다.
    if (const ClassDefaultsState* state =
            platform::AtomicLoad<platform::MemoryOrder::Acquire>(&record->defaults)) {
        return settled(*state);
    }

    ClassDefaultsDraft draft;
    ClassDefaultsDiagnostic local;
    local.type = record->schema.id;
    platform::AtomicStore<platform::MemoryOrder::Relaxed>(&owner.defaultsBuilder_, self);
    auto built = builder(user, *this, owner, draft, local);
    platform::AtomicStore<platform::MemoryOrder::Relaxed>(&owner.defaultsBuilder_, uint64{0});
    if (!built) {
        local.error = built.Error();
        if (local.reason == ClassDefaultsReason::None) {
            local.reason = ClassDefaultsReason::EncodeFailed;
        }

        if (diagnostic != nullptr) {
            *diagnostic = local;
        }

        if (!IsRememberedClassDefaultsFailure(local)) {
            return Out::Failure(built.Error());
        }

        // 기억할 자리를 받지 못하면 기억하지 않고 원래 오류를 돌려준다(다음 호출이 다시 만든다).
        auto memory =
            owner.allocator_.Allocate(sizeof(ClassDefaultsState), alignof(ClassDefaultsState));
        if (!memory) {
            return Out::Failure(built.Error());
        }

        auto* state = ::new (memory.Value()) ClassDefaultsState();
        state->failed = true;
        state->diagnostic = local;
        platform::AtomicStore<platform::MemoryOrder::Release>(&record->defaults, state);
        return Out::Failure(built.Error());
    }

    // 상태, 두 Soft 참조 목록, 두 Record byte를 한 블록에 둔다(상태 뒤에 editor → cooked 목록,
    // 그 뒤에 editor → cooked byte). 상태 크기는 목록 원소 정렬의 배수로 올린다.
    constexpr usize SoftAlign = alignof(ClassDefaultsSoftReference);
    const usize softOffset = (sizeof(ClassDefaultsState) + SoftAlign - 1) / SoftAlign * SoftAlign;
    const usize softCount = draft.editorSoftReferences.Size() + draft.cookedSoftReferences.Size();
    usize softBytes = 0;
    usize total = 0;
    if (!TryMultiply(softCount, sizeof(ClassDefaultsSoftReference), softBytes) ||
        !TryAdd(softOffset, softBytes, total) || !TryAdd(total, draft.editorRecord.Size(), total) ||
        !TryAdd(total, draft.cookedRecord.Size(), total)) {
        return Out::Failure(ErrorCode::Overflow);
    }

    constexpr usize BlockAlign =
        alignof(ClassDefaultsState) > SoftAlign ? alignof(ClassDefaultsState) : SoftAlign;
    auto memory = owner.allocator_.Allocate(total, BlockAlign);
    if (!memory) {
        if (diagnostic != nullptr) {
            *diagnostic = local;
            diagnostic->error = memory.Error();
        }

        return Out::Failure(memory.Error());
    }

    auto* state = ::new (memory.Value()) ClassDefaultsState();
    auto* soft = reinterpret_cast<ClassDefaultsSoftReference*>(static_cast<uint8*>(memory.Value()) +
                                                               softOffset);
    for (usize index = 0; index < draft.editorSoftReferences.Size(); ++index) {
        ::new (soft + index) ClassDefaultsSoftReference(draft.editorSoftReferences[index]);
    }

    ClassDefaultsSoftReference* cookedSoft = soft + draft.editorSoftReferences.Size();
    for (usize index = 0; index < draft.cookedSoftReferences.Size(); ++index) {
        ::new (cookedSoft + index) ClassDefaultsSoftReference(draft.cookedSoftReferences[index]);
    }

    state->defaults.editorSoft_ =
        Span<const ClassDefaultsSoftReference>(soft, draft.editorSoftReferences.Size());
    state->defaults.cookedSoft_ =
        Span<const ClassDefaultsSoftReference>(cookedSoft, draft.cookedSoftReferences.Size());
    uint8* bytes = static_cast<uint8*>(memory.Value()) + softOffset + softBytes;
    platform::MemoryCopy(bytes, draft.editorRecord.Data(), draft.editorRecord.Size());
    platform::MemoryCopy(bytes + draft.editorRecord.Size(), draft.cookedRecord.Data(),
                         draft.cookedRecord.Size());
    state->defaults.editor_ = Span<const uint8>(bytes, draft.editorRecord.Size());
    state->defaults.cooked_ =
        Span<const uint8>(bytes + draft.editorRecord.Size(), draft.cookedRecord.Size());
    state->defaults.editorFingerprint_ = draft.editorFingerprint;
    state->defaults.cookedFingerprint_ = draft.cookedFingerprint;
    platform::AtomicStore<platform::MemoryOrder::Release>(&record->defaults, state);
    return Out::Success(&state->defaults);
}

Result<Span<const ClassDefaults>>
TypeLease::ResolveSubobjectDefaults(SubobjectDefaultsBuilder builder, void* user,
                                    ClassDefaultsDiagnostic* diagnostic) const noexcept {
    using Out = Result<Span<const ClassDefaults>>;
    if (!record_) {
        platform::Fatal("Access to an empty TypeLease");
    }

    auto* record = static_cast<TypeRegistry::Record*>(record_);
    if (record->kind != TypeKind::Class || builder == nullptr) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    const usize count = record->schema.subobjects.Size();
    if (count == 0) {
        return Out::Success({});
    }

    auto settled = [&](const SubobjectDefaultsState& state) noexcept {
        if (!state.failed) {
            return Out::Success(Span<const ClassDefaults>(state.entries, state.count));
        }

        if (diagnostic != nullptr) {
            *diagnostic = state.diagnostic;
        }

        return Out::Failure(state.diagnostic.error);
    };
    if (const SubobjectDefaultsState* state =
            platform::AtomicLoad<platform::MemoryOrder::Acquire>(&record->subobjectDefaults)) {
        return settled(*state);
    }

    TypeRegistry& owner = *owner_;
    const uint64 self = platform::CurrentThreadId();
    if (platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&owner.defaultsBuilder_) == self) {
        platform::Fatal("Subobject defaults builder re-entered on the same thread");
    }

    platform::LockGuard lock(owner.defaultsGate_);
    if (const SubobjectDefaultsState* state =
            platform::AtomicLoad<platform::MemoryOrder::Acquire>(&record->subobjectDefaults)) {
        return settled(*state);
    }

    // 초안은 표 크기만큼 TypeRegistry allocator에서 받는다(스택에 표 상한만큼 두지 않는다).
    Array<ClassDefaultsDraft> drafts(owner.allocator_);
    if (auto resized = drafts.TryResize(count); !resized) {
        return Out::Failure(resized.Error());
    }

    ClassDefaultsDiagnostic local;
    local.type = record->schema.id;
    platform::AtomicStore<platform::MemoryOrder::Relaxed>(&owner.defaultsBuilder_, self);
    auto built = builder(user, *this, owner, Span<ClassDefaultsDraft>(drafts.Data(), count), local);
    platform::AtomicStore<platform::MemoryOrder::Relaxed>(&owner.defaultsBuilder_, uint64{0});
    if (!built) {
        local.error = built.Error();
        if (local.reason == ClassDefaultsReason::None) {
            local.reason = ClassDefaultsReason::EncodeFailed;
        }

        if (diagnostic != nullptr) {
            *diagnostic = local;
        }

        if (!IsRememberedClassDefaultsFailure(local)) {
            return Out::Failure(built.Error());
        }

        auto memory = owner.allocator_.Allocate(sizeof(SubobjectDefaultsState),
                                                alignof(SubobjectDefaultsState));
        if (!memory) {
            return Out::Failure(built.Error());
        }

        auto* state = ::new (memory.Value()) SubobjectDefaultsState();
        state->failed = true;
        state->diagnostic = local;
        platform::AtomicStore<platform::MemoryOrder::Release>(&record->subobjectDefaults, state);
        return Out::Failure(built.Error());
    }

    // 상태 → ClassDefaults[count] → 항목마다 editor·cooked Soft 참조 목록 → 항목마다 editor·cooked
    // byte를 한 블록에 둔다.
    const usize entriesOffset = (sizeof(SubobjectDefaultsState) + alignof(ClassDefaults) - 1) &
                                ~(alignof(ClassDefaults) - 1);
    constexpr usize SoftAlign = alignof(ClassDefaultsSoftReference);
    const usize softOffset =
        (entriesOffset + count * sizeof(ClassDefaults) + SoftAlign - 1) / SoftAlign * SoftAlign;
    usize softCount = 0;
    usize softBytes = 0;
    usize total = 0;
    for (usize index = 0; index < count; ++index) {
        softCount +=
            drafts[index].editorSoftReferences.Size() + drafts[index].cookedSoftReferences.Size();
    }

    if (!TryMultiply(softCount, sizeof(ClassDefaultsSoftReference), softBytes) ||
        !TryAdd(softOffset, softBytes, total)) {
        return Out::Failure(ErrorCode::Overflow);
    }

    for (usize index = 0; index < count; ++index) {
        if (!TryAdd(total, drafts[index].editorRecord.Size(), total) ||
            !TryAdd(total, drafts[index].cookedRecord.Size(), total)) {
            return Out::Failure(ErrorCode::Overflow);
        }
    }

    static_assert(IsTriviallyDestructibleV<ClassDefaults>,
                  "Subobject defaults entries are released without running destructors");
    static_assert(IsTriviallyDestructibleV<ClassDefaultsSoftReference>,
                  "Subobject defaults soft references are released without running destructors");
    constexpr usize EntryAlign = alignof(SubobjectDefaultsState) > alignof(ClassDefaults)
                                     ? alignof(SubobjectDefaultsState)
                                     : alignof(ClassDefaults);
    constexpr usize BlockAlignment = EntryAlign > SoftAlign ? EntryAlign : SoftAlign;
    auto memory = owner.allocator_.Allocate(total, BlockAlignment);
    if (!memory) {
        if (diagnostic != nullptr) {
            *diagnostic = local;
            diagnostic->error = memory.Error();
        }

        return Out::Failure(memory.Error());
    }

    auto* base = static_cast<uint8*>(memory.Value());
    auto* state = ::new (base) SubobjectDefaultsState();
    auto* entries = reinterpret_cast<ClassDefaults*>(base + entriesOffset);
    auto* soft = reinterpret_cast<ClassDefaultsSoftReference*>(base + softOffset);
    // 목록 하나를 블록에 복사하고 그 자리를 돌려준다(soft는 다음 목록의 자리로 나아간다).
    const auto place = [&soft](Span<const ClassDefaultsSoftReference> references) noexcept {
        ClassDefaultsSoftReference* const start = soft;
        for (const ClassDefaultsSoftReference& reference : references) {
            ::new (soft) ClassDefaultsSoftReference(reference);
            ++soft;
        }

        return Span<const ClassDefaultsSoftReference>(start, references.Size());
    };
    uint8* bytes = base + softOffset + softBytes;
    for (usize index = 0; index < count; ++index) {
        ClassDefaults& entry = *::new (entries + index) ClassDefaults();
        const ClassDefaultsDraft& draft = drafts[index];
        entry.editorSoft_ = place(draft.editorSoftReferences);
        entry.cookedSoft_ = place(draft.cookedSoftReferences);
        platform::MemoryCopy(bytes, draft.editorRecord.Data(), draft.editorRecord.Size());
        entry.editor_ = Span<const uint8>(bytes, draft.editorRecord.Size());
        bytes += draft.editorRecord.Size();
        platform::MemoryCopy(bytes, draft.cookedRecord.Data(), draft.cookedRecord.Size());
        entry.cooked_ = Span<const uint8>(bytes, draft.cookedRecord.Size());
        bytes += draft.cookedRecord.Size();
        entry.editorFingerprint_ = draft.editorFingerprint;
        entry.cookedFingerprint_ = draft.cookedFingerprint;
    }

    state->count = count;
    state->entries = entries;
    platform::AtomicStore<platform::MemoryOrder::Release>(&record->subobjectDefaults, state);
    return Out::Success(Span<const ClassDefaults>(entries, count));
}

bool TypeLease::HasGeneratedFieldCodecs() const noexcept {
    if (!record_) {
        platform::Fatal("Access to an empty TypeLease");
    }

    // base 사슬은 등록 동안 바뀌지 않는다(base는 의존 계수로 파생보다 오래 산다).
    for (const auto* record = static_cast<const TypeRegistry::Record*>(record_); record != nullptr;
         record = record->base) {
        if (!record->ops.generatedFieldCodecs) {
            return false;
        }
    }

    return true;
}

const ObjectHandle* TypeLease::ReferenceSlot(const Object& object, uint32 slot) const noexcept {
    const RuntimeTypeOps& ops = Ops();
    const usize offset = ObjectOffset();
    if (slot >= ops.referenceSlotCount || offset == NoObjectOffset) {
        return nullptr;
    }

    const auto* start = reinterpret_cast<const unsigned char*>(&object) - offset;
    return reinterpret_cast<const ObjectHandle*>(start + detail::ReferenceSlotStart(ops) +
                                                 usize(slot) * detail::ReferenceSlotSize);
}

ObjectHandle* TypeLease::ReferenceSlot(Object& object, uint32 slot) const noexcept {
    return const_cast<ObjectHandle*>(ReferenceSlot(static_cast<const Object&>(object), slot));
}

namespace detail {

void TraceObject(const TypeLease& type, const Object& object, TraceVisitor& visitor) noexcept {
    const RuntimeTypeOps& ops = type.Ops();
    ops.trace(object, visitor);
    for (uint32 slot = 0; slot < ops.referenceSlotCount; ++slot) {
        // 살아 있는 객체의 타입은 기반 위치가 기록되어 있다(첫 객체 생성) — null이면 계약 위반이다.
        const ObjectHandle* handle = type.ReferenceSlot(object, slot);
        if (handle == nullptr) {
            platform::Fatal("A traced object's type has no recorded object offset");
        }

        visitor.Visit(*handle);
    }
}

} // namespace detail

bool TypeLease::RecordObjectOffset(usize offset) const noexcept {
    if (!record_) {
        platform::Fatal("Access to an empty TypeLease");
    }

    usize* slot = &static_cast<TypeRegistry::Record*>(record_)->objectOffset;
    usize expected = NoObjectOffset;
    if (platform::AtomicCompareExchangeStrong<platform::MemoryOrder::Relaxed,
                                              platform::MemoryOrder::Relaxed>(slot, expected,
                                                                              offset)) {
        // 첫 객체에서 interface 하위 객체의 시작이 저장소 안에 있는지 확인한다(Docs/Design/
        // InterfaceReflection.ko.md IR-D5 — 등록은 Object 위치를 몰라 느슨하게만 본다). 끝은 보지
        // 않는다(interface 레코드에 다형 여부가 없다). 객체를 만들지 않는 Abstract 타입은 보지
        // 않는다. 어긋나면 생성 코드의 offset 계산이 잘못된 계약 위반이다.
        const auto* record = static_cast<TypeRegistry::Record*>(record_);
        const int64 size = static_cast<int64>(record->ops.size);
        for (const InterfaceImplSchema& entry : record->schema.interfaces) {
            const int64 position = static_cast<int64>(offset) + entry.thisOffset;
            if (position < 0 || position >= size) {
                platform::Fatal("Interface subobject offset lies outside the object storage");
            }
        }

        return true;
    }

    return expected == offset;
}

namespace {

// 레코드 타입 이름(private)은 부르는 TypeLease 멤버(TypeRegistry의 friend)에서 접근 검사된다.
// 스키마 위치 index 필드가 host 이벤트(연산표 context가 있다 — 상태를 host가 객체 밖에 둔다,
// ScriptRuntime 13장 d2-D2·29장 32.11절 b3-D1)인지다. 생성 이벤트(Event<> 멤버)는 객체 안이다.
template <class Record>
bool IsHostEventAt(const Record& record, usize index) noexcept {
    const FieldSchema& field = record.schema.fields[index];
    if (field.kind != FieldKind::Event) {
        return false;
    }

    for (const RuntimeEventOps& event : record.ops.events) {
        if (event.fieldId == field.id) {
            return event.context != nullptr;
        }
    }

    return false;
}

// 객체 밖 필드(external 연산 또는 host 이벤트)인지다.
template <class Record>
bool IsExternalAt(const Record& record, usize index) noexcept {
    const uint32 position = record.opsIndex[index];
    return (position != Record::NoOps && record.ops.fields[position].external != nullptr) ||
           IsHostEventAt(record, index);
}

// 스키마 위치 index 필드의 런타임 참조 칸 번호다(칸 필드가 아니면 NoReferenceSlot).
template <class Record>
uint32 ReferenceSlotAt(const Record& record, usize index) noexcept {
    const uint32 position = record.opsIndex[index];
    return position == Record::NoOps ? NoReferenceSlot : record.ops.fields[position].referenceSlot;
}

// 두 레코드의 객체 안 필드가 FieldId로 짝지어 같은지다(객체 밖 필드는 revision 사이에 달라도 된다 —
// Docs/Design/ExternalFieldStorage.ko.md XF-D9). 색인이 아니라 ID로 짝짓는 것은 객체 밖 필드가
// 사이에 끼면 색인이 revision마다 밀리기 때문이다.
template <class Record>
bool SameInObjectFields(const Record& left, const Record& right) noexcept {
    usize leftCount = 0;
    for (usize index = 0; index < left.schema.fields.Size(); ++index) {
        if (IsExternalAt(left, index)) {
            continue;
        }

        ++leftCount;
        const FieldSchema& field = left.schema.fields[index];
        bool matched = false;
        for (usize other = 0; other < right.schema.fields.Size(); ++other) {
            if (right.schema.fields[other].id == field.id) {
                // 런타임 참조 칸 필드는 칸 번호까지 같아야 한다(XF-D35).
                matched =
                    !IsExternalAt(right, other) &&
                    ReferenceSlotAt(left, index) == ReferenceSlotAt(right, other) &&
                    detail::ContainsInheritedFields({&field, 1}, {&right.schema.fields[other], 1});
                break;
            }
        }

        if (!matched) {
            return false;
        }
    }

    usize rightCount = 0;
    for (usize index = 0; index < right.schema.fields.Size(); ++index) {
        rightCount += IsExternalAt(right, index) ? 0 : 1;
    }

    return leftCount == rightCount;
}

} // namespace

bool TypeLease::HasSameObjectLayout(const TypeLease& other) const noexcept {
    if (!record_ || !other.record_) {
        platform::Fatal("TypeLease::HasSameObjectLayout called on empty lease");
    }

    const auto& left = *static_cast<const TypeRegistry::Record*>(record_);
    const auto& right = *static_cast<const TypeRegistry::Record*>(other.record_);
    constexpr uint32 LayoutFlags =
        static_cast<uint32>(TypeFlags::WorldOnly) | static_cast<uint32>(TypeFlags::Abstract);
    // 앞부분 규칙을 양쪽으로 맞추면 같은 표다(필드는 같은 수에 포함 관계).
    return left.kind == TypeKind::Class && right.kind == TypeKind::Class &&
           left.ops.size == right.ops.size && left.ops.alignment == right.ops.alignment &&
           left.ops.referenceSlotCount == right.ops.referenceSlotCount &&
           left.ops.nativeType == right.ops.nativeType &&
           (left.schema.flags & LayoutFlags) == (right.schema.flags & LayoutFlags) &&
           left.schema.withinType == right.schema.withinType && SameInObjectFields(left, right) &&
           left.schema.subobjects.Size() == right.schema.subobjects.Size() &&
           detail::InheritsSubobjects(left.schema, right.schema) &&
           left.schema.interfaces.Size() == right.schema.interfaces.Size() &&
           detail::InheritsInterfaces(left.schema, right.schema);
}

uint32 TypeLease::Revision() const noexcept {
    if (!record_) {
        platform::Fatal("TypeLease::Revision called on empty lease");
    }

    // revision 번호는 등록 뒤 바뀌지 않는다.
    return static_cast<TypeRegistry::Record*>(record_)->revision;
}

bool TypeLease::IsCurrent() const noexcept {
    if (!record_) {
        platform::Fatal("TypeLease::IsCurrent called on empty lease");
    }

    return owner_->IsCurrentRecord(record_);
}

bool TypeLease::IsA(TypeId expected) const noexcept {
    if (!record_) {
        platform::Fatal("TypeLease::IsA called on empty lease");
    }

    for (auto* record = static_cast<TypeRegistry::Record*>(record_); record;
         record = record->base) {
        if (record->schema.id == expected) {
            return true;
        }
    }

    return false;
}

const InterfaceImplSchema* TypeLease::FindInterface(TypeId interfaceType) const& noexcept {
    if (!record_) {
        platform::Fatal("TypeLease::FindInterface called on empty lease");
    }

    // 클래스가 아닌 레코드의 구현 표는 등록이 비워 둔다(RegisterStruct·RegisterInterface 거부).
    for (const InterfaceImplSchema& entry :
         static_cast<TypeRegistry::Record*>(record_)->schema.interfaces) {
        if (entry.interfaceType == interfaceType) {
            return &entry;
        }
    }

    return nullptr;
}

bool TypeLease::Implements(TypeId interfaceType) const noexcept {
    return FindInterface(interfaceType) != nullptr;
}

bool TypeLease::SatisfiesReference(const TypeLease& expected) const noexcept {
    if (!record_ || !expected.record_) {
        platform::Fatal("TypeLease::SatisfiesReference called on empty lease");
    }

    switch (static_cast<TypeRegistry::Record*>(expected.record_)->kind) {
    case TypeKind::Class:
        return IsNativeA(expected.Ops().nativeType);
    case TypeKind::Interface:
        return Implements(expected.Id());
    default:
        return false;
    }
}

bool TypeLease::IsNativeA(const void* nativeType) const noexcept {
    if (!record_) {
        platform::Fatal("TypeLease::IsNativeA called on empty lease");
    }

    // nullptr는 기반 Object이며 모든 등록 타입이 만족한다. 등록 시 base 레코드의 nativeType과
    // 파생 레코드의 nativeBaseType 일치를 검증했으므로 base 사슬이 곧 C++ 상속 사슬이다.
    if (nativeType == nullptr) {
        return true;
    }

    for (auto* record = static_cast<TypeRegistry::Record*>(record_); record;
         record = record->base) {
        if (record->ops.nativeType == nativeType) {
            return true;
        }
    }

    return false;
}

bool TypeLease::SubobjectIsNativeA(usize index, const void* nativeType) const noexcept {
    if (!record_) {
        platform::Fatal("TypeLease::SubobjectIsNativeA called on empty lease");
    }

    const auto* owner = static_cast<const TypeRegistry::Record*>(record_);
    if (index >= owner->schema.subobjects.Size() || owner->subobjectTypes == nullptr) {
        return false;
    }

    if (nativeType == nullptr) {
        return true;
    }

    for (const TypeRegistry::Record* record = owner->subobjectTypes[index]; record;
         record = record->base) {
        if (record->ops.nativeType == nativeType) {
            return true;
        }
    }

    return false;
}

} // namespace rocks
