#include "ScriptClasses.h"

#include <Base/NumericLimits.h>
#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Object/ExternalFieldOps.h>
#include <Object/ObjectRefs.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Fatal.h>
#include <Platform/Memory.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <SparksVm/Vm.h>

// Sparks 클래스의 런타임 타입 등록(Docs/Design/ScriptRuntime.ko.md 10절 — SR-D8·SR-D9·SR-D10):
// TypeSchema·함수표 합성, 스크립트 필드의 객체 밖 함수표(VM instance 저장소 ↔ 엔진 상자), instance
// hook(attach·release).
namespace rocks {

namespace detail {

namespace {

constexpr LogCategory LogScriptClass{"ScriptRuntime"};

constexpr uint8 ScalarBank = static_cast<uint8>(sparks::BytecodeBank::Scalar);
constexpr uint8 RefBank = static_cast<uint8>(sparks::BytecodeBank::Ref);
constexpr uint8 BufBank = static_cast<uint8>(sparks::BytecodeBank::Buf);

// 도구 이름을 만드는 임시 버퍼 크기다(넘치면 builder가 늘린다).
constexpr usize ToolNameBytes = 128;

Guid GuidOf(const sparks::BytecodeStableId& id) noexcept {
    return Guid{id.high, id.low};
}

constexpr uint32 FlagBits(FieldFlags flag) noexcept {
    return static_cast<uint32>(flag);
}

// 준비한 쓰기다(PreparedExternalStore 안 — commit이 저장소와 교환한다).
struct PreparedSlot {
    uint64 handle = 0; // VM Ref 값(commit의 instance 번호 확인)
    uint32 instance = 0;
    uint32 at = 0;
    uint8 bank = 0;
    uint64 value = 0;
    sparks::VmBuffer* buffer = nullptr;
};

static_assert(sizeof(PreparedSlot) <= PreparedExternalStoreBytes,
              "PreparedSlot must fit in PreparedExternalStore");

PreparedSlot ReadPrepared(const PreparedExternalStore& prepared) noexcept {
    PreparedSlot slot;
    platform::MemoryCopy(&slot, prepared.bytes, sizeof(slot));
    return slot;
}

void WritePrepared(PreparedExternalStore& prepared, const PreparedSlot& slot) noexcept {
    platform::MemoryCopy(prepared.bytes, &slot, sizeof(slot));
}

// CLAS 필드 타입 표기의 Scalar 값 종류다(SR-D6 — `int`·`float`는 64비트). 대응하지 않으면 Opaque.
ValueKind ScalarKindOf(StringView type) noexcept {
    struct Entry {
        StringView name;
        ValueKind kind;
    };
    constexpr Entry Kinds[] = {{"bool", ValueKind::Bool},       {"int8", ValueKind::Int8},
                               {"int16", ValueKind::Int16},     {"int32", ValueKind::Int32},
                               {"int64", ValueKind::Int64},     {"int", ValueKind::Int64},
                               {"uint8", ValueKind::UInt8},     {"uint16", ValueKind::UInt16},
                               {"uint32", ValueKind::UInt32},   {"uint64", ValueKind::UInt64},
                               {"float32", ValueKind::Float32}, {"float64", ValueKind::Float64},
                               {"float", ValueKind::Float64}};
    for (const Entry& entry : Kinds) {
        if (entry.name == type) {
            return entry.kind;
        }
    }

    return ValueKind::Opaque;
}

// 클래스 도구 이름이다(10절 — `<모듈 경로>.<클래스>`, 경로의 `/`는 `.`, 확장자 `.spark`는 뗀다,
// 식별자가 아닌 글자는 `_`). IsTypeToolName 규칙(점으로 나눈 식별자)을 만족한다.
void AppendToolName(StringBuilderBase& out, StringView path, StringView className) noexcept {
    constexpr StringView Extension = ".spark";
    if (path.EndsWith(Extension)) {
        path = StringView(path.Data(), path.ByteCount() - Extension.ByteCount());
    }

    bool start = true;
    const auto put = [&](char c) noexcept {
        const bool letter = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
        const bool digit = c >= '0' && c <= '9';
        if (c == '.') {
            if (!start) {
                out.Append(".");
                start = true;
            }

            return;
        }

        if (start && digit) {
            out.Append("_");
        }

        out.Append(StringView(letter || digit ? &c : "_", 1));
        start = false;
    };
    for (usize at = 0; at < path.ByteCount(); ++at) {
        const char c = path.Data()[at];
        put(c == '/' || c == '\\' ? '.' : c);
    }

    put('.');
    for (usize at = 0; at < className.ByteCount(); ++at) {
        put(className.Data()[at]);
    }
}

} // namespace

struct ScriptClassOps {
    // ---- 저장소 접근 ----

    // target의 VM 저장소(게시·staged는 instance, raw는 캡처)와 필드 위치다. 없으면 오류다(raw이고
    // 캡처가 없으면 Unsupported — 엔진이 ExternalDefaults로 남긴다, XF-D10).
    struct Storage {
        uint32 instance = sparks::NoBytecodeIndex;
        Span<uint64> scalars;
        Span<uint64> refs;
        Span<sparks::VmBuffer*> buffers;
    };

    static Result<Storage> StorageOf(const ScriptFieldRecord& field,
                                     const ExternalFieldTarget& target) noexcept {
        ScriptClassRecord& record = *field.owner;
        ScriptRuntime& runtime = *record.runtime;
        Storage storage;
        if (target.handle.IsNull()) {
            if (!record.captured) {
                return Result<Storage>::Failure(ErrorCode::Unsupported);
            }

            storage.scalars =
                Span<uint64>(record.initial.scalars.Data(), record.initial.scalars.Size());
            storage.refs = Span<uint64>(record.initial.refs.Data(), record.initial.refs.Size());
            storage.buffers = Span<sparks::VmBuffer*>(record.initial.buffers.Data(),
                                                      record.initial.buffers.Size());
            return Result<Storage>::Success(storage);
        }

        auto encoded = runtime.host_.ToVm(target.handle);
        if (!encoded) {
            return Result<Storage>::Failure(encoded.Error());
        }

        storage.instance = runtime.session_.Find(encoded.Value());
        const sparks::VmInstanceStorage slots = runtime.session_.InstanceStorage(storage.instance);
        // 붙지 않은 instance다(bank 저장소는 빌 수 있다 — Ref 필드만 있는 클래스).
        if (storage.instance == sparks::NoBytecodeIndex) {
            return Result<Storage>::Failure(ErrorCode::NotFound);
        }

        storage.scalars = slots.scalars;
        storage.refs = slots.refs;
        storage.buffers = slots.buffers;
        return Result<Storage>::Success(storage);
    }

    static bool InRange(const ScriptFieldRecord& field, const Storage& storage) noexcept {
        const usize size = field.location.bank == ScalarBank ? storage.scalars.Size()
                           : field.location.bank == RefBank  ? storage.refs.Size()
                                                             : storage.buffers.Size();
        return usize(field.location.at) < size;
    }

    // ---- 값 변환(SR-D6) ----

    template <class T>
    static void FromScalar(uint64 slot, T& out) noexcept {
        if constexpr (IsSameV<T, bool>) {
            out = slot != 0;
        } else if constexpr (IsSameV<T, float>) {
            out = static_cast<float>(platform::BitCast<double>(slot));
        } else if constexpr (IsSameV<T, double>) {
            out = platform::BitCast<double>(slot);
        } else if constexpr (static_cast<T>(-1) < static_cast<T>(0)) {
            out = static_cast<T>(static_cast<int64>(slot));
        } else {
            out = static_cast<T>(slot);
        }
    }

    template <class T>
    static uint64 ToScalar(const T& value) noexcept {
        if constexpr (IsSameV<T, bool>) {
            return value ? 1 : 0;
        } else if constexpr (IsSameV<T, float>) {
            return platform::BitCast<uint64>(static_cast<double>(value));
        } else if constexpr (IsSameV<T, double>) {
            return platform::BitCast<uint64>(value);
        } else if constexpr (static_cast<T>(-1) < static_cast<T>(0)) {
            return static_cast<uint64>(static_cast<int64>(value));
        } else {
            return static_cast<uint64>(value);
        }
    }

    // ---- 객체 밖 함수표(SR-D9) ----

    template <class T>
    static Result<void> Load(const RuntimeExternalFieldOps& self, const ExternalFieldTarget& target,
                             void* box) noexcept {
        const ScriptFieldRecord& field = *static_cast<const ScriptFieldRecord*>(self.context);
        auto storage = StorageOf(field, target);
        if (!storage) {
            return Result<void>::Failure(storage.Error());
        }

        if (!InRange(field, storage.Value())) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        T& out = *static_cast<T*>(box);
        const uint32 at = field.location.at;
        if constexpr (IsSameV<T, String>) {
            const sparks::VmBuffer* buffer = storage.Value().buffers[at];
            return out.TryAssign(buffer == nullptr ? StringView() : sparks::VmStringOf(buffer));
        } else if constexpr (IsSameV<T, WeakObjectRef<Object>>) {
            // 약한 참조다: 죽은 handle은 엔진 weak 규칙(읽을 때 null)을 따른다.
            out =
                WeakObjectRef<Object>(field.owner->runtime->host_.FromVm(storage.Value().refs[at]));
            return Result<void>::Success();
        } else {
            FromScalar(storage.Value().scalars[at], out);
            return Result<void>::Success();
        }
    }

    template <class T>
    static Result<void> Prepare(const RuntimeExternalFieldOps& self,
                                const ExternalFieldTarget& target, void* box,
                                PreparedExternalStore& prepared) noexcept {
        const ScriptFieldRecord& field = *static_cast<const ScriptFieldRecord*>(self.context);
        if (target.handle.IsNull()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument); // 레코드에는 쓰지 않는다
        }

        auto storage = StorageOf(field, target);
        if (!storage) {
            return Result<void>::Failure(storage.Error());
        }

        if (!InRange(field, storage.Value())) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        ScriptRuntime& runtime = *field.owner->runtime;
        const T& value = *static_cast<const T*>(box);
        PreparedSlot slot;
        slot.handle = runtime.host_.ToVm(target.handle).Value();
        slot.instance = storage.Value().instance;
        slot.at = field.location.at;
        slot.bank = field.location.bank;
        if constexpr (IsSameV<T, String>) {
            // 상자는 dispatcher가 소멸하므로 VM 문자열로 복사해 쥔다.
            auto made = runtime.session_.Execution().NewString(value.View());
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            // 엔진 경로 쓰기도 VM SETF와 같은 instance 메모리 예산을 지킨다(넘는 값을 두면 뒤의 VM
            // Buf 쓰기가 모두 BudgetExceeded가 된다).
            if (!runtime.session_.InstanceBufferFits(slot.instance, slot.at, made.Value())) {
                runtime.session_.Execution().Release(made.Value());
                Log::Warning(
                    LogScriptClass,
                    "Engine write to script field {Field} exceeds the script instance memory "
                    "budget",
                    field.owner->name.View());
                return Result<void>::Failure(ErrorCode::CapacityExceeded);
            }

            slot.buffer = made.Value();
        } else if constexpr (IsSameV<T, WeakObjectRef<Object>>) {
            auto encoded = runtime.host_.ToVm(value.Handle());
            if (!encoded) {
                return Result<void>::Failure(encoded.Error());
            }

            slot.value = encoded.Value();
        } else {
            slot.value = ToScalar(value);
        }

        WritePrepared(prepared, slot);
        return Result<void>::Success();
    }

    static void Commit(const RuntimeExternalFieldOps& self,
                       PreparedExternalStore& prepared) noexcept {
        const ScriptFieldRecord& field = *static_cast<const ScriptFieldRecord*>(self.context);
        PreparedSlot slot = ReadPrepared(prepared);
        sparks::VmSession& session = field.owner->runtime->session_;
        // 준비 뒤 instance가 사라지거나 번호가 바뀌지 않는다(같은 객체의 묶음 게시 구간 — 회수되지
        // 않고 VM이 돌지 않는다). 교환만 한다.
        ROCKS_ASSERT(session.Find(slot.handle) == slot.instance);
        const sparks::VmInstanceStorage storage = session.InstanceStorage(slot.instance);
        if (slot.bank == BufBank) {
            sparks::VmBuffer* previous = storage.buffers[slot.at];
            storage.buffers[slot.at] = slot.buffer;
            slot.buffer = previous;
        } else {
            uint64& target =
                slot.bank == ScalarBank ? storage.scalars[slot.at] : storage.refs[slot.at];
            const uint64 previous = target;
            target = slot.value;
            slot.value = previous;
        }

        WritePrepared(prepared, slot);
    }

    static void Discard(const RuntimeExternalFieldOps& self,
                        PreparedExternalStore& prepared) noexcept {
        const ScriptFieldRecord& field = *static_cast<const ScriptFieldRecord*>(self.context);
        PreparedSlot slot = ReadPrepared(prepared);
        if (slot.buffer != nullptr) {
            field.owner->runtime->session_.Execution().Release(slot.buffer);
            slot.buffer = nullptr;
            WritePrepared(prepared, slot);
        }
    }

    template <class T, ValueKind Kind>
    static RuntimeExternalFieldOps OpsOf() noexcept {
        RuntimeExternalFieldOps ops = MakeExternalFieldOps<T, Kind>();
        ops.load = &Load<T>;
        ops.prepareStore = &Prepare<T>;
        ops.commitStore = &Commit;
        ops.discardStore = &Discard;
        return ops;
    }

    static RuntimeExternalFieldOps OpsFor(ValueKind kind) noexcept {
        switch (kind) {
        case ValueKind::Bool:
            return OpsOf<bool, ValueKind::Bool>();
        case ValueKind::Int8:
            return OpsOf<int8, ValueKind::Int8>();
        case ValueKind::Int16:
            return OpsOf<int16, ValueKind::Int16>();
        case ValueKind::Int32:
            return OpsOf<int32, ValueKind::Int32>();
        case ValueKind::Int64:
            return OpsOf<int64, ValueKind::Int64>();
        case ValueKind::UInt8:
            return OpsOf<uint8, ValueKind::UInt8>();
        case ValueKind::UInt16:
            return OpsOf<uint16, ValueKind::UInt16>();
        case ValueKind::UInt32:
            return OpsOf<uint32, ValueKind::UInt32>();
        case ValueKind::UInt64:
            return OpsOf<uint64, ValueKind::UInt64>();
        case ValueKind::Float32:
            return OpsOf<float, ValueKind::Float32>();
        case ValueKind::Float64:
            return OpsOf<double, ValueKind::Float64>();
        case ValueKind::Utf8String:
            return OpsOf<String, ValueKind::Utf8String>();
        default:
            return OpsOf<WeakObjectRef<Object>, ValueKind::WeakObjectReference>();
        }
    }

    // ---- instance hook(XF-D6) ----

    static Result<void> Attach(const RuntimeExternalInstanceOps& self, ObjectHandle handle,
                               Object&) noexcept {
        ScriptClassRecord& record =
            *static_cast<ScriptClassRecord*>(const_cast<void*>(self.context));
        ScriptRuntime& runtime = *record.runtime;
        auto encoded = runtime.host_.ToVm(handle);
        if (!encoded) {
            return Result<void>::Failure(encoded.Error());
        }

        // host 상태(바뀐 필드 자리와 대기열 자리)를 먼저 잡는다 — 실패하면 instance를 붙이지
        // 않는다.
        ScriptRuntime::InstanceState state(*runtime.allocator_);
        state.record = &record;
        if (auto reserved = state.dirty.TryReserve(record.chainFields); !reserved) {
            return reserved;
        }

        if (auto reserved = runtime.dirty_.TryReserve(runtime.instances_.Count() + 1); !reserved) {
            return reserved;
        }

        auto attached =
            runtime.session_.AttachInstance(encoded.Value(), *record.module, record.classIndex,
                                            record.captured ? &record.initial : nullptr);
        if (!attached) {
            return Result<void>::Failure(attached.Error());
        }

        if (auto inserted = runtime.instances_.Insert(encoded.Value(), Move(state)); !inserted) {
            static_cast<void>(runtime.session_.Detach(attached.Value()));
            return Result<void>::Failure(inserted.Error());
        }

        return Result<void>::Success();
    }

    static void Release(const RuntimeExternalInstanceOps& self, ObjectHandle handle) noexcept {
        ScriptClassRecord& record =
            *static_cast<ScriptClassRecord*>(const_cast<void*>(self.context));
        ScriptRuntime& runtime = *record.runtime;
        auto encoded = runtime.host_.ToVm(handle);
        if (!encoded) {
            return;
        }

        // 대기열에서 빼고(Flush가 사라진 instance를 보지 않게) instance를 뗀다.
        for (usize at = 0; at < runtime.dirty_.Size(); ++at) {
            if (runtime.dirty_[at] == encoded.Value()) {
                static_cast<void>(runtime.dirty_.TryRemoveAtSwap(at));
                break;
            }
        }

        static_cast<void>(runtime.instances_.Erase(encoded.Value()));
        static_cast<void>(runtime.session_.Detach(runtime.session_.Find(encoded.Value())));
    }

    // ---- 등록(SR-D8) ----

    static Result<void> Register(ScriptRuntime& runtime, const sparks::VmLinkedModule& linked,
                                 uint32 classIndex, StringBuilderBase& reason) noexcept {
        const sparks::BytecodeModule& bytecode = linked.Module();
        const sparks::BytecodeClass& entry = bytecode.classes[classIndex];
        const StringView className = bytecode.String(entry.name);
        const auto refuse = [&](ErrorCode error, const char* why) noexcept {
            reason.AppendFormat("Sparks class '{}': {}", className, why);
            return Result<void>::Failure(error);
        };
        if (entry.id.IsZero()) {
            return refuse(ErrorCode::InvalidArgument,
                          "has no stable TypeId (the manifest entry is still pending)");
        }

        if (entry.baseId.IsZero()) {
            return refuse(ErrorCode::InvalidArgument, "has no base TypeId");
        }

        TypeRegistry& types = runtime.host_.Registry().Types();
        auto base = types.Acquire(GuidOf(entry.baseId));
        if (!base) {
            return refuse(base.Error() == ErrorCode::NotFound ? ErrorCode::NotFound
                                                              : ErrorCode::TypeMismatch,
                          "the base class is not a registered class");
        }

        const TypeSchema& baseSchema = base.Value().Schema();
        const RuntimeTypeOps& baseOps = base.Value().Ops();
        if (baseOps.construct == nullptr) {
            return refuse(ErrorCode::Unsupported,
                          "the C++ base class is abstract (a proxy class arrives with FR3)");
        }

        uint32 baseFields = 0;
        ScriptClassRecord* sparksBase = nullptr;
        for (const UniquePtr<ScriptClassRecord>& other : runtime.classes_) {
            if (other->id == GuidOf(entry.baseId)) {
                baseFields = other->chainFields;
                sparksBase = other.Get();
            }
        }

        auto made = UniquePtr<ScriptClassRecord>::TryMake(*runtime.allocator_, *runtime.allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        ScriptClassRecord& record = *made.Value();
        record.runtime = &runtime;
        record.module = &linked;
        record.classIndex = classIndex;
        record.id = GuidOf(entry.id);
        record.chainFields = baseFields + entry.fieldCount;
        record.base = sparksBase;
        StringBuilder<ToolNameBytes> toolName(*runtime.allocator_);
        AppendToolName(toolName,
                       bytecode.path == sparks::NoBytecodeIndex ? StringView()
                                                                : bytecode.String(bytecode.path),
                       className);
        if (toolName.HasFailed() || !record.name.TryAssign(className) ||
            !record.toolName.TryAssign(toolName.View()) ||
            !record.fields.TryReserve(baseSchema.fields.Size() + entry.fieldCount) ||
            !record.fieldOps.TryReserve(baseOps.fields.Size() + entry.fieldCount) ||
            !record.scriptFields.TryReserve(entry.fieldCount)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        // 기반 필드 표와 함수표를 앞부분으로 싣는다(파생은 상속 필드의 함수표를 가져야 한다).
        for (const FieldSchema& inherited : baseSchema.fields) {
            static_cast<void>(record.fields.TryPushBack(inherited));
        }

        // 상속한 객체 밖 필드(Sparks 기반)는 등록이 채운 dispatcher 칸 없이 fieldId·external만
        // 싣는다(객체 밖 필드는 객체 안 칸이 비어야 한다 — 등록이 다시 채운다).
        for (const RuntimeFieldOps& inherited : baseOps.fields) {
            if (inherited.external != nullptr) {
                RuntimeFieldOps external;
                external.fieldId = inherited.fieldId;
                external.external = inherited.external;
                static_cast<void>(record.fieldOps.TryPushBack(external));
            } else {
                static_cast<void>(record.fieldOps.TryPushBack(inherited));
            }
        }

        // 이 클래스의 스크립트 필드(유지 자원은 VM 전용 — 싣지 않는다).
        for (uint32 at = entry.firstField; at < entry.firstField + entry.fieldCount; ++at) {
            const sparks::BytecodeTypeField& field = bytecode.classFields[at];
            if ((field.flags & sparks::BytecodeFieldHeld) != 0) {
                continue;
            }

            if ((field.attributes & sparks::BytecodeFieldSubobject) != 0) {
                return refuse(ErrorCode::Unsupported,
                              "component construction fields arrive in EI2f (default subobjects)");
            }

            if (field.id.IsZero()) {
                return refuse(
                    ErrorCode::InvalidArgument,
                    "a field has no stable FieldId (the manifest entry is still pending)");
            }

            ValueType value{};
            const StringView type =
                field.type == sparks::NoBytecodeIndex ? StringView() : bytecode.String(field.type);
            if (field.slots == 1 && field.bank == ScalarBank) {
                value.kind = ScalarKindOf(type);
            } else if (field.slots == 1 && field.bank == BufBank && type == "string") {
                value.kind = ValueKind::Utf8String;
            } else if (field.slots == 1 && field.bank == RefBank && !field.targetId.IsZero()) {
                // 객체 필드는 대상 TypeId의 약한 참조다(XF-D5) — 엔진 경로가 다른 타입을 넣지
                // 못한다.
                // 자기 자신·이 runtime의 Sparks 클래스는 등록 전이어도 받는다(자기 참조·같은 모듈
                // 뒤 클래스·상호 참조 — weak 대상은 등록을 요구하지 않는다), 엔진 타입은 등록돼
                // 있어야 한다.
                const TypeId target = GuidOf(field.targetId);
                if (types.AcquireValueType(target, TypeKind::Interface)) {
                    // 엔진 참조 쓰기·로드는 기대 타입을 클래스(native 키)로만 대조한다 — interface
                    // 대상은 엔진 경로가 쓸 수 없어 반쪽 동작이 된다(EI2f).
                    return refuse(ErrorCode::Unsupported,
                                  "interface-typed object fields arrive in EI2f (engine reference "
                                  "checks for interface targets)");
                }

                if (target != record.id && !runtime.host_.IsScriptClass(target) &&
                    !types.Acquire(target)) {
                    return refuse(ErrorCode::NotFound,
                                  "an object field's target type is not registered");
                }

                value = ValueType{ValueKind::WeakObjectReference, target};
            }

            if (value.kind == ValueKind::Opaque) {
                return refuse(ErrorCode::Unsupported,
                              "a field type has no engine value mapping yet (EI2f)");
            }

            auto fieldMade = UniquePtr<ScriptFieldRecord>::TryMake(*runtime.allocator_);
            if (!fieldMade) {
                return Result<void>::Failure(fieldMade.Error());
            }

            ScriptFieldRecord& script = *fieldMade.Value();
            script.owner = &record;
            script.id = GuidOf(field.id);
            script.kind = value.kind;
            if (!runtime.session_.FieldLocation(linked, classIndex, at, script.location)) {
                return refuse(ErrorCode::InvalidArgument, "a field has no storage location");
            }

            script.ops = OpsFor(value.kind);
            script.ops.context = &script;
            // FieldFlags(10절): 모두 Notify, `@edit`·`@save`가 없으면 Transient, `@save`는
            // SaveGame, `let`은 ReadOnly.
            const bool stored =
                (field.attributes & (sparks::BytecodeFieldEdit | sparks::BytecodeFieldSave)) != 0;
            FieldSchema schema;
            schema.id = script.id;
            schema.kind = FieldKind::Value;
            schema.flags =
                FlagBits(FieldFlags::Notify) | (stored ? 0u : FlagBits(FieldFlags::Transient)) |
                ((field.attributes & sparks::BytecodeFieldSave) != 0
                     ? FlagBits(FieldFlags::SaveGame)
                     : 0u) |
                ((field.attributes & sparks::BytecodeFieldLet) != 0 ? FlagBits(FieldFlags::ReadOnly)
                                                                    : 0u);
            const StringView name = bytecode.String(field.name);
            schema.name = Span<const char>(name.Data(), name.ByteCount());
            schema.value = value;
            RuntimeFieldOps ops;
            ops.fieldId = script.id;
            ops.external = &script.ops;
            static_cast<void>(record.fields.TryPushBack(schema));
            static_cast<void>(record.fieldOps.TryPushBack(ops));
            static_cast<void>(record.scriptFields.TryPushBack(Move(fieldMade.Value())));
        }

        // 초기값 캡처(SR-D10 — NeedsInit이면 attach는 0 값, raw load는 Unsupported).
        auto captured = runtime.session_.CaptureInitialValues(linked, classIndex, record.initial);
        if (!captured) {
            return Result<void>::Failure(captured.Error());
        }

        record.captured = captured.Value() == sparks::VmCaptureOutcome::Captured;

        // TypeSchema(SR-D8): 기반의 subobject·interface·Within·EditorOnly 목록을 그대로, 함수 표는
        // 비운다(FD10), Abstract는 물려받지 않는다.
        TypeSchema schema;
        schema.id = record.id;
        schema.version = 1;
        schema.fields = record.fields.View();
        schema.name = Span<const char>(record.name.View().Data(), record.name.View().ByteCount());
        schema.baseType = GuidOf(entry.baseId);
        schema.flags = baseSchema.flags & ~static_cast<uint32>(TypeFlags::Abstract);
        schema.toolName =
            Span<const char>(record.toolName.View().Data(), record.toolName.View().ByteCount());
        schema.withinType = baseSchema.withinType;
        schema.editorOnlyFieldIds = baseSchema.editorOnlyFieldIds;
        schema.subobjects = baseSchema.subobjects;
        schema.subobjectListField = baseSchema.subobjectListField;
        schema.subobjectRootField = baseSchema.subobjectRootField;
        schema.subobjectAttachField = baseSchema.subobjectAttachField;
        schema.interfaces = baseSchema.interfaces;

        // RuntimeTypeOps(10절): 기반 것을 그대로 두되 native 기반은 기반 native(같은 C++ 객체),
        // 함수표는 비우고, 필드 함수표와 instance hook을 바꾼다. module(ModuleLease)은 비운다 —
        // 기반 레코드가 의존 계수로 붙잡혀 기반 모듈 코드가 살아 있고, 이 runtime의 코드(hook·
        // 함수표)는 종료 순서(등록 해제 뒤 runtime 소멸 — SR-D2)가 지킨다.
        RuntimeTypeOps ops;
        ops.size = baseOps.size;
        ops.alignment = baseOps.alignment;
        ops.nativeType = baseOps.nativeType;
        ops.construct = baseOps.construct;
        ops.destroy = baseOps.destroy;
        ops.trace = baseOps.trace;
        ops.fields = record.fieldOps.View();
        ops.nativeBaseType = baseOps.nativeType;
        ops.parallelTraceSafe = baseOps.parallelTraceSafe;
        ops.hasStrongReferences = baseOps.hasStrongReferences;
        ops.completeFieldLayout = baseOps.completeFieldLayout;
        // native 파생 base(조상 배치 선언 — LevelPackage 3.6절)의 Sparks 파생도 그 배치로 저장한다.
        ops.ancestorFieldLayout = baseOps.ancestorFieldLayout;
        ops.generatedFieldCodecs = baseOps.generatedFieldCodecs;
        ops.referenceLayout = baseOps.referenceLayout;
        ops.events = baseOps.events;
        ops.subobjects = baseOps.subobjects;
        ops.initSubobjectDefaults = baseOps.initSubobjectDefaults;
        ops.subobjectListAccess = baseOps.subobjectListAccess;
        ops.subobjectRootAccess = baseOps.subobjectRootAccess;
        ops.subobjectAttachAccess = baseOps.subobjectAttachAccess;
        ops.editHooks = baseOps.editHooks;
        ops.externalInstance.context = &record;
        ops.externalInstance.attach = &Attach;
        ops.externalInstance.release = &Release;
        auto registered = types.Register(schema, Move(ops));
        if (!registered) {
            runtime.session_.ReleaseInitialValues(record.initial);
            reason.AppendFormat("Sparks class '{}': the type registry refused it ({})", className,
                                ErrorCodeName(registered.Error()));
            return Result<void>::Failure(registered.Error());
        }

        record.token = registered.Value();
        record.registered = true;
        if (auto pushed = runtime.classes_.TryPushBack(Move(made.Value())); !pushed) {
            static_cast<void>(types.Unregister(record.token));
            runtime.session_.ReleaseInitialValues(record.initial);
            return pushed;
        }

        return Result<void>::Success();
    }
};

} // namespace detail

Result<void> ScriptRuntime::RegisterClasses(const sparks::VmLinkedModule& linked,
                                            StringBuilderBase& reason) noexcept {
    const usize first = classes_.Size();
    const sparks::BytecodeModule& bytecode = linked.Module();
    // CLAS는 같은 모듈 기반이 앞선다(verifier) — 순서대로 등록하면 기반이 먼저다.
    for (uint32 index = 0; index < bytecode.classes.Size(); ++index) {
        if (auto registered = detail::ScriptClassOps::Register(*this, linked, index, reason);
            !registered) {
            RollbackClasses(first);
            return registered;
        }
    }

    // 레코드 대조(SR-D13): 등록한 클래스마다 탐침 객체로 본다 — 어긋나면 등록을 되돌린다.
    for (usize at = first; at < classes_.Size(); ++at) {
        if (auto probed = ProbeDefaults(*classes_[at], reason); !probed) {
            RollbackClasses(first);
            return probed;
        }
    }

    return Result<void>::Success();
}

void ScriptRuntime::RollbackClasses(usize first) noexcept {
    TypeRegistry& types = host_.Registry().Types();
    while (classes_.Size() > first) {
        detail::ScriptClassRecord& record = *classes_[classes_.Size() - 1];
        // 방금 등록한 타입이라 객체가 없다(탐침은 회수했다) — 해제가 실패하면 함수표가 해제될
        // 문맥을 가리키게 되므로 계약 위반이다.
        if (auto removed = types.Unregister(record.token); !removed) {
            platform::Fatal("Rollback of a just-registered Sparks class failed");
        }
        session_.ReleaseInitialValues(record.initial);
        static_cast<void>(classes_.TryRemoveAt(classes_.Size() - 1));
    }
}

Result<void> ScriptRuntime::UnregisterClasses() noexcept {
    TypeRegistry& types = host_.Registry().Types();
    while (!classes_.IsEmpty()) {
        detail::ScriptClassRecord& record = *classes_[classes_.Size() - 1];
        if (auto removed = types.Unregister(record.token); !removed) {
            return removed;
        }

        session_.ReleaseInitialValues(record.initial);
        static_cast<void>(classes_.TryRemoveAt(classes_.Size() - 1));
    }

    return Result<void>::Success();
}

} // namespace rocks
