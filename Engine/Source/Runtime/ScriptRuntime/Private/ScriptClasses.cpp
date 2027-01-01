#include "ScriptClasses.h"
#include "ScriptModuleOrder.h"

#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Containers/OrderedSet.h>
#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Localization/Text.h>
#include <Object/ClassRef.h>
#include <Object/ExternalFieldOps.h>
#include <Object/ObjectRefs.h>
#include <Object/ObjectRegistry.h>
#include <Object/PathTarget.h>
#include <Object/SoftObjectRef.h>
#include <Object/SubobjectDefaultsContext.h>
#include <Object/ConstructionContext.h>
#include <Platform/Fatal.h>
#include <Platform/Memory.h>
#include <ScriptRuntime/ScriptClock.generated.h>
#include <ScriptRuntime/ScriptHost.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptRuntime/ScriptToolName.h>
#include <SparksVm/Vm.h>
#include <Tags/Tag.generated.h>

#include "ScriptTagValues.h"
#include "ScriptTypeRefusal.h"

// Sparks 클래스의 런타임 타입 등록(Docs/Design/ScriptRuntime/README.ko.md 10절 —
// SR-D8·SR-D9·SR-D10): TypeSchema·함수표 합성, 스크립트 필드의 객체 밖 함수표(VM instance 저장소 ↔
// 엔진 상자), instance hook(attach·release).
namespace rocks {

namespace detail {

namespace {

constexpr LogCategory LogScriptClass{"ScriptRuntime"};

constexpr uint8 ScalarBank = static_cast<uint8>(sparks::BytecodeBank::Scalar);
constexpr uint8 RefBank = static_cast<uint8>(sparks::BytecodeBank::Ref);
constexpr uint8 BufBank = static_cast<uint8>(sparks::BytecodeBank::Buf);

// 도구 이름을 만드는 임시 버퍼 크기다(넘치면 builder가 늘린다).
constexpr usize ToolNameBytes = 128;

// 기본 뿌리 component의 소유 필드·객체 이름이다(f9-D2 — UE DefaultSceneRoot와 같다).
constexpr StringView DefaultRootName = "DefaultSceneRoot";

Guid GuidOf(const sparks::BytecodeStableId& id) noexcept {
    return Guid{id.high, id.low};
}

constexpr uint32 FlagBits(FieldFlags flag) noexcept {
    return static_cast<uint32>(flag);
}

// prepared 고정 저장소 안에 두는 Scalar slot 수다(4 slot — vec4·quat·Color까지, Transform은 host
// 블록 — 12절 EI2f8a).
constexpr usize InlineSlots = 4;

// Soft 필드의 Scalar slot 수다([있음, AssetLo, AssetHi] — 12절 EI2f3).
constexpr uint8 SoftSlots = 3;

// 준비한 쓰기다(PreparedExternalStore 안 — commit이 저장소와 교환한다). count개 Scalar slot은
// InlineSlots 이하면 values, 넘으면 owned(host 블록)다. Buf는 owned가 VM 버퍼다. Ref는 values[0].
struct PreparedSlot {
    uint64 handle = 0; // VM Ref 값(commit의 instance 번호 확인)
    uint32 instance = 0;
    uint32 at = 0;
    uint8 bank = 0;
    uint8 count = 1;
    // 준비한 runtime의 공유 객체 자리다(commit·discard dispatch — 16장 20.3절 g2-D3).
    uint16 provider = NoScriptTypeShareSlot;
    void* owned = nullptr;
    uint64 values[InlineSlots] = {};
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

// CLAS 필드 타입 표기의 수학 미러다(12절 EI2f8a — 엔진 필드는 double 판, Color만 LinearColor).
// 수학 타입이 아니면 null이다.
const script_math::MathMirror* MathFieldMirror(StringView type) noexcept {
    struct Entry {
        StringView name;
        TypeId type;
    };
    const Entry Types[] = {{"vec2", TypeIdOf<Vec2d>()},
                           {"vec3", TypeIdOf<Vec3d>()},
                           {"vec4", TypeIdOf<Vec4d>()},
                           {"quat", TypeIdOf<Quatd>()},
                           {"Rotator", TypeIdOf<Rotator<double>>()},
                           {"Color", TypeIdOf<LinearColor>()},
                           {"Transform", TypeIdOf<Transform>()}};
    for (const Entry& entry : Types) {
        if (entry.name == type) {
            return script_math::FindMathMirror(entry.type);
        }
    }

    return nullptr;
}

// 타입 표기가 이 모듈 TYPE 표의 enum(Sparks enum) 이름인지다(12절 EI2f8b — 모듈 자기 선언이라
// 이름으로 본다, TYPE 표에는 id가 없다).
bool IsModuleType(const sparks::BytecodeModule& module, StringView name,
                  sparks::BytecodeTypeKind kind) noexcept {
    for (const sparks::BytecodeType& type : module.types) {
        if (type.kind == kind && module.String(type.name) == name) {
            return true;
        }
    }

    return false;
}

// `Map<K, V>` 표기의 안쪽(`K, V`)을 최상위 쉼표에서 키·값 표기로 나눈다(12절 EI2f8d2b3 — 값
// 표기는 `Soft<A>`처럼 꺾쇠를 담을 수 있다). 쉼표가 없거나 한쪽이 비면 거짓이다.
bool SplitMapType(StringView inner, StringView& key, StringView& value) noexcept {
    uint32 depth = 0;
    for (usize at = 0; at < inner.ByteCount(); ++at) {
        const char letter = inner.Data()[at];
        if (letter == '<') {
            ++depth;
        } else if (letter == '>') {
            depth = depth == 0 ? 0 : depth - 1;
        } else if (letter == ',' && depth == 0) {
            usize start = at + 1;
            while (start < inner.ByteCount() && inner.Data()[start] == ' ') {
                ++start;
            }

            key = StringView(inner.Data(), at);
            value = StringView(inner.Data() + start, inner.ByteCount() - start);
            return key.ByteCount() != 0 && value.ByteCount() != 0;
        }
    }

    return false;
}

// 언어 enum `Clock`의 표기다(엔진 값 형식은 ScriptClock — 23장 27.5절 g3-D1).
constexpr StringView ClockTypeName = "Clock";
constexpr StringView ClockOptionalName = "Clock?";

// ScriptClock이 등록되지 않은 registry의 `Clock` 필드·멤버·원소 거부 사유다(27.5절 g3-D2).
constexpr const char* UnregisteredScriptClock =
    "the script clock enum rocks::ScriptClock is not registered (RegisterScriptRuntimeTypes)";

// 등록되지 않은 Sparks enum을 가리키는 필드의 거부 사유다(12절 EI2f8e2 — 선언 모듈이 등록한다).
constexpr const char* UnregisteredSparksEnum =
    "the Sparks enum is not registered (its manifest case ids are pending, or its declaring "
    "module is not registered yet - register modules in import order)";

// 등록되지 않은 Sparks struct를 가리키는 필드·원소·멤버의 거부 사유다(12절 EI2f8e3d — 선언
// 모듈이 등록한다).
constexpr const char* UnregisteredSparksStruct =
    "the Sparks struct is not registered (its manifest ids are pending, it holds a pending struct "
    "or enum, or its declaring module is not registered yet - register modules in import order)";

// interface를 대상으로 하는 Soft 필드·원소·키의 거부 사유다(12절 EI2f10 f10-D5 — 소프트 참조는
// 에셋 객체 경로다, UE에도 interface 소프트 참조가 없다).
constexpr const char* SoftInterfaceTarget =
    "a Soft reference cannot target an interface (soft references name asset objects)";

// 에셋 값 Set 원소·Map 키의 거부 사유다(25장 29.7절 a2-D6 — 에셋 값에는 같음 비교가 없다).
constexpr const char* AssetValueKey =
    "asset values have no equality, so they cannot be set elements or map keys";

// target이 등록된 엔진 interface인지다(EI2f10 — interface 대상 weak 참조는 받고 Soft는 거부한다).
bool IsInterfaceTarget(TypeRegistry& types, TypeId target) noexcept {
    return target != TypeId{} &&
           static_cast<bool>(types.AcquireValueType(target, TypeKind::Interface));
}

// 등록하지 않은 이 모듈 Sparks struct와 그 사유·오류다(12절 EI2f8e3d — 발급 대기, 아직 엔진 대응이
// 없는 멤버 형식, 그런 struct·enum을 담은 멤버). 그 struct를 쓰는 필드·원소·Map 값·멤버가 이
// 사유와 오류로 거부된다(VM 안에서만 쓰는 struct는 모듈 등록을 막지 않는다).
struct SkippedStruct {
    explicit SkippedStruct(Allocator& allocator) noexcept : why(allocator) {
    }

    StringView name;
    ErrorCode error = ErrorCode::NotFound;
    String why;
};

// Sparks enum case 수 상한이다(Core RegisterEnum의 열거자 상한과 같다).
constexpr usize MaxSparksEnumCases = 4096;

// CLAS 필드 타입 표기·배치의 태그 필드 종류다(18장 22.5절 a2-D5 — 표기와 배치가 다 맞아야 한다).
ScriptTagField TagFieldOf(StringView type, uint8 bank, uint8 slots) noexcept {
    if (type == "Tag" && bank == ScalarBank && slots == 1) {
        return ScriptTagField::Tag;
    }

    if (type == "Tag?" && bank == ScalarBank && slots == script_tags::TagSlots) {
        return ScriptTagField::OptionalTag;
    }

    return type == "TagSet" && bank == BufBank && slots == 1 ? ScriptTagField::TagSet
                                                             : ScriptTagField::None;
}

// 원소·Map 값 형식 type이 언어 값 `Tag`(엔진 tags::Tag 칸)인지다.
bool IsTagValue(const ValueType& type) noexcept {
    return type.kind == ValueKind::Struct && type.type == TypeIdOf<tags::Tag>();
}

// CLAS 필드 타입 표기가 `Soft<…>?`(SL 3.6 정규형 — 12절 EI2f8a)인지다.
bool IsSoftFieldType(StringView type) noexcept {
    return type.StartsWith("Soft<") && type.EndsWith(">?");
}

// CLAS 필드·TYPE 멤버 타입 표기가 `Soft<…>`(빈 값 없는 Soft — 25장 29.30절 c3-D2)인지다.
bool IsRequiredSoftFieldType(StringView type) noexcept {
    return type.StartsWith("Soft<") && type.EndsWith(">");
}

// Sparks 타입 표기가 host 값 타입(`InputAction`·`InputAction?`)인지다(23장 27.15절 g5b-D1).
bool IsHostValueType(StringView type) noexcept {
    return type == "InputAction" || type == "InputAction?";
}

// 클래스 필드 타입 표기의 컨테이너다. kind는 엔진 값 종류(컨테이너가 아니면 Opaque), inner는
// `<>` 안이다. 표준 복제 컨테이너(56장 7b-D29)는 보통 컨테이너와 같은 종류로 싣고, `NetArray`·
// `NetList`는 원소 ID가 있다(elementIds).
struct ContainerNotation {
    ValueKind kind = ValueKind::Opaque;
    bool elementIds = false;
    StringView inner;
};

ContainerNotation ContainerNotationOf(StringView type) noexcept {
    struct Entry {
        StringView head;
        ValueKind kind;
        bool elementIds;
    };
    constexpr Entry Heads[] = {
        {"Array<", ValueKind::Array, false},  {"Set<", ValueKind::Set, false},
        {"Map<", ValueKind::Map, false},      {"NetArray<", ValueKind::Array, true},
        {"NetList<", ValueKind::Array, true}, {"NetSet<", ValueKind::Set, false},
        {"NetMap<", ValueKind::Map, false}};
    if (type.EndsWith(">")) {
        for (const Entry& entry : Heads) {
            if (type.StartsWith(entry.head)) {
                const usize head = entry.head.ByteCount();
                return {entry.kind, entry.elementIds,
                        StringView(type.Data() + head, type.ByteCount() - head - 1)};
            }
        }
    }

    return {};
}

// 원소·키·멤버 칸 분류가 함께 돌려주는 host 값 자리다(25장 29.7절 a2-D2 — Guid 칸의 InputAction,
// 소프트 참조 칸의 Asset. 같은 칸 종류의 `Soft<T>`와 가른다). required는 `T?`가 아닌 자리다(a2-D5).
struct HostValueSlot {
    ScriptHostValueKind kind = ScriptHostValueKind::None;
    bool required = false;
};

// 루트 객체 타입 `Object`의 필드·원소 표기다(49장 ob-D3 — 대상 TypeId 없이 표기로 구별한다).
constexpr StringView ObjectRootNotation = "Object";
constexpr StringView OptionalObjectRootNotation = "Object?";

// Sparks 타입 표기가 `T?`(없음이 있는 자리)인지다.
bool IsOptionalNotation(StringView type) noexcept {
    return type.EndsWith("?");
}

// 필드·멤버에 지연 표지(`FieldFlags::LazyLoad`)를 다는지다(25장 29.27절 c-D2): 칸이 담은 소프트
// 참조가 있고 모두 Sparks `Soft<…>`다. 에셋 `T`(host 값 Asset)가 섞이면 Hard가 이긴다 — 지연으로
// 두면 하드 값을 담는 패키지가 그 에셋을 읽지 않는다.
bool LazySoftSlots(const ValueType& value, const ValueType& element, const ValueType& key,
                   const HostValueSlot& valueHost, const HostValueSlot& elementHost,
                   const HostValueSlot& keyHost) noexcept {
    bool soft = false;
    bool hard = false;
    const auto note = [&](const ValueType& type, const HostValueSlot& host) noexcept {
        if (type.kind != ValueKind::SoftObjectReference) {
            return;
        }

        if (host.kind == ScriptHostValueKind::Asset) {
            hard = true;
        } else {
            soft = true;
        }
    };
    note(value, valueHost);
    note(element, elementHost);
    note(key, keyHost);
    return soft && !hard;
}

// 필드·멤버에 느슨한 참조 표지(`FieldFlags::LooseReference`)를 다는지다(52장 e1-D1): 없을 수 있는
// 객체 참조 `T?`와, 사라진 원소의 자리가 null로 남는 `Array<T>`다. `T`는 대상과 함께 상주한다.
bool IsLooseNotation(const ValueType& value, const ValueType& element, StringView type) noexcept {
    return value.kind == ValueKind::WeakObjectReference
               ? type.EndsWith("?")
               : value.kind == ValueKind::Array && element.kind == ValueKind::WeakObjectReference;
}

// CLAS 필드 타입 표기가 `Class<…>`(Scalar 1)·`Class<…>?`(Scalar 2)인지다(23장 27.7절 g4a-D2).
bool IsClassFieldType(StringView type, uint32 slots) noexcept {
    return type.StartsWith("Class<") &&
           ((slots == 1 && type.EndsWith(">")) || (slots == 2 && type.EndsWith(">?")));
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

// reload 준비 중이면 아직 적용하지 않은 VM 쌍이다(다른 모듈 기반을 새 revision에서 찾게 한다).
Span<const sparks::VmReloadModule> PendingOf(const ScriptRevisionStage* stage) noexcept {
    return stage != nullptr ? stage->pending : Span<const sparks::VmReloadModule>();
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

    // ---- 공유 등록 dispatch(16장 20.3절 g2-D3) ----

    // runtime의 공유 클래스 번호 기록이다(runtime이 null이거나 그 클래스가 없으면 null).
    static ScriptClassRecord* SharedRecordIn(const ScriptRuntime* runtime, uint32 shared) noexcept {
        return runtime != nullptr && shared < runtime->shared_.Size() ? runtime->shared_[shared]
                                                                      : nullptr;
    }

    // 공유 클래스를 가진 첫 자리의 기록이다(기본값 읽기 — 캡처는 어느 runtime 것이든 같다).
    static ScriptClassRecord* AnySharedRecord(const ScriptTypeShare& share,
                                              uint32 shared) noexcept {
        for (uint32 slot = 0; slot < MaxScriptTypeShareRuntimes; ++slot) {
            if (ScriptClassRecord* found =
                    SharedRecordIn(share.RuntimeAt(static_cast<uint16>(slot)), shared)) {
                return found;
            }
        }

        return nullptr;
    }

    static void NoRuntimeFor(const ScriptClassRecord& context) noexcept {
        Log::Error(LogScriptClass,
                   "Sparks class {Class} has no runtime bound to the object's registry (no "
                   "session for that World, or its session did not load the class)",
                   context.toolName.View());
    }

    // registry를 묶은 runtime의 같은 클래스 기록이다. defaults(null handle — 클래스 기본값
    // 읽기)면 그 runtime이 클래스를 갖지 않을 때 클래스를 가진 첫 자리의 기록이다. 없으면 원인
    // 로그 뒤 null이다.
    static ScriptClassRecord* ClassForRegistry(const ScriptClassRecord& context,
                                               const ObjectRegistry* registry,
                                               bool defaults) noexcept {
        const ScriptTypeShare& share = *context.share;
        ScriptClassRecord* found = SharedRecordIn(share.RuntimeFor(registry), context.shared);
        if (found == nullptr && defaults) {
            found = AnySharedRecord(share, context.shared);
        }

        if (found == nullptr) {
            NoRuntimeFor(context);
        }

        return found;
    }

    // handle의 Registry(domain)를 묶은 runtime의 같은 클래스 기록이다(없으면 null — 로그는
    // 호출자가 정한다: release·수명 통로는 travel 뒤 옛 World 객체에서 정상으로 없다).
    static ScriptClassRecord* ClassForHandle(const ScriptClassRecord& context,
                                             ObjectHandle handle) noexcept {
        return SharedRecordIn(context.share->RuntimeForDomain(handle.registry), context.shared);
    }

    // record에서 context 필드의 기록이다(29장 32.7절 b-D3): 번호 칸이 같은 FieldId면 그 칸이고,
    // 아니면(R2 reload가 필드를 더하거나 빼 번호가 밀렸다 — 옛 revision 함수표) FieldId로 찾는다.
    // 없으면(지운 필드) null이다.
    static const ScriptFieldRecord* FieldIn(const ScriptClassRecord& record,
                                            const ScriptFieldRecord& context) noexcept {
        if (context.index < record.scriptFields.Size() &&
            record.scriptFields[context.index]->id == context.id) {
            return record.scriptFields[context.index].Get();
        }

        for (const UniquePtr<ScriptFieldRecord>& field : record.scriptFields) {
            if (field->id == context.id) {
                return field.Get();
            }
        }

        return nullptr;
    }

    // 객체 밖 필드 연산의 대상 runtime 필드 기록이다(없으면 원인 로그 뒤 null).
    static const ScriptFieldRecord* FieldFor(const RuntimeExternalFieldOps& self,
                                             const ExternalFieldTarget& target) noexcept {
        const ScriptFieldRecord& context = *static_cast<const ScriptFieldRecord*>(self.context);
        const ScriptClassRecord* record =
            ClassForRegistry(*context.owner, target.registry, target.handle.IsNull());
        if (record == nullptr) {
            return nullptr;
        }

        const ScriptFieldRecord* found = FieldIn(*record, context);
        if (found == nullptr) {
            Log::Error(LogScriptClass,
                       "Sparks field {Field} of class {Class} is no longer declared (the object "
                       "still uses an older class revision)",
                       context.name, record->name.View());
            return nullptr;
        }

        // 같은 FieldId라도 형식이나 담은 struct revision이 바뀌었으면 옛 함수표의 칸 해석이 맞지
        // 않는다(29장 32.15절 b4b-D7).
        if (found != &context && !SameFieldShape(*found, context)) {
            Log::Error(LogScriptClass,
                       "Sparks field {Field} of class {Class} changed its type (the object still "
                       "uses an older class revision)",
                       context.name, record->name.View());
            return nullptr;
        }

        return found;
    }

    static bool SameValueType(const ValueType& left, const ValueType& right) noexcept {
        return left.kind == right.kind && left.type == right.type;
    }

    // 두 필드 기록의 형식(값·원소·키)과 담은 struct revision이 같은지다(b4b-D7).
    static bool SameFieldShape(const ScriptFieldRecord& left,
                               const ScriptFieldRecord& right) noexcept {
        if (left.kind != right.kind || !SameValueType(left.value, right.value) ||
            !SameValueType(left.element, right.element) || !SameValueType(left.key, right.key) ||
            left.structType.IsValid() != right.structType.IsValid()) {
            return false;
        }

        return !left.structType.IsValid() ||
               left.structType.Revision() == right.structType.Revision();
    }

    // 준비한 runtime(준비 저장소의 자리)의 필드 기록이다. 준비와 commit·discard 사이에 runtime은
    // 떠나지 않는다(같은 게시 구간).
    static const ScriptFieldRecord& PreparedField(const RuntimeExternalFieldOps& self,
                                                  const PreparedSlot& slot) noexcept {
        const ScriptFieldRecord& context = *static_cast<const ScriptFieldRecord*>(self.context);
        const ScriptClassRecord* record =
            SharedRecordIn(context.owner->share->RuntimeAt(slot.provider), context.owner->shared);
        const ScriptFieldRecord* found = record == nullptr ? nullptr : FieldIn(*record, context);
        if (found == nullptr) {
            platform::Fatal("Prepared Sparks field store outlived its runtime or its field");
        }

        return *found;
    }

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
        // 붙지 않은 instance다(bank 저장소는 빌 수 있다 — Ref 필드만 있는 클래스). attach가 성공한
        // 객체에서 instance가 없는 것은 수명 통로가 뗀 뒤뿐이다(Destroy·spawn 실패 — 회수 전, 14절
        // EI3b1b).
        if (storage.instance == sparks::NoBytecodeIndex) {
            return Result<Storage>::Failure(ErrorCode::Destroyed);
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
        return usize(field.location.at) + field.location.slots <= size;
    }

    // 준비의 Scalar slot 자리다(인라인 또는 host 블록).
    static uint64* PreparedValues(PreparedSlot& slot) noexcept {
        return slot.count > InlineSlots ? static_cast<uint64*>(slot.owned) : slot.values;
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

    // 엔진 실수 값이 VM에 넣을 수 있는 유한 값인지다(host 경계의 VM 실수는 유한 — SparksVm V8,
    // 12절 EI2f4 양방향 규칙). 실수가 아니면 늘 참이다. 아니면 필드 이름과 함께 원인 로그를 남긴다.
    template <class T>
    static bool FiniteForVm(const ScriptFieldRecord& field, const T& value) noexcept {
        if constexpr (IsSameV<T, float> || IsSameV<T, double>) {
            if (!math::IsFinite(static_cast<double>(value))) {
                Log::Error(LogScriptClass,
                           "Engine write to script field {Field} of {Class} was rejected: the "
                           "value is not finite",
                           field.name, field.ownerName);
                return false;
            }
        }

        return true;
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
        const ScriptFieldRecord* resolved = FieldFor(self, target);
        if (resolved == nullptr) {
            return Result<void>::Failure(ErrorCode::WrongContext);
        }

        const ScriptFieldRecord& field = *resolved;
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
        } else if constexpr (IsSameV<T, Text>) {
            // null은 빈 Text다(19장 b-D5). 다른 종류의 버퍼는 저장소 손상이다.
            const Text* text = nullptr;
            if (!ScriptHost::TextOfBuffer(storage.Value().buffers[at], text)) {
                return Result<void>::Failure(ErrorCode::CorruptData);
            }

            out = text != nullptr ? text->Clone() : Text();
            return Result<void>::Success();
        } else if constexpr (IsSameV<T, WeakObjectRef<Object>>) {
            // 약한 참조다: 죽은 handle은 엔진 weak 규칙(읽을 때 null)을 따른다.
            out = WeakObjectRef<Object>(field.runtime->host_.FromVm(storage.Value().refs[at]));
            return Result<void>::Success();
        } else if constexpr (IsSameV<T, SoftObjectRef<Object>>) {
            out.objectPath.Clear();
            // 에셋 값 필드는 VM host 값 → 에셋 id다(25장 29.7절 a2-D3 — 0은 빈 참조).
            if (field.hostValue != ScriptHostValueKind::None) {
                out.asset = AssetId{};
                return field.runtime->host_.HostValueToId(field.hostValue, storage.Value().refs[at],
                                                          field.name, out.asset.value);
            }

            // `Soft<T>?` [있음, AssetLo, AssetHi]·`Soft<T>` [AssetLo, AssetHi] → 에셋만 담은
            // 참조(경로 없음 — 12절 EI2f8a, 25장 29.30절 c3-D2).
            Guid asset{};
            if (!ScriptHost::SoftOfSlots(storage.Value().scalars.Data() + at, field.location.slots,
                                         field.name, asset)) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            out.asset = AssetId{asset};
            return Result<void>::Success();
        } else if constexpr (IsSameV<T, ClassRef<Object>>) {
            // `Class<T>`는 [번호], `Class<T>?`는 [있음, 번호]다(23장 27.7절 g4a-D2 — 없음은 null).
            TypeId type{};
            if (!field.runtime->host_.ClassOfSlots(storage.Value().scalars.Data() + at,
                                                   field.location.slots, field.name, type)) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            out = ClassRef<Object>(type);
            return Result<void>::Success();
        } else if constexpr (IsSameV<T, Guid>) {
            // host 값 필드(InputAction)는 VM 번호 → 엔진 id다(23장 27.13절 g5-D3 — 0은 빈 Guid).
            return field.runtime->host_.HostValueToId(field.hostValue, storage.Value().refs[at],
                                                      field.name, out);
        } else {
            FromScalar(storage.Value().scalars[at], out);
            return Result<void>::Success();
        }
    }

    // 준비를 마친다(18절 e2-D1): 준비 칸을 쓰고 VM 쓰기 기록(시작 값 — commit 전 값, Changed
    // 자리)에 넣는다. 기록이 실패하면 준비한 값을 거두고 그 실패를 돌려준다.
    static Result<void> FinishPrepare(const RuntimeExternalFieldOps& self,
                                      const ScriptFieldRecord& field, const PreparedSlot& slot,
                                      PreparedExternalStore& prepared) noexcept {
        PreparedSlot stored = slot;
        stored.provider = field.runtime->shareSlot_;
        WritePrepared(prepared, stored);
        auto noted = field.runtime->session_.NoteExternalWrite(
            slot.instance, sparks::VmEventKey{field.keyPath, field.keyName}, slot.bank, slot.at,
            slot.count);
        if (!noted) {
            Log::Error(LogScriptClass,
                       "Engine write to script field {Field} of {Class} could not be recorded "
                       "for Changed: {Error}",
                       field.name, field.ownerName, StringView(ErrorCodeName(noted.Error())));
            self.discardStore(self, prepared);
            return noted;
        }

        return Result<void>::Success();
    }

    // 엔진 문자열·Text 값의 새 VM 버퍼다(Prepare).
    static Result<sparks::VmBuffer*> BufferOf(ScriptRuntime& runtime,
                                              const String& value) noexcept {
        return runtime.session_.Execution().NewString(value.View());
    }

    static Result<sparks::VmBuffer*> BufferOf(ScriptRuntime& runtime, const Text& value) noexcept {
        return runtime.host_.TextBufferOf(runtime.session_.Execution(), value);
    }

    template <class T>
    static Result<void> Prepare(const RuntimeExternalFieldOps& self,
                                const ExternalFieldTarget& target, void* box,
                                PreparedExternalStore& prepared) noexcept {
        const ScriptFieldRecord* resolved = FieldFor(self, target);
        if (resolved == nullptr) {
            return Result<void>::Failure(ErrorCode::WrongContext);
        }

        const ScriptFieldRecord& field = *resolved;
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

        ScriptRuntime& runtime = *field.runtime;
        const T& value = *static_cast<const T*>(box);
        PreparedSlot slot;
        slot.handle = runtime.host_.ToVm(target.handle).Value();
        slot.instance = storage.Value().instance;
        slot.at = field.location.at;
        slot.bank = field.location.bank;
        if constexpr (IsSameV<T, String> || IsSameV<T, Text>) {
            // 상자는 dispatcher가 소멸하므로 VM 문자열·Text 버퍼로 복사해 쥔다(빈 Text는 null —
            // 19장 b-D5).
            auto made = BufferOf(runtime, value);
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            // 엔진 경로 쓰기도 VM SETF와 같은 instance 메모리 예산을 지킨다(넘는 값을 두면 뒤의 VM
            // Buf 쓰기가 모두 BudgetExceeded가 된다).
            if (made.Value() != nullptr &&
                !runtime.session_.InstanceBufferFits(slot.instance, slot.at, made.Value())) {
                runtime.session_.Execution().Release(made.Value());
                Log::Warning(
                    LogScriptClass,
                    "Engine write to script field {Field} exceeds the script instance memory "
                    "budget",
                    field.ownerName);
                return Result<void>::Failure(ErrorCode::CapacityExceeded);
            }

            slot.owned = made.Value();
        } else if constexpr (IsSameV<T, WeakObjectRef<Object>>) {
            // Core 검증은 native 파생만 본다 — Sparks 클래스 대상은 TypeId로 다시 본다(12절
            // EI2f8d2b).
            if (runtime.host_.IsOtherTypeObject(value.Handle(), field.value.type)) {
                Log::Error(LogScriptClass,
                           "Engine write to script field {Field} of {Class} was rejected: the "
                           "object is not of the field's target type",
                           field.name, field.ownerName);
                return Result<void>::Failure(ErrorCode::TypeMismatch);
            }

            auto encoded = runtime.host_.ToVm(value.Handle());
            if (!encoded) {
                return Result<void>::Failure(encoded.Error());
            }

            slot.values[0] = encoded.Value();
        } else if constexpr (IsSameV<T, SoftObjectRef<Object>>) {
            // 에셋 안 하위 객체 경로는 Sparks `Soft<T>`로 나타낼 수 없다(에셋 단위 — EI2f3). 경로를
            // 조용히 버리지 않고 거부한다.
            if (value.objectPath.ByteCount() != 0) {
                Log::Error(LogScriptClass,
                           "Engine write to script Soft field {Field} of {Class} has an object "
                           "path ('{Path}'); Sparks Soft values name whole assets",
                           field.name, field.ownerName, value.objectPath.View());
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            // 에셋 값 필드는 에셋 id → VM host 값이다(25장 29.7절 a2-D4 — 상주 에셋만, bridge가
            // 거부 원인을 로그로 남긴다).
            if (field.hostValue != ScriptHostValueKind::None) {
                auto made =
                    runtime.host_.HostValueOfId(field.hostValue, value.asset.value, field.name,
                                                field.value.type, field.hostValueRequired);
                if (!made) {
                    return Result<void>::Failure(made.Error());
                }

                slot.values[0] = made.Value();
                return FinishPrepare(self, field, slot, prepared);
            }

            // `Soft<T>`의 빈 값은 원인 로그 뒤 거부다(25장 29.30절 c3-D3 — 값 유지).
            slot.count = field.location.slots;
            if (auto made =
                    ScriptHost::SoftSlotsOf(value.asset.value, slot.count, field.name, slot.values);
                !made) {
                return made;
            }
        } else if constexpr (IsSameV<T, ClassRef<Object>>) {
            // 이름 번호다(23장 27.7절 g4a-D1). 등록·Base 파생은 리플렉션 쓰기가 이미
            // 보았다(g4a-D3).
            slot.count = field.location.slots;
            if (auto numbered = runtime.host_.ClassSlotsOf(value.Id(), slot.count, slot.values);
                !numbered) {
                return numbered;
            }
        } else if constexpr (IsSameV<T, Guid>) {
            // 엔진 id → VM host 값(빈 Guid는 없음 — 23장 27.13절 g5-D2). 모르는 id는 원인 로그
            // 뒤 거부다(값 유지).
            auto made = runtime.host_.HostValueOfId(field.hostValue, value, field.name, TypeId{},
                                                    field.hostValueRequired);
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            slot.values[0] = made.Value();
        } else {
            if (!FiniteForVm(field, value)) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            slot.values[0] = ToScalar(value);
        }

        return FinishPrepare(self, field, slot, prepared);
    }

    static void Commit(const RuntimeExternalFieldOps& self,
                       PreparedExternalStore& prepared) noexcept {
        PreparedSlot slot = ReadPrepared(prepared);
        const ScriptFieldRecord& field = PreparedField(self, slot);
        sparks::VmSession& session = field.runtime->session_;
        // 준비 뒤 instance가 사라지거나 번호가 바뀌지 않는다(같은 객체의 묶음 게시 구간 — 회수되지
        // 않고 VM이 돌지 않는다). 교환만 한다.
        ROCKS_ASSERT(session.Find(slot.handle) == slot.instance);
        const sparks::VmInstanceStorage storage = session.InstanceStorage(slot.instance);
        if (slot.bank == BufBank) {
            sparks::VmBuffer* previous = storage.buffers[slot.at];
            storage.buffers[slot.at] = static_cast<sparks::VmBuffer*>(slot.owned);
            slot.owned = previous;
        } else if (slot.bank == ScalarBank) {
            uint64* values = PreparedValues(slot);
            for (usize index = 0; index < slot.count; ++index) {
                const uint64 previous = storage.scalars[slot.at + index];
                storage.scalars[slot.at + index] = values[index];
                values[index] = previous;
            }
        } else {
            const uint64 previous = storage.refs[slot.at];
            storage.refs[slot.at] = slot.values[0];
            slot.values[0] = previous;
        }

        // 엔진 경로 쓰기도 reload가 지킬 값이다(SparksReload K5 — 29장 32.8절).
        session.MarkHostWrite(slot.instance, slot.bank, slot.at,
                              slot.bank == ScalarBank ? static_cast<uint32>(slot.count) : 1);
        WritePrepared(prepared, slot);
    }

    static void Discard(const RuntimeExternalFieldOps& self,
                        PreparedExternalStore& prepared) noexcept {
        PreparedSlot slot = ReadPrepared(prepared);
        const ScriptFieldRecord& field = PreparedField(self, slot);
        if (slot.owned == nullptr) {
            return; // 인라인 준비는 거둘 것이 없다
        }

        ScriptRuntime& runtime = *field.runtime;
        if (slot.bank == BufBank) {
            runtime.session_.Execution().Release(static_cast<sparks::VmBuffer*>(slot.owned));
        } else {
            static_cast<void>(runtime.allocator_->Deallocate(slot.owned));
        }

        slot.owned = nullptr;
        WritePrepared(prepared, slot);
    }

    // ---- 태그 필드(18장 22.5절 a2-D5 — EI5a2c1) ----

    static bool IsTagField(const ScriptFieldRecord& field, ScriptTagField kind) noexcept {
        return field.tagField == static_cast<uint8>(kind);
    }

    // 태그 필드 변환의 사전이 runtime에 묶였는지다(없으면 원인 로그).
    static bool HasTagDictionary(const ScriptFieldRecord& field) noexcept {
        if (field.runtime->host_.TagDictionary() != nullptr) {
            return true;
        }

        Log::Error(LogScriptClass,
                   "Script tag field {Field} of {Class} has no tag dictionary bound to the script "
                   "runtime",
                   field.name, field.ownerName);
        return false;
    }

    // VM → 엔진: `Tag`·`Tag?`는 tags::Tag(없음은 빈 id), `TagSet`은 tags::TagSet(명시 태그 번호
    // 순)이다. 사전 밖 번호는 계약 위반이다(원인 로그 — InvalidArgument).
    static Result<void> LoadTag(const RuntimeExternalFieldOps& self,
                                const ExternalFieldTarget& target, void* box) noexcept {
        const ScriptFieldRecord* resolved = FieldFor(self, target);
        if (resolved == nullptr) {
            return Result<void>::Failure(ErrorCode::WrongContext);
        }

        const ScriptFieldRecord& field = *resolved;
        auto storage = StorageOf(field, target);
        if (!storage) {
            return Result<void>::Failure(storage.Error());
        }

        if (!InRange(field, storage.Value())) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (!HasTagDictionary(field)) {
            return Result<void>::Failure(ErrorCode::WrongContext);
        }

        ScriptHost& host = field.runtime->host_;
        const uint32 at = field.location.at;
        if (IsTagField(field, ScriptTagField::TagSet)) {
            Array<Guid> ids(*field.runtime->allocator_);
            if (auto converted = host.GuidsOfTagSet(storage.Value().buffers[at], field.name, ids);
                !converted) {
                return converted;
            }

            tags::TagSet& out = *static_cast<tags::TagSet*>(box);
            out.tags.Clear();
            if (auto reserved = out.tags.TryReserve(ids.Size()); !reserved) {
                return reserved;
            }

            for (const Guid& id : ids) {
                tags::Tag tag;
                tag.id = id;
                static_cast<void>(out.tags.TryPushBack(tag)); // 예약 안
            }

            return Result<void>::Success();
        }

        // `Tag`는 [번호], `Tag?`는 [있음, 번호]다.
        const uint64* slots = storage.Value().scalars.Data() + at;
        const bool plain = IsTagField(field, ScriptTagField::Tag);
        const uint64 pair[script_tags::TagSlots] = {plain ? uint64(1) : slots[0],
                                                    plain ? slots[0] : slots[1]};
        Guid id{};
        if (!host.GuidOfTagSlots(pair, field.name, id)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        static_cast<tags::Tag*>(box)->id = id;
        return Result<void>::Success();
    }

    // 엔진 → VM: `Tag?`·`TagSet`은 빈·모르는 id를 없음·뺌으로 두고 Warning을 남긴다(a2-D3).
    // `Tag`(없음이 없다)의 빈·모르는 id는 거부다(로드라면 그 객체의 로드 실패 — 원인 로그).
    static Result<void> PrepareTag(const RuntimeExternalFieldOps& self,
                                   const ExternalFieldTarget& target, void* box,
                                   PreparedExternalStore& prepared) noexcept {
        const ScriptFieldRecord* resolved = FieldFor(self, target);
        if (resolved == nullptr) {
            return Result<void>::Failure(ErrorCode::WrongContext);
        }

        const ScriptFieldRecord& field = *resolved;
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

        if (!HasTagDictionary(field)) {
            return Result<void>::Failure(ErrorCode::WrongContext);
        }

        ScriptRuntime& runtime = *field.runtime;
        ScriptHost& host = runtime.host_;
        PreparedSlot slot;
        // StorageOf가 같은 handle의 ToVm을 이미 성공시켰다(실패할 수 없다).
        slot.handle = host.ToVm(target.handle).Value();
        slot.instance = storage.Value().instance;
        slot.at = field.location.at;
        slot.bank = field.location.bank;
        if (IsTagField(field, ScriptTagField::TagSet)) {
            const tags::TagSet& value = *static_cast<const tags::TagSet*>(box);
            Array<Guid> ids(*runtime.allocator_);
            if (auto reserved = ids.TryReserve(value.tags.Size()); !reserved) {
                return reserved;
            }

            for (const tags::Tag& tag : value.tags) {
                static_cast<void>(ids.TryPushBack(tag.id)); // 예약 안
            }

            auto made = host.TagSetOf(runtime.session_.Execution(), ids.View(), field.name);
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            // 엔진 경로 쓰기도 VM SETF와 같은 instance 메모리 예산을 지킨다(문자열 필드와 같다).
            if (made.Value() != nullptr &&
                !runtime.session_.InstanceBufferFits(slot.instance, slot.at, made.Value())) {
                runtime.session_.Execution().Release(made.Value());
                Log::Warning(LogScriptClass,
                             "Engine write to script field {Field} of {Class} exceeds the script "
                             "instance memory budget",
                             field.name, field.ownerName);
                return Result<void>::Failure(ErrorCode::CapacityExceeded);
            }

            slot.owned = made.Value();
            return FinishPrepare(self, field, slot, prepared);
        }

        const Guid id = static_cast<const tags::Tag*>(box)->id;
        if (IsTagField(field, ScriptTagField::OptionalTag)) {
            slot.count = static_cast<uint8>(script_tags::TagSlots);
            host.TagSlotsOf(id, field.name, slot.values);
            return FinishPrepare(self, field, slot, prepared);
        }

        const uint64 number = host.TagNumberOf(id);
        if (number == 0) {
            Log::Error(LogScriptClass,
                       "Engine write to script field {Field} of {Class} was rejected: the tag id "
                       "{Id} is empty or not in the tag dictionary, and a Sparks Tag field "
                       "cannot hold none",
                       field.name, field.ownerName, id);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        slot.count = 1;
        slot.values[0] = number;
        return FinishPrepare(self, field, slot, prepared);
    }

    template <class T>
    static RuntimeExternalFieldOps TagOpsOf() noexcept {
        RuntimeExternalFieldOps ops = MakeExternalFieldOps<T, ValueKind::Struct>();
        ops.load = &LoadTag;
        ops.prepareStore = &PrepareTag;
        ops.commitStore = &Commit;
        ops.discardStore = &Discard;
        return ops;
    }

    // ---- 수학 미러 필드(12절 EI2f8a) ----

    static Result<void> LoadMath(const RuntimeExternalFieldOps& self,
                                 const ExternalFieldTarget& target, void* box) noexcept {
        const ScriptFieldRecord* resolved = FieldFor(self, target);
        if (resolved == nullptr) {
            return Result<void>::Failure(ErrorCode::WrongContext);
        }

        const ScriptFieldRecord& field = *resolved;
        auto storage = StorageOf(field, target);
        if (!storage) {
            return Result<void>::Failure(storage.Error());
        }

        if (!InRange(field, storage.Value())) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // VM 성분은 유한한 f64다. Color는 float로 줄이며 범위 밖이면 원인(성분)을
        // ValuesFromSlots가, 필드를 여기서 남긴다.
        double values[script_math::MaxMathSlots] = {};
        if (!script_math::ValuesFromSlots(
                *field.mirror, storage.Value().scalars.Data() + field.location.at, values)) {
            Log::Error(LogScriptClass,
                       "Script field {Field} of {Class} holds a value its engine field cannot "
                       "store",
                       field.name, field.ownerName);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        field.mirror->toBox(values, box);
        return Result<void>::Success();
    }

    static Result<void> PrepareMath(const RuntimeExternalFieldOps& self,
                                    const ExternalFieldTarget& target, void* box,
                                    PreparedExternalStore& prepared) noexcept {
        const ScriptFieldRecord* resolved = FieldFor(self, target);
        if (resolved == nullptr) {
            return Result<void>::Failure(ErrorCode::WrongContext);
        }

        const ScriptFieldRecord& field = *resolved;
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

        ScriptRuntime& runtime = *field.runtime;
        PreparedSlot slot;
        // StorageOf가 같은 handle의 ToVm을 이미 성공시켰다(실패할 수 없다).
        slot.handle = runtime.host_.ToVm(target.handle).Value();
        slot.instance = storage.Value().instance;
        slot.at = field.location.at;
        slot.bank = ScalarBank;
        slot.count = field.mirror->slots;
        if (slot.count > InlineSlots) {
            auto block = runtime.allocator_->Allocate(slot.count * sizeof(uint64), alignof(uint64));
            if (!block) {
                return Result<void>::Failure(block.Error());
            }

            slot.owned = block.Value();
        }

        // 엔진 값의 NaN·무한은 VM에 넣지 않는다(SparksVm V8 — 원인 성분은 SlotsFromValues가
        // 남긴다).
        double values[script_math::MaxMathSlots] = {};
        field.mirror->fromBox(box, values);
        if (!script_math::SlotsFromValues(*field.mirror, values, PreparedValues(slot))) {
            if (slot.owned != nullptr) {
                static_cast<void>(runtime.allocator_->Deallocate(slot.owned));
            }

            Log::Error(LogScriptClass,
                       "Engine write to script field {Field} of {Class} was rejected: the value "
                       "is not finite",
                       field.name, field.ownerName);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        return FinishPrepare(self, field, slot, prepared);
    }

    template <class T>
    static RuntimeExternalFieldOps MathOpsOf() noexcept {
        RuntimeExternalFieldOps ops = MakeExternalFieldOps<T, ValueKind::Struct>();
        ops.load = &LoadMath;
        ops.prepareStore = &PrepareMath;
        ops.commitStore = &Commit;
        ops.discardStore = &Discard;
        return ops;
    }

    static RuntimeExternalFieldOps MathOpsFor(TypeId type) noexcept {
        if (type == TypeIdOf<Vec2d>()) {
            return MathOpsOf<Vec2d>();
        }

        if (type == TypeIdOf<Vec3d>()) {
            return MathOpsOf<Vec3d>();
        }

        if (type == TypeIdOf<Vec4d>()) {
            return MathOpsOf<Vec4d>();
        }

        if (type == TypeIdOf<Quatd>()) {
            return MathOpsOf<Quatd>();
        }

        if (type == TypeIdOf<Rotator<double>>()) {
            return MathOpsOf<Rotator<double>>();
        }

        if (type == TypeIdOf<LinearColor>()) {
            return MathOpsOf<LinearColor>();
        }

        if (type == TypeIdOf<Transform>()) {
            return MathOpsOf<Transform>();
        }

        // MathFieldMirror가 고른 형식만 온다 — 표가 늘었는데 여기를 빠뜨리면 다른 상자 형식이 된다.
        platform::Fatal("Script math field type has no external field ops");
    }

    // ---- 엔진 struct 필드(12절 EI2f8c — 형식 지움 struct 상자, ExternalFieldStorage XF-D16) ----

    // 상자(그 struct 기본 생성 값)를 경로 대상으로 본다(load는 ReadOnly 멤버도 복원한다).
    static PathTarget StructTarget(const ScriptFieldRecord& field, void* box) noexcept {
        return PathTarget::Value(field.structType, field.structType.Struct(), box,
                                 field.runtime->host_.Registry().ObjectAllocator());
    }

    // VM struct 버퍼 → 상자. 버퍼가 null이면(NeedsInit attach의 `$init` 전) 상자의 기본 값이다.
    static Result<void> LoadStruct(const RuntimeExternalFieldOps& self,
                                   const ExternalFieldTarget& target, void* box) noexcept {
        const ScriptFieldRecord* resolved = FieldFor(self, target);
        if (resolved == nullptr) {
            return Result<void>::Failure(ErrorCode::WrongContext);
        }

        const ScriptFieldRecord& field = *resolved;
        auto storage = StorageOf(field, target);
        if (!storage) {
            return Result<void>::Failure(storage.Error());
        }

        if (!InRange(field, storage.Value())) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const sparks::VmBuffer* buffer = storage.Value().buffers[field.location.at];
        if (buffer == nullptr) {
            return Result<void>::Success();
        }

        if (auto written = field.runtime->host_.WriteStructValue(
                StructTarget(field, box).AcceptingReadOnlyWrites(), field.structLayout, *buffer);
            !written) {
            Log::Error(LogScriptClass,
                       "Script field {Field} of {Class} holds a struct value its engine field "
                       "cannot take ({Error})",
                       field.name, field.ownerName, ErrorCodeName(written.Error()));
            return written;
        }

        return Result<void>::Success();
    }

    // 상자 → 새 VM struct 버퍼(instance 메모리 예산 검사).
    static Result<void> PrepareStruct(const RuntimeExternalFieldOps& self,
                                      const ExternalFieldTarget& target, void* box,
                                      PreparedExternalStore& prepared) noexcept {
        const ScriptFieldRecord* resolved = FieldFor(self, target);
        if (resolved == nullptr) {
            return Result<void>::Failure(ErrorCode::WrongContext);
        }

        const ScriptFieldRecord& field = *resolved;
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

        ScriptRuntime& runtime = *field.runtime;
        PreparedSlot slot;
        // StorageOf가 같은 handle의 ToVm을 이미 성공시켰다(실패할 수 없다).
        slot.handle = runtime.host_.ToVm(target.handle).Value();
        slot.instance = storage.Value().instance;
        slot.at = field.location.at;
        slot.bank = BufBank;
        auto made = runtime.host_.StructBufferOf(runtime.session_.Execution(),
                                                 StructTarget(field, box), field.structLayout);
        if (!made) {
            Log::Error(LogScriptClass,
                       "Engine write to script field {Field} of {Class} could not be converted "
                       "({Error})",
                       field.name, field.ownerName, ErrorCodeName(made.Error()));
            return Result<void>::Failure(made.Error());
        }

        if (!runtime.session_.InstanceBufferFits(slot.instance, slot.at, made.Value())) {
            runtime.session_.Execution().Release(made.Value());
            Log::Warning(LogScriptClass,
                         "Engine write to script field {Field} of {Class} exceeds the script "
                         "instance memory budget",
                         field.name, field.ownerName);
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        slot.owned = made.Value();
        return FinishPrepare(self, field, slot, prepared);
    }

    // ---- 배열 필드(12절 EI2f8d1a — 고정 원소 형식, 상자 Array<T>) ----

    // 원소 T의 VM 모양이다(EI2f6 원소 모양 — 수·enum Scalar 1, Soft Scalar 2(`zs2`), 수학 Scalar n,
    // weak Ref 1, 문자열 Buf 1).
    template <class T>
    static void ArrayElementShape(const ScriptFieldRecord& field, uint8& bank,
                                  uint8& slots) noexcept {
        if constexpr (IsSameV<T, String> || IsSameV<T, Text>) {
            bank = BufBank;
            slots = 1;
        } else if constexpr (IsSameV<T, SoftObjectRef<Object>>) {
            // 에셋 값 원소는 host 값 하나다(25장 29.7절 a2-D2).
            const bool asset = field.elementHostValue != ScriptHostValueKind::None;
            bank = asset ? RefBank : ScalarBank;
            slots = asset ? 1 : 2;
        } else if constexpr (IsSameV<T, WeakObjectRef<Object>>) {
            bank = RefBank;
            slots = 1;
        } else if constexpr (IsSameV<T, tags::Tag>) {
            bank = ScalarBank; // 원소 `Tag`는 이름 번호 하나다(18장 22.5절 a2-D2)
            slots = 1;
        } else if constexpr (IsSameV<T, ClassRef<Object>>) {
            bank = ScalarBank; // 원소 `Class<T>`는 이름 번호 하나다(23장 27.7절 g4a-D1)
            slots = 1;
        } else if constexpr (IsSameV<T, Guid>) {
            bank = RefBank; // 원소 `InputAction`은 host 값 하나다(23장 27.15절 g5b-D3)
            slots = 1;
        } else if constexpr (IsClassV<T>) {
            bank = ScalarBank;
            slots = field.mirror->slots;
        } else {
            bank = ScalarBank;
            slots = 1;
        }
    }

    // 컨테이너 C(Array<T> 또는 OrderedSet<T> — 12절 EI2f8d1a·f8d2a)에 원소 하나를 넣는다.
    template <class T>
    static Result<void> AppendElement(const ScriptFieldRecord&, uint32, Array<T>& out,
                                      T&& value) noexcept {
        return out.TryPushBack(Move(value));
    }

    // VM Set의 원소는 고유하다 — 엔진 같음으로 겹치면 VM 계약 위반이라 조용히 빼지 않고 거부한다.
    template <class T>
    static Result<void> AppendElement(const ScriptFieldRecord& field, uint32 index,
                                      OrderedSet<T>& out, T&& value) noexcept {
        auto added = out.Add(Move(value));
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        if (added.Value() == InsertOutcome::AlreadyPresent) {
            Log::Error(LogScriptClass,
                       "Script field {Field} of {Class} element {Index} repeats an earlier set "
                       "element",
                       field.name, field.ownerName, index);
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        return Result<void>::Success();
    }

    template <class T>
    static Result<void> ReserveElements(Array<T>& out, usize count) noexcept {
        return out.TryReserve(count);
    }

    template <class T>
    static Result<void> ReserveElements(OrderedSet<T>& out, usize count) noexcept {
        return out.Reserve(count);
    }

    // 목록 필드(`Array`·`NetArray`·`NetList`)의 VM 버퍼 종류다.
    static sparks::VmBufferKind ListKind(const ScriptFieldRecord& field) noexcept {
        return field.elementIds ? sparks::VmBufferKind::NetArray : sparks::VmBufferKind::Array;
    }

    // 원소가 있는 목록 버퍼의 배치가 필드의 원소 모양과 맞는지다(원소 ID는 key 자리의 1 slot이다).
    static bool ListShaped(const ScriptFieldRecord& field, const sparks::VmBuffer& buffer,
                           uint8 bank, uint8 slots) noexcept {
        return buffer.valueBank == bank && buffer.valueSlots == slots &&
               buffer.keySlots == (field.elementIds ? 1 : 0);
    }

    // 목록 버퍼의 index번째 원소 값이다(원소 ID를 건너뛴다).
    static const uint64* ListElement(const sparks::VmBuffer& buffer, uint32 index) noexcept {
        return sparks::VmContainerElement(&buffer, index) + buffer.keySlots;
    }

    // VM 배열·Set 버퍼 → 상자 C(원소마다 — 버퍼 모양이 원소 모양과 다르면 원인 로그 뒤 load
    // 실패).
    // VM 버퍼 → 상자다(클래스 필드 load와 Sparks struct 상자 멤버가 함께 쓴다 — 12절 EI2f8e3e2).
    template <class C, class T>
    static Result<void> ArrayFromVm(const ScriptFieldRecord& field, const sparks::VmBuffer* buffer,
                                    void* box) noexcept {
        // VM Set은 원소를 key 자리에 둔다(LC5b2).
        constexpr bool set = !IsSameV<C, Array<T>>;
        C& out = *static_cast<C*>(box);
        out.Clear();
        if (buffer == nullptr) {
            return Result<void>::Success(); // NeedsInit attach의 `$init` 전 — 빈 배열
        }

        uint8 bank = 0;
        uint8 slots = 0;
        ArrayElementShape<T>(field, bank, slots);
        // 빈 VM 배열(빈 리터럴)은 원소 배치 표지가 0일 수 있다 — 원소가 있을 때만 모양을 본다.
        const bool shaped =
            set ? buffer->keyBank == bank && buffer->keySlots == slots && buffer->valueSlots == 0
                : ListShaped(field, *buffer, bank, slots);
        if (buffer->kind != (set ? sparks::VmBufferKind::Set : ListKind(field)) ||
            (buffer->count != 0 && !shaped)) {
            Log::Error(LogScriptClass,
                       "Script field {Field} of {Class} holds a container (kind {Kind}, element "
                       "bank {Bank} x{Slots}, key x{Keys}) that does not match its element type "
                       "(bank {ExpectedBank} x{ExpectedSlots})",
                       field.name, field.ownerName, static_cast<uint32>(buffer->kind),
                       buffer->valueBank, buffer->valueSlots, buffer->keySlots, bank, slots);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto reserved = ReserveElements(out, buffer->count); !reserved) {
            return reserved;
        }

        ScriptRuntime& runtime = *field.runtime;
        if constexpr (IsSameV<T, tags::Tag>) {
            if (!HasTagDictionary(field)) {
                return Result<void>::Failure(ErrorCode::WrongContext);
            }
        }

        for (uint32 index = 0; index < buffer->count; ++index) {
            const uint64* element =
                set ? sparks::VmContainerElement(buffer, index) : ListElement(*buffer, index);
            if constexpr (IsSameV<T, String>) {
                const auto* text =
                    reinterpret_cast<const sparks::VmBuffer*>(static_cast<usize>(element[0]));
                String made(out.GetAllocator());
                if (auto assigned = made.TryAssign(sparks::VmStringOf(text)); !assigned) {
                    return assigned;
                }

                if (auto added = AppendElement(field, index, out, Move(made)); !added) {
                    return added;
                }
            } else if constexpr (IsSameV<T, Text>) {
                // 원소의 null은 빈 Text다(19장 b-D9). 다른 종류 버퍼는 모양 손상이다.
                const auto* child =
                    reinterpret_cast<const sparks::VmBuffer*>(static_cast<usize>(element[0]));
                const Text* text = nullptr;
                if (!ScriptHost::TextOfBuffer(child, text)) {
                    Log::Error(LogScriptClass,
                               "Script field {Field} of {Class} element {Index} is not a Text "
                               "value",
                               field.name, field.ownerName, index);
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }

                if (auto added =
                        AppendElement(field, index, out, text != nullptr ? text->Clone() : Text());
                    !added) {
                    return added;
                }
            } else if constexpr (IsSameV<T, SoftObjectRef<Object>>) {
                SoftObjectRef<Object> made(out.GetAllocator());
                if (field.elementHostValue != ScriptHostValueKind::None) {
                    // 에셋 값 원소 → 에셋 id(25장 29.7절 a2-D3 — 실패는 host가 원인 로그).
                    if (auto converted = runtime.host_.HostValueToId(
                            field.elementHostValue, element[0], field.name, made.asset.value);
                        !converted) {
                        return converted;
                    }
                } else {
                    made.asset = AssetId{ScriptHost::AssetOfSlots(element[0], element[1])};
                }

                if (auto added = AppendElement(field, index, out, Move(made)); !added) {
                    return added;
                }
            } else if constexpr (IsSameV<T, WeakObjectRef<Object>>) {
                if (auto pushed = AppendElement(
                        field, index, out, WeakObjectRef<Object>(runtime.host_.FromVm(element[0])));
                    !pushed) {
                    return pushed;
                }
            } else if constexpr (IsSameV<T, tags::Tag>) {
                // 원소 `Tag`는 [번호]다(있음으로 본다 — 사전 밖 번호는 계약 위반).
                const uint64 pair[script_tags::TagSlots] = {1, element[0]};
                tags::Tag value;
                if (!runtime.host_.GuidOfTagSlots(pair, field.name, value.id)) {
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }

                if (auto pushed = AppendElement(field, index, out, Move(value)); !pushed) {
                    return pushed;
                }
            } else if constexpr (IsSameV<T, ClassRef<Object>>) {
                TypeId type{};
                if (!runtime.host_.ClassOfSlots(element, 1, field.name, type)) {
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }

                if (auto pushed = AppendElement(field, index, out, ClassRef<Object>(type));
                    !pushed) {
                    return pushed;
                }
            } else if constexpr (IsSameV<T, Guid>) {
                // host 값 원소 → 엔진 id(23장 27.15절 g5b-D3 — 실패는 host가 원인 로그).
                Guid id{};
                if (auto converted = runtime.host_.HostValueToId(field.elementHostValue, element[0],
                                                                 field.name, id);
                    !converted) {
                    return converted;
                }

                if (auto pushed = AppendElement(field, index, out, Move(id)); !pushed) {
                    return pushed;
                }
            } else if constexpr (IsClassV<T>) {
                double values[script_math::MaxMathSlots] = {};
                if (!script_math::ValuesFromSlots(*field.mirror, element, values)) {
                    Log::Error(LogScriptClass,
                               "Script field {Field} of {Class} element {Index} holds a value its "
                               "engine field cannot store",
                               field.name, field.ownerName, index);
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }

                T value{};
                field.mirror->toBox(values, &value);
                if (auto pushed = AppendElement(field, index, out, Move(value)); !pushed) {
                    return pushed;
                }
            } else {
                T value{};
                FromScalar(element[0], value);
                if (auto pushed = AppendElement(field, index, out, Move(value)); !pushed) {
                    return pushed;
                }
            }
        }

        return Result<void>::Success();
    }

    template <class C, class T>
    static Result<void> LoadArray(const RuntimeExternalFieldOps& self,
                                  const ExternalFieldTarget& target, void* box) noexcept {
        const ScriptFieldRecord* resolved = FieldFor(self, target);
        if (resolved == nullptr) {
            return Result<void>::Failure(ErrorCode::WrongContext);
        }

        const ScriptFieldRecord& field = *resolved;
        auto storage = StorageOf(field, target);
        if (!storage) {
            return Result<void>::Failure(storage.Error());
        }

        if (!InRange(field, storage.Value())) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        return ArrayFromVm<C, T>(field, storage.Value().buffers[field.location.at], box);
    }

    // 상자 Array<T> → 새 VM 배열 버퍼(원소마다 — VM이 담을 수 없는 원소는 원인 로그 뒤 거부, 예산
    // 검사).
    // 상자 → 새 VM 버퍼다(예산·게시는 호출자 — 클래스 필드 prepare와 Sparks struct 상자 멤버가 함께
    // 쓴다, 12절 EI2f8e3e2). previous는 바꿀 필드의 지금 버퍼다(56장 7b-D13 — 원소 ID가 있는 목록은
    // 자리가 같은 원소의 ID를 물려받는다, 다른 필드와 struct 멤버는 보지 않는다).
    template <class C, class T>
    static Result<void> ArrayToVm(const ScriptFieldRecord& field, const void* box,
                                  const sparks::VmBuffer* previous,
                                  sparks::VmBuffer*& out) noexcept {
        ScriptRuntime& runtime = *field.runtime;
        sparks::VmExecution& execution = runtime.session_.Execution();
        constexpr bool set = !IsSameV<C, Array<T>>;
        const C& value = *static_cast<const C*>(box);
        usize size = 0;
        if constexpr (set) {
            size = value.Count();
        } else {
            size = value.Size();
        }

        uint8 bank = 0;
        uint8 slots = 0;
        ArrayElementShape<T>(field, bank, slots);
        Array<uint64> elements(*runtime.allocator_);
        Array<sparks::VmBuffer*> children(*runtime.allocator_);
        const auto release = [&]() noexcept {
            for (sparks::VmBuffer* child : children) {
                execution.Release(child);
            }
        };
        const auto reject = [&](usize index, const char* why) noexcept {
            release();
            Log::Error(LogScriptClass,
                       "Engine write to script field {Field} of {Class} was rejected: element "
                       "{Index} {Why}",
                       field.name, field.ownerName, index, StringView(why));
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        };
        if (auto sized = elements.TryResize(size * slots); !sized) {
            return sized;
        }

        if (auto reserved = children.TryReserve(IsSameV<T, String> || IsSameV<T, Text> ? size : 0);
            !reserved) {
            return reserved;
        }

        if constexpr (IsSameV<T, tags::Tag>) {
            if (!HasTagDictionary(field)) {
                return Result<void>::Failure(ErrorCode::WrongContext);
            }
        }

        usize next = 0;
        for (const T& item : value) {
            const usize index = next++;
            uint64* element = elements.Data() + index * slots;
            if constexpr (IsSameV<T, String>) {
                auto made = execution.NewString(item.View());
                if (!made) {
                    release();
                    return Result<void>::Failure(made.Error());
                }

                static_cast<void>(children.TryPushBack(made.Value())); // 예약했다
                element[0] = static_cast<uint64>(reinterpret_cast<usize>(made.Value()));
            } else if constexpr (IsSameV<T, Text>) {
                // 빈 Text 원소는 null이다(19장 b-D9).
                auto made = runtime.host_.TextBufferOf(execution, item);
                if (!made) {
                    release();
                    return Result<void>::Failure(made.Error());
                }

                if (made.Value() != nullptr) {
                    static_cast<void>(children.TryPushBack(made.Value())); // 예약했다
                }

                element[0] = static_cast<uint64>(reinterpret_cast<usize>(made.Value()));
            } else if constexpr (IsSameV<T, SoftObjectRef<Object>>) {
                if (field.elementHostValue != ScriptHostValueKind::None) {
                    // 에셋 값 원소 ← 상주 에셋(25장 29.7절 a2-D4·D5 — bridge가 원인 로그).
                    if (item.objectPath.ByteCount() != 0) {
                        return reject(index, "is a soft reference with an object path");
                    }

                    auto made = runtime.host_.HostValueOfId(
                        field.elementHostValue, item.asset.value, field.name, field.element.type,
                        field.elementHostValueRequired);
                    if (!made) {
                        release();
                        return Result<void>::Failure(made.Error());
                    }

                    element[0] = made.Value();
                    continue;
                }

                // Sparks `Soft<T>` 원소는 에셋 하나다(없음·하위 경로가 없다 — EI2f3).
                if (item.asset.IsNull() || item.objectPath.ByteCount() != 0) {
                    return reject(index, "is a soft reference that is null or has an object path");
                }

                ScriptHost::AssetSlots(item.asset.value, element[0], element[1]);
            } else if constexpr (IsSameV<T, WeakObjectRef<Object>>) {
                // Core 검증은 native 파생만 본다 — Sparks 클래스 대상은 TypeId로 다시 본다(12절
                // EI2f8d2b).
                if (runtime.host_.IsOtherTypeObject(item.Handle(), field.element.type)) {
                    return reject(index, "is an object that is not of the element target type");
                }

                auto encoded = runtime.host_.ToVm(item.Handle());
                if (!encoded) {
                    release();
                    Log::Error(LogScriptClass,
                               "Engine write to script field {Field} of {Class} was rejected: "
                               "element {Index} is an object of another registry ({Error})",
                               field.name, field.ownerName, index, ErrorCodeName(encoded.Error()));
                    return Result<void>::Failure(encoded.Error());
                }

                element[0] = encoded.Value();
            } else if constexpr (IsSameV<T, tags::Tag>) {
                // 원소 `Tag`에는 없음이 없다 — 빈·모르는 id는 거부(로드라면 그 객체의 로드
                // 실패, 18장 22.5절 a2-D5).
                element[0] = runtime.host_.TagNumberOf(item.id);
                if (element[0] == 0) {
                    return reject(index, "is an empty tag id or one not in the tag dictionary");
                }
            } else if constexpr (IsSameV<T, ClassRef<Object>>) {
                if (auto numbered = runtime.host_.ClassSlotsOf(item.Id(), 1, element); !numbered) {
                    release();
                    return numbered;
                }
            } else if constexpr (IsSameV<T, Guid>) {
                // 엔진 id → host 값(사전 밖 id는 host가 원인 로그 뒤 거부 — 값 유지).
                auto made = runtime.host_.HostValueOfId(field.elementHostValue, item, field.name,
                                                        TypeId{}, field.elementHostValueRequired);
                if (!made) {
                    release();
                    return Result<void>::Failure(made.Error());
                }

                element[0] = made.Value();
            } else if constexpr (IsClassV<T>) {
                double components[script_math::MaxMathSlots] = {};
                field.mirror->fromBox(&item, components);
                if (!script_math::SlotsFromValues(*field.mirror, components, element)) {
                    return reject(index, "is not finite");
                }
            } else {
                if (!FiniteForVm(field, item)) {
                    release();
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }

                element[0] = ToScalar(item);
            }
        }

        // Set은 원소를 값 자리 표지로 주면 VM이 key 자리로 옮긴다(NewContainer — LC5b2).
        auto made = execution.NewContainer(set ? sparks::VmBufferKind::Set : ListKind(field),
                                           sparks::EncodeContainerMarker(bank, slots, 0, 0),
                                           elements.View(), field.elementIds ? previous : nullptr);
        release(); // Buf 원소는 빌려 주었다(컨테이너가 참조를 더했다)
        if (!made) {
            // Set의 InvalidArgument는 원소가 VM 같음으로 겹친 계약 위반이다(엔진 같음과 같아야
            // 한다).
            Log::Error(LogScriptClass,
                       "Engine write to script field {Field} of {Class} could not build its VM "
                       "container ({Error})",
                       field.name, field.ownerName, ErrorCodeName(made.Error()));
            return Result<void>::Failure(made.Error());
        }

        out = made.Value();
        return Result<void>::Success();
    }

    template <class C, class T>
    static Result<void> PrepareArray(const RuntimeExternalFieldOps& self,
                                     const ExternalFieldTarget& target, void* box,
                                     PreparedExternalStore& prepared) noexcept {
        const ScriptFieldRecord* resolved = FieldFor(self, target);
        if (resolved == nullptr) {
            return Result<void>::Failure(ErrorCode::WrongContext);
        }

        const ScriptFieldRecord& field = *resolved;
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

        sparks::VmBuffer* converted = nullptr;
        const sparks::VmBuffer* previous = storage.Value().buffers[field.location.at];
        if (auto built = ArrayToVm<C, T>(field, box, previous, converted); !built) {
            return built;
        }

        ScriptRuntime& runtime = *field.runtime;
        sparks::VmExecution& execution = runtime.session_.Execution();
        auto made = Result<sparks::VmBuffer*>::Success(converted);
        PreparedSlot slot;
        // StorageOf가 같은 handle의 ToVm을 이미 성공시켰다(실패할 수 없다).
        slot.handle = runtime.host_.ToVm(target.handle).Value();
        slot.instance = storage.Value().instance;
        slot.at = field.location.at;
        slot.bank = BufBank;
        if (!runtime.session_.InstanceBufferFits(slot.instance, slot.at, made.Value())) {
            execution.Release(made.Value());
            Log::Warning(LogScriptClass,
                         "Engine write to script field {Field} of {Class} exceeds the script "
                         "instance memory budget",
                         field.name, field.ownerName);
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        slot.owned = made.Value();
        return FinishPrepare(self, field, slot, prepared);
    }

    // ---- enum·struct 원소 배열(12절 EI2f8d1b — 형식 지움 배열 상자, ExternalFieldStorage XF-D18)
    // ----

    // VM 버퍼 → 상자다(클래스 필드 load와 Sparks struct 상자 멤버가 함께 쓴다 — 12절 EI2f8e3e2).
    static Result<void> ErasedArrayFromVm(const ScriptFieldRecord& field,
                                          const sparks::VmBuffer* buffer, void* box) noexcept {
        ErasedArray& out = *static_cast<ErasedArray*>(box);
        const bool structure = field.element.kind == ValueKind::Struct;
        if (structure) {
            out.SetStructElements(field.structValueOps);
        } else {
            out.SetEnumElements(field.element.type);
        }

        out.Release();
        if (buffer == nullptr) {
            return Result<void>::Success(); // NeedsInit attach의 `$init` 전 — 빈 배열
        }

        const uint8 bank = structure ? BufBank : ScalarBank;
        if (buffer->kind != ListKind(field) ||
            (buffer->count != 0 && !ListShaped(field, *buffer, bank, 1))) {
            Log::Error(LogScriptClass,
                       "Script field {Field} of {Class} holds a container that does not match its "
                       "element type",
                       field.name, field.ownerName);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto reserved = out.Reserve(buffer->count); !reserved) {
            return reserved;
        }

        ScriptRuntime& runtime = *field.runtime;
        for (uint32 index = 0; index < buffer->count; ++index) {
            const uint64* element = ListElement(*buffer, index);
            if (auto appended = out.AppendDefault(); !appended) {
                return appended;
            }

            Result<void> converted = Result<void>::Success();
            if (structure) {
                const auto* child =
                    reinterpret_cast<const sparks::VmBuffer*>(static_cast<usize>(element[0]));
                // VM struct 원소는 늘 버퍼다 — null은 계약 위반이라 기본 원소로 넘기지 않는다.
                converted = Result<void>::Failure(ErrorCode::InvalidArgument);
                if (child != nullptr) {
                    converted = runtime.host_.WriteStructValue(
                        PathTarget::Value(field.structType, field.structType.Struct(),
                                          out.StructAt(index), out.GetAllocator())
                            .AcceptingReadOnlyWrites(),
                        field.structLayout, *child);
                }
            } else {
                FieldValue value(*runtime.allocator_);
                if (!runtime.host_.FromScalars(field.element, element, value)) {
                    converted = Result<void>::Failure(ErrorCode::InvalidArgument);
                } else {
                    out.SetEnumAt(index, value.signedInteger);
                }
            }

            if (!converted) {
                Log::Error(LogScriptClass,
                           "Script field {Field} of {Class} element {Index} cannot be taken by its "
                           "engine field ({Error})",
                           field.name, field.ownerName, index, ErrorCodeName(converted.Error()));
                return converted;
            }
        }

        return Result<void>::Success();
    }

    static Result<void> LoadErasedArray(const RuntimeExternalFieldOps& self,
                                        const ExternalFieldTarget& target, void* box) noexcept {
        const ScriptFieldRecord* resolved = FieldFor(self, target);
        if (resolved == nullptr) {
            return Result<void>::Failure(ErrorCode::WrongContext);
        }

        const ScriptFieldRecord& field = *resolved;
        auto storage = StorageOf(field, target);
        if (!storage) {
            return Result<void>::Failure(storage.Error());
        }

        if (!InRange(field, storage.Value())) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        return ErasedArrayFromVm(field, storage.Value().buffers[field.location.at], box);
    }

    // 상자 → 새 VM 버퍼다(예산·게시는 호출자 — 클래스 필드 prepare와 Sparks struct 상자 멤버가 함께
    // 쓴다, 12절 EI2f8e3e2). previous는 ArrayToVm과 같다.
    static Result<void> ErasedArrayToVm(const ScriptFieldRecord& field, const void* box,
                                        const sparks::VmBuffer* previous,
                                        sparks::VmBuffer*& out) noexcept {
        ScriptRuntime& runtime = *field.runtime;
        sparks::VmExecution& execution = runtime.session_.Execution();
        const ErasedArray& value = *static_cast<const ErasedArray*>(box);
        const bool structure = field.element.kind == ValueKind::Struct;
        Array<uint64> elements(*runtime.allocator_);
        Array<sparks::VmBuffer*> children(*runtime.allocator_);
        const auto release = [&]() noexcept {
            for (sparks::VmBuffer* child : children) {
                execution.Release(child);
            }
        };
        if (auto sized = elements.TryResize(value.Size()); !sized) {
            return sized;
        }

        if (auto reserved = children.TryReserve(structure ? value.Size() : 0); !reserved) {
            return reserved;
        }

        for (usize index = 0; index < value.Size(); ++index) {
            if (structure) {
                auto made = runtime.host_.StructBufferOf(
                    execution,
                    PathTarget::Value(field.structType, field.structType.Struct(),
                                      value.StructAt(index), value.GetAllocator()),
                    field.structLayout);
                if (!made) {
                    release();
                    Log::Error(LogScriptClass,
                               "Engine write to script field {Field} of {Class} element {Index} "
                               "could not be converted ({Error})",
                               field.name, field.ownerName, index, ErrorCodeName(made.Error()));
                    return Result<void>::Failure(made.Error());
                }

                static_cast<void>(children.TryPushBack(made.Value())); // 예약했다
                elements[index] = static_cast<uint64>(reinterpret_cast<usize>(made.Value()));
            } else {
                FieldValue enumerator(*runtime.allocator_);
                enumerator.kind = ValueKind::Enum;
                enumerator.type = field.element.type;
                enumerator.signedInteger = value.EnumAt(index);
                uint64 cases[ScriptHost::MaxValueSlots] = {};
                if (!runtime.host_.ScalarsOf(field.element, enumerator, cases)) {
                    Log::Error(LogScriptClass,
                               "Engine write to script field {Field} of {Class} was rejected: "
                               "element {Index} enumerator {Value} has no Sparks case (hidden or "
                               "undeclared)",
                               field.name, field.ownerName, index, enumerator.signedInteger);
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }

                elements[index] = cases[0];
            }
        }

        auto made = execution.NewContainer(
            ListKind(field),
            sparks::EncodeContainerMarker(structure ? BufBank : ScalarBank, 1, 0, 0),
            elements.View(), field.elementIds ? previous : nullptr);
        release(); // Buf 원소는 빌려 주었다(컨테이너가 참조를 더했다)
        if (!made) {
            // Set의 InvalidArgument는 원소가 VM 같음으로 겹친 계약 위반이다(엔진 같음과 같아야
            // 한다).
            Log::Error(LogScriptClass,
                       "Engine write to script field {Field} of {Class} could not build its VM "
                       "container ({Error})",
                       field.name, field.ownerName, ErrorCodeName(made.Error()));
            return Result<void>::Failure(made.Error());
        }

        out = made.Value();
        return Result<void>::Success();
    }

    static Result<void> PrepareErasedArray(const RuntimeExternalFieldOps& self,
                                           const ExternalFieldTarget& target, void* box,
                                           PreparedExternalStore& prepared) noexcept {
        const ScriptFieldRecord* resolved = FieldFor(self, target);
        if (resolved == nullptr) {
            return Result<void>::Failure(ErrorCode::WrongContext);
        }

        const ScriptFieldRecord& field = *resolved;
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

        sparks::VmBuffer* converted = nullptr;
        const sparks::VmBuffer* previous = storage.Value().buffers[field.location.at];
        if (auto built = ErasedArrayToVm(field, box, previous, converted); !built) {
            return built;
        }

        ScriptRuntime& runtime = *field.runtime;
        sparks::VmExecution& execution = runtime.session_.Execution();
        auto made = Result<sparks::VmBuffer*>::Success(converted);
        PreparedSlot slot;
        // StorageOf가 같은 handle의 ToVm을 이미 성공시켰다(실패할 수 없다).
        slot.handle = runtime.host_.ToVm(target.handle).Value();
        slot.instance = storage.Value().instance;
        slot.at = field.location.at;
        slot.bank = BufBank;
        if (!runtime.session_.InstanceBufferFits(slot.instance, slot.at, made.Value())) {
            execution.Release(made.Value());
            Log::Warning(LogScriptClass,
                         "Engine write to script field {Field} of {Class} exceeds the script "
                         "instance memory budget",
                         field.name, field.ownerName);
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        slot.owned = made.Value();
        return FinishPrepare(self, field, slot, prepared);
    }

    static RuntimeExternalFieldOps ErasedArrayOps(const ScriptFieldRecord& field,
                                                  const void*& nativeType) noexcept {
        const bool structure = field.element.kind == ValueKind::Struct;
        nativeType = structure ? field.structValueOps.nativeType : ErasedValueNativeType();
        RuntimeExternalFieldOps ops = MakeErasedArrayExternalFieldOps(
            field.structSlot, structure ? &field.structValueOps : nullptr);
        ops.load = &LoadErasedArray;
        ops.prepareStore = &PrepareErasedArray;
        ops.commitStore = &Commit;
        ops.discardStore = &Discard;
        return ops;
    }

    // ---- Set·Map(12절 EI2f8d2b3 — 형식 지움 Set·Map 상자, ExternalFieldStorage XF9) ----

    // 필드의 상자 형식이다(Set은 element가 원소, Map은 key·element).
    static ErasedMapShape ErasedShapeOf(const ScriptFieldRecord& field) noexcept {
        ErasedMapShape shape;
        shape.set = field.kind == ValueKind::Set;
        shape.key = shape.set ? field.element : field.key;
        if (!shape.set) {
            shape.value = field.element;
            shape.valueInner =
                field.element.kind == ValueKind::Struct ? &field.structValueOps : nullptr;
        }

        return shape;
    }

    // 칸 형식 type(mirror는 수학 미러 Map 값)의 VM 원소 모양이다(배열 원소와 같다 — EI2f6).
    static void ErasedElementShape(const ValueType& type, ScriptHostValueKind hostValue,
                                   const script_math::MathMirror* mirror, uint8& bank,
                                   uint8& slots) noexcept {
        slots = 1;
        if (hostValue != ScriptHostValueKind::None) {
            bank = RefBank; // host 값 칸(InputAction·에셋)은 host 값 하나다(25장 29.7절 a2-D2)
        } else if (mirror != nullptr) {
            bank = ScalarBank;
            slots = mirror->slots;
        } else if (IsTagValue(type)) {
            bank = ScalarBank; // Map 값 `Tag`는 이름 번호 하나다(18장 22.5절 a2-D2)
        } else if (type.kind == ValueKind::Utf8String || type.kind == ValueKind::Struct ||
                   type.kind == ValueKind::Text) {
            bank = BufBank; // Map 값 Text는 Text 버퍼 하나다(19장 23.14절 — 빈 Text는 null)
        } else if (type.kind == ValueKind::WeakObjectReference || type.kind == ValueKind::Guid) {
            bank = RefBank; // Guid 칸은 host 값 하나다(23장 27.15절 g5b-D3)
        } else {
            bank = ScalarBank;
            slots = type.kind == ValueKind::SoftObjectReference ? 2 : 1;
        }
    }

    // VM 원소 묶음 → 칸(정규형은 Core 칸 변환 — FieldValue를 거친다).
    // hostValue는 Guid 칸의 host 값 종류다(키·값 자리마다 — 23장 27.15절 g5b-D2).
    static Result<void> SlotFromVm(const ScriptFieldRecord& field, const ValueType& type,
                                   ScriptHostValueKind hostValue,
                                   const script_math::MathMirror* mirror, const uint64* slots,
                                   ErasedMap& map, ErasedSlot& out) noexcept {
        ScriptRuntime& runtime = *field.runtime;
        // host 값 칸: InputAction은 Guid, 에셋은 소프트 참조의 에셋 id다(25장 29.7절 a2-D3).
        if (hostValue != ScriptHostValueKind::None) {
            FieldValue id(*runtime.allocator_);
            id.kind = type.kind;
            if (auto converted =
                    runtime.host_.HostValueToId(hostValue, slots[0], field.name, id.guid);
                !converted) {
                return converted;
            }

            return AssignErasedSlot(type.kind, id, out);
        }

        if (mirror != nullptr || type.kind == ValueKind::Struct) {
            if (auto made = MakeErasedStructSlot(field.structValueOps, map.GetAllocator(), out);
                !made) {
                return made;
            }

            if (mirror != nullptr) {
                double values[script_math::MaxMathSlots] = {};
                if (!script_math::ValuesFromSlots(*mirror, slots, values)) {
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }

                mirror->toBox(values, out.structure);
                return Result<void>::Success();
            }

            // Map 값 `Tag`는 [번호]다(있음으로 본다 — 사전 밖 번호는 계약 위반).
            if (IsTagValue(type)) {
                if (!HasTagDictionary(field)) {
                    return Result<void>::Failure(ErrorCode::WrongContext);
                }

                const uint64 pair[script_tags::TagSlots] = {1, slots[0]};
                if (!runtime.host_.GuidOfTagSlots(pair, field.name,
                                                  static_cast<tags::Tag*>(out.structure)->id)) {
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }

                return Result<void>::Success();
            }

            const auto* child =
                reinterpret_cast<const sparks::VmBuffer*>(static_cast<usize>(slots[0]));
            // VM struct 값은 늘 버퍼다 — null은 계약 위반이라 기본 값으로 넘기지 않는다.
            if (child == nullptr) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            return runtime.host_.WriteStructValue(
                PathTarget::Value(field.structType, field.structType.Struct(), out.structure,
                                  map.GetAllocator())
                    .AcceptingReadOnlyWrites(),
                field.structLayout, *child);
        }

        FieldValue value(*runtime.allocator_);
        value.kind = type.kind;
        value.type = type.kind == ValueKind::Enum ? type.type : TypeId{};
        if (type.kind == ValueKind::Utf8String) {
            // VM string은 null이 아니다(`$init` 뒤 불변식) — null은 계약 위반이다.
            const auto* text =
                reinterpret_cast<const sparks::VmBuffer*>(static_cast<usize>(slots[0]));
            if (text == nullptr) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            if (auto assigned = value.string.TryAssign(sparks::VmStringOf(text)); !assigned) {
                return assigned;
            }
        } else if (type.kind == ValueKind::Text) {
            // Map 값의 null은 빈 Text다(19장 b-D9). 다른 종류 버퍼는 모양 손상이다(호출자가 원소
            // 번호와 함께 원인 로그).
            const auto* child =
                reinterpret_cast<const sparks::VmBuffer*>(static_cast<usize>(slots[0]));
            const Text* text = nullptr;
            if (!ScriptHost::TextOfBuffer(child, text)) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            value.text = text != nullptr ? text->Clone() : Text();
        } else if (type.kind == ValueKind::SoftObjectReference) {
            value.guid = ScriptHost::AssetOfSlots(slots[0], slots[1]);
        } else if (type.kind == ValueKind::WeakObjectReference) {
            value.reference = runtime.host_.FromVm(slots[0]);
        } else if (type.kind == ValueKind::ClassReference) {
            // 키·값 `Class<T>`는 이름 번호 하나다(23장 27.11절 g4d-D3 — 0은 null).
            if (!runtime.host_.ClassOfSlots(slots, 1, field.name, value.guid)) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        } else if (!runtime.host_.FromScalars(type, slots, value)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        return AssignErasedSlot(type.kind, value, out);
    }

    // 칸 → VM 원소 묶음(Buf 원소는 children에 빌려 준다 — 호출자가 컨테이너를 만든 뒤 놓는다).
    // 거부는 why에 원소 사유를 둔다.
    static Result<void> SlotToVm(const ScriptFieldRecord& field, const ValueType& type,
                                 ScriptHostValueKind hostValue, bool required,
                                 const script_math::MathMirror* mirror, const ErasedSlot& slot,
                                 uint64* element, Array<sparks::VmBuffer*>& children,
                                 const char*& why) noexcept {
        ScriptRuntime& runtime = *field.runtime;
        sparks::VmExecution& execution = runtime.session_.Execution();
        // host 값 칸 ← 엔진 id(에셋은 상주 에셋만 — 25장 29.7절 a2-D4·D5).
        if (hostValue != ScriptHostValueKind::None) {
            Guid id = slot.guid;
            if (type.kind == ValueKind::SoftObjectReference) {
                FieldValue soft(*runtime.allocator_);
                if (auto copied = CopyErasedSlotValue(type, slot, soft); !copied) {
                    return copied;
                }

                if (soft.string.ByteCount() != 0) {
                    why = "is a soft reference with an object path";
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }

                id = soft.guid;
            }

            auto made = runtime.host_.HostValueOfId(hostValue, id, field.name, type.type, required);
            if (!made) {
                why = "is an id its host value kind cannot convert";
                return Result<void>::Failure(made.Error());
            }

            element[0] = made.Value();
            return Result<void>::Success();
        }

        if (mirror != nullptr) {
            double components[script_math::MaxMathSlots] = {};
            mirror->fromBox(slot.structure, components);
            if (!script_math::SlotsFromValues(*mirror, components, element)) {
                why = "is not finite";
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            return Result<void>::Success();
        }

        // Map 값 `Tag`에는 없음이 없다 — 빈·모르는 id는 거부(로드라면 그 객체의 로드 실패, 18장
        // 22.5절 a2-D5).
        if (IsTagValue(type)) {
            if (!HasTagDictionary(field)) {
                why = "needs the tag dictionary";
                return Result<void>::Failure(ErrorCode::WrongContext);
            }

            element[0] =
                runtime.host_.TagNumberOf(static_cast<const tags::Tag*>(slot.structure)->id);
            if (element[0] == 0) {
                why = "is an empty tag id or one not in the tag dictionary";
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            return Result<void>::Success();
        }

        if (type.kind == ValueKind::Struct) {
            auto made = runtime.host_.StructBufferOf(
                execution,
                PathTarget::Value(field.structType, field.structType.Struct(), slot.structure,
                                  slot.text.GetAllocator()),
                field.structLayout);
            if (!made) {
                why = "could not be converted to a script struct";
                return Result<void>::Failure(made.Error());
            }

            static_cast<void>(children.TryPushBack(made.Value())); // 예약했다
            element[0] = static_cast<uint64>(reinterpret_cast<usize>(made.Value()));
            return Result<void>::Success();
        }

        FieldValue value(*runtime.allocator_);
        if (auto copied = CopyErasedSlotValue(type, slot, value); !copied) {
            return copied;
        }

        if (type.kind == ValueKind::Utf8String) {
            auto made = execution.NewString(value.string.View());
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            static_cast<void>(children.TryPushBack(made.Value())); // 예약했다
            element[0] = static_cast<uint64>(reinterpret_cast<usize>(made.Value()));
        } else if (type.kind == ValueKind::Text) {
            // 빈 Text 값은 null 원소다(19장 b-D9 — 빌려 줄 자식이 없다).
            auto made = runtime.host_.TextBufferOf(execution, value.text);
            if (!made) {
                why = "could not be converted to a script Text";
                return Result<void>::Failure(made.Error());
            }

            if (made.Value() != nullptr) {
                static_cast<void>(children.TryPushBack(made.Value())); // 예약했다
            }

            element[0] = static_cast<uint64>(reinterpret_cast<usize>(made.Value()));
        } else if (type.kind == ValueKind::SoftObjectReference) {
            // Sparks `Soft<T>` 값은 에셋 하나다(없음·하위 경로가 없다 — EI2f3).
            if (value.guid == Guid{} || value.string.ByteCount() != 0) {
                why = "is a soft reference that is null or has an object path";
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            ScriptHost::AssetSlots(value.guid, element[0], element[1]);
        } else if (type.kind == ValueKind::WeakObjectReference) {
            // Core 검증은 native 파생만 본다 — Sparks 클래스 대상은 TypeId로 다시 본다(12절
            // EI2f8d2b).
            if (runtime.host_.IsOtherTypeObject(value.reference, type.type)) {
                why = "is an object that is not of the value target type";
                return Result<void>::Failure(ErrorCode::TypeMismatch);
            }

            auto encoded = runtime.host_.ToVm(value.reference);
            if (!encoded) {
                why = "is an object of another registry";
                return Result<void>::Failure(encoded.Error());
            }

            element[0] = encoded.Value();
        } else if (type.kind == ValueKind::ClassReference) {
            if (auto numbered = runtime.host_.ClassSlotsOf(value.guid, 1, element); !numbered) {
                why = "has no class name number (the class name table is full)";
                return numbered;
            }
        } else {
            uint64 scalars[ScriptHost::MaxValueSlots] = {};
            if (!runtime.host_.ScalarsOf(type, value, scalars)) {
                why = "has no Sparks value (a hidden enumerator or a non-finite number)";
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            element[0] = scalars[0];
        }

        return Result<void>::Success();
    }

    // VM Set·Map 버퍼 → 상자(항목마다 — 버퍼 모양이 키·값 모양과 다르면 원인 로그 뒤 load 실패,
    // 엔진 같음으로 겹친 키는 VM 계약 위반이라 CorruptData).
    // VM 버퍼 → 상자다(클래스 필드 load와 Sparks struct 상자 멤버가 함께 쓴다 — 12절 EI2f8e3e2).
    static Result<void> ErasedMapFromVm(const ScriptFieldRecord& field,
                                        const sparks::VmBuffer* buffer, void* box) noexcept {
        ErasedMap& out = *static_cast<ErasedMap*>(box);
        const ErasedMapShape shape = ErasedShapeOf(field);
        out.SetShape(shape);
        out.Clear();
        if (buffer == nullptr) {
            return Result<void>::Success(); // NeedsInit attach의 `$init` 전 — 빈 컨테이너
        }

        uint8 keyBank = 0;
        uint8 keySlots = 0;
        uint8 valueBank = 0;
        uint8 valueSlots = 0;
        ErasedElementShape(shape.key, field.keyHostValue, nullptr, keyBank, keySlots);
        if (!shape.set) {
            ErasedElementShape(shape.value, field.elementHostValue, field.mirror, valueBank,
                               valueSlots);
        }

        // VM Set은 원소를 key 자리에 둔다(LC5b2).
        const bool shaped =
            buffer->keyBank == keyBank && buffer->keySlots == keySlots &&
            (shape.set ? buffer->valueSlots == 0
                       : buffer->valueBank == valueBank && buffer->valueSlots == valueSlots);
        if (buffer->kind != (shape.set ? sparks::VmBufferKind::Set : sparks::VmBufferKind::Map) ||
            (buffer->count != 0 && !shaped)) {
            Log::Error(LogScriptClass,
                       "Script field {Field} of {Class} holds a container that does not match its "
                       "key and value types",
                       field.name, field.ownerName);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto reserved =
            shape.set ? out.Set().Reserve(buffer->count) : out.Map().Reserve(buffer->count);
        if (!reserved) {
            return reserved;
        }

        for (uint32 index = 0; index < buffer->count; ++index) {
            const uint64* element = sparks::VmContainerElement(buffer, index);
            ErasedSlot key = out.MakeSlot();
            ErasedSlot value = out.MakeSlot();
            Result<void> converted =
                SlotFromVm(field, shape.key, field.keyHostValue, nullptr, element, out, key);
            if (converted && !shape.set) {
                converted = SlotFromVm(field, shape.value, field.elementHostValue, field.mirror,
                                       element + keySlots, out, value);
            }

            if (!converted) {
                Log::Error(LogScriptClass,
                           "Script field {Field} of {Class} element {Index} cannot be taken by its "
                           "engine field ({Error})",
                           field.name, field.ownerName, index, ErrorCodeName(converted.Error()));
                return converted;
            }

            auto added =
                shape.set ? out.Set().Add(Move(key)) : out.Map().Insert(Move(key), Move(value));
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            if (added.Value() == InsertOutcome::AlreadyPresent) {
                Log::Error(LogScriptClass,
                           "Script field {Field} of {Class} element {Index} repeats an earlier key",
                           field.name, field.ownerName, index);
                return Result<void>::Failure(ErrorCode::CorruptData);
            }
        }

        return Result<void>::Success();
    }

    static Result<void> LoadErasedMap(const RuntimeExternalFieldOps& self,
                                      const ExternalFieldTarget& target, void* box) noexcept {
        const ScriptFieldRecord* resolved = FieldFor(self, target);
        if (resolved == nullptr) {
            return Result<void>::Failure(ErrorCode::WrongContext);
        }

        const ScriptFieldRecord& field = *resolved;
        auto storage = StorageOf(field, target);
        if (!storage) {
            return Result<void>::Failure(storage.Error());
        }

        if (!InRange(field, storage.Value())) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        return ErasedMapFromVm(field, storage.Value().buffers[field.location.at], box);
    }

    // 상자 → 새 VM Set·Map 버퍼(항목마다 — VM이 담을 수 없는 키·값은 원인 로그 뒤 거부, 예산
    // 검사).
    // 상자 → 새 VM 버퍼다(예산·게시는 호출자 — 클래스 필드 prepare와 Sparks struct 상자 멤버가 함께
    // 쓴다, 12절 EI2f8e3e2).
    static Result<void> ErasedMapToVm(const ScriptFieldRecord& field, const void* box,
                                      sparks::VmBuffer*& out) noexcept {
        ScriptRuntime& runtime = *field.runtime;
        sparks::VmExecution& execution = runtime.session_.Execution();
        const ErasedMap& value = *static_cast<const ErasedMap*>(box);
        const ErasedMapShape shape = ErasedShapeOf(field);
        uint8 keyBank = 0;
        uint8 keySlots = 0;
        uint8 valueBank = 0;
        uint8 valueSlots = 0;
        ErasedElementShape(shape.key, field.keyHostValue, nullptr, keyBank, keySlots);
        if (!shape.set) {
            ErasedElementShape(shape.value, field.elementHostValue, field.mirror, valueBank,
                               valueSlots);
        }

        const usize stride = usize{keySlots} + valueSlots;
        const usize count = value.Count();
        Array<uint64> elements(*runtime.allocator_);
        Array<sparks::VmBuffer*> children(*runtime.allocator_);
        const auto release = [&]() noexcept {
            for (sparks::VmBuffer* child : children) {
                execution.Release(child);
            }
        };
        if (auto sized = elements.TryResize(count * stride); !sized) {
            return sized;
        }

        if (auto reserved = children.TryReserve(count * 2); !reserved) {
            return reserved;
        }

        const auto convert = [&](usize index, const ErasedSlot& key,
                                 const ErasedSlot* entry) noexcept -> Result<void> {
            uint64* slots = elements.Data() + index * stride;
            const char* why = "could not be converted";
            Result<void> converted =
                SlotToVm(field, shape.key, field.keyHostValue, field.keyHostValueRequired, nullptr,
                         key, slots, children, why);
            if (converted && entry != nullptr) {
                converted = SlotToVm(field, shape.value, field.elementHostValue,
                                     field.elementHostValueRequired, field.mirror, *entry,
                                     slots + keySlots, children, why);
            }

            if (!converted) {
                Log::Error(LogScriptClass,
                           "Engine write to script field {Field} of {Class} was rejected: element "
                           "{Index} {Why} ({Error})",
                           field.name, field.ownerName, index, StringView(why),
                           ErrorCodeName(converted.Error()));
            }

            return converted;
        };

        usize index = 0;
        if (shape.set) {
            for (const ErasedSlot& key : value.Set()) {
                if (auto converted = convert(index++, key, nullptr); !converted) {
                    release();
                    return converted;
                }
            }
        } else {
            for (auto entry : value.Map()) {
                if (auto converted = convert(index++, entry.key, &entry.value); !converted) {
                    release();
                    return converted;
                }
            }
        }

        // Set은 원소를 값 자리 표지로 주면 VM이 key 자리로 옮긴다(NewContainer — LC5b2). Map 항목은
        // [키 slot…, 값 slot…]이다.
        auto made = execution.NewContainer(
            shape.set ? sparks::VmBufferKind::Set : sparks::VmBufferKind::Map,
            shape.set ? sparks::EncodeContainerMarker(keyBank, keySlots, 0, 0)
                      : sparks::EncodeContainerMarker(valueBank, valueSlots, keyBank, keySlots),
            elements.View());
        release(); // Buf 원소는 빌려 주었다(컨테이너가 참조를 더했다)
        if (!made) {
            // InvalidArgument는 키가 VM 같음으로 겹친 계약 위반이다(엔진 같음과 같아야 한다).
            Log::Error(LogScriptClass,
                       "Engine write to script field {Field} of {Class} could not build its VM "
                       "container ({Error})",
                       field.name, field.ownerName, ErrorCodeName(made.Error()));
            return Result<void>::Failure(made.Error());
        }

        out = made.Value();
        return Result<void>::Success();
    }

    static Result<void> PrepareErasedMap(const RuntimeExternalFieldOps& self,
                                         const ExternalFieldTarget& target, void* box,
                                         PreparedExternalStore& prepared) noexcept {
        const ScriptFieldRecord* resolved = FieldFor(self, target);
        if (resolved == nullptr) {
            return Result<void>::Failure(ErrorCode::WrongContext);
        }

        const ScriptFieldRecord& field = *resolved;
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

        sparks::VmBuffer* converted = nullptr;
        if (auto built = ErasedMapToVm(field, box, converted); !built) {
            return built;
        }

        ScriptRuntime& runtime = *field.runtime;
        sparks::VmExecution& execution = runtime.session_.Execution();
        auto made = Result<sparks::VmBuffer*>::Success(converted);
        PreparedSlot slot;
        // StorageOf가 같은 handle의 ToVm을 이미 성공시켰다(실패할 수 없다).
        slot.handle = runtime.host_.ToVm(target.handle).Value();
        slot.instance = storage.Value().instance;
        slot.at = field.location.at;
        slot.bank = BufBank;
        if (!runtime.session_.InstanceBufferFits(slot.instance, slot.at, made.Value())) {
            execution.Release(made.Value());
            Log::Warning(LogScriptClass,
                         "Engine write to script field {Field} of {Class} exceeds the script "
                         "instance memory budget",
                         field.name, field.ownerName);
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        slot.owned = made.Value();
        return FinishPrepare(self, field, slot, prepared);
    }

    static RuntimeExternalFieldOps ErasedMapOps(const ScriptFieldRecord& field,
                                                const void*& nativeType) noexcept {
        const bool set = field.kind == ValueKind::Set;
        const bool structure = !set && field.element.kind == ValueKind::Struct;
        // 값(Set 원소) 표지: struct 값은 그 레코드 native, enum 값·원소는 형식 지움 표지.
        nativeType = structure                               ? field.structValueOps.nativeType
                     : field.element.kind == ValueKind::Enum ? ErasedValueNativeType()
                                                             : nullptr;
        RuntimeExternalFieldOps ops = MakeErasedMapExternalFieldOps(
            field.structSlot, structure ? &field.structValueOps : nullptr);
        ops.load = &LoadErasedMap;
        ops.prepareStore = &PrepareErasedMap;
        ops.commitStore = &Commit;
        ops.discardStore = &Discard;
        return ops;
    }

    template <class T, ValueKind Kind>
    static RuntimeExternalFieldOps ArrayOpsOf() noexcept {
        RuntimeExternalFieldOps ops = MakeExternalFieldOps<Array<T>, Kind>();
        ops.load = &LoadArray<Array<T>, T>;
        ops.prepareStore = &PrepareArray<Array<T>, T>;
        ops.commitStore = &Commit;
        ops.discardStore = &Discard;
        return ops;
    }

    template <class T, ValueKind Kind>
    static RuntimeExternalFieldOps SetOpsOf() noexcept {
        RuntimeExternalFieldOps ops = MakeExternalFieldOps<OrderedSet<T>, Kind>();
        ops.load = &LoadArray<OrderedSet<T>, T>;
        ops.prepareStore = &PrepareArray<OrderedSet<T>, T>;
        ops.commitStore = &Commit;
        ops.discardStore = &Discard;
        return ops;
    }

    // Set 원소(12절 EI2f8d2a — 고정 원소: 정수·bool·문자열·Soft, `Class<T>`는 23장 g4d-D3).
    static RuntimeExternalFieldOps SetOpsFor(const ScriptFieldRecord& field) noexcept {
        switch (field.element.kind) {
        case ValueKind::Bool:
            return SetOpsOf<bool, ValueKind::Bool>();
        case ValueKind::Int8:
            return SetOpsOf<int8, ValueKind::Int8>();
        case ValueKind::Int16:
            return SetOpsOf<int16, ValueKind::Int16>();
        case ValueKind::Int32:
            return SetOpsOf<int32, ValueKind::Int32>();
        case ValueKind::Int64:
            return SetOpsOf<int64, ValueKind::Int64>();
        case ValueKind::UInt8:
            return SetOpsOf<uint8, ValueKind::UInt8>();
        case ValueKind::UInt16:
            return SetOpsOf<uint16, ValueKind::UInt16>();
        case ValueKind::UInt32:
            return SetOpsOf<uint32, ValueKind::UInt32>();
        case ValueKind::UInt64:
            return SetOpsOf<uint64, ValueKind::UInt64>();
        case ValueKind::Utf8String:
            return SetOpsOf<String, ValueKind::Utf8String>();
        case ValueKind::SoftObjectReference:
            return SetOpsOf<SoftObjectRef<Object>, ValueKind::SoftObjectReference>();
        case ValueKind::ClassReference:
            return SetOpsOf<ClassRef<Object>, ValueKind::ClassReference>();
        case ValueKind::Guid:
            return SetOpsOf<Guid, ValueKind::Guid>(); // 원소 `InputAction`(23장 g5b-D3)
        default:
            platform::Fatal("Script set field element type has no external field ops");
        }
    }

    template <class T>
    static RuntimeExternalFieldOps MathArrayOps(const void*& nativeType) noexcept {
        nativeType = NativeTypeKey<T>();
        return ArrayOpsOf<T, ValueKind::Struct>();
    }

    static RuntimeExternalFieldOps ArrayOpsFor(const ScriptFieldRecord& field,
                                               const void*& nativeType) noexcept {
        switch (field.element.kind) {
        case ValueKind::Bool:
            return ArrayOpsOf<bool, ValueKind::Bool>();
        case ValueKind::Int8:
            return ArrayOpsOf<int8, ValueKind::Int8>();
        case ValueKind::Int16:
            return ArrayOpsOf<int16, ValueKind::Int16>();
        case ValueKind::Int32:
            return ArrayOpsOf<int32, ValueKind::Int32>();
        case ValueKind::Int64:
            return ArrayOpsOf<int64, ValueKind::Int64>();
        case ValueKind::UInt8:
            return ArrayOpsOf<uint8, ValueKind::UInt8>();
        case ValueKind::UInt16:
            return ArrayOpsOf<uint16, ValueKind::UInt16>();
        case ValueKind::UInt32:
            return ArrayOpsOf<uint32, ValueKind::UInt32>();
        case ValueKind::UInt64:
            return ArrayOpsOf<uint64, ValueKind::UInt64>();
        case ValueKind::Float32:
            return ArrayOpsOf<float, ValueKind::Float32>();
        case ValueKind::Float64:
            return ArrayOpsOf<double, ValueKind::Float64>();
        case ValueKind::Utf8String:
            return ArrayOpsOf<String, ValueKind::Utf8String>();
        case ValueKind::Text:
            return ArrayOpsOf<Text, ValueKind::Text>();
        case ValueKind::SoftObjectReference:
            return ArrayOpsOf<SoftObjectRef<Object>, ValueKind::SoftObjectReference>();
        case ValueKind::WeakObjectReference:
            return ArrayOpsOf<WeakObjectRef<Object>, ValueKind::WeakObjectReference>();
        case ValueKind::ClassReference:
            return ArrayOpsOf<ClassRef<Object>, ValueKind::ClassReference>();
        case ValueKind::Guid:
            return ArrayOpsOf<Guid, ValueKind::Guid>(); // 원소 `InputAction`(23장 g5b-D3)
        case ValueKind::Enum:
            return ErasedArrayOps(field, nativeType);
        case ValueKind::Struct:
            // 원소 `Tag`는 언어 값이다(18장 22.5절 a2-D5 — 상자 Array<tags::Tag>).
            if (field.element.type == TypeIdOf<tags::Tag>()) {
                return MathArrayOps<tags::Tag>(nativeType);
            }

            if (field.mirror == nullptr) {
                return ErasedArrayOps(field, nativeType);
            }

            break;
        default:
            platform::Fatal("Script array field element type has no external field ops");
        }

        const TypeId type = field.element.type;
        if (type == TypeIdOf<Vec2d>()) {
            return MathArrayOps<Vec2d>(nativeType);
        }

        if (type == TypeIdOf<Vec3d>()) {
            return MathArrayOps<Vec3d>(nativeType);
        }

        if (type == TypeIdOf<Vec4d>()) {
            return MathArrayOps<Vec4d>(nativeType);
        }

        if (type == TypeIdOf<Quatd>()) {
            return MathArrayOps<Quatd>(nativeType);
        }

        if (type == TypeIdOf<Rotator<double>>()) {
            return MathArrayOps<Rotator<double>>(nativeType);
        }

        if (type == TypeIdOf<LinearColor>()) {
            return MathArrayOps<LinearColor>(nativeType);
        }

        if (type == TypeIdOf<Transform>()) {
            return MathArrayOps<Transform>(nativeType);
        }

        platform::Fatal("Script math array element type has no external field ops");
    }

    // ---- `S?` 필드(12절 EI2f8c2 — 형식 지움 Optional<struct> 상자, ExternalFieldStorage XF-D17)
    // ----

    // VM 버퍼(null = 없음) → 상자. 상자 inner는 늘 채운다(없음일 때도 — XF-D17 불변식). 클래스
    // 필드 load와 Sparks struct 상자 멤버(12절 EI2f8e3e2)가 함께 쓴다.
    static Result<void> OptionalStructFromVm(const ScriptFieldRecord& field,
                                             const sparks::VmBuffer* buffer, void* box) noexcept {
        ErasedOptionalStruct& out = *static_cast<ErasedOptionalStruct*>(box);
        out.SetInner(field.structValueOps);
        if (buffer == nullptr) {
            out.Reset();
            return Result<void>::Success();
        }

        auto made = out.Emplace();
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        const PathTarget value = PathTarget::Value(field.structType, field.structType.Struct(),
                                                   made.Value(), out.GetAllocator())
                                     .AcceptingReadOnlyWrites();
        if (auto written =
                field.runtime->host_.WriteStructValue(value, field.structLayout, *buffer);
            !written) {
            Log::Error(LogScriptClass,
                       "Script field {Field} of {Class} holds a struct value its engine field "
                       "cannot take ({Error})",
                       field.name, field.ownerName, ErrorCodeName(written.Error()));
            return written;
        }

        return Result<void>::Success();
    }

    // 상자 → 새 VM 버퍼(없음은 null — 예산·게시는 호출자).
    static Result<void> OptionalStructToVm(const ScriptFieldRecord& field, const void* box,
                                           sparks::VmBuffer*& out) noexcept {
        const ErasedOptionalStruct& value = *static_cast<const ErasedOptionalStruct*>(box);
        out = nullptr;
        if (!value.HasValue()) {
            return Result<void>::Success();
        }

        ScriptRuntime& runtime = *field.runtime;
        auto made = runtime.host_.StructBufferOf(
            runtime.session_.Execution(),
            PathTarget::Value(field.structType, field.structType.Struct(), value.Value(),
                              value.GetAllocator()),
            field.structLayout);
        if (!made) {
            Log::Error(LogScriptClass,
                       "Engine write to script field {Field} of {Class} could not be converted "
                       "({Error})",
                       field.name, field.ownerName, ErrorCodeName(made.Error()));
            return Result<void>::Failure(made.Error());
        }

        out = made.Value();
        return Result<void>::Success();
    }

    static Result<void> LoadOptionalStruct(const RuntimeExternalFieldOps& self,
                                           const ExternalFieldTarget& target, void* box) noexcept {
        const ScriptFieldRecord* resolved = FieldFor(self, target);
        if (resolved == nullptr) {
            return Result<void>::Failure(ErrorCode::WrongContext);
        }

        const ScriptFieldRecord& field = *resolved;
        auto storage = StorageOf(field, target);
        if (!storage) {
            return Result<void>::Failure(storage.Error());
        }

        if (!InRange(field, storage.Value())) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        return OptionalStructFromVm(field, storage.Value().buffers[field.location.at], box);
    }

    // 상자 → VM 버퍼(없음은 null — 교환으로 VM 없음).
    static Result<void> PrepareOptionalStruct(const RuntimeExternalFieldOps& self,
                                              const ExternalFieldTarget& target, void* box,
                                              PreparedExternalStore& prepared) noexcept {
        const ScriptFieldRecord* resolved = FieldFor(self, target);
        if (resolved == nullptr) {
            return Result<void>::Failure(ErrorCode::WrongContext);
        }

        const ScriptFieldRecord& field = *resolved;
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

        sparks::VmBuffer* converted = nullptr;
        if (auto built = OptionalStructToVm(field, box, converted); !built) {
            return built;
        }

        ScriptRuntime& runtime = *field.runtime;
        PreparedSlot slot;
        // StorageOf가 같은 handle의 ToVm을 이미 성공시켰다(실패할 수 없다).
        slot.handle = runtime.host_.ToVm(target.handle).Value();
        slot.instance = storage.Value().instance;
        slot.at = field.location.at;
        slot.bank = BufBank;
        if (converted != nullptr) {
            if (!runtime.session_.InstanceBufferFits(slot.instance, slot.at, converted)) {
                runtime.session_.Execution().Release(converted);
                Log::Warning(LogScriptClass,
                             "Engine write to script field {Field} of {Class} exceeds the script "
                             "instance memory budget",
                             field.name, field.ownerName);
                return Result<void>::Failure(ErrorCode::CapacityExceeded);
            }

            slot.owned = converted;
        }

        return FinishPrepare(self, field, slot, prepared);
    }

    static RuntimeExternalFieldOps OptionalStructOps(const ScriptFieldRecord& field) noexcept {
        RuntimeExternalFieldOps ops =
            MakeErasedOptionalStructExternalFieldOps(field.structSlot, field.structValueOps);
        ops.load = &LoadOptionalStruct;
        ops.prepareStore = &PrepareOptionalStruct;
        ops.commitStore = &Commit;
        ops.discardStore = &Discard;
        return ops;
    }

    static RuntimeExternalFieldOps StructOps(const ScriptFieldRecord& field) noexcept {
        RuntimeExternalFieldOps ops = MakeErasedStructExternalFieldOps(field.structSlot);
        ops.load = &LoadStruct;
        ops.prepareStore = &PrepareStruct;
        ops.commitStore = &Commit;
        ops.discardStore = &Discard;
        return ops;
    }

    // ---- 엔진 enum 필드(12절 EI2f8b — 형식 지움 상자, ExternalFieldStorage XF-D15) ----

    // 필드의 enum TypeId다(`E?`면 내부).
    static ValueType EnumTypeOf(const ScriptFieldRecord& field) noexcept {
        return field.kind == ValueKind::Optional ? field.element : field.value;
    }

    // VM case 번호([case] 또는 [있음, case]) → 상자 FieldValue{Enum, id, enumerator 값}.
    static Result<void> LoadEnum(const RuntimeExternalFieldOps& self,
                                 const ExternalFieldTarget& target, void* box) noexcept {
        const ScriptFieldRecord* resolved = FieldFor(self, target);
        if (resolved == nullptr) {
            return Result<void>::Failure(ErrorCode::WrongContext);
        }

        const ScriptFieldRecord& field = *resolved;
        auto storage = StorageOf(field, target);
        if (!storage) {
            return Result<void>::Failure(storage.Error());
        }

        if (!InRange(field, storage.Value())) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        FieldValue& out = *static_cast<FieldValue*>(box);
        const ValueType type = EnumTypeOf(field);
        const uint64* slots = storage.Value().scalars.Data() + field.location.at;
        out.kind = ValueKind::Enum;
        out.type = type.type;
        out.signedInteger = 0;
        out.present = true;
        if (field.kind == ValueKind::Optional) {
            // f8a2와 같은 표지 규칙(0·1, 없음은 모든 slot 0).
            if (slots[0] > 1 || (slots[0] == 0 && slots[1] != 0)) {
                Log::Error(LogScriptClass,
                           "Script field {Field} of {Class} holds an optional value with flag "
                           "{Flag} that the VM does not make",
                           field.name, field.ownerName, slots[0]);
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            if (slots[0] == 0) {
                out.present = false; // type은 그 enum ID로 둔다
                return Result<void>::Success();
            }

            ++slots;
        }

        if (!field.runtime->host_.FromScalars(type, slots, out)) {
            Log::Error(LogScriptClass,
                       "Script field {Field} of {Class} holds enum case {Case} with no engine "
                       "enumerator",
                       field.name, field.ownerName, slots[0]);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        out.kind = ValueKind::Enum;
        out.present = true;
        return Result<void>::Success();
    }

    // 상자 FieldValue → case 번호. 필드 enum이 아니면 TypeMismatch, case가 없는 값(Hidden·선언 안
    // 됨)이면 InvalidArgument(값 유지).
    static Result<void> PrepareEnum(const RuntimeExternalFieldOps& self,
                                    const ExternalFieldTarget& target, void* box,
                                    PreparedExternalStore& prepared) noexcept {
        const ScriptFieldRecord* resolved = FieldFor(self, target);
        if (resolved == nullptr) {
            return Result<void>::Failure(ErrorCode::WrongContext);
        }

        const ScriptFieldRecord& field = *resolved;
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

        ScriptRuntime& runtime = *field.runtime;
        const FieldValue& value = *static_cast<const FieldValue*>(box);
        const ValueType type = EnumTypeOf(field);
        const bool optional = field.kind == ValueKind::Optional;
        PreparedSlot slot;
        // StorageOf가 같은 handle의 ToVm을 이미 성공시켰다(실패할 수 없다).
        slot.handle = runtime.host_.ToVm(target.handle).Value();
        slot.instance = storage.Value().instance;
        slot.at = field.location.at;
        slot.bank = ScalarBank;
        slot.count = field.location.slots;
        if (!optional || value.present) {
            if (value.kind != ValueKind::Enum || value.type != type.type) {
                Log::Error(LogScriptClass,
                           "Engine write to script enum field {Field} of {Class} carries a value "
                           "of another type",
                           field.name, field.ownerName);
                return Result<void>::Failure(ErrorCode::TypeMismatch);
            }

            uint64 cases[ScriptHost::MaxValueSlots] = {};
            if (!runtime.host_.ScalarsOf(type, value, cases)) {
                Log::Error(LogScriptClass,
                           "Engine write to script enum field {Field} of {Class} was rejected: "
                           "enumerator value {Value} has no Sparks case (hidden or undeclared)",
                           field.name, field.ownerName, value.signedInteger);
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            if (optional) {
                slot.values[0] = 1;
                slot.values[1] = cases[0];
            } else {
                slot.values[0] = cases[0];
            }
        }

        return FinishPrepare(self, field, slot, prepared);
    }

    static RuntimeExternalFieldOps EnumOps(bool optional) noexcept {
        RuntimeExternalFieldOps ops = MakeErasedExternalFieldOps(optional);
        ops.load = &LoadEnum;
        ops.prepareStore = &PrepareEnum;
        ops.commitStore = &Commit;
        ops.discardStore = &Discard;
        return ops;
    }

    // ---- Optional 필드(12절 EI2f8a2) ----

    // [있음, 값…](없음은 모든 slot 0) 또는 Buf(null = 없음) → Optional<U> 상자.
    template <class U, bool Math>
    static Result<void> LoadOptional(const RuntimeExternalFieldOps& self,
                                     const ExternalFieldTarget& target, void* box) noexcept {
        const ScriptFieldRecord* resolved = FieldFor(self, target);
        if (resolved == nullptr) {
            return Result<void>::Failure(ErrorCode::WrongContext);
        }

        const ScriptFieldRecord& field = *resolved;
        auto storage = StorageOf(field, target);
        if (!storage) {
            return Result<void>::Failure(storage.Error());
        }

        if (!InRange(field, storage.Value())) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        Optional<U>& out = *static_cast<Optional<U>*>(box);
        const uint32 at = field.location.at;
        if constexpr (IsSameV<U, String>) {
            const sparks::VmBuffer* buffer = storage.Value().buffers[at];
            if (buffer == nullptr) {
                out.Reset();
                return Result<void>::Success();
            }

            // 빈 Optional 상자에는 allocator가 없다 — 경로의 빈 자리 새 값과 같이 엔진 Object
            // allocator로 만든다(PropertyPath "빈 자리에 만드는 새 값", String이 자기 allocator로
            // 놓는다).
            String& text = out.Emplace(field.runtime->host_.Registry().ObjectAllocator());
            return text.TryAssign(sparks::VmStringOf(buffer));
        } else {
            const uint64* slots = storage.Value().scalars.Data() + at;
            // 표지는 0·1이고 없음은 모든 slot이 0이다(host OptionalFlag와 같은 규칙 — VM이 만들 수
            // 없는 값은 원인 로그 뒤 load 실패).
            bool valid = slots[0] <= 1;
            for (usize index = 1; valid && slots[0] == 0 && index < field.location.slots; ++index) {
                valid = slots[index] == 0;
            }

            if (!valid) {
                Log::Error(LogScriptClass,
                           "Script field {Field} of {Class} holds an optional value with flag "
                           "{Flag} that the VM does not make",
                           field.name, field.ownerName, slots[0]);
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            if (slots[0] == 0) {
                out.Reset();
                return Result<void>::Success();
            }

            if constexpr (Math) {
                double values[script_math::MaxMathSlots] = {};
                if (!script_math::ValuesFromSlots(*field.mirror, slots + 1, values)) {
                    Log::Error(LogScriptClass,
                               "Script field {Field} of {Class} holds a value its engine field "
                               "cannot store",
                               field.name, field.ownerName);
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }

                field.mirror->toBox(values, &out.Emplace());
            } else {
                FromScalar(slots[1], out.Emplace());
            }

            return Result<void>::Success();
        }
    }

    // Optional<U> 상자 → 없음(모든 slot 0·null) 또는 [1, 값…]·새 VM 문자열.
    template <class U, bool Math>
    static Result<void> PrepareOptional(const RuntimeExternalFieldOps& self,
                                        const ExternalFieldTarget& target, void* box,
                                        PreparedExternalStore& prepared) noexcept {
        const ScriptFieldRecord* resolved = FieldFor(self, target);
        if (resolved == nullptr) {
            return Result<void>::Failure(ErrorCode::WrongContext);
        }

        const ScriptFieldRecord& field = *resolved;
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

        ScriptRuntime& runtime = *field.runtime;
        const Optional<U>& value = *static_cast<const Optional<U>*>(box);
        PreparedSlot slot;
        // StorageOf가 같은 handle의 ToVm을 이미 성공시켰다(실패할 수 없다).
        slot.handle = runtime.host_.ToVm(target.handle).Value();
        slot.instance = storage.Value().instance;
        slot.at = field.location.at;
        slot.bank = field.location.bank;
        if constexpr (IsSameV<U, String>) {
            // 없음은 null(owned 그대로), 있음은 빈 문자열도 새 VM 문자열이다.
            if (value.HasValue()) {
                auto made = runtime.session_.Execution().NewString(value.Value().View());
                if (!made) {
                    return Result<void>::Failure(made.Error());
                }

                if (!runtime.session_.InstanceBufferFits(slot.instance, slot.at, made.Value())) {
                    runtime.session_.Execution().Release(made.Value());
                    Log::Warning(LogScriptClass,
                                 "Engine write to script field {Field} of {Class} exceeds the "
                                 "script instance memory budget",
                                 field.name, field.ownerName);
                    return Result<void>::Failure(ErrorCode::CapacityExceeded);
                }

                slot.owned = made.Value();
            }
        } else {
            slot.count = field.location.slots;
            if (slot.count > InlineSlots) {
                auto block =
                    runtime.allocator_->Allocate(slot.count * sizeof(uint64), alignof(uint64));
                if (!block) {
                    return Result<void>::Failure(block.Error());
                }

                slot.owned = block.Value();
            }

            uint64* values = PreparedValues(slot);
            for (usize index = 0; index < slot.count; ++index) {
                values[index] = 0;
            }

            if (value.HasValue()) {
                values[0] = 1;
                if constexpr (Math) {
                    double components[script_math::MaxMathSlots] = {};
                    field.mirror->fromBox(&value.Value(), components);
                    if (!script_math::SlotsFromValues(*field.mirror, components, values + 1)) {
                        if (slot.owned != nullptr) {
                            static_cast<void>(runtime.allocator_->Deallocate(slot.owned));
                        }

                        Log::Error(LogScriptClass,
                                   "Engine write to script field {Field} of {Class} was rejected: "
                                   "the value is not finite",
                                   field.name, field.ownerName);
                        return Result<void>::Failure(ErrorCode::InvalidArgument);
                    }
                } else {
                    if (!FiniteForVm(field, value.Value())) {
                        if (slot.owned != nullptr) {
                            static_cast<void>(runtime.allocator_->Deallocate(slot.owned));
                        }

                        return Result<void>::Failure(ErrorCode::InvalidArgument);
                    }

                    values[1] = ToScalar(value.Value());
                }
            }
        }

        return FinishPrepare(self, field, slot, prepared);
    }

    template <class U, bool Math = false>
    static RuntimeExternalFieldOps OptionalOpsOf() noexcept {
        // 경로 thunk의 대상 종류는 Optional 내부 종류다(생성 코드와 같다 — FieldAccessKind).
        RuntimeExternalFieldOps ops =
            MakeExternalFieldOps<Optional<U>, FieldAccessKind<Optional<U>>()>();
        ops.load = &LoadOptional<U, Math>;
        ops.prepareStore = &PrepareOptional<U, Math>;
        ops.commitStore = &Commit;
        ops.discardStore = &Discard;
        return ops;
    }

    // 수학 내부 Optional의 함수표와 내부 native 키다(생성 코드 Optional<Inner>와 같다).
    static RuntimeExternalFieldOps OptionalMathOpsFor(TypeId type,
                                                      const void*& nativeType) noexcept {
        if (type == TypeIdOf<Vec2d>()) {
            nativeType = NativeTypeKey<Vec2d>();
            return OptionalOpsOf<Vec2d, true>();
        }

        if (type == TypeIdOf<Vec3d>()) {
            nativeType = NativeTypeKey<Vec3d>();
            return OptionalOpsOf<Vec3d, true>();
        }

        if (type == TypeIdOf<Vec4d>()) {
            nativeType = NativeTypeKey<Vec4d>();
            return OptionalOpsOf<Vec4d, true>();
        }

        if (type == TypeIdOf<Quatd>()) {
            nativeType = NativeTypeKey<Quatd>();
            return OptionalOpsOf<Quatd, true>();
        }

        if (type == TypeIdOf<Rotator<double>>()) {
            nativeType = NativeTypeKey<Rotator<double>>();
            return OptionalOpsOf<Rotator<double>, true>();
        }

        if (type == TypeIdOf<LinearColor>()) {
            nativeType = NativeTypeKey<LinearColor>();
            return OptionalOpsOf<LinearColor, true>();
        }

        if (type == TypeIdOf<Transform>()) {
            nativeType = NativeTypeKey<Transform>();
            return OptionalOpsOf<Transform, true>();
        }

        platform::Fatal("Script optional math field type has no external field ops");
    }

    static RuntimeExternalFieldOps OptionalOpsFor(const ScriptFieldRecord& field,
                                                  const void*& nativeType) noexcept {
        switch (field.element.kind) {
        case ValueKind::Bool:
            return OptionalOpsOf<bool>();
        case ValueKind::Int8:
            return OptionalOpsOf<int8>();
        case ValueKind::Int16:
            return OptionalOpsOf<int16>();
        case ValueKind::Int32:
            return OptionalOpsOf<int32>();
        case ValueKind::Int64:
            return OptionalOpsOf<int64>();
        case ValueKind::UInt8:
            return OptionalOpsOf<uint8>();
        case ValueKind::UInt16:
            return OptionalOpsOf<uint16>();
        case ValueKind::UInt32:
            return OptionalOpsOf<uint32>();
        case ValueKind::UInt64:
            return OptionalOpsOf<uint64>();
        case ValueKind::Float32:
            return OptionalOpsOf<float>();
        case ValueKind::Float64:
            return OptionalOpsOf<double>();
        case ValueKind::Utf8String:
            return OptionalOpsOf<String>();
        case ValueKind::Struct:
            return OptionalMathOpsFor(field.element.type, nativeType);
        default:
            platform::Fatal("Script optional field inner type has no external field ops");
        }
    }

    // VM이 바꾼 필드를 엔진 필드가 담을 수 있는지 미리 본다(WarnUnstorableScriptField).
    static void WarnUnstorable(ScriptRuntime& runtime, uint64 handle,
                               const ScriptClassRecord& record, const Guid& id) noexcept {
        const ScriptFieldRecord* found = nullptr;
        for (const ScriptClassRecord* at = &record; at != nullptr && found == nullptr;
             at = at->base) {
            for (const UniquePtr<ScriptFieldRecord>& field : at->scriptFields) {
                if (field->id == id) {
                    found = field.Get();
                }
            }
        }

        // 줄이는(narrow) 수학 필드만 담지 못할 수 있다(VM 값은 늘 유한하다).
        const bool array =
            found != nullptr && (found->kind == ValueKind::Array || found->kind == ValueKind::Set ||
                                 found->kind == ValueKind::Map);
        if (found == nullptr || (!array && (found->mirror == nullptr || !found->mirror->narrow))) {
            return;
        }

        // 같은 VM 진입 안에서 회수된 instance는 건너뛴다(Flush의 다른 처리와 같다).
        const uint32 instance = runtime.session_.Find(handle);
        if (instance == sparks::NoBytecodeIndex) {
            return;
        }

        const sparks::VmInstanceStorage storage = runtime.session_.InstanceStorage(instance);
        // 배열·Set(12절 EI2f8d1a·f8d2a): codec 상한을 넘는 길이와 Color 원소의 float 범위 밖 값은
        // 저장이 실패한다 — 미리 알린다.
        if (array) {
            if (usize(found->location.at) >= storage.buffers.Size()) {
                return;
            }

            const sparks::VmBuffer* buffer = storage.buffers[found->location.at];
            if (buffer == nullptr || buffer->count == 0) {
                return;
            }

            bool fits = buffer->count <= MaxArrayElements;
            if (fits && found->mirror != nullptr && found->mirror->narrow &&
                buffer->valueSlots == found->mirror->slots) {
                for (uint32 index = 0; fits && index < buffer->count; ++index) {
                    // Map 항목은 [키, 값]이라 값은 키 slot 뒤다.
                    fits = script_math::SlotsFitEngine(*found->mirror,
                                                       sparks::VmContainerElement(buffer, index) +
                                                           buffer->keySlots);
                }
            }

            if (!fits) {
                Log::Warning(LogScriptClass,
                             "Script field {Field} of {Class} was set to a container ({Count} "
                             "elements) its engine field cannot store; saving or reading it from "
                             "the engine will fail",
                             found->name, found->owner->name.View(), buffer->count);
            }

            return;
        }
        if (usize(found->location.at) + found->location.slots > storage.scalars.Size()) {
            return;
        }

        // Optional 내부는 있음일 때만 성분을 본다(12절 EI2f8a2 — [있음, 값…]).
        const uint64* slots = storage.scalars.Data() + found->location.at;
        if (found->kind == ValueKind::Optional) {
            if (slots[0] == 0) {
                return;
            }

            ++slots;
        }

        // 미리 경고는 아직 실패가 아니라 로그 없는 판정으로 본다(load 실패의 원인 로그는 그때).
        if (!script_math::SlotsFitEngine(*found->mirror, slots)) {
            Log::Warning(LogScriptClass,
                         "Script field {Field} of {Class} was set to a value its engine field "
                         "cannot store; saving or reading it from the engine will fail",
                         found->name, found->owner->name.View());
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

    // nativeType은 enum·struct 대상의 값 native 키다(등록이 대조한다 — 그 밖은 null로 둔다).
    static RuntimeExternalFieldOps OpsFor(const ScriptFieldRecord& field,
                                          const void*& nativeType) noexcept {
        if (field.kind == ValueKind::Array) {
            return ArrayOpsFor(field, nativeType);
        }

        if (field.kind == ValueKind::Map ||
            (field.kind == ValueKind::Set && field.element.kind == ValueKind::Enum)) {
            return ErasedMapOps(field, nativeType);
        }

        if (field.kind == ValueKind::Set) {
            return SetOpsFor(field);
        }

        // 태그 필드는 엔진 struct 상자이지만 언어 값이다(18장 22.5절 a2-D5).
        if (field.tagField != static_cast<uint8>(ScriptTagField::None)) {
            RuntimeExternalFieldOps ops = IsTagField(field, ScriptTagField::TagSet)
                                              ? TagOpsOf<tags::TagSet>()
                                              : TagOpsOf<tags::Tag>();
            nativeType = ops.slot->value->nativeType;
            return ops;
        }

        if (field.kind == ValueKind::Struct && field.mirror == nullptr) {
            nativeType = field.structValueOps.nativeType;
            return StructOps(field);
        }

        if (field.kind == ValueKind::Optional && field.element.kind == ValueKind::Struct &&
            field.mirror == nullptr) {
            nativeType = field.structValueOps.nativeType;
            return OptionalStructOps(field);
        }

        if (field.kind == ValueKind::Enum ||
            (field.kind == ValueKind::Optional && field.element.kind == ValueKind::Enum)) {
            nativeType = ErasedValueNativeType();
            return EnumOps(field.kind == ValueKind::Optional);
        }

        if (field.kind == ValueKind::Optional) {
            return OptionalOpsFor(field, nativeType);
        }

        if (field.mirror != nullptr) {
            RuntimeExternalFieldOps ops = MathOpsFor(field.mirror->type);
            nativeType = ops.slot->value->nativeType;
            return ops;
        }

        switch (field.kind) {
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
        case ValueKind::Text:
            return OpsOf<Text, ValueKind::Text>();
        case ValueKind::SoftObjectReference:
            return OpsOf<SoftObjectRef<Object>, ValueKind::SoftObjectReference>();
        case ValueKind::ClassReference:
            return OpsOf<ClassRef<Object>, ValueKind::ClassReference>();
        case ValueKind::Guid:
            return OpsOf<Guid, ValueKind::Guid>(); // host 값 필드(InputAction — 23장 g5-D3)
        default:
            return OpsOf<WeakObjectRef<Object>, ValueKind::WeakObjectReference>();
        }
    }

    // ---- 소유 component(08-EI2f9 f9-D4·D5) ----

    // 모듈 클래스의 등록 순서다(f9-D8): CLAS 순서를 지킨 깊이 우선 — 같은 모듈 기반과 소유
    // component 필드 대상 클래스를 먼저 둔다. 명시 스택이라 재귀 깊이에 기대지 않는다. 소유 관계
    // 순환(자기 자신 포함)은 원인과 함께 InvalidArgument다.
    static Result<void> RegistrationOrder(const sparks::BytecodeModule& bytecode,
                                          Array<uint32>& order,
                                          StringBuilderBase& reason) noexcept {
        constexpr uint8 Unvisited = 0;
        constexpr uint8 Visiting = 1;
        constexpr uint8 Done = 2;
        const uint32 count = static_cast<uint32>(bytecode.classes.Size());
        Array<uint8> state(order.GetAllocator());
        // 스택 항목: 클래스 번호와 다음에 볼 의존 번호(0 = 기반, 1.. = 필드 순서).
        struct Frame {
            uint32 index = 0;
            uint32 next = 0;
        };
        Array<Frame> stack(order.GetAllocator());
        if (!state.TryResize(count) || !order.TryReserve(count) || !stack.TryReserve(count)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        // 예약 안의 넣기·빼기는 실패하지 않는다(클래스마다 Visiting 한 번 — 깨지면 순서가 빠진다).
        const auto must = [](bool done) noexcept {
            if (!done) {
                platform::Fatal("Sparks class registration order exceeded its reservation");
            }
        };

        for (uint32 index = 0; index < count; ++index) {
            state[index] = Unvisited;
        }

        // 의존 하나(dependency 번째)의 모듈 클래스 번호다(없으면 NoBytecodeIndex, 끝이면 거짓).
        const auto dependency = [&](uint32 index, uint32 at, uint32& out) noexcept {
            const sparks::BytecodeClass& entry = bytecode.classes[index];
            out = sparks::NoBytecodeIndex;
            if (at > entry.fieldCount) {
                return false;
            }

            const sparks::BytecodeStableId target =
                at == 0 ? entry.baseId : bytecode.classFields[entry.firstField + at - 1].targetId;
            if (at != 0 && (bytecode.classFields[entry.firstField + at - 1].attributes &
                            sparks::BytecodeFieldSubobject) == 0) {
                return true;
            }

            for (uint32 other = 0; other < count && !target.IsZero(); ++other) {
                if (GuidOf(bytecode.classes[other].id) == GuidOf(target)) {
                    out = other;
                }
            }

            return true;
        };

        for (uint32 root = 0; root < count; ++root) {
            if (state[root] != Unvisited) {
                continue;
            }

            state[root] = Visiting;
            must(static_cast<bool>(stack.TryPushBack(Frame{root, 0})));
            while (!stack.IsEmpty()) {
                Frame& top = stack[stack.Size() - 1];
                uint32 next = sparks::NoBytecodeIndex;
                if (!dependency(top.index, top.next, next)) {
                    state[top.index] = Done;
                    must(static_cast<bool>(order.TryPushBack(top.index)));
                    must(static_cast<bool>(stack.TryRemoveAt(stack.Size() - 1)));
                    continue;
                }

                ++top.next;
                if (next == sparks::NoBytecodeIndex || state[next] == Done) {
                    continue;
                }

                if (state[next] == Visiting) {
                    reason.AppendFormat("Sparks class '{}': owned components and bases form a "
                                        "cycle through class '{}'",
                                        bytecode.String(bytecode.classes[top.index].name),
                                        bytecode.String(bytecode.classes[next].name));
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }

                state[next] = Visiting;
                // 예약했다(클래스마다 한 번 Visiting — 스택 깊이 count 이하).
                must(static_cast<bool>(stack.TryPushBack(Frame{next, 0})));
            }
        }

        return Result<void>::Success();
    }

    // 캡처 초안을 소유 component 필드에 맞춘다: 초안마다 놓인 자리가 이 클래스나 Sparks 기반의 소유
    // 필드여야 하고(`var` 자리 등은 거부 — 조용히 null이 되지 않게), 이 클래스 필드의 초안은 타입이
    // 같아야 하며, 자기 소유 필드마다 초안이 있어야 한다. 같은 모듈 Sparks 클래스 필드
    // 쓰기(local)는 Sparks component 클래스(f9d) 전까지 거부한다.
    static Result<void> MatchDrafts(ScriptRuntime& runtime, ScriptClassRecord& record,
                                    StringView className, StringBuilderBase& reason) noexcept {
        const auto refuse = [&](ErrorCode error, const char* why, StringView field) noexcept {
            if (field.IsEmpty()) {
                reason.AppendFormat("Sparks class '{}': {}", className, why);
            } else {
                reason.AppendFormat("Sparks class '{}' field '{}': {}", className, field, why);
            }

            return Result<void>::Failure(error);
        };
        if (record.owned.IsEmpty() && record.initial.components.Size() == 0) {
            return Result<void>::Success();
        }

        // 기본 뿌리는 생성 인자가 없어 캡처가 필요 없다. 그것만 가진 클래스는 볼 초안이 없다.
        if (DeclaresOwnedComponent(record) && !record.captured) {
            return refuse(ErrorCode::Unsupported,
                          "owned component fields need captured initial values (the class "
                          "initializer could not be captured without the engine)",
                          record.owned[0].name);
        }

        const sparks::VmInitialValues& initial = record.initial;
        for (usize index = 0; index < initial.components.Size(); ++index) {
            const sparks::VmComponentDraft& draft = initial.components[index];
            ScriptOwnedComponent* found = nullptr;
            bool own = false;
            for (ScriptClassRecord* at = &record; at != nullptr && found == nullptr;
                 at = at->base) {
                for (ScriptOwnedComponent& owned : at->owned) {
                    if (owned.refLocation == draft.refSlot) {
                        found = &owned;
                        own = at == &record;
                    }
                }
            }

            if (found == nullptr) {
                return refuse(ErrorCode::InvalidArgument,
                              "a component construction is stored in a field that is not an "
                              "owned component field of this class or its Sparks bases ('let' "
                              "with a component initial value; bases from another script "
                              "runtime are not matched)",
                              StringView());
            }

            if (!own) {
                continue; // 기반 클래스 hook이 그 기반의 캡처로 재생한다
            }

            if (runtime.host_.BoundType(draft.typeBinding) != found->type) {
                return refuse(ErrorCode::TypeMismatch,
                              "the constructed component type differs from the field type",
                              found->name);
            }

            found->draft = static_cast<uint32>(index);
        }

        for (usize at = 0; at < initial.componentWrites.Size(); ++at) {
            const sparks::VmComponentWrite& write = initial.componentWrites[at];
            // 자기 초안의 인자는 재생할 수 있는 필드여야 한다(spawn마다 실패하지 않게 등록 때
            // 거른다). 기반 사슬 초안의 인자는 그 기반 등록이 보았다.
            const ScriptOwnedComponent* owner = nullptr;
            for (const ScriptOwnedComponent& owned : record.owned) {
                owner = owned.draft == write.draft ? &owned : owner;
            }

            if (owner == nullptr) {
                continue;
            }

            // Sparks 필드 인자(f9-D9): 필드의 클래스가 component Sparks 클래스 사슬이다. 비교는
            // 필드를 선언한 클래스의 링크로 한다(다른 모듈 component 클래스의 필드면 쓰는 모듈이
            // 아니라 주인 — 34장 32.92절 EI6e4 설계 리뷰 M1).
            if (write.local) {
                const sparks::VmLinkedModule* fieldModule = nullptr;
                uint32 fieldClass = sparks::NoBytecodeIndex;
                bool inChain = runtime.session_.LocalDraftWriteClass(
                    initial, static_cast<uint32>(at), fieldModule, fieldClass);
                const ScriptClassRecord* chain = nullptr;
                for (const UniquePtr<ScriptClassRecord>& other : runtime.classes_) {
                    chain = other->id == owner->type ? other.Get() : chain;
                }

                bool found = false;
                for (; inChain && chain != nullptr && !found; chain = chain->base) {
                    found = chain->module == fieldModule && chain->classIndex == fieldClass;
                }

                if (!found) {
                    return refuse(ErrorCode::TypeMismatch,
                                  "a construction argument is not a field of the component class",
                                  owner->name);
                }

                if (!runtime.session_.LocalDraftWriteFits(initial, static_cast<uint32>(at))) {
                    return refuse(ErrorCode::InvalidArgument,
                                  "a construction argument does not fit the Sparks field (a held "
                                  "resource field or a different layout)",
                                  owner->name);
                }

                continue;
            }

            if (auto replayable = runtime.host_.CheckReplayableField(write.binding, owner->type);
                !replayable) {
                return refuse(replayable.Error(),
                              replayable.Error() == ErrorCode::Unsupported
                                  ? "a construction argument sets an engine property whose setter "
                                    "cannot run before the component is published"
                                  : "a construction argument is not a field of the component type",
                              owner->name);
            }
        }

        for (const ScriptOwnedComponent& owned : record.owned) {
            if (!owned.defaultRoot && owned.draft == sparks::NoBytecodeIndex) {
                return refuse(ErrorCode::InvalidArgument,
                              "the owned component field has no captured construction", owned.name);
            }
        }

        return Result<void>::Success();
    }

    // component 타입이 baseSchema의 Root 필드에 들어갈 수 있는지다(그 필드의 대상 타입의 파생).
    static bool FitsRootField(const TypeSchema& baseSchema, const TypeLease& component) noexcept {
        if (baseSchema.subobjectRootField == Guid{}) {
            return false;
        }

        for (const FieldSchema& field : baseSchema.fields) {
            if (field.id == baseSchema.subobjectRootField) {
                return component.IsA(field.value.type);
            }
        }

        return false;
    }

    // 클래스가 스크립트로 선언한 소유 component가 있는지다(등록이 넣은 기본 뿌리는 세지 않는다).
    static bool DeclaresOwnedComponent(const ScriptClassRecord& record) noexcept {
        for (const ScriptOwnedComponent& owned : record.owned) {
            if (!owned.defaultRoot) {
                return true;
            }
        }

        return false;
    }

    // 기본 뿌리를 더한다(f9-D2 — UE DefaultSceneRoot). 기반 표에 Root 항목이 없고 자기 소유
    // component 가운데 Root 필드에 들어가는 것도 없으면, Root 필드의 대상 타입(SceneComponent)
    // 하나를 자기 소유 component로 넣는다. Root 필드가 없는 기반(Actor가 아님)과
    // NoDefaultRoot 클래스는 그대로다.
    static Result<void> AddDefaultRoot(TypeRegistry& types, ScriptClassRecord& record,
                                       const TypeSchema& baseSchema, const RuntimeTypeOps& baseOps,
                                       StringView className, StringBuilderBase& reason) noexcept {
        if (baseSchema.subobjectRootField == Guid{} ||
            HasFlag(baseSchema.flags, TypeFlags::NoDefaultRoot)) {
            return Result<void>::Success();
        }

        for (const SubobjectSchema& entry : baseSchema.subobjects) {
            if ((entry.flags & static_cast<uint32>(SubobjectFlags::Root)) != 0) {
                return Result<void>::Success();
            }
        }

        for (const ScriptOwnedComponent& owned : record.owned) {
            auto component = types.Acquire(owned.type);
            if (!component) {
                return Result<void>::Failure(component.Error());
            }

            if (FitsRootField(baseSchema, component.Value())) {
                return Result<void>::Success();
            }
        }

        const auto refuse = [&](ErrorCode error, StringView why) noexcept {
            reason.AppendFormat("Sparks class '{}': {}", className, why);
            return Result<void>::Failure(error);
        };
        if (baseOps.referenceSlotCount + record.owned.Size() >= MaxReferenceSlots ||
            baseSchema.subobjects.Size() + record.owned.Size() >= MaxClassSubobjects) {
            return refuse(ErrorCode::CapacityExceeded, "has too many owned components");
        }

        TypeId rootType{};
        for (const FieldSchema& field : baseSchema.fields) {
            if (field.id == baseSchema.subobjectRootField) {
                rootType = field.value.type;
            }
        }

        auto root = types.Acquire(rootType);
        if (!root || root.Value().Ops().construct == nullptr) {
            return refuse(ErrorCode::Unsupported,
                          "the default root component type is not a registered concrete class");
        }

        // 사용자가 그 이름을 뿌리가 될 수 없는 필드에 쓰면 도구 이름이 겹친다(등록부처럼 대소문자를
        // 무시한다).
        for (const FieldSchema& field : record.fields) {
            if (EqualsIgnoringAsciiCase(StringView(field.name.Data(), field.name.Size()),
                                        DefaultRootName)) {
                return refuse(ErrorCode::AlreadyExists,
                              "a field named 'DefaultSceneRoot' hides the default root component; "
                              "rename the field, or declare a SceneComponent");
            }
        }

        ScriptOwnedComponent owned;
        owned.id = DefaultSceneRootId;
        owned.type = rootType;
        owned.name = DefaultRootName;
        owned.refLocation = sparks::NoBytecodeIndex;
        owned.defaultRoot = true;
        FieldSchema schema;
        schema.id = owned.id;
        schema.kind = FieldKind::ObjectReference;
        schema.flags = FlagBits(FieldFlags::ReadOnly) | FlagBits(FieldFlags::ScriptReadOnly);
        schema.name = Span<const char>(owned.name.Data(), owned.name.ByteCount());
        schema.value = ValueType{ValueKind::ObjectReference, rootType};
        const uint32 slot = baseOps.referenceSlotCount + static_cast<uint32>(record.owned.Size());
        if (!record.owned.TryPushBack(owned)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        static_cast<void>(record.fields.TryPushBack(schema)); // 예약했다
        static_cast<void>(record.fieldOps.TryPushBack(MakeReferenceSlotFieldOps(owned.id, slot)));
        return Result<void>::Success();
    }

    // 펼친 subobject 표를 만든다(기반 표 + 자기 항목). 부착(f9-D2 — UE SCS 기본): 기반 표에 Root
    // 항목이 없으면 Root 필드에 들어가는 첫 자기 component가 Root다. Root 항목이 있고 component
    // 타입에 부착 필드가 있으며 그 필드의 기대 타입이 Root 항목 타입을 받으면 Root에 붙인다.
    static Result<void> BuildSubobjectTable(TypeRegistry& types, ScriptClassRecord& record,
                                            const TypeSchema& baseSchema,
                                            const RuntimeTypeOps& baseOps) noexcept {
        const usize count = baseSchema.subobjects.Size() + record.owned.Size();
        if (!record.subobjects.TryReserve(count) || !record.subobjectOps.TryReserve(count)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        int32 root = -1;
        for (usize index = 0; index < baseSchema.subobjects.Size(); ++index) {
            const SubobjectSchema& entry = baseSchema.subobjects[index];
            if ((entry.flags & static_cast<uint32>(SubobjectFlags::Root)) != 0) {
                root = static_cast<int32>(index);
            }

            static_cast<void>(record.subobjects.TryPushBack(entry));
            static_cast<void>(record.subobjectOps.TryPushBack(baseOps.subobjects[index]));
        }

        for (usize index = 0; index < record.owned.Size(); ++index) {
            const ScriptOwnedComponent& owned = record.owned[index];
            SubobjectSchema entry;
            entry.id = owned.id;
            entry.type = owned.type;
            auto component = types.Acquire(owned.type);
            if (!component) {
                return Result<void>::Failure(component.Error());
            }

            const Guid attach = component.Value().Schema().subobjectAttachField;
            if (root < 0 && FitsRootField(baseSchema, component.Value())) {
                entry.flags |= static_cast<uint32>(SubobjectFlags::Root);
                root = static_cast<int32>(record.subobjects.Size());
            } else if (root >= 0 && attach != Guid{}) {
                auto rootType = types.Acquire(record.subobjects[root].type);
                for (const FieldSchema& field : component.Value().Schema().fields) {
                    if (field.id == attach && rootType && rootType.Value().IsA(field.value.type)) {
                        entry.attachParent = root;
                    }
                }
            }

            RuntimeSubobjectOps ops;
            ops.id = owned.id;
            ops.referenceSlot = baseOps.referenceSlotCount + static_cast<uint32>(index);
            static_cast<void>(record.subobjects.TryPushBack(entry));
            static_cast<void>(record.subobjectOps.TryPushBack(ops));
        }

        return Result<void>::Success();
    }

    // 선언 component 기본값 레코드의 기록 모드다(Registry 밖 임시 인스턴스 — Prefab 10.6절, 28장
    // 32.57절 c5b3-D4). 소유 객체 handle이 없어 그 클래스를 가진 첫 runtime 기록의 캡처 초안을
    // 쓴다(공유 타입의 revision마다 같다 — 32.23절). 엔진 필드 인자는 Registry 밖 subobject 경로
    // (PathTarget::Raw)로 재생한다. Sparks 필드 인자(VM instance가 없다)·참조 인자·캡처 없는
    // component가 있으면 원인 Info 뒤 Unsupported다 — 그 클래스는 선언 component 기본값 레코드가
    // 없다(전부 저장). VM Ref 자리는 instancing 모드만 쓴다.
    static Result<void> RecordSubobjectDefaults(SubobjectDefaultsContext& context,
                                                const ScriptClassRecord& record) noexcept {
        if (record.runtime == nullptr || record.runtime->types_ == nullptr) {
            NoRuntimeFor(record);
            return Result<void>::Failure(ErrorCode::WrongContext);
        }

        // 준비 모드 기록은 적용 뒤에 초안을 캡처한다 — 그 전 요청(적용 전 등록 구간, 아직 적용하지
        // 않은 공유 사슬 runtime의 기록)은 일시 실패다(레코드 없음으로 기억하지 않는다).
        if (record.captureDeferred) {
            return Result<void>::Failure(ErrorCode::Busy);
        }

        ScriptRuntime& runtime = *record.runtime;
        auto& initial = const_cast<sparks::VmInitialValues&>(record.initial);
        const auto unrecordable = [&](const ScriptOwnedComponent& owned,
                                      const char* cause) noexcept {
            Log::Info(LogScriptClass,
                      "Sparks class '{Class}' has no declared component defaults record: owned "
                      "component '{Field}' {Cause}",
                      record.name.View(), owned.name, StringView(cause));
            return Result<void>::Failure(ErrorCode::Unsupported);
        };
        for (const ScriptOwnedComponent& owned : record.owned) {
            if (owned.defaultRoot) {
                continue; // 생성 인자가 없다 — component 클래스 기본값 그대로다
            }

            const usize index = context.IndexOf(owned.id);
            Object* subobject = context.Subobject(index);
            if (index == SubobjectDefaultsContext::NoIndex || subobject == nullptr) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            if (owned.draft == sparks::NoBytecodeIndex) {
                return unrecordable(owned, "has no captured construction");
            }

            // 임시 subobject를 만든 lease다(다시 얻으면 그 사이 등록된 revision일 수 있다).
            const TypeLease* lease = context.SubobjectType(index);
            if (lease == nullptr) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            for (usize write = 0; write < initial.componentWrites.Size(); ++write) {
                if (initial.componentWrites[write].draft != owned.draft) {
                    continue;
                }

                if (initial.componentWrites[write].local) {
                    return unrecordable(owned, "sets a script field in its construction");
                }

                sparks::VmHostCall call;
                if (!runtime.session_.DraftWriteCall(initial, static_cast<uint32>(write), call)) {
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }

                auto replayed = runtime.host_.ReplayFieldWrite(
                    call, PathTarget::Raw(*subobject, *lease), *subobject, *lease);
                if (!replayed && replayed.Error() == ErrorCode::Unsupported) {
                    return unrecordable(owned, "sets an argument that a defaults record cannot "
                                               "hold (an object reference)");
                }

                if (!replayed) {
                    Log::Error(LogScriptClass,
                               "Sparks class '{Class}' could not record a construction argument "
                               "of owned component '{Field}' ({Error})",
                               record.name.View(), owned.name, ErrorCodeName(replayed.Error()));
                    return replayed;
                }
            }
        }

        return Result<void>::Success();
    }

    // subobject 기본값 hook(f9-D5): 자기 소유 component마다 캡처한 생성 인자를 공개 전 subobject에
    // 재생하고, 소유 객체 VM instance의 그 필드 Ref 자리에 subobject handle을 둔다(VM 필드는
    // 약한 handle — 원본은 엔진 칸). 쓰기 거부는 원인 로그 뒤 그 오류로 생성 실패다.
    static Result<void> SubobjectDefaults(SubobjectDefaultsContext& context) noexcept {
        const ScriptClassRecord& declared = *static_cast<const ScriptClassRecord*>(
            context.DeclaringType().Ops().externalInstance.context);
        ConstructionContext* transaction = context.Transaction();
        if (transaction == nullptr) {
            // 기록 모드는 클래스 기본값 읽기(원본 모드 load)와 같은 기록이다(그 클래스를 가진 첫
            // runtime — 등록 문맥 기록은 캡처 초안을 갖지 않을 수 있다).
            const ScriptClassRecord* defaults = ClassForRegistry(declared, nullptr, true);
            return defaults == nullptr ? Result<void>::Failure(ErrorCode::WrongContext)
                                       : RecordSubobjectDefaults(context, *defaults);
        }

        const ScriptClassRecord* resolved = ClassForHandle(declared, context.Owner().Handle());
        if (resolved == nullptr) {
            NoRuntimeFor(declared);
            return Result<void>::Failure(ErrorCode::WrongContext);
        }

        const ScriptClassRecord& record = *resolved;
        ScriptRuntime& runtime = *record.runtime;
        auto owner = runtime.host_.ToVm(context.Owner().Handle());
        if (!owner) {
            return Result<void>::Failure(owner.Error());
        }

        const uint32 instance = runtime.session_.Find(owner.Value());
        if (instance == sparks::NoBytecodeIndex) {
            // attach는 객체 생성 직후 instance를 붙인다(ObjectRegistry Create) — 없으면 계약
            // 위반이다.
            Log::Error(LogScriptClass,
                       "Sparks class '{Class}' owner object has no attached script instance while "
                       "creating its owned components",
                       record.name.View());
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const sparks::VmInstanceStorage storage = runtime.session_.InstanceStorage(instance);
        auto& initial = const_cast<sparks::VmInitialValues&>(record.initial);
        for (const ScriptOwnedComponent& owned : record.owned) {
            if (owned.defaultRoot) {
                continue; // 생성 인자도 스크립트 필드도 없다
            }

            const usize index = context.IndexOf(owned.id);
            const ObjectHandle subobject = context.SubobjectHandle(index);
            Object* const object = context.Subobject(index);
            if (index == SubobjectDefaultsContext::NoIndex || subobject.IsNull() ||
                object == nullptr) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            auto type = runtime.types_->Acquire(owned.type);
            if (!type) {
                return Result<void>::Failure(type.Error());
            }

            // reload 뒤 캡처·대조가 실패한 revision은 생성 인자를 모른다(32.31절 c1-D2 — 인자
            // 없이 만들지 않는다).
            if (owned.draft == sparks::NoBytecodeIndex) {
                Log::Error(LogScriptClass,
                           "Sparks class '{Class}' owned component '{Field}' has no captured "
                           "construction (its initial values were not matched after a reload)",
                           record.name.View(), owned.name);
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            for (usize write = 0; write < initial.componentWrites.Size(); ++write) {
                if (initial.componentWrites[write].draft != owned.draft) {
                    continue;
                }

                Result<void> replayed = Result<void>::Success();
                if (initial.componentWrites[write].local) {
                    // Sparks 필드 인자(f9-D9): subobject의 VM instance(Create의 attach가 붙였다).
                    auto vm = runtime.host_.ToVm(subobject);
                    replayed = !vm ? Result<void>::Failure(vm.Error())
                                   : runtime.session_.ApplyLocalDraftWrite(
                                         initial, static_cast<uint32>(write), vm.Value());
                } else {
                    sparks::VmHostCall call;
                    if (!runtime.session_.DraftWriteCall(initial, static_cast<uint32>(write),
                                                         call)) {
                        return Result<void>::Failure(ErrorCode::InvalidArgument);
                    }

                    replayed = runtime.host_.ReplayFieldWrite(
                        call, PathTarget::Staged(*transaction, subobject), *object, type.Value());
                }

                if (!replayed) {
                    Log::Error(LogScriptClass,
                               "Sparks class '{Class}' could not apply a construction argument "
                               "to owned component '{Field}' ({Error})",
                               record.name.View(), owned.name, ErrorCodeName(replayed.Error()));
                    return replayed;
                }
            }

            auto encoded = runtime.host_.ToVm(subobject);
            if (!encoded) {
                return Result<void>::Failure(encoded.Error());
            }

            // attach가 instance를 이미 붙였다(생성 직후 — ObjectRegistry Create). 쓰기
            // bit·Changed는 없다(기본값).
            if (owned.refLocation >= storage.refs.Size()) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            storage.refs[owned.refLocation] = encoded.Value();
        }

        return Result<void>::Success();
    }

    // ---- instance hook(XF-D6) ----

    static Result<void> Attach(const RuntimeExternalInstanceOps& self, ObjectHandle handle,
                               Object&) noexcept {
        const ScriptClassRecord& context = *static_cast<const ScriptClassRecord*>(self.context);
        ScriptClassRecord* resolved = ClassForHandle(context, handle);
        // 재생성 종료 동안 바뀌는 클래스의 새 객체는 만들지 않는다(30장 32.44절 c4c-D1). 이번
        // reload가 더한 클래스는 확정 전이라 공유 번호로 찾지 못한다 — 등록 문맥 기록으로 본다
        // (32.51절 c5a2-D4).
        const ScriptRuntime* const owner =
            resolved != nullptr ? resolved->runtime : context.runtime;
        const ScriptClassRecord* const subject = resolved != nullptr ? resolved : &context;
        for (const ScriptClassRecord* frozen :
             owner != nullptr ? owner->ending_ : Span<const ScriptClassRecord* const>()) {
            if (frozen == subject) {
                Log::Warning(LogScriptClass,
                             "Sparks object of class {Class} cannot be made while objects of "
                             "changed Sparks classes are ended for a reload",
                             subject->name.View());
                return Result<void>::Failure(ErrorCode::Busy);
            }
        }

        // 묶음 밖 World(프리팹 편집기 장면 — 35장 32.103절 f3-D3·32.110절 f3c-D1)에서 사람이 만들려
        // 한 결과라 Warning이다(필드 연산의 "runtime 없음"은 계약 위반 Error로 둔다).
        if (resolved == nullptr) {
            Log::Warning(LogScriptClass,
                         "Sparks class {Class} objects can only be made in the World its script "
                         "session is bound to",
                         context.toolName.View());
            return Result<void>::Failure(ErrorCode::WrongContext);
        }

        ScriptClassRecord& record = *resolved;
        ScriptRuntime& runtime = *record.runtime;
        for (const ScriptClassRecord* frozen : runtime.ending_) {
            if (frozen == &record) {
                Log::Warning(LogScriptClass,
                             "Sparks object of class {Class} cannot be made while objects of "
                             "changed Sparks classes are ended for a reload",
                             record.name.View());
                return Result<void>::Failure(ErrorCode::Busy);
            }
        }

        // 내리는 중인 외부 모듈의 객체는 만들지 않는다(SparksRelease 7.6절).
        const StringView path = ScriptModuleOrderPath(record.module->Module());
        if (runtime.ModuleStanding(path) == ScriptModuleStanding::Closing) {
            Log::Warning(LogScriptClass,
                         "Sparks object of class {Class} cannot be made because its module "
                         "{Module} is being unloaded",
                         record.name.View(), path);
            return Result<void>::Failure(ErrorCode::ShuttingDown);
        }

        auto encoded = runtime.host_.ToVm(handle);
        if (!encoded) {
            return Result<void>::Failure(encoded.Error());
        }

        // host 상태(바뀐 필드 자리와 대기열 자리)를 먼저 잡는다 — 실패하면 instance를 붙이지
        // 않는다.
        ScriptRuntime::InstanceState state(*runtime.allocator_);
        state.record = &record;
        state.object = handle;
        if (auto reserved = state.dirty.TryReserve(record.chainFields); !reserved) {
            return reserved;
        }

        // 바뀐 필드 대기열·Start 작업 목록·완료 관찰자 대기열은 instance마다 한 자리다(hook 안에서
        // 할당하지 않는다 — 14절 EI3b1b).
        const usize capacity = runtime.instances_.Count() + 1;
        if (auto reserved = runtime.dirty_.TryReserve(capacity); !reserved) {
            return reserved;
        }

        if (auto reserved = runtime.flushing_.TryReserve(capacity); !reserved) {
            return reserved;
        }

        if (auto reserved = runtime.starts_.TryReserve(capacity); !reserved) {
            return reserved;
        }

        if (auto reserved = runtime.startsDone_.TryReserve(capacity); !reserved) {
            return reserved;
        }

        auto attached =
            runtime.session_.AttachInstance(encoded.Value(), *record.module, record.classIndex,
                                            record.captured ? &record.initial : nullptr);
        if (!attached) {
            // 편집 World에는 C++ 생성이 스크립트 안에서 돌 자리(ScriptCreationScope)가 없다(55장
            // 13a-D10).
            if (runtime.EditMode() && runtime.session_.Running()) {
                Log::Error(LogScriptClass,
                           "Sparks class {Class} cannot be created while script code runs in an "
                           "edited world",
                           record.name.View());
            }

            return Result<void>::Failure(attached.Error());
        }

        if (auto inserted = runtime.instances_.Insert(encoded.Value(), Move(state)); !inserted) {
            static_cast<void>(runtime.session_.Detach(attached.Value()));
            return Result<void>::Failure(inserted.Error());
        }

        return Result<void>::Success();
    }

    static void Release(const RuntimeExternalInstanceOps& self, ObjectHandle handle) noexcept {
        const ScriptClassRecord& context = *static_cast<const ScriptClassRecord*>(self.context);
        // 묶인 runtime이 없으면(travel 뒤 옛 World 객체) 뗄 instance도 없다.
        ScriptClassRecord* record = ClassForHandle(context, handle);
        if (record == nullptr) {
            return;
        }

        ScriptRuntime& runtime = *record->runtime;
        auto encoded = runtime.host_.ToVm(handle);
        if (!encoded) {
            return;
        }

        // host 상태(대기열·Start 작업 목록)를 지우고 instance를 뗀다(수명 통로가 이미 뗐으면 할
        // 일이 없다).
        runtime.ForgetInstance(encoded.Value());
    }

    // 수명 통로(14절 EI3b1b): World 수명 dispatch가 부른다.
    static Result<ExternalLifecycleOutcome> Lifecycle(const RuntimeExternalInstanceOps& self,
                                                      ObjectHandle handle,
                                                      const ExternalLifecycleCall& call) noexcept {
        const ScriptClassRecord& context = *static_cast<const ScriptClassRecord*>(self.context);
        ScriptClassRecord* record = ClassForHandle(context, handle);
        if (record == nullptr) {
            return Result<ExternalLifecycleOutcome>::Failure(ErrorCode::WrongContext);
        }

        return record->runtime->RunLifecycle(handle, call);
    }

    // reload 확정 뒤 재정의 표를 지금 모듈로 다시 잇는다(d-D10 — RelinkScriptOverrides). 기록은
    // 기반이 파생보다 앞이라(classes_ 순서) 물려받은 항목은 기반의 이미 고친 항목을 복사한다.
    // Interface 항목(45장 e-D4)은 (a) 본문이면 지금 모듈의 같은 항목, (b) NoIndex면 기반 사슬
    // 재조회(할당 없음 — FindScriptMethod)다. (b) 재조회 실패는 Fatal이다(기반 메서드를 지우면 기반
    // interface hash가 바뀌어 R2이고 파생도 묶음으로 다시 등록되므로 commit 뒤에는 일어날 수 없다 —
    // 계약 위반).
    static void RelinkOverrides(ScriptRuntime& runtime) noexcept {
        for (usize index = 0; index < runtime.classes_.Size(); ++index) {
            ScriptClassRecord& record = *runtime.classes_[index];
            // 기반이 앞에 없으면 물려받은 항목이 옛 모듈을 가리킨 채 남는다(ReleaseRetired 뒤
            // 해제된 메모리) — 순서 불변식 위반은 조용히 넘기지 않는다.
            if (record.base != nullptr) {
                bool earlier = false;
                for (usize at = 0; at < index && !earlier; ++at) {
                    earlier = runtime.classes_[at].Get() == record.base;
                }

                if (!earlier) {
                    platform::Fatal("A Sparks class record precedes its Sparks base record");
                }
            }

            const sparks::BytecodeModule& bytecode = record.module->Module();
            const sparks::BytecodeClass& entry = bytecode.classes[record.classIndex];
            for (ScriptOverrideEntry& item : record.overrides) {
                bool own = false;
                for (uint32 at = entry.firstNative; at < entry.firstNative + entry.nativeCount;
                     ++at) {
                    const sparks::BytecodeClassNative& native = bytecode.classNatives[at];
                    if (native.kind != item.kind || GuidOf(native.function) != item.function) {
                        continue;
                    }

                    own = true;
                    item.module = record.module;
                    item.body = native.body;
                    if (native.body != sparks::NoBytecodeIndex) {
                        continue;
                    }

                    ScriptClassRecord* found =
                        record.base != nullptr
                            ? FindScriptMethod(*record.base, bytecode.String(native.member),
                                               item.body)
                            : nullptr;
                    if (found == nullptr) {
                        platform::Fatal("A Sparks interface implementation inherited from a "
                                        "Sparks base was not found after a reload");
                    }

                    item.module = found->module;
                }

                if (own || record.base == nullptr) {
                    continue;
                }

                for (const ScriptOverrideEntry& inherited : record.base->overrides) {
                    if (inherited.function == item.function) {
                        item = inherited;
                    }
                }
            }
        }
    }

    // 재정의 표시(44장 33.10절 d-D6 — EI10a 대리가 묻는다): 등록 문맥 기록의 표에 그 함수가
    // 있는지다(합류 runtime의 기록도 같은 모듈의 같은 표다). 할당 없음.
    static bool Overrides(const RuntimeExternalInstanceOps& self, const Guid& function) noexcept {
        const ScriptClassRecord& context = *static_cast<const ScriptClassRecord*>(self.context);
        for (const ScriptOverrideEntry& entry : context.overrides) {
            if (entry.function == function) {
                return true;
            }
        }

        return false;
    }

    // 재정의 호출(d-D6 1행 — 그 handle의 Registry를 묶은 runtime이 없으면 NotReady).
    static ExternalInvokeOutcome Invoke(const RuntimeExternalInstanceOps& self, ObjectHandle handle,
                                        const Guid& function, void* frame) noexcept {
        const ScriptClassRecord& context = *static_cast<const ScriptClassRecord*>(self.context);
        ScriptClassRecord* record = ClassForHandle(context, handle);
        if (record == nullptr) {
            return ExternalInvokeOutcome{false, ErrorCode::NotReady};
        }

        return record->runtime->InvokeOverride(*record, handle, function, frame);
    }

#if ROCKS_WITH_EDITOR_DATA
    // 버튼 함수 호출(55장 55.4절 13b-D5)이다.
    static EditorButtonOutcome PressButton(const RuntimeExternalInstanceOps& self,
                                           ObjectHandle handle, const Guid& function) noexcept {
        const ScriptClassRecord& context = *static_cast<const ScriptClassRecord*>(self.context);
        ScriptClassRecord* record = ClassForHandle(context, handle);
        if (record == nullptr) {
            return EditorButtonOutcome{false, ErrorCode::NotReady};
        }

        return record->runtime->PressEditorButton(*record, handle, function);
    }
#endif

    // 클래스 Tick 기본값이다(14절 EI3b1d): hook 종류(Tick·FixedTick·LateTick)마다 기반 사슬부터
    // 값마다 파생 지정이 이기고, Phase는 on Tick의 것이다. 엔진 Tick 설정은 객체 하나에 하나라
    // Interval· Priority를 준 hook들은 같은 값이어야 한다(다르면 reason과 InvalidArgument — 같은
    // 클래스 안은 컴파일러가 S0623으로 먼저 거부한다).
    static Result<void> ResolveTickDefaults(ScriptClassRecord& record,
                                            const sparks::BytecodeModule& bytecode,
                                            const sparks::BytecodeClass& entry,
                                            StringView className,
                                            StringBuilderBase& reason) noexcept {
        constexpr const char* HookNames[ScriptTickHookKinds] = {"on Tick", "on FixedTick",
                                                                "on LateTick"};
        for (usize kind = 0; kind < ScriptTickHookKinds; ++kind) {
            record.tickHooks[kind] =
                record.base != nullptr ? record.base->tickHooks[kind] : sparks::BytecodeHook{};
        }

        for (uint32 hook = entry.firstHook; hook < entry.firstHook + entry.hookCount; ++hook) {
            const sparks::BytecodeHook& declared = bytecode.hooks[hook];
            const usize kind = declared.kind == sparks::BytecodeHookKind::Tick        ? 0
                               : declared.kind == sparks::BytecodeHookKind::FixedTick ? 1
                               : declared.kind == sparks::BytecodeHookKind::LateTick
                                   ? 2
                                   : ScriptTickHookKinds;
            if (kind == ScriptTickHookKinds) {
                continue;
            }

            sparks::BytecodeHook& merged = record.tickHooks[kind];
            if ((declared.tickFlags & sparks::BytecodeTickPhaseSet) != 0) {
                merged.tickFlags |= sparks::BytecodeTickPhaseSet;
                merged.tickPhase = declared.tickPhase;
            }

            if ((declared.tickFlags & sparks::BytecodeTickIntervalSet) != 0) {
                merged.tickFlags |= sparks::BytecodeTickIntervalSet;
                merged.tickInterval = declared.tickInterval;
            }

            if ((declared.tickFlags & sparks::BytecodeTickPrioritySet) != 0) {
                merged.tickFlags |= sparks::BytecodeTickPrioritySet;
                merged.tickPriority = declared.tickPriority;
            }
        }

        ExternalTickDefaults defaults;
        usize intervalFrom = ScriptTickHookKinds;
        usize priorityFrom = ScriptTickHookKinds;
        for (usize kind = 0; kind < ScriptTickHookKinds; ++kind) {
            const sparks::BytecodeHook& merged = record.tickHooks[kind];
            if ((merged.tickFlags & sparks::BytecodeTickPhaseSet) != 0) {
                defaults.set |= ExternalTickPhaseSet;
                switch (merged.tickPhase) {
                case sparks::BytecodeTickPhase::PostPhysics:
                    defaults.phase = ExternalTickPhase::PostPhysics;
                    break;
                case sparks::BytecodeTickPhase::PreRender:
                    defaults.phase = ExternalTickPhase::PreRender;
                    break;
                case sparks::BytecodeTickPhase::PrePhysics:
                    defaults.phase = ExternalTickPhase::PrePhysics;
                    break;
                case sparks::BytecodeTickPhase::Count:
                    // 읽기가 범위 밖 phase를 거부한다 — 여기 오면 계약 위반이다.
                    platform::Fatal("Sparks class tick phase is out of range after loading");
                }
            }

            if ((merged.tickFlags & sparks::BytecodeTickIntervalSet) != 0) {
                if (intervalFrom != ScriptTickHookKinds &&
                    record.tickHooks[intervalFrom].tickInterval != merged.tickInterval) {
                    reason.AppendFormat("Sparks class '{}': '{}' and '{}' give different tick "
                                        "Interval values ({} and {}); an object has one tick "
                                        "setting",
                                        className, HookNames[intervalFrom], HookNames[kind],
                                        record.tickHooks[intervalFrom].tickInterval,
                                        merged.tickInterval);
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }

                intervalFrom = kind;
                defaults.set |= ExternalTickIntervalSet;
                defaults.intervalSeconds = merged.tickInterval;
            }

            if ((merged.tickFlags & sparks::BytecodeTickPrioritySet) != 0) {
                if (priorityFrom != ScriptTickHookKinds &&
                    record.tickHooks[priorityFrom].tickPriority != merged.tickPriority) {
                    reason.AppendFormat("Sparks class '{}': '{}' and '{}' give different tick "
                                        "Priority values ({} and {}); an object has one tick "
                                        "setting",
                                        className, HookNames[priorityFrom], HookNames[kind],
                                        record.tickHooks[priorityFrom].tickPriority,
                                        merged.tickPriority);
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }

                priorityFrom = kind;
                defaults.set |= ExternalTickPrioritySet;
                defaults.priority = merged.tickPriority;
            }
        }

        record.tickDefaults = defaults;
        return Result<void>::Success();
    }

    // 엔진 재정의 표(44장 33.10절 d-D1·d-D3)다: 기반 Sparks 기록의 표를 물려받고 자기
    // classNatives의 Override 항목마다 링크 대조와 변환 계획을 만들어 더한다(같은 함수면 자기 것이
    // 이긴다 — SL 3.2 재정의의 재정의). 그 뒤 Interface 항목(45장 33.11 e-D4 —
    // BuildInterfaceItems)을 같은 표에 싣는다. 대조 실패는 reason과 그 오류(어긋남
    // InvalidArgument, 변환 없음 Unsupported)로 클래스 등록 거부다.
    static Result<void> BuildOverrides(ScriptRuntime& runtime, ScriptClassRecord& record,
                                       const sparks::BytecodeModule& bytecode,
                                       const sparks::BytecodeClass& entry, StringView className,
                                       StringBuilderBase& reason) noexcept {
        if (record.base != nullptr && !record.overrides.TryAppend(record.base->overrides.View())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (uint32 at = entry.firstNative; at < entry.firstNative + entry.nativeCount; ++at) {
            const sparks::BytecodeClassNative& native = bytecode.classNatives[at];
            if (native.kind != sparks::BytecodeClassNativeKind::Override) {
                continue;
            }

            // verifier가 body를 이 class의 메서드로 묶었다(e10-D7).
            const sparks::BytecodeFunction& body = bytecode.functions[native.body];
            // 메서드의 짧은 이름이다(엔진 함수 이름과 같다 — 본문 이름은 `<클래스>.<메서드>`).
            const StringView qualified = bytecode.String(body.name);
            const usize prefix = className.ByteCount() + 1;
            const StringView method = qualified.SliceBytes(prefix, qualified.ByteCount() - prefix);
            auto plan =
                UniquePtr<ScriptOverridePlan>::TryMake(*runtime.allocator_, *runtime.allocator_);
            if (!plan) {
                return Result<void>::Failure(plan.Error());
            }

            StringBuilder<256> why(*runtime.allocator_);
            const Guid function = GuidOf(native.function);
            auto planned =
                runtime.host_.PlanOverride(record.engineBase, GuidOf(native.owner), function, body,
                                           bytecode.String(native.descriptor), *plan.Value(), why);
            if (!planned) {
                if (planned.Error() == ErrorCode::Unsupported) {
                    reason.AppendFormat("Sparks class '{}' overrides {}, whose {}", className,
                                        method, why.View());
                } else if (planned.Error() != ErrorCode::OutOfMemory) {
                    reason.AppendFormat("Sparks class '{}' overrides {}, which is no longer "
                                        "overridable or has a different signature; recompile "
                                        "the script ({})",
                                        className, method, why.View());
                }

                return planned;
            }

            const ScriptOverrideEntry made{function, record.module, native.body,
                                           plan.Value().Get()};
            if (!record.overridePlans.TryPushBack(Move(plan.Value()))) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            bool replaced = false;
            for (ScriptOverrideEntry& inherited : record.overrides) {
                if (inherited.function == function) {
                    inherited = made;
                    replaced = true;
                }
            }

            if (!replaced && !record.overrides.TryPushBack(made)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        return BuildInterfaceItems(runtime, *runtime.types_, record, bytecode, entry, className,
                                   reason);
    }

    // 클래스의 수명 hook 비트다: 기반 Sparks 사슬의 비트(엔진 기반이면 늘 싣는 Awake·Enable·
    // Disable·Destroy와 편집 World 생성 초기화 Construct — 35장 32.110절 f3c-D2)에 자기가 선언한
    // Start·Tick 계열을 더한다. 물리 hook·Validate는 수명 칸이
    // 아니다(EI3f·EI6).
    static uint32 LifecycleHooks(const ScriptClassRecord& record,
                                 const sparks::BytecodeModule& bytecode,
                                 const sparks::BytecodeClass& entry) noexcept {
        uint32 hooks = record.base != nullptr
                           ? record.base->lifecycleHooks
                           : ExternalLifecycleHookBit(ExternalLifecycleHook::Awake) |
                                 ExternalLifecycleHookBit(ExternalLifecycleHook::Enable) |
                                 ExternalLifecycleHookBit(ExternalLifecycleHook::Disable) |
                                 ExternalLifecycleHookBit(ExternalLifecycleHook::Destroy) |
                                 ExternalLifecycleHookBit(ExternalLifecycleHook::Construct);
        for (uint32 hook = entry.firstHook; hook < entry.firstHook + entry.hookCount; ++hook) {
            switch (bytecode.hooks[hook].kind) {
            case sparks::BytecodeHookKind::Start:
                hooks |= ExternalLifecycleHookBit(ExternalLifecycleHook::Start);
                break;
            case sparks::BytecodeHookKind::Tick:
                hooks |= ExternalLifecycleHookBit(ExternalLifecycleHook::Tick);
                break;
            case sparks::BytecodeHookKind::FixedTick:
                hooks |= ExternalLifecycleHookBit(ExternalLifecycleHook::FixedTick);
                break;
            case sparks::BytecodeHookKind::LateTick:
                hooks |= ExternalLifecycleHookBit(ExternalLifecycleHook::LateTick);
                break;
            default:
                break;
            }
        }

        return hooks;
    }

    // CLAS 필드·TYPE struct 멤버의 값 형식 분류다(12절 EI2f8d·f8e3d — 같은 표기 규칙): Set 원소·
    // Map 키(Key)와 배열 원소·Map 값·struct 멤버(Element — 단일 값). 거부는 reason에 "Sparks <kind>
    // '<owner>'"(struct 멤버면 멤버 이름까지) 접두로 사유를 남긴다. self는 등록 중인 클래스 TypeId
    // (자기 참조 weak 대상 — struct는 0)다.
    struct FieldTypes {
        ScriptHost& host;
        TypeRegistry& types;
        const sparks::BytecodeModule& bytecode;
        TypeId self;
        StringBuilderBase& reason;
        const char* kind;
        StringView owner;
        StringView member;
        // 이 모듈에서 건너뛴 struct(RegisterStructs — 없으면 null)다.
        const Array<SkippedStruct>* skipped = nullptr;

        void Prefix() const noexcept {
            if (member.ByteCount() == 0) {
                reason.AppendFormat("Sparks {} '{}': ", kind, owner);
            } else {
                reason.AppendFormat("Sparks {} '{}' member '{}': ", kind, owner, member);
            }
        }

        Result<void> Refuse(ErrorCode error, const char* why) const noexcept {
            Prefix();
            reason.Append(why);
            return Result<void>::Failure(error);
        }

        // 등록되지 않은 이 모듈 Sparks struct name의 거부다(건너뛴 사유가 있으면 그 사유·오류,
        // 아니면 UnregisteredSparksStruct·NotFound).
        Result<void> RefuseStruct(StringView name) const noexcept {
            if (skipped != nullptr) {
                for (const SkippedStruct& entry : *skipped) {
                    if (entry.name == name) {
                        Prefix();
                        reason.AppendFormat("the Sparks struct '{}' is not registered ({})", name,
                                            entry.why.View());
                        return Result<void>::Failure(entry.error);
                    }
                }
            }

            return Refuse(ErrorCode::NotFound, UnregisteredSparksStruct);
        }

        // 언어 enum `Clock`(대상 0 — 컴파일러는 엔진 타입을 모른다)의 대상을 엔진 enum
        // ScriptClock으로 바꾼다(23장 27.5절 g3-D2). 등록되지 않았으면 원인과 함께 거부한다.
        Result<void> ClockTarget(StringView inner, TypeId& target) const noexcept {
            if (inner != ClockTypeName || target != TypeId{}) {
                return Result<void>::Success();
            }

            if (!types.AcquireValueType(TypeIdOf<ScriptClock>(), TypeKind::Enum)) {
                return Refuse(ErrorCode::NotFound, UnregisteredScriptClock);
            }

            target = TypeIdOf<ScriptClock>();
            return Result<void>::Success();
        }

        // `Class<T>` 값(대상 T)의 엔진 형식 ClassReference다(23장 27.7절 g4a-D3). 대상이 없거나
        // 등록되지 않았으면 원인과 함께 거부한다(자기 자신·이 runtime의 Sparks 클래스는 받는다 —
        // 객체 필드와 같은 대상 규칙).
        Result<void> ClassValue(TypeId target, ValueType& out) const noexcept {
            if (target == TypeId{}) {
                return Refuse(ErrorCode::InvalidArgument,
                              "a Class value has no target TypeId (the manifest entry is still "
                              "pending)");
            }

            if (target != self && !host.IsScriptClass(target) && !types.Acquire(target)) {
                return Refuse(ErrorCode::NotFound, "a Class field's target type is not registered");
            }

            out = ValueType{ValueKind::ClassReference, target};
            return Result<void>::Success();
        }

        // Set 원소·Map 키(12절 EI2f8d2a·f8d2b3 — SL 키 규칙 중 엔진 키로 받는 것)의 형식이다.
        Result<void> Key(StringView inner, TypeId target, ValueType& out,
                         HostValueSlot& hostValue) const noexcept {
            hostValue = HostValueSlot{};
            const ValueKind scalar = ScalarKindOf(inner);
            if (auto clock = ClockTarget(inner, target); !clock) {
                return clock;
            }

            // 키·원소 `Class<T>`는 이름 번호 하나다(23장 27.11절 g4d-D3 — 같은 클래스는 같은 번호).
            if (inner.StartsWith("Class<")) {
                return ClassValue(target, out);
            }

            // 키·원소 `InputAction`은 액션 id Guid다(23장 27.15절 g5b-D1 — 사전 번호와 id는
            // 일대일).
            if (IsHostValueType(inner)) {
                out = ValueType{ValueKind::Guid, TypeId{}};
                hostValue = {ScriptHostValueKind::InputAction, !IsOptionalNotation(inner)};
                return Result<void>::Success();
            }

            if (scalar == ValueKind::Float32 || scalar == ValueKind::Float64) {
                return Refuse(ErrorCode::Unsupported,
                              "floats have no defined equality as set elements or map keys");
            }

            if (scalar != ValueKind::Opaque) {
                out = ValueType{scalar, TypeId{}};
                return Result<void>::Success();
            }

            if (inner == "string") {
                out = ValueType{ValueKind::Utf8String, TypeId{}};
                return Result<void>::Success();
            }

            if (inner.StartsWith("Soft<")) {
                if (target == TypeId{}) {
                    return Refuse(ErrorCode::InvalidArgument,
                                  "a set element or map key has no target TypeId (the manifest "
                                  "entry is still pending)");
                }

                if (IsInterfaceTarget(types, target)) {
                    return Refuse(ErrorCode::Unsupported, SoftInterfaceTarget);
                }

                if (target != self && !host.IsScriptClass(target) && !types.Acquire(target)) {
                    return Refuse(ErrorCode::NotFound,
                                  "a set element's or map key's target type is not registered");
                }

                out = ValueType{ValueKind::SoftObjectReference, target};
                return Result<void>::Success();
            }

            if (target != TypeId{}) {
                if (auto enumeration = types.AcquireValueType(target, TypeKind::Enum)) {
                    // 엔진 enum 키는 형식 지움 Set·Map 상자다(12절 EI2f8d2b3).
                    if ((enumeration.Value().Enum().flags &
                         static_cast<uint32>(EnumFlags::Flags)) != 0) {
                        return Refuse(ErrorCode::Unsupported, "a flags enum has no Sparks cases");
                    }

                    out = ValueType{ValueKind::Enum, target};
                    return Result<void>::Success();
                }
            }

            if (IsModuleType(bytecode, inner, sparks::BytecodeTypeKind::Enum)) {
                return Refuse(ErrorCode::NotFound, UnregisteredSparksEnum);
            }

            if (target != TypeId{} &&
                host.HostValueKindOfType(target) != ScriptHostValueKind::None) {
                return Refuse(ErrorCode::Unsupported, AssetValueKey);
            }

            if (target != TypeId{} || inner == ObjectRootNotation) {
                // 객체 키는 엔진 형식이 weak 키라 죽은 대상의 null 키가 겹친다(12절 EI2f8d2 —
                // `Object` 키도 같다, 49장 ob-D4).
                return Refuse(ErrorCode::Unsupported,
                              "object set elements and map keys wait for destruction "
                              "notifications (EI3) to remove dead keys");
            }

            // 태그 집합은 TagSet이다(엔진 키 형식이 없다 — 18장 22.5절 a2-D5).
            if (inner == "Tag") {
                return Refuse(ErrorCode::Unsupported, "use TagSet for a set of tags");
            }

            return Refuse(ErrorCode::Unsupported, "Row set elements and map keys arrive in EI5");
        }

        // 배열 원소·Map 값(12절 EI2f8d1·f8d2b3)의 형식이다(엔진 struct면 structLayout·structLease도
        // 채운다).
        Result<void> Element(StringView inner, TypeId target, ValueType& out, usize& structLayout,
                             TypeLease& structLease, HostValueSlot& hostValue) const noexcept {
            hostValue = HostValueSlot{};
            const script_math::MathMirror* mirror = MathFieldMirror(inner);
            if (auto clock = ClockTarget(inner, target); !clock) {
                return clock;
            }
            if (ContainerNotationOf(inner).kind != ValueKind::Opaque) {
                return Refuse(ErrorCode::Unsupported,
                              "nested containers have no engine field type");
            }

            if (inner == "TagSet") {
                return Refuse(ErrorCode::Unsupported,
                              "a TagSet inside a container or an Optional has no engine storage "
                              "(use a TagSet field or member)");
            }

            // 원소·멤버 `Class<T>`는 이름 번호 하나다(23장 27.7절 g4a-D1).
            if (inner.StartsWith("Class<")) {
                return ClassValue(target, out);
            }

            // 원소·Map 값·멤버 `InputAction`·`InputAction?`는 액션 id Guid다(23장 27.15절 g5b-D1 —
            // 없음은 빈 Guid).
            if (IsHostValueType(inner)) {
                out = ValueType{ValueKind::Guid, TypeId{}};
                hostValue = {ScriptHostValueKind::InputAction, !IsOptionalNotation(inner)};
                return Result<void>::Success();
            }

            if (ScalarKindOf(inner) != ValueKind::Opaque) {
                out = ValueType{ScalarKindOf(inner), TypeId{}};
            } else if (inner == "string") {
                out = ValueType{ValueKind::Utf8String, TypeId{}};
            } else if (inner == "Text") {
                // 원소·Map 값 `Text`는 엔진 Text다(19장 23.13절 — 빈 Text 원소는 null).
                out = ValueType{ValueKind::Text, TypeId{}};
            } else if (inner == "Tag") {
                // 원소 `Tag`(18장 22.5절 a2-D5 — 엔진 tags::Tag, 없음이 없다).
                if (!types.AcquireValueType(TypeIdOf<tags::Tag>(), TypeKind::Struct)) {
                    return Refuse(ErrorCode::NotFound,
                                  "the tag value type rocks::tags::Tag is not registered");
                }

                out = ValueType{ValueKind::Struct, TypeIdOf<tags::Tag>()};
            } else if (mirror != nullptr) {
                out = ValueType{ValueKind::Struct, mirror->type};
            } else if (auto enumeration = types.AcquireValueType(target, TypeKind::Enum);
                       target != TypeId{} && enumeration) {
                // enum 원소(12절 EI2f8d1b — 형식 지움 상자).
                if ((enumeration.Value().Enum().flags & static_cast<uint32>(EnumFlags::Flags)) !=
                    0) {
                    return Refuse(ErrorCode::Unsupported, "a flags enum has no Sparks cases");
                }

                out = ValueType{ValueKind::Enum, target};
            } else if (auto structure = types.AcquireValueType(target, TypeKind::Struct);
                       target != TypeId{} && structure) {
                // 엔진 struct 원소(12절 EI2f8d1b — f8c와 같은 판정).
                if (structure.Value().Struct().ContainsStrongReference()) {
                    return Refuse(ErrorCode::Unsupported,
                                  "a struct holding object references cannot be a script field "
                                  "element");
                }

                auto layout = host.StructLayoutIndex(target);
                if (!layout) {
                    return Refuse(layout.Error(), "the engine struct has no script layout");
                }

                if (!host.LayoutCoversAllMembers(layout.Value())) {
                    return Refuse(ErrorCode::Unsupported,
                                  "the engine struct has members with no script value mapping "
                                  "(their values would be lost)");
                }

                out = ValueType{ValueKind::Struct, target};
                structLayout = layout.Value();
                structLease = Move(structure.Value());
            } else if (IsModuleType(bytecode, inner, sparks::BytecodeTypeKind::Enum)) {
                return Refuse(ErrorCode::NotFound, UnregisteredSparksEnum);
            } else if (IsModuleType(bytecode, inner, sparks::BytecodeTypeKind::Struct)) {
                return RefuseStruct(inner);
            } else if (inner == ObjectRootNotation || inner == OptionalObjectRootNotation) {
                // 원소·값·struct 멤버 `Object`(`Object?`)는 대상 TypeId가 없는 약한 참조다(49장
                // ob-D4).
                out = ValueType{ValueKind::WeakObjectReference, TypeId{}};
            } else if (target == TypeId{}) {
                return Refuse(ErrorCode::InvalidArgument,
                              "a container element has no target TypeId (the manifest entry is "
                              "still pending)");
            } else if (IsInterfaceTarget(types, target)) {
                // interface 대상 원소·멤버는 weak 참조다(12절 EI2f10 — Core 참조 검사가 구현 표로
                // 본다), Soft는 받지 않는다.
                if (inner.StartsWith("Soft<")) {
                    return Refuse(ErrorCode::Unsupported, SoftInterfaceTarget);
                }

                out = ValueType{ValueKind::WeakObjectReference, target};
            } else if (target != self && !host.IsScriptClass(target) && !types.Acquire(target)) {
                return Refuse(ErrorCode::NotFound,
                              "a container element's target type is not registered");
            } else if (const ScriptHostValueKind kind = host.HostValueKindOfType(target);
                       !inner.StartsWith("Soft<") && kind != ScriptHostValueKind::None) {
                // 에셋 값 원소·멤버는 VM host 값, 엔진 칸은 대상의 소프트 참조다(25장 29.7절
                // a2-D2).
                out = ValueType{ValueKind::SoftObjectReference, target};
                hostValue = {kind, !IsOptionalNotation(inner)};
            } else {
                // 객체 원소는 weak(XF-D5), `Soft<A>` 원소는 그 에셋 대상의 소프트 참조다.
                out = inner.StartsWith("Soft<") ? ValueType{ValueKind::SoftObjectReference, target}
                                                : ValueType{ValueKind::WeakObjectReference, target};
            }

            return Result<void>::Success();
        }
    };

    // ---- Sparks struct 상자 멤버(12절 EI2f8e3e2 — ExternalFieldStorage XF10b) ----

    static const ScriptFieldRecord& BoxRecord(const void* context) noexcept {
        return *static_cast<const ScriptFieldRecord*>(context);
    }

    template <class C, class T>
    static Result<void> BoxArrayFromVm(const void* context, const sparks::VmBuffer* buffer,
                                       void* box) noexcept {
        return ArrayFromVm<C, T>(BoxRecord(context), buffer, box);
    }

    template <class C, class T>
    static Result<void> BoxArrayToVm(const void* context, const void* box,
                                     sparks::VmBuffer*& out) noexcept {
        return ArrayToVm<C, T>(BoxRecord(context), box, nullptr, out);
    }

    static Result<void> BoxErasedArrayFromVm(const void* context, const sparks::VmBuffer* buffer,
                                             void* box) noexcept {
        return ErasedArrayFromVm(BoxRecord(context), buffer, box);
    }

    static Result<void> BoxErasedArrayToVm(const void* context, const void* box,
                                           sparks::VmBuffer*& out) noexcept {
        return ErasedArrayToVm(BoxRecord(context), box, nullptr, out);
    }

    static Result<void> BoxErasedMapFromVm(const void* context, const sparks::VmBuffer* buffer,
                                           void* box) noexcept {
        return ErasedMapFromVm(BoxRecord(context), buffer, box);
    }

    static Result<void> BoxErasedMapToVm(const void* context, const void* box,
                                         sparks::VmBuffer*& out) noexcept {
        return ErasedMapToVm(BoxRecord(context), box, out);
    }

    static Result<void> BoxOptionalStructFromVm(const void* context, const sparks::VmBuffer* buffer,
                                                void* box) noexcept {
        return OptionalStructFromVm(BoxRecord(context), buffer, box);
    }

    static Result<void> BoxOptionalStructToVm(const void* context, const void* box,
                                              sparks::VmBuffer*& out) noexcept {
        return OptionalStructToVm(BoxRecord(context), box, out);
    }

    // `Text` 멤버 상자(엔진 Text 하나 — 19장 23.12절) ↔ VM Text 버퍼다. null은 빈 Text다.
    static Result<void> BoxTextFromVm(const void*, const sparks::VmBuffer* buffer,
                                      void* box) noexcept {
        const Text* text = nullptr;
        if (!ScriptHost::TextOfBuffer(buffer, text)) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        *static_cast<Text*>(box) = text != nullptr ? text->Clone() : Text();
        return Result<void>::Success();
    }

    static Result<void> BoxTextToVm(const void* context, const void* box,
                                    sparks::VmBuffer*& out) noexcept {
        ScriptRuntime& runtime = *BoxRecord(context).runtime;
        auto made = runtime.host_.TextBufferOf(runtime.session_.Execution(),
                                               *static_cast<const Text*>(box));
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        out = made.Value();
        return Result<void>::Success();
    }

    template <class C, class T>
    static ScriptHost::BoxedMember BoxedOf(const ScriptFieldRecord& field) noexcept {
        return ScriptHost::BoxedMember{&field, &BoxArrayFromVm<C, T>, &BoxArrayToVm<C, T>};
    }

    // 배열 원소 형식 T의 상자 변환이다(ArrayOpsFor와 같은 대응 — 형식 지움 원소는 null 반환).
    template <template <class> class C>
    static ScriptHost::BoxedMember BoxedSequence(const ScriptFieldRecord& field) noexcept {
        switch (field.element.kind) {
        case ValueKind::Bool:
            return BoxedOf<C<bool>, bool>(field);
        case ValueKind::Int8:
            return BoxedOf<C<int8>, int8>(field);
        case ValueKind::Int16:
            return BoxedOf<C<int16>, int16>(field);
        case ValueKind::Int32:
            return BoxedOf<C<int32>, int32>(field);
        case ValueKind::Int64:
            return BoxedOf<C<int64>, int64>(field);
        case ValueKind::UInt8:
            return BoxedOf<C<uint8>, uint8>(field);
        case ValueKind::UInt16:
            return BoxedOf<C<uint16>, uint16>(field);
        case ValueKind::UInt32:
            return BoxedOf<C<uint32>, uint32>(field);
        case ValueKind::UInt64:
            return BoxedOf<C<uint64>, uint64>(field);
        case ValueKind::Utf8String:
            return BoxedOf<C<String>, String>(field);
        case ValueKind::Text:
            if constexpr (IsSameV<C<Text>, Array<Text>>) {
                return BoxedOf<Array<Text>, Text>(field); // Set<Text>는 없다(SL — `==`가 없다)
            } else {
                return ScriptHost::BoxedMember{};
            }
        case ValueKind::SoftObjectReference:
            return BoxedOf<C<SoftObjectRef<Object>>, SoftObjectRef<Object>>(field);
        case ValueKind::ClassReference:
            return BoxedOf<C<ClassRef<Object>>, ClassRef<Object>>(field);
        case ValueKind::Guid:
            return BoxedOf<C<Guid>, Guid>(field);
        default:
            return ScriptHost::BoxedMember{};
        }
    }

    // 멤버 기록 field(OpsFor와 같은 분류)의 host 상자 변환이다(컨테이너·`S?`만 — 대응이 없으면
    // 빈 변환).
    static ScriptHost::BoxedMember BoxedFor(const ScriptFieldRecord& field) noexcept {
        if (field.kind == ValueKind::Text) {
            return ScriptHost::BoxedMember{&field, &BoxTextFromVm, &BoxTextToVm};
        }

        if (field.kind == ValueKind::Map ||
            (field.kind == ValueKind::Set && field.element.kind == ValueKind::Enum)) {
            return ScriptHost::BoxedMember{&field, &BoxErasedMapFromVm, &BoxErasedMapToVm};
        }

        if (field.kind == ValueKind::Optional && field.element.kind == ValueKind::Struct &&
            field.mirror == nullptr) {
            return ScriptHost::BoxedMember{&field, &BoxOptionalStructFromVm,
                                           &BoxOptionalStructToVm};
        }

        if (field.kind == ValueKind::Set) {
            ScriptHost::BoxedMember made = BoxedSequence<OrderedSet>(field);
            if (made.fromVm != nullptr) {
                return made;
            }
        }

        if (field.kind == ValueKind::Array) {
            if (field.element.kind == ValueKind::Struct &&
                field.element.type == TypeIdOf<tags::Tag>()) {
                return BoxedOf<Array<tags::Tag>, tags::Tag>(field);
            }

            if (field.element.kind == ValueKind::Enum ||
                (field.element.kind == ValueKind::Struct && field.mirror == nullptr)) {
                return ScriptHost::BoxedMember{&field, &BoxErasedArrayFromVm, &BoxErasedArrayToVm};
            }

            ScriptHost::BoxedMember made = BoxedSequence<Array>(field);
            if (made.fromVm != nullptr) {
                return made;
            }

            switch (field.element.kind) {
            case ValueKind::Float32:
                return BoxedOf<Array<float>, float>(field);
            case ValueKind::Float64:
                return BoxedOf<Array<double>, double>(field);
            case ValueKind::WeakObjectReference:
                return BoxedOf<Array<WeakObjectRef<Object>>, WeakObjectRef<Object>>(field);
            default:
                break;
            }

            const TypeId type = field.element.type;
            if (type == TypeIdOf<Vec2d>()) {
                return BoxedOf<Array<Vec2d>, Vec2d>(field);
            }

            if (type == TypeIdOf<Vec3d>()) {
                return BoxedOf<Array<Vec3d>, Vec3d>(field);
            }

            if (type == TypeIdOf<Vec4d>()) {
                return BoxedOf<Array<Vec4d>, Vec4d>(field);
            }

            if (type == TypeIdOf<Quatd>()) {
                return BoxedOf<Array<Quatd>, Quatd>(field);
            }

            if (type == TypeIdOf<Rotator<double>>()) {
                return BoxedOf<Array<Rotator<double>>, Rotator<double>>(field);
            }

            if (type == TypeIdOf<LinearColor>()) {
                return BoxedOf<Array<LinearColor>, LinearColor>(field);
            }

            if (type == TypeIdOf<Transform>()) {
                return BoxedOf<Array<Transform>, Transform>(field);
            }
        }

        // 대응이 없으면 빈 변환이다(등록이 사유와 함께 건너뛴다 — OpsFor와 어긋난 형식).
        return ScriptHost::BoxedMember{};
    }

    // 상자 멤버의 기본 상자 형식(Core가 기본 이미지·2단계 decode 상자에 부른다 — XF10b
    // shapeBox)이다. 형식 지움 상자는 원소·키 형식을, enum Optional(XF5 FieldValue)은 없음을 둔다.
    static void ShapeErasedArray(const ErasedStructMember& member, void* box) noexcept {
        const ScriptFieldRecord& field = BoxRecord(member.box->context);
        ErasedArray& out = *static_cast<ErasedArray*>(box);
        if (field.element.kind == ValueKind::Struct) {
            out.SetStructElements(field.structValueOps);
        } else {
            out.SetEnumElements(field.element.type);
        }
    }

    static void ShapeErasedMap(const ErasedStructMember& member, void* box) noexcept {
        static_cast<ErasedMap*>(box)->SetShape(ErasedShapeOf(BoxRecord(member.box->context)));
    }

    static void ShapeOptionalStruct(const ErasedStructMember& member, void* box) noexcept {
        static_cast<ErasedOptionalStruct*>(box)->SetInner(
            BoxRecord(member.box->context).structValueOps);
    }

    static void ShapeOptionalEnum(const ErasedStructMember& member, void* box) noexcept {
        FieldValue& value = *static_cast<FieldValue*>(box);
        value.kind = ValueKind::Enum;
        value.type = BoxRecord(member.box->context).element.type;
        value.present = false;
    }

    static void (*ShapeFor(const ScriptFieldRecord& field))(const ErasedStructMember&,
                                                            void*) noexcept {
        if (field.kind == ValueKind::Map ||
            (field.kind == ValueKind::Set && field.element.kind == ValueKind::Enum)) {
            return &ShapeErasedMap;
        }

        if (field.kind == ValueKind::Array &&
            (field.element.kind == ValueKind::Enum ||
             (field.element.kind == ValueKind::Struct && field.mirror == nullptr &&
              field.element.type != TypeIdOf<tags::Tag>()))) {
            return &ShapeErasedArray;
        }

        if (field.kind == ValueKind::Optional && field.element.kind == ValueKind::Struct) {
            return &ShapeOptionalStruct;
        }

        if (field.kind == ValueKind::Optional && field.element.kind == ValueKind::Enum) {
            return &ShapeOptionalEnum;
        }

        return nullptr;
    }

    // Sparks struct 멤버 타입 표기의 구성 이름(`X`·`X?`·`Array<X>`·`Set<X>`·`Map<K, V>`)마다
    // visit(이름, 컨테이너 밖인지)를 부른다(멤버 의존 순서·자기 참조 판정 — 12절 EI2f8e3e2).
    template <class Visit>
    static void ForEachMemberComponent(StringView text, Visit&& visit) noexcept {
        if (text.EndsWith(">")) {
            if (text.StartsWith("Array<")) {
                visit(StringView(text.Data() + 6, text.ByteCount() - 7), false);
                return;
            }

            if (text.StartsWith("Set<")) {
                visit(StringView(text.Data() + 4, text.ByteCount() - 5), false);
                return;
            }

            if (text.StartsWith("Map<")) {
                StringView key;
                StringView value;
                if (SplitMapType(StringView(text.Data() + 4, text.ByteCount() - 5), key, value)) {
                    visit(key, false);
                    visit(value, false);
                }

                return;
            }
        }

        visit(text.EndsWith("?") ? StringView(text.Data(), text.ByteCount() - 1) : text, true);
    }

    // ---- 등록(SR-D8) ----

    // 모듈이 선언한 Sparks enum을 등록한다(12절 EI2f8e2 — 클래스보다 먼저). 열거자 i는 case 이름과
    // case manifest ID의 low 63비트(저장 wire가 case 재배열에 견딘다), underlying Int64, native
    // 키는 기록 주소다. case ID가 하나라도 발급 대기면 그 enum은 등록하지 않는다(그 enum을 쓰는
    // 필드가 사유와 함께 거부된다).
    static Result<void> RegisterEnums(ScriptRuntime& runtime, const sparks::VmLinkedModule& linked,
                                      StringBuilderBase& reason) noexcept {
        const sparks::BytecodeModule& bytecode = linked.Module();
        TypeRegistry& types = *runtime.types_;
        // revision 모드(29장 32.15절 b4b-D3)는 바뀐·새 enum만 새 기록으로 준비한다.
        ScriptValueRevision* const revision = runtime.valueRevision_;
        for (const sparks::BytecodeType& type : bytecode.types) {
            if (type.kind != sparks::BytecodeTypeKind::Enum ||
                (type.flags & sparks::BytecodeTypeDeclared) == 0 || type.id.IsZero() ||
                (revision != nullptr && !revision->Has(GuidOf(type.id)))) {
                continue;
            }

            const StringView name = bytecode.String(type.name);
            const usize slot = revision != nullptr ? EnumSlot(runtime, GuidOf(type.id))
                                                   : ScriptStagedValue::NoSlot;
            if (type.fieldCount > MaxSparksEnumCases) {
                reason.AppendFormat("Sparks enum '{}': has more than {} cases", name,
                                    MaxSparksEnumCases);
                return Result<void>::Failure(ErrorCode::Unsupported);
            }

            bool pending = false;
            for (uint32 at = type.firstField; at < type.firstField + type.fieldCount; ++at) {
                pending = pending || bytecode.typeFields[at].id.IsZero();
            }

            if (pending) {
                if (slot != ScriptStagedValue::NoSlot) {
                    reason.AppendFormat("Sparks enum '{}': a case manifest id is pending, so the "
                                        "reload cannot register its new revision",
                                        name);
                    return Result<void>::Failure(ErrorCode::Unsupported);
                }

                continue;
            }

            auto made =
                UniquePtr<ScriptEnumRecord>::TryMake(*runtime.allocator_, *runtime.allocator_);
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            ScriptEnumRecord& record = *made.Value();
            record.id = GuidOf(type.id);
            StringBuilder<ToolNameBytes> toolName(*runtime.allocator_);
            AppendScriptToolName(toolName,
                                 bytecode.path == sparks::NoBytecodeIndex
                                     ? StringView()
                                     : bytecode.String(bytecode.path),
                                 name);
            Array<EnumeratorSchema> values(*runtime.allocator_);
            if (toolName.HasFailed() || !record.toolName.TryAssign(toolName.View()) ||
                !values.TryReserve(type.fieldCount) ||
                (revision != nullptr ? !revision->values.TryReserve(revision->values.Size() + 1)
                                     : !runtime.enums_.TryReserve(runtime.enums_.Size() + 1))) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            for (uint32 at = type.firstField; at < type.firstField + type.fieldCount; ++at) {
                const sparks::BytecodeTypeField& entry = bytecode.typeFields[at];
                const StringView caseName = bytecode.String(entry.name);
                EnumeratorSchema value;
                value.name = Span<const char>(caseName.Data(), caseName.ByteCount());
                value.value =
                    static_cast<int64>(entry.id.low & uint64(NumericLimits<int64>::Max()));
                static_cast<void>(values.TryPushBack(value)); // 예약했다
            }

            EnumSchema schema;
            schema.id = record.id;
            schema.name = Span<const char>(record.toolName.Data(), record.toolName.ByteCount());
            schema.underlying = ValueKind::Int64;
            schema.flags = static_cast<uint32>(EnumFlags::Script);
            schema.values = values.View();
            if (runtime.joining_) {
                // 합류(16장 20.3절 g2-D4): 등록 runtime이 등록한 enum을 쓴다.
                if (!types.AcquireValueType(record.id, TypeKind::Enum)) {
                    reason.AppendFormat("Sparks enum '{}': the shared registration of its module "
                                        "has no such enum",
                                        name);
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }

                static_cast<void>(runtime.enums_.TryPushBack(Move(made.Value()))); // 예약했다
                continue;
            }

            RuntimeEnumOps ops;
            ops.nativeType = &record;
            if (revision != nullptr) {
                ScriptStagedValue staged;
                if (auto registered = RegisterValueRevision(runtime, slot, TypeKind::Enum, name,
                                                            schema, Move(ops), staged, reason);
                    !registered) {
                    return registered;
                }

                record.token = staged.token;
                record.registration = !staged.joined;
                staged.enumRecord = Move(made.Value());
                static_cast<void>(revision->values.TryPushBack(Move(staged))); // 예약했다
                continue;
            }

            auto token = types.RegisterEnum(schema, Move(ops));
            if (!token) {
                // AlreadyExists는 같은 enum의 재등록(재적재 — TR·EI3 몫), 도구 이름 충돌, 또는
                // case ID low 63비트가 겹친 열거자 값(사실상 없다)이다.
                reason.AppendFormat("Sparks enum '{}': registration failed ({} - a repeated "
                                    "registration, a tool name clash or colliding case ids)",
                                    name, ErrorCodeName(token.Error()));
                return Result<void>::Failure(token.Error());
            }

            record.token = token.Value();
            record.registration = true;
            static_cast<void>(runtime.enums_.TryPushBack(Move(made.Value()))); // 예약했다
        }

        return Result<void>::Success();
    }

    // enums_·structs_에서 id 기록의 번호다(없으면 NoSlot — revision 모드의 지금 기록).
    static usize EnumSlot(const ScriptRuntime& runtime, TypeId id) noexcept {
        for (usize at = 0; at < runtime.enums_.Size(); ++at) {
            if (runtime.enums_[at]->id == id) {
                return at;
            }
        }

        return ScriptStagedValue::NoSlot;
    }

    static usize StructSlot(const ScriptRuntime& runtime, TypeId id) noexcept {
        for (usize at = 0; at < runtime.structs_.Size(); ++at) {
            if (runtime.structs_[at]->id == id) {
                return at;
            }
        }

        return ScriptStagedValue::NoSlot;
    }

    static Result<TypeRegistrationToken>
    RegisterValue(TypeRegistry& types, const EnumSchema& schema, RuntimeEnumOps ops) noexcept {
        return types.RegisterEnum(schema, Move(ops));
    }

    static Result<TypeRegistrationToken>
    RegisterValue(TypeRegistry& types, const TypeSchema& schema, RuntimeStructOps ops) noexcept {
        return types.RegisterStruct(schema, Move(ops));
    }

    // revision 모드 등록(b4b-D3): 지금 기록(slot)이 있으면 그 revision lease를 먼저 쥐고(되돌리기
    // 몫) 등록 보유 기록의 token으로 새 revision을(32.22절 b5-D4), 없으면 새 등록을 한다. 합류
    // 모듈(b5-D3)은 lead가 등록한 지금 revision이 있는지만 본다. staged에 slot·module·lease·token을
    // 채우고, 공유 요청이면 바꾼 타입의 옛 revision을 사슬에 남긴다(합류 runtime의 옛 기록 회수).
    template <typename Schema, typename Ops>
    static Result<void> RegisterValueRevision(ScriptRuntime& runtime, usize slot, TypeKind kind,
                                              StringView name, const Schema& schema, Ops ops,
                                              ScriptStagedValue& staged,
                                              StringBuilderBase& reason) noexcept {
        TypeRegistry& types = *runtime.types_;
        ScriptValueRevision& revision = *runtime.valueRevision_;
        const char* const noun = kind == TypeKind::Enum ? "enum" : "struct";
        staged.slot = slot;
        staged.module = revision.module;
        staged.joined = revision.Joins(revision.module);
        if (staged.joined) {
            if (!types.AcquireValueType(schema.id, kind)) {
                reason.AppendFormat("Sparks {} '{}': the shared reload registered no revision of "
                                    "it",
                                    noun, name);
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            return Result<void>::Success();
        }

        Result<TypeRegistrationToken> token =
            Result<TypeRegistrationToken>::Failure(ErrorCode::InvalidArgument);
        if (slot != ScriptStagedValue::NoSlot) {
            const ScriptHolderKind holderKind =
                kind == TypeKind::Enum ? ScriptHolderKind::Enum : ScriptHolderKind::Struct;
            if (!runtime.FindHolder(schema.id, holderKind, staged.holder)) {
                reason.AppendFormat("Sparks {} '{}': no runtime holds its type registration", noun,
                                    name);
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            if (revision.chain != nullptr &&
                !revision.chain->revised.TryReserve(revision.chain->revised.Size() + 1)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            auto previous = types.AcquireValueType(schema.id, kind);
            if (!previous) {
                reason.AppendFormat("Sparks {} '{}': its current revision could not be leased ({})",
                                    noun, name, ErrorCodeName(previous.Error()));
                return Result<void>::Failure(previous.Error());
            }

            staged.previousLease = Move(previous.Value());
            token = types.RegisterRevision(*staged.holder.token, schema, Move(ops));
        } else {
            token = RegisterValue(types, schema, Move(ops));
        }

        if (!token) {
            reason.AppendFormat("Sparks {} '{}': the type registry refused its new revision ({})",
                                noun, name, ErrorCodeName(token.Error()));
            staged.previousLease = TypeLease{};
            return Result<void>::Failure(token.Error());
        }

        staged.token = token.Value();
        if (revision.chain != nullptr && slot != ScriptStagedValue::NoSlot) {
            static_cast<void>(revision.chain->revised.TryPushBack(ScriptReloadChain::Revised{
                schema.id, staged.previousLease.Revision()})); // 예약했다
        }

        return Result<void>::Success();
    }

    // TYPE 표에서 이 모듈이 선언한 이름 name의 struct·enum 번호다(없으면 NoIndex — 다른 모듈 타입은
    // `<경로>:` 접두가 붙어 맞지 않는다).
    static uint32 DeclaredTypeIndex(const sparks::BytecodeModule& bytecode,
                                    StringView name) noexcept {
        for (uint32 index = 0; index < bytecode.types.Size(); ++index) {
            const sparks::BytecodeType& type = bytecode.types[index];
            if ((type.flags & sparks::BytecodeTypeDeclared) != 0 &&
                bytecode.String(type.name) == name) {
                return index;
            }
        }

        return sparks::NoBytecodeIndex;
    }

    // 건너뛴 struct 기록을 더한다(할당 실패는 OutOfMemory).
    static Result<void> Skip(Array<SkippedStruct>& skipped, Allocator& allocator, StringView name,
                             ErrorCode error, StringView why) noexcept {
        SkippedStruct entry(allocator);
        entry.name = name;
        entry.error = error;
        if (auto assigned = entry.why.TryAssign(why); !assigned) {
            return assigned;
        }

        return skipped.TryPushBack(Move(entry));
    }

    // 모듈이 선언한 Sparks struct를 등록한다(12절 EI2f8e3d — enum 뒤·클래스 앞). 선언 표지
    // struct끼리 멤버 의존 순(멤버 struct가 먼저 — TYPE 순은 위상 순이 아닐 수 있다)이다.
    // TypeId·멤버 FieldId 발급 대기, 아직 엔진 대응이 없는 멤버 형식(컨테이너·Optional — f8e3e, EI5
    // 형식 등), 등록하지 않은 이 모듈 struct·enum을 담은 멤버면 그 struct는 건너뛰고 사유를
    // skipped에 남긴다 (쓰는 필드·원소·멤버가 그 사유로 거부된다 — VM 안에서만 쓰는 struct는 모듈
    // 등록을 막지 않는다). 모듈 실패는 계약 위반(타입 표기 없음, TYPE 배치 불일치, 기본값 함수
    // 없음·실패·모양 불일치, 값 순환)과 Core 등록 거부·할당 실패다.
    static Result<void> RegisterStructs(ScriptRuntime& runtime,
                                        const sparks::VmLinkedModule& linked,
                                        Array<SkippedStruct>& skipped,
                                        StringBuilderBase& reason) noexcept {
        constexpr uint8 Waiting = 0;
        constexpr uint8 Registered = 1;
        constexpr uint8 Skipped = 2;
        const sparks::BytecodeModule& bytecode = linked.Module();
        TypeRegistry& types = *runtime.types_;
        Allocator& allocator = *runtime.allocator_;
        Array<uint8> states(allocator);
        if (auto sized = states.TryResize(bytecode.types.Size()); !sized) {
            return sized;
        }

        const auto isStruct = [&](uint32 index) noexcept {
            const sparks::BytecodeType& type = bytecode.types[index];
            return type.kind == sparks::BytecodeTypeKind::Struct &&
                   (type.flags & sparks::BytecodeTypeDeclared) != 0;
        };
        // revision 모드(29장 32.15절 b4b-D3)는 바뀐·새 struct만 등록한다. 나머지는 지금 기록이
        // 있으면 등록됨, 없으면(전에 건너뜀) 건너뜀이다.
        const ScriptValueRevision* const revision = runtime.valueRevision_;
        for (uint32 index = 0; revision != nullptr && index < bytecode.types.Size(); ++index) {
            const Guid id = GuidOf(bytecode.types[index].id);
            if (isStruct(index) && !revision->Has(id)) {
                states[index] =
                    StructSlot(runtime, id) != ScriptStagedValue::NoSlot ? Registered : Skipped;
            }
        }
        const auto skippedError = [&](StringView name) noexcept {
            for (const SkippedStruct& entry : skipped) {
                if (entry.name == name) {
                    return entry.error;
                }
            }

            return ErrorCode::NotFound;
        };
        bool progress = true;
        while (progress) {
            progress = false;
            for (uint32 index = 0; index < bytecode.types.Size(); ++index) {
                if (states[index] != Waiting || !isStruct(index)) {
                    continue;
                }

                // 건너뛸 첫 사유(error가 None이 아니면)다.
                const sparks::BytecodeType& type = bytecode.types[index];
                bool ready = true;
                ErrorCode error = ErrorCode::None;
                StringBuilder<ToolNameBytes> why(allocator);
                if (type.id.IsZero()) {
                    error = ErrorCode::NotFound;
                    why.Append("its manifest TypeId is pending");
                }

                for (uint32 at = type.firstField; at < type.firstField + type.fieldCount; ++at) {
                    const sparks::BytecodeTypeField& member = bytecode.typeFields[at];
                    if (member.id.IsZero() && error == ErrorCode::None) {
                        error = ErrorCode::NotFound;
                        why.AppendFormat("the manifest id of member '{}' is pending",
                                         bytecode.String(member.name));
                    }

                    if (member.type == sparks::NoBytecodeIndex) {
                        continue;
                    }

                    // 컨테이너·Optional 멤버는 그 원소·키·값 타입에 의존한다(12절 EI2f8e3e2).
                    // 컨테이너 안 자기 이름(`Array<Node>` — XF10c)은 기다리지 않는다.
                    ForEachMemberComponent(
                        bytecode.String(member.type), [&](StringView part, bool outside) noexcept {
                            const uint32 used = DeclaredTypeIndex(bytecode, part);
                            if (used == sparks::NoBytecodeIndex || (used == index && !outside)) {
                                return;
                            }

                            const sparks::BytecodeType& dependency = bytecode.types[used];
                            const StringView dependencyName = bytecode.String(dependency.name);
                            if (dependency.kind == sparks::BytecodeTypeKind::Enum) {
                                if (error == ErrorCode::None &&
                                    !types.AcquireValueType(GuidOf(dependency.id),
                                                            TypeKind::Enum)) {
                                    error = ErrorCode::NotFound;
                                    why.AppendFormat("it holds the Sparks enum '{}', which is not "
                                                     "registered (its manifest ids are pending)",
                                                     dependencyName);
                                }
                            } else {
                                ready = ready && states[used] != Waiting;
                                if (error == ErrorCode::None && states[used] == Skipped) {
                                    error = skippedError(dependencyName);
                                    why.AppendFormat(
                                        "it holds the Sparks struct '{}', which is not "
                                        "registered",
                                        dependencyName);
                                }
                            }
                        });
                }

                if (!ready) {
                    continue;
                }

                progress = true;
                if (error != ErrorCode::None) {
                    if (why.HasFailed()) {
                        return Result<void>::Failure(ErrorCode::OutOfMemory);
                    }

                    if (auto noted =
                            Skip(skipped, allocator, bytecode.String(type.name), error, why.View());
                        !noted) {
                        return noted;
                    }

                    states[index] = Skipped;
                    continue;
                }

                bool registered = false;
                if (auto made = RegisterStruct(runtime, linked, index, skipped, registered, reason);
                    !made) {
                    return made;
                }

                states[index] = registered ? Registered : Skipped;
            }
        }

        // 남은 struct는 순환에 걸렸거나 그런 struct를 담는다. SL은 직접·`S?` 순환을 막는다(S0426
        // — 손으로 만든 모듈의 계약 위반). 컨테이너를 거친 자기 참조(`Array<Node>`)는 기다리지
        // 않으므로 남은 컨테이너 순환은 상호 재귀(XF-D30 — 한 레코드씩 등록해 받지 않는다)이고,
        // 그런 struct를 담기만 한 struct는 등록하지 않은 struct 사유다.
        for (uint32 index = 0; index < bytecode.types.Size(); ++index) {
            if (states[index] != Waiting || !isStruct(index)) {
                continue;
            }

            const StringView name = bytecode.String(bytecode.types[index].name);
            auto direct = ReachesItself(bytecode, allocator, index, true);
            auto any = ReachesItself(bytecode, allocator, index, false);
            if (!direct || !any) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            if (direct.Value()) {
                reason.AppendFormat("Sparks struct '{}': its members form a value cycle", name);
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            StringBuilder<ToolNameBytes> why(allocator);
            ErrorCode error = ErrorCode::Unsupported;
            if (any.Value()) {
                why.Append("it holds itself through another struct's container (mutually "
                           "recursive structs are not registered)");
            } else {
                error = ErrorCode::NotFound;
                StringView held;
                const sparks::BytecodeType& type = bytecode.types[index];
                for (uint32 at = type.firstField; at < type.firstField + type.fieldCount; ++at) {
                    const uint32 typeText = bytecode.typeFields[at].type;
                    if (typeText == sparks::NoBytecodeIndex || !held.IsEmpty()) {
                        continue;
                    }

                    ForEachMemberComponent(
                        bytecode.String(typeText), [&](StringView part, bool) noexcept {
                            const uint32 used = DeclaredTypeIndex(bytecode, part);
                            if (held.IsEmpty() && used != sparks::NoBytecodeIndex &&
                                states[used] != Registered && isStruct(used)) {
                                held = part;
                            }
                        });
                }

                why.AppendFormat("it holds the Sparks struct '{}', which is not registered", held);
            }

            if (why.HasFailed()) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            if (auto noted = Skip(skipped, allocator, name, error, why.View()); !noted) {
                return noted;
            }

            states[index] = Skipped;
        }

        return Result<void>::Success();
    }

    // TYPE struct start가 멤버 간선으로 자신에 닿는지다(direct면 컨테이너 밖 간선 — `S`·`S?` —
    // 만, 아니면 모든 간선). 순환 판정은 등록하지 못하고 남은 struct에만 부른다.
    static Result<bool> ReachesItself(const sparks::BytecodeModule& bytecode, Allocator& allocator,
                                      uint32 start, bool direct) noexcept {
        // 깊이 우선(방문 표지는 TYPE 수만큼 — 할당 실패는 OutOfMemory).
        Array<uint8> seen(allocator);
        Array<uint32> stack(allocator);
        if (!seen.TryResize(bytecode.types.Size()) || !stack.TryPushBack(start)) {
            return Result<bool>::Failure(ErrorCode::OutOfMemory);
        }

        while (!stack.IsEmpty()) {
            const uint32 at = stack[stack.Size() - 1];
            static_cast<void>(stack.TryRemoveAt(stack.Size() - 1, 1));
            const sparks::BytecodeType& type = bytecode.types[at];
            bool found = false;
            bool failed = false;
            for (uint32 member = type.firstField; member < type.firstField + type.fieldCount;
                 ++member) {
                const uint32 typeText = bytecode.typeFields[member].type;
                if (typeText == sparks::NoBytecodeIndex) {
                    continue;
                }

                ForEachMemberComponent(
                    bytecode.String(typeText), [&](StringView part, bool outside) noexcept {
                        if (direct && !outside) {
                            return;
                        }

                        const uint32 used = DeclaredTypeIndex(bytecode, part);
                        if (used == sparks::NoBytecodeIndex ||
                            bytecode.types[used].kind != sparks::BytecodeTypeKind::Struct) {
                            return;
                        }

                        if (used == start) {
                            found = true;
                        } else if (seen[used] == 0) {
                            seen[used] = 1;
                            failed = failed || !stack.TryPushBack(used);
                        }
                    });
            }

            if (failed) {
                return Result<bool>::Failure(ErrorCode::OutOfMemory);
            }

            if (found) {
                return Result<bool>::Success(true);
            }
        }

        return Result<bool>::Success(false);
    }

    // 상자 멤버 box가 자기 struct를 담는지다(XF10c).
    static bool IsSelfBox(const ScriptStructRecord& record, const ScriptFieldRecord& box) noexcept {
        return box.element.kind == ValueKind::Struct && box.element.type == record.id;
    }

    // 자기 상자 멤버의 자기 타입 lease를 얻는다(등록된 타입이라 실패하면 계약 위반이다).
    static void AcquireSelfLeases(TypeRegistry& types, ScriptStructRecord& record) noexcept {
        for (UniquePtr<ScriptFieldRecord>& box : record.boxes) {
            if (!IsSelfBox(record, *box) || box->structType.IsValid()) {
                continue;
            }

            auto lease = types.AcquireValueType(record.id, TypeKind::Struct);
            if (!lease) {
                Log::Error(LogScriptClass,
                           "Sparks struct {Struct} could not lease itself ({Error}) while "
                           "registered",
                           record.toolName.View(), ErrorCodeName(lease.Error()));
                platform::Fatal("Sparks struct self lease failed while registered");
            }

            box->structType = Move(lease.Value());
        }
    }

    // 자기 타입 lease를 놓는다(쥔 채 해제하면 Busy — 해제 앞에서 부른다).
    static void ReleaseSelfLeases(ScriptStructRecord& record) noexcept {
        for (UniquePtr<ScriptFieldRecord>& box : record.boxes) {
            if (IsSelfBox(record, *box)) {
                box->structType = TypeLease{};
            }
        }
    }

    // TYPE 표 typeIndex의 Sparks struct 하나를 런타임 struct로 등록한다(12절 EI2f8e3d): 멤버
    // FieldSchema(CLAS 원소와 같은 분류 — `let`은 ReadOnly), 함수표(MakeErasedStructOps), host 배치
    // (TYPE 배치 그대로 — 형태 대조), 기본 이미지(기본값 함수 `$default`를 VM으로 불러 멤버를 엔진
    // 값으로 옮긴다). 멤버 형식 거부(엔진 대응 없음·미등록 대상)는 그 struct만 건너뛰고(skipped에
    // 사유, registered 거짓) 성공이다. 계약 위반은 reason과 실패다 — 등록 뒤 실패는 기록을
    // runtime에 둔 채 돌아간다(호출자가 RollbackStructs).
    static Result<void> RegisterStruct(ScriptRuntime& runtime, const sparks::VmLinkedModule& linked,
                                       uint32 typeIndex, Array<SkippedStruct>& skipped,
                                       bool& registered, StringBuilderBase& reason) noexcept {
        registered = false;
        const sparks::BytecodeModule& bytecode = linked.Module();
        const sparks::BytecodeType& type = bytecode.types[typeIndex];
        const StringView name = bytecode.String(type.name);
        TypeRegistry& types = *runtime.types_;
        Allocator& allocator = *runtime.allocator_;
        // 계약 위반은 owner(reason — 모듈 실패), 멤버 형식 거부는 classify(why — 건너뜀 사유)다.
        FieldTypes owner{runtime.host_, types, bytecode,     TypeId{}, reason,
                         "struct",      name,  StringView(), &skipped};
        StringBuilder<ToolNameBytes> why(allocator);
        FieldTypes classify{runtime.host_, types, bytecode,     TypeId{}, why,
                            "struct",      name,  StringView(), &skipped};
        const auto skip = [&](ErrorCode error) noexcept -> Result<void> {
            if (error == ErrorCode::OutOfMemory || why.HasFailed()) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            return Skip(skipped, allocator, name, error, why.View());
        };
        // 멤버가 없는 struct는 엔진 값이 없다(NEWS 0 slot 계약 — 엔진 struct와 같다).
        if (type.fieldCount == 0) {
            static_cast<void>(classify.Refuse(ErrorCode::Unsupported,
                                              "has no members (an empty struct has no engine "
                                              "value)"));
            return skip(ErrorCode::Unsupported);
        }

        auto made = UniquePtr<ScriptStructRecord>::TryMake(allocator, allocator);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        ScriptStructRecord& record = *made.Value();
        record.id = GuidOf(type.id);
        StringBuilder<ToolNameBytes> toolName(allocator);
        AppendScriptToolName(toolName,
                             bytecode.path == sparks::NoBytecodeIndex
                                 ? StringView()
                                 : bytecode.String(bytecode.path),
                             name);
        Array<ErasedStructMember> members(allocator);
        Array<ScriptHost::StructMember> placed(allocator);
        Array<RuntimeStructFieldOps> fieldOps(allocator);
        if (toolName.HasFailed() || !record.toolName.TryAssign(toolName.View()) ||
            !record.fields.TryReserve(type.fieldCount) ||
            !record.inners.TryReserve(type.fieldCount) ||
            !record.leases.TryReserve(type.fieldCount) || !members.TryReserve(type.fieldCount) ||
            !placed.TryReserve(type.fieldCount) || !fieldOps.TryResize(type.fieldCount) ||
            !record.fieldNets.TryReserve(type.fieldCount) ||
            (runtime.valueRevision_ != nullptr
                 ? !runtime.valueRevision_->values.TryReserve(
                       runtime.valueRevision_->values.Size() + 1)
                 : !runtime.structs_.TryReserve(runtime.structs_.Size() + 1))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

#if ROCKS_WITH_EDITOR_DATA
        if (!record.fieldEditors.TryReserve(type.fieldCount) ||
            !record.editorOrder.TryReserve(type.fieldCount)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
#endif

        for (uint32 at = type.firstField; at < type.firstField + type.fieldCount; ++at) {
            const sparks::BytecodeTypeField& field = bytecode.typeFields[at];
            owner.member = bytecode.String(field.name);
            classify.member = owner.member;
            if (field.type == sparks::NoBytecodeIndex) {
                return owner.Refuse(ErrorCode::InvalidArgument, "has no type notation");
            }

            if (field.offset > NumericLimits<uint16>::Max()) {
                return owner.Refuse(ErrorCode::CapacityExceeded,
                                    "lies beyond the script struct slot limit");
            }

            // 단일 값·struct 멤버(XF10a)와 상자 멤버(XF10b — 12절 EI2f8e3e2): 컨테이너·Optional.
            // 객체(`T?` — Ref bank)·`Soft<T>?`는 단일 값(weak·소프트 참조)이다.
            const StringView text = bytecode.String(field.type);
            const bool reference = field.bank == RefBank || IsSoftFieldType(text);
            const bool optional = text.EndsWith("?") && !reference;
            const bool closed = text.EndsWith(">");
            const bool array = closed && text.StartsWith("Array<");
            const bool set = closed && text.StartsWith("Set<");
            const bool map = closed && text.StartsWith("Map<");
            const StringView bare = optional ? StringView(text.Data(), text.ByteCount() - 1) : text;
            // `Class<T>?` 멤버는 상자 없는 단일 값이다(아래 Optional 갈래가 정한다).
            bool classOptional = false;
            // 태그 멤버(18장 22.5절 a2-D5): `Tag`·`Tag?`는 단일 값, `TagSet`은 Buf 1 단일 값이다.
            const ScriptTagField tagMember = TagFieldOf(text, field.bank, field.slots);
            // `Text`·`Text?` 멤버는 엔진 Text 상자 멤버다(19장 23.12절 — 형식 지움 칸은 Text를
            // 담지 못한다, 빈 Text와 없음은 같은 null).
            const bool textMember =
                (text == "Text" || text == "Text?") && field.bank == BufBank && field.slots == 1;

            // 대상 TypeId가 없는 언어 타입(Row)은 아직 엔진 대응이 없다(클래스
            // 단일 필드와 같은 사유 — 대상 발급 대기와 가른다). `Clock`은 ScriptClock이다(27.5절).
            if (tagMember == ScriptTagField::None && !textMember && !array && !set && !map &&
                field.targetId.IsZero() && !reference && ScalarKindOf(bare) == ValueKind::Opaque &&
                bare != "string" && bare != ClockTypeName && MathFieldMirror(bare) == nullptr &&
                !IsModuleType(bytecode, bare, sparks::BytecodeTypeKind::Enum) &&
                !IsModuleType(bytecode, bare, sparks::BytecodeTypeKind::Struct)) {
                static_cast<void>(classify.Refuse(ErrorCode::Unsupported,
                                                  "the member type has no engine value mapping "
                                                  "yet (Row: EI5)"));
                return skip(ErrorCode::Unsupported);
            }

            ValueType value{};
            ValueType element{};
            ValueType key{};
            usize nestedLayout = 0;
            TypeLease lease;
            HostValueSlot valueHost;
            HostValueSlot elementHost;
            HostValueSlot keyHost;
            Result<void> classified = Result<void>::Success();
            // 상자 원소·Map 값이 등록 중인 struct 자신이면(XF10c — ExternalFieldStorage XF-D27)
            // 아직 등록되지 않았으므로 찾지 않고 자기 대상으로 둔다(lease·배치는 등록 뒤 채운다).
            bool self = false;
            const auto elementOrSelf = [&](StringView part, Guid target) noexcept {
                if (DeclaredTypeIndex(bytecode, part) == typeIndex) {
                    self = true;
                    element = ValueType{ValueKind::Struct, record.id};
                    return Result<void>::Success();
                }

                return classify.Element(part, target, element, nestedLayout, lease, elementHost);
            };
            if (textMember) {
                value = ValueType{ValueKind::Text, TypeId{}};
            } else if (tagMember != ScriptTagField::None) {
                const TypeId tagType = tagMember == ScriptTagField::TagSet
                                           ? TypeIdOf<tags::TagSet>()
                                           : TypeIdOf<tags::Tag>();
                if (!types.AcquireValueType(tagType, TypeKind::Struct)) {
                    static_cast<void>(classify.Refuse(ErrorCode::NotFound,
                                                      "the tag value types (rocks::tags::Tag, "
                                                      "TagSet) are not registered"));
                    return skip(ErrorCode::NotFound);
                }

                value = ValueType{ValueKind::Struct, tagType};
            } else if (array) {
                value = ValueType{ValueKind::Array, TypeId{}};
                classified = elementOrSelf(StringView(text.Data() + 6, text.ByteCount() - 7),
                                           GuidOf(field.targetId));
            } else if (set) {
                value = ValueType{ValueKind::Set, TypeId{}};
                classified = classify.Key(StringView(text.Data() + 4, text.ByteCount() - 5),
                                          GuidOf(field.targetId), element, elementHost);
            } else if (map) {
                value = ValueType{ValueKind::Map, TypeId{}};
                StringView keyText;
                StringView valueText;
                if (!SplitMapType(StringView(text.Data() + 4, text.ByteCount() - 5), keyText,
                                  valueText)) {
                    return owner.Refuse(ErrorCode::InvalidArgument,
                                        "a map member type has no key and value");
                }

                classified = classify.Key(keyText, GuidOf(field.targetId), key, keyHost);
                if (classified) {
                    classified = elementOrSelf(valueText, GuidOf(field.valueTargetId));
                }

                // 수학 미러 값·`Tag` 값은 엔진 struct 칸이다(클래스 Map 필드와 같다).
                if (classified && (MathFieldMirror(valueText) != nullptr || IsTagValue(element))) {
                    auto structure = types.AcquireValueType(element.type, TypeKind::Struct);
                    if (!structure) {
                        static_cast<void>(classify.Refuse(ErrorCode::NotFound,
                                                          "the math value's engine struct is not "
                                                          "registered"));
                        return skip(ErrorCode::NotFound);
                    }

                    lease = Move(structure.Value());
                }
            } else if (optional) {
                value = ValueType{ValueKind::Optional, TypeId{}};
                // `S?` 자기는 SL 값 순환(S0426)이라 등록 순서에서 계약 위반으로 끝난다.
                // 수학 Optional(`vec3?`)은 host Scalar 단일 값이다(23장 27.3절 g1-D2).
                classified = classify.Element(bare, GuidOf(field.targetId), element, nestedLayout,
                                              lease, elementHost);
                // 엔진 Optional은 ClassRef를 담지 못한다(ReflectionExtensions 6절 표). `Class<T>?`
                // 멤버는 클래스 필드처럼 ClassRef 하나이고 없음은 null이다 — host가 멤버 slot
                // 수(Scalar 2 — [있음, 번호])로 바꾼다(23장 27.9절 g4c1-D3).
                if (classified && element.kind == ValueKind::ClassReference) {
                    value = element;
                    element = ValueType{};
                    classOptional = true;
                }
            } else {
                classified = classify.Element(text, GuidOf(field.targetId), value, nestedLayout,
                                              lease, valueHost);
            }

            if (!classified) {
                return skip(classified.Error());
            }

            const bool readOnly = (field.attributes & sparks::BytecodeFieldLet) != 0;
            FieldSchema schema;
            schema.id = GuidOf(field.id);
            schema.kind = FieldKind::Value;
            // Sparks 노출 표지(10장 g-D3 — `let`은 읽기, `var`는 읽기·쓰기 노출)와 `Soft<…>`의
            // 지연 표지(25장 29.27절 c-D2), `Soft<T>` 멤버(Scalar 2)의 Required(29.30절 c3-D4).
            const bool requiredSoft = value.kind == ValueKind::SoftObjectReference &&
                                      valueHost.kind == ScriptHostValueKind::None &&
                                      field.bank == ScalarBank && field.slots == ScriptSoftSlots;
            schema.flags =
                (readOnly ? FlagBits(FieldFlags::ReadOnly) | FlagBits(FieldFlags::ScriptReadOnly)
                          : FlagBits(FieldFlags::ScriptWritable)) |
                (LazySoftSlots(value, element, key, valueHost, elementHost, keyHost)
                     ? FlagBits(FieldFlags::LazyLoad)
                     : 0u) |
                (IsLooseNotation(value, element, text) ? FlagBits(FieldFlags::LooseReference)
                                                       : 0u) |
                (requiredSoft ? FlagBits(FieldFlags::Required) : 0u);
            schema.name = Span<const char>(owner.member.Data(), owner.member.ByteCount());
            schema.value = value;
            schema.element = element;
            schema.key = key;
            if (array || set || map) {
                schema.maxElements = MaxArrayElements;
            }

#if ROCKS_WITH_EDITOR_DATA
            // 편집 블록(35장 32.109절 f3b2-D2): `@edit` 멤버만.
            if ((field.attributes & sparks::BytecodeFieldEdit) != 0) {
                FieldEditorMeta editor;
                if (!MakeScriptFieldEditor(bytecode, sparks::BytecodeEditOwner::StructMember, at,
                                           value.kind, editor)) {
                    return owner.Refuse(ErrorCode::InvalidArgument,
                                        "its '@edit' range does not match the member value kind");
                }

                static_cast<void>(record.fieldEditors.TryPushBack(editor));   // 예약했다
                static_cast<void>(record.editorOrder.TryPushBack(schema.id)); // 예약했다
                schema.editor = &record.fieldEditors[record.fieldEditors.Size() - 1];
            }
#endif

            // 복제 값 지정자(56장 7b-D10): 이 struct를 복제하는 필드가 읽는다.
            if ((field.attributes & sparks::BytecodeFieldNet) != 0) {
                const sparks::BytecodeNetField* const net = FindScriptFieldEntry(
                    bytecode.netFields, sparks::BytecodeEditOwner::StructMember, at);
                FieldNetMeta meta;
                if (net == nullptr || !MakeScriptNetMeta(bytecode, *net, value, element, meta)) {
                    return owner.Refuse(ErrorCode::InvalidArgument,
                                        "its '@net' arguments do not match the member value kind");
                }

                static_cast<void>(record.fieldNets.TryPushBack(meta)); // 예약했다
                schema.net = &record.fieldNets[record.fieldNets.Size() - 1];
            }

            ScriptHost::StructMember slot;
            slot.field = schema.id;
            slot.value = value;
            slot.element = element;
            slot.readOnly = readOnly;
            slot.exposure = schema.flags;
            slot.bank = field.bank;
            slot.slots = field.slots;
            slot.offset = static_cast<uint16>(field.offset);
            slot.plainTag = tagMember == ScriptTagField::Tag;
            slot.hostValue = valueHost.kind;
            slot.hostValueRequired = valueHost.required;
            if (tagMember == ScriptTagField::None &&
                (array || set || map || (optional && !classOptional) || textMember)) {
                // 상자 멤버: 멤버 함수표·상자 형식·host 변환은 멤버 기록이 쥔다(클래스 필드와
                // 같은 분류 — OpsFor).
                auto boxMade = UniquePtr<ScriptFieldRecord>::TryMake(allocator);
                if (!boxMade || !record.boxes.TryPushBack(Move(boxMade.Value()))) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }

                ScriptFieldRecord& script = *record.boxes[record.boxes.Size() - 1];
                script.runtime = &runtime;
                script.ownerName = record.toolName.View();
                script.id = schema.id;
                script.kind = value.kind;
                script.value = value;
                script.name = owner.member;
                script.element = element;
                script.key = key;
                script.elementHostValue = elementHost.kind;
                script.elementHostValueRequired = elementHost.required;
                script.keyHostValue = keyHost.kind;
                script.keyHostValueRequired = keyHost.required;
                // 담긴 생성 struct의 정적 깊이(데이터 깊이 불변식 — XF-D31)다.
                uint32 depth = 0;
                if (lease.IsValid()) {
                    depth = lease.Struct().Depth();
                    script.structType = Move(lease);
                    script.structLayout = nestedLayout;
                    StructValueOps(script.structType, script.structValueOps);
                    script.structSlot = RuntimeParameterOps{};
                    script.structSlot.value = optional ? &ErasedOptionalStructValueOps()
                                              : array  ? &ErasedArrayValueOps()
                                                       : &script.structValueOps;
                } else if (self) {
                    // 값 연산은 배치가 정해진 뒤(등록 직전) 채운다 — native 키는 지금 정한다(함수표
                    // 대조). 기본 상자는 비어 있어 그 전에 값을 만들지 않는다. Map 값은 아래에서
                    // Map 상자 연산으로 덮는다.
                    script.structValueOps.nativeType = &record.layout;
                    script.structSlot = RuntimeParameterOps{};
                    script.structSlot.value = &ErasedArrayValueOps();
                }

                if (array && element.kind == ValueKind::Enum) {
                    script.structSlot = RuntimeParameterOps{};
                    script.structSlot.value = &ErasedArrayValueOps();
                }

                if (map || (set && element.kind == ValueKind::Enum)) {
                    script.structSlot = RuntimeParameterOps{};
                    script.structSlot.value = &ErasedMapValueOps();
                }

                script.mirror = element.kind == ValueKind::Struct
                                    ? script_math::FindMathMirror(element.type)
                                    : nullptr;
                const void* nativeType = nullptr;
                script.ops = OpsFor(script, nativeType);
                script.ops.context = &script;
                // host 변환은 Buf 상자 멤버만이다(`int?`·`E?`·`string?`·`vec3?`은 host 단일 값
                // Optional — 12절 EI2f5e2, 23장 27.3절).
                if (!optional || (element.kind == ValueKind::Struct && script.mirror == nullptr) ||
                    textMember) {
                    script.hostBox = BoxedFor(script);
                    if (script.hostBox.fromVm == nullptr) {
                        static_cast<void>(classify.Refuse(ErrorCode::Unsupported,
                                                          "the member's container element has no "
                                                          "host conversion"));
                        return skip(ErrorCode::Unsupported);
                    }

                    slot.box = &script.hostBox;
                }

                static_cast<void>(members.TryPushBack(ErasedStructMember{
                    schema.id, value, nullptr, &script.ops, nativeType,
                    key.kind == ValueKind::Enum ? ErasedValueNativeType() : nullptr,
                    ShapeFor(script), depth})); // 예약했다
            } else {
                // struct 멤버(엔진·Sparks struct, 수학 미러의 double 판 엔진 struct)는 그 값
                // 연산을 쥔다.
                const RuntimeValueOps* inner = nullptr;
                uint32 depth = 0;
                if (value.kind == ValueKind::Struct) {
                    if (!lease.IsValid()) {
                        auto structure = types.AcquireValueType(value.type, TypeKind::Struct);
                        if (!structure) {
                            static_cast<void>(classify.Refuse(ErrorCode::NotFound,
                                                              "the math value's engine struct "
                                                              "is not registered"));
                            return skip(ErrorCode::NotFound);
                        }

                        lease = Move(structure.Value());
                    }

                    depth = lease.Struct().Depth();
                    static_cast<void>(record.inners.TryPushBack(RuntimeValueOps{})); // 예약했다
                    StructValueOps(lease, record.inners[record.inners.Size() - 1]);
                    inner = &record.inners[record.inners.Size() - 1];
                    static_cast<void>(record.leases.TryPushBack(Move(lease))); // 예약했다
                }

                static_cast<void>(members.TryPushBack(
                    ErasedStructMember{schema.id, value, inner, nullptr, nullptr, nullptr, nullptr,
                                       depth})); // 예약했다
            }

            static_cast<void>(record.fields.TryPushBack(schema)); // 예약했다
            static_cast<void>(placed.TryPushBack(slot));          // 예약했다
        }

        owner.member = StringView();
        if (auto assigned = record.layout.Assign(members.View()); !assigned) {
            return assigned;
        }

        TypeSchema schema;
        schema.id = record.id;
        schema.version = 1;
        schema.flags = static_cast<uint32>(TypeFlags::Script);
        schema.fields = record.fields.View();
        schema.name = Span<const char>(name.Data(), name.ByteCount());
        schema.toolName =
            Span<const char>(record.toolName.View().Data(), record.toolName.View().ByteCount());
#if ROCKS_WITH_EDITOR_DATA
        // 타입 블록(35장 32.109절 f3b2-D3 — struct는 표시 이름과 fieldOrder만).
        record.typeEditor.displayName = schema.name;
        record.typeEditor.fieldOrder = record.editorOrder.View();
        schema.editor = &record.typeEditor;
#endif
        RuntimeStructOps ops = MakeErasedStructOps(record.layout, &record.layout, fieldOps.View());
        for (UniquePtr<ScriptFieldRecord>& box : record.boxes) {
            if (IsSelfBox(record, *box)) {
                StructValueOps(ops, box->structValueOps);
            }
        }

        // revision 모드(b4b-D3): 새 revision(또는 새 등록)을 준비 목록에 넣고, 새 배치 앞에 옛
        // 배치를 대체됨으로 둔다(되돌리기는 RestoreStructLayout — 넣은 뒤 실패도 준비 목록이
        // 맡는다).
        if (runtime.valueRevision_ != nullptr) {
            ScriptStagedValue staged;
            if (auto registered =
                    RegisterValueRevision(runtime, StructSlot(runtime, record.id), TypeKind::Struct,
                                          name, schema, Move(ops), staged, reason);
                !registered) {
                return registered;
            }

            record.token = staged.token;
            record.registration = !staged.joined;
            staged.structRecord = Move(made.Value());
            staged.superseded = runtime.host_.SupersedeStructLayout(record.id);
            static_cast<void>(runtime.valueRevision_->values.TryPushBack(Move(staged))); // 예약했다
        } else if (runtime.joining_) {
            // 합류(16장 20.3절 g2-D4): 등록 runtime이 등록한 struct를 쓴다(자기 lease·host
            // 배치·기본 이미지는 이 runtime 것이다).
            if (!types.AcquireValueType(record.id, TypeKind::Struct)) {
                reason.AppendFormat("Sparks struct '{}': the shared registration of its module has "
                                    "no such struct",
                                    name);
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        } else {
            auto token = types.RegisterStruct(schema, Move(ops));
            if (!token) {
                // AlreadyExists는 같은 struct의 재등록(재적재 — TR·EI3 몫) 또는 도구 이름 충돌이다.
                reason.AppendFormat("Sparks struct '{}': registration failed ({} - a repeated "
                                    "registration or a tool name clash)",
                                    name, ErrorCodeName(token.Error()));
                return Result<void>::Failure(token.Error());
            }

            record.token = token.Value();
            record.registration = true;
        }

        if (runtime.valueRevision_ == nullptr) {
            static_cast<void>(runtime.structs_.TryPushBack(Move(made.Value()))); // 예약했다
        }

        // 자기 상자 멤버의 변환이 쓰는 자기 타입 lease다(해제 앞에서 놓는다 — ReleaseSelfLeases).
        AcquireSelfLeases(types, record);

        // host 배치 = TYPE 배치(VM 버퍼 모양은 TYPE이 정한다 — 멤버마다 host 형태와 대조).
        usize mismatch = 0;
        auto layout = runtime.host_.AddStructLayout(record.id, placed.View(), type.slots, mismatch);
        if (!layout) {
            if (layout.Error() == ErrorCode::TypeMismatch && mismatch < type.fieldCount) {
                owner.member =
                    bytecode.String(bytecode.typeFields[type.firstField + mismatch].name);
                return owner.Refuse(ErrorCode::TypeMismatch,
                                    "its bytecode slot placement does not match its value type");
            }

            return owner.Refuse(layout.Error(),
                                "its bytecode slot counts do not match its members");
        }

        record.hostLayout = layout.Value();
        for (UniquePtr<ScriptFieldRecord>& box : record.boxes) {
            if (IsSelfBox(record, *box)) {
                box->structLayout = layout.Value();
            }
        }

        if (auto filled = FillDefaults(runtime, linked, type, record, layout.Value(), owner);
            !filled) {
            return filled;
        }

        registered = true;
        return Result<void>::Success();
    }

    // 기본 이미지(12절 EI2f8e3d): 기본값 함수를 VM으로 불러(엔진 상태를 바꾸지 않는 SL 상수식 —
    // verifier가 본다) 결과 struct 버퍼를 임시 값에 host 배치로 쓰고(ReadOnly 멤버 포함) 그 칸을
    // 기본 이미지와 맞바꾼다. 실행 실패(fault·예산)·모양 불일치는 사유와 함께 등록 실패다.
    static Result<void> FillDefaults(ScriptRuntime& runtime, const sparks::VmLinkedModule& linked,
                                     const sparks::BytecodeType& type, ScriptStructRecord& record,
                                     usize layout, const FieldTypes& classify) noexcept {
        if (type.defaultFunction == sparks::NoBytecodeIndex) {
            return classify.Refuse(ErrorCode::InvalidArgument, "has no default value function");
        }

        sparks::VmExecution& execution = runtime.session_.Execution();
        auto called = execution.Call(linked, type.defaultFunction, {}, {}, {});
        if (!called) {
            // InvalidArgument는 VM 실행 중 재진입이다(RegisterClasses를 VM 호출 안에서 불렀다).
            classify.reason.AppendFormat(
                "Sparks struct '{}': its default value function could not run ({}{})",
                classify.owner, ErrorCodeName(called.Error()),
                called.Error() == ErrorCode::InvalidArgument
                    ? " - the VM execution is busy (RegisterClasses inside a VM call) or the "
                      "function takes parameters"
                    : "");
            return Result<void>::Failure(called.Error());
        }

        if (called.Value().outcome != sparks::VmOutcome::Returned) {
            const bool faulted = called.Value().outcome == sparks::VmOutcome::Faulted;
            classify.reason.AppendFormat(
                "Sparks struct '{}': its default value function did not return ({})",
                classify.owner,
                faulted ? sparks::VmFaultKindName(called.Value().fault.kind)
                        : "suspended or ended");
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const Span<sparks::VmBuffer* const> returned = execution.ReturnedBuffers();
        if (returned.Size() != 1 || returned[0] == nullptr) {
            execution.ReleaseReturned();
            return classify.Refuse(ErrorCode::TypeMismatch,
                                   "its default value function returned no struct");
        }

        TypeRegistry& types = *runtime.types_;
        Allocator& allocator = *runtime.allocator_;
        auto lease = types.AcquireValueType(record.id, TypeKind::Struct);
        if (!lease) {
            execution.ReleaseReturned();
            return Result<void>::Failure(lease.Error());
        }

        const RuntimeStructOps& ops = lease.Value().Struct().StructOps();
        auto storage = allocator.Allocate(ops.size, ops.alignment);
        if (!storage) {
            execution.ReleaseReturned();
            return Result<void>::Failure(storage.Error());
        }

        Result<void> result = ConstructValue(ops, storage.Value(), allocator);
        if (result) {
            result = runtime.host_.WriteStructDefaults(
                PathTarget::Value(lease.Value(), lease.Value().Struct(), storage.Value(), allocator)
                    .AcceptingReadOnlyWrites(),
                layout, *returned[0]);
            // 칸 교환(할당 없음 — 임시 값과 배치가 같은 allocator다): 옛 기본 칸(0 값·inner 기본
            // 값)은 임시 값과 함께 소멸한다.
            ErasedSlot* slots = ErasedStructSlots(storage.Value());
            for (usize index = 0; result && index < record.layout.MemberCount(); ++index) {
                record.layout.DefaultSlot(index) = Move(slots[index]);
            }

            ops.destroy(storage.Value());
        }

        execution.ReleaseReturned();
        static_cast<void>(allocator.Deallocate(storage.Value()));
        if (!result) {
            classify.reason.AppendFormat("Sparks struct '{}': its default value could not be "
                                         "stored ({})",
                                         classify.owner, ErrorCodeName(result.Error()));
        }

        return result;
    }

    // 값 타입 준비(29장 32.15절 b4b-D3 — runtime.valueRevision_이 가리키는 동안): 모듈의 바뀐·새
    // enum·struct를 revision 모드로 등록하고, 지금 기록이 있는 바뀐 struct를 건너뛰었으면(새
    // revision을 등록하지 못한다) 그 사유로 거부한다.
    static Result<void> StageValueTypes(ScriptRuntime& runtime,
                                        const sparks::VmLinkedModule& linked,
                                        StringBuilderBase& reason) noexcept {
        if (auto enums = RegisterEnums(runtime, linked, reason); !enums) {
            return enums;
        }

        Array<SkippedStruct> skipped(*runtime.allocator_);
        if (auto structs = RegisterStructs(runtime, linked, skipped, reason); !structs) {
            return structs;
        }

        const sparks::BytecodeModule& bytecode = linked.Module();
        for (const SkippedStruct& entry : skipped) {
            const uint32 index = DeclaredTypeIndex(bytecode, entry.name);
            if (index == sparks::NoBytecodeIndex ||
                StructSlot(runtime, GuidOf(bytecode.types[index].id)) ==
                    ScriptStagedValue::NoSlot) {
                continue;
            }

            reason.AppendFormat(
                "Sparks struct '{}' can no longer be registered ({}), so the reload "
                "cannot replace its current registration",
                entry.name, entry.why.View());
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        return Result<void>::Success();
    }

    // stage가 있으면 준비 모드다(29장 32.7절 b-D4 — StageScriptClass).
    static Result<void> Register(ScriptRuntime& runtime, const sparks::VmLinkedModule& linked,
                                 uint32 classIndex, const Array<SkippedStruct>& skipped,
                                 StringBuilderBase& reason,
                                 ScriptRevisionStage* stage = nullptr) noexcept {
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

        TypeRegistry& types = *runtime.types_;
        // 준비 모드에서 기반도 준비했으면(같은 reload의 R2 기반) 그 새 schema·ops·기록이다.
        const ScriptStagedClass* stagedBase =
            stage != nullptr ? stage->Find(GuidOf(entry.baseId)) : nullptr;
        TypeLease baseLease;
        if (stagedBase == nullptr) {
            auto base = types.Acquire(GuidOf(entry.baseId));
            if (!base) {
                return refuse(base.Error() == ErrorCode::NotFound ? ErrorCode::NotFound
                                                                  : ErrorCode::TypeMismatch,
                              "the base class is not a registered class");
            }

            baseLease = Move(base.Value());
        }

        const TypeSchema& baseSchema =
            stagedBase != nullptr ? stagedBase->schema : baseLease.Schema();
        const RuntimeTypeOps& baseOps = stagedBase != nullptr ? stagedBase->ops : baseLease.Ops();
        // 추상 C++ 기반은 대리(재정의 가능 함수가 있는 기반의 ScriptProxy)로 만든다(44장 33.10절
        // d-D4 — 구체 Sparks class가 모든 abstract 함수를 구현했는지는 컴파일러 S0328이 본다).
        if (baseOps.construct == nullptr && baseOps.scriptProxy.construct == nullptr) {
            return refuse(ErrorCode::Unsupported,
                          "the C++ base class is abstract and has no script overridable functions");
        }

        uint32 baseFields = 0;
        ScriptClassRecord* sparksBase = nullptr;
        for (const UniquePtr<ScriptClassRecord>& other : runtime.classes_) {
            if (other->id == GuidOf(entry.baseId)) {
                baseFields = other->chainFields;
                sparksBase = other.Get();
            }
        }

        if (stagedBase != nullptr) {
            baseFields = stagedBase->record->chainFields;
            sparksBase = stagedBase->record.Get();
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
        AppendScriptToolName(toolName,
                             bytecode.path == sparks::NoBytecodeIndex
                                 ? StringView()
                                 : bytecode.String(bytecode.path),
                             className);
        if (toolName.HasFailed() || !record.name.TryAssign(className) ||
            !record.toolName.TryAssign(toolName.View()) ||
            !record.fields.TryReserve(baseSchema.fields.Size() + entry.fieldCount + 1) ||
            !record.fieldOps.TryReserve(baseOps.fields.Size() + entry.fieldCount + 1) ||
            !record.scriptFields.TryReserve(entry.fieldCount) ||
            !record.netFields.TryReserve(entry.fieldCount) ||
            !record.netGroups.TryReserve(entry.fieldCount)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

#if ROCKS_WITH_EDITOR_DATA
        if (!record.fieldEditors.TryReserve(entry.fieldCount) ||
            !record.editorOrder.TryReserve(entry.fieldCount)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
#endif

        // 기반 필드 표와 함수표를 앞부분으로 싣는다(파생은 상속 필드의 함수표를 가져야 한다).
        for (const FieldSchema& inherited : baseSchema.fields) {
            static_cast<void>(record.fields.TryPushBack(inherited));
        }

        // 상속한 객체 밖 필드(Sparks 기반)는 등록이 채운 dispatcher 칸 없이 fieldId·external·값
        // native 형식만 싣는다(객체 밖 필드는 객체 안 칸이 비어야 한다 — 등록이 다시 채운다).
        for (const RuntimeFieldOps& inherited : baseOps.fields) {
            if (inherited.external != nullptr) {
                RuntimeFieldOps external;
                external.fieldId = inherited.fieldId;
                external.external = inherited.external;
                external.valueNativeType = inherited.valueNativeType;
                static_cast<void>(record.fieldOps.TryPushBack(external));
            } else {
                static_cast<void>(record.fieldOps.TryPushBack(inherited));
            }
        }

        FieldTypes classify{runtime.host_, types,     bytecode,     record.id, reason,
                            "class",       className, StringView(), &skipped};

        // 이 클래스의 스크립트 필드(유지 자원·CVarRef는 VM 전용 — 싣지 않는다).
        for (uint32 at = entry.firstField; at < entry.firstField + entry.fieldCount; ++at) {
            const sparks::BytecodeTypeField& field = bytecode.classFields[at];
            // CVarRef 필드(21장 d-D9)는 엔진 노출 attribute를 받지 않는다(조용히 저장·편집에서
            // 빠지지 않게 거부) — 설정 변수는 이름으로 다시 찾는다.
            if (ScriptHost::IsCVarRefClassField(bytecode, field) &&
                (field.attributes & (sparks::BytecodeFieldEdit | sparks::BytecodeFieldSave |
                                     sparks::BytecodeFieldNet)) != 0) {
                return refuse(ErrorCode::Unsupported,
                              "CVarRef fields stay in the script; save or edit the CVar name "
                              "instead");
            }

            if (ScriptHost::IsVmOnlyClassField(bytecode, field)) {
                continue;
            }

            // 소유 component 필드(08-EI2f9 f9-D1): 선언 subobject의 소유 필드 = 런타임 참조 칸.
            if ((field.attributes & sparks::BytecodeFieldSubobject) != 0) {
                if (field.id.IsZero()) {
                    return refuse(
                        ErrorCode::InvalidArgument,
                        "a field has no stable FieldId (the manifest entry is still pending)");
                }

                if (baseSchema.subobjectListField == Guid{}) {
                    return refuse(ErrorCode::Unsupported,
                                  "owned component fields need a base class with a subobject "
                                  "list (an Actor)");
                }

                if (field.bank != RefBank || field.slots != 1 || field.targetId.IsZero()) {
                    return refuse(ErrorCode::InvalidArgument,
                                  "an owned component field must hold one component reference");
                }

                const TypeId componentType = GuidOf(field.targetId);
                auto component = types.Acquire(componentType);
                if (!component || component.Value().Ops().construct == nullptr) {
                    return refuse(ErrorCode::Unsupported,
                                  "an owned component field's type must be a registered concrete "
                                  "class (a Sparks component class from a later module is not "
                                  "registered yet)");
                }

                // component 타입의 선언 subobject는 Core가 만들지 않는다(subobject의 subobject —
                // 조용히 빠지지 않게 거부, f9-D8).
                if (!component.Value().Schema().subobjects.IsEmpty()) {
                    return refuse(ErrorCode::Unsupported,
                                  "an owned component class must not declare owned components of "
                                  "its own (nested default subobjects are not created)");
                }

                // Sparks component 클래스는 초기값이 Captured여야 한다(f9-D8 — NeedsInit이면 나중
                // Initialize의 `$init`이 생성 인자를 덮는다).
                for (const UniquePtr<ScriptClassRecord>& other : runtime.classes_) {
                    if (other->id == componentType && !other->captured) {
                        return refuse(ErrorCode::Unsupported,
                                      "an owned Sparks component class needs captured initial "
                                      "values (its initializer could not be captured)");
                    }
                }

                // 기반의 소유 목록(ObjectRefArray<T>)이 담을 수 있어야 한다(T의 파생 — UE의
                // Components 목록이 UActorComponent를 담는 것과 같다).
                TypeId listElement{};
                for (const FieldSchema& inherited : baseSchema.fields) {
                    if (inherited.id == baseSchema.subobjectListField) {
                        listElement = inherited.element.type;
                    }
                }

                if (listElement != TypeId{} && !component.Value().IsA(listElement)) {
                    return refuse(ErrorCode::TypeMismatch,
                                  "an owned component field's type does not derive from the "
                                  "element type of the base class's subobject list");
                }

                if (baseOps.referenceSlotCount + record.owned.Size() >= MaxReferenceSlots ||
                    baseSchema.subobjects.Size() + record.owned.Size() >= MaxClassSubobjects) {
                    return refuse(ErrorCode::CapacityExceeded, "has too many owned components");
                }

                ScriptOwnedComponent owned;
                owned.id = GuidOf(field.id);
                owned.type = componentType;
                owned.name = bytecode.String(field.name);
                sparks::VmFieldLocation location;
                if (!runtime.session_.FieldLocation(linked, classIndex, at, location,
                                                    PendingOf(stage))) {
                    return refuse(ErrorCode::InvalidArgument, "a field has no storage location");
                }

                owned.refLocation = location.at;
                // 소유 필드는 ReadOnly 저장 필드다(Prefab 10.4절 — Notify 없음, 쓰기는 Registry
                // subobject 규칙).
                FieldSchema schema;
                schema.id = owned.id;
                schema.kind = FieldKind::ObjectReference;
                // 스크립트는 소유 component를 읽기만 한다(10장 g-D3).
                schema.flags =
                    FlagBits(FieldFlags::ReadOnly) | FlagBits(FieldFlags::ScriptReadOnly);
                schema.name = Span<const char>(owned.name.Data(), owned.name.ByteCount());
                schema.value = ValueType{ValueKind::ObjectReference, componentType};
                const uint32 slot =
                    baseOps.referenceSlotCount + static_cast<uint32>(record.owned.Size());
                if (!record.owned.TryPushBack(owned)) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }

                static_cast<void>(record.fields.TryPushBack(schema));
                static_cast<void>(
                    record.fieldOps.TryPushBack(MakeReferenceSlotFieldOps(owned.id, slot)));
                continue;
            }

            if (field.id.IsZero()) {
                return refuse(
                    ErrorCode::InvalidArgument,
                    "a field has no stable FieldId (the manifest entry is still pending)");
            }

            ValueType value{};
            ValueType element{};
            ValueType key{};
            TypeLease structLease;
            usize structLayout = 0;
            HostValueSlot fieldHost;
            // 비 Optional `Soft<T>` 필드다(Required — 25장 29.30절 c3-D3).
            bool requiredSoft = false;
            HostValueSlot elementHost;
            HostValueSlot keyHost;
            const StringView type =
                field.type == sparks::NoBytecodeIndex ? StringView() : bytecode.String(field.type);
            // 태그 필드(18장 22.5절 a2-D5): 엔진 형식은 tags::Tag·tags::TagSet이다.
            const ScriptTagField tagField = TagFieldOf(type, field.bank, field.slots);
            // InputAction 필드(23장 27.13절 g5-D1): 엔진 형식은 액션 실효 id Guid다.
            const bool inputAction = ScriptHost::IsInputActionClassField(bytecode, field);
            // 컨테이너 필드다(표준 복제 컨테이너는 같은 값 종류로 싣는다 — 56장 7b-D29).
            const ContainerNotation container = field.slots == 1 && field.bank == BufBank
                                                    ? ContainerNotationOf(type)
                                                    : ContainerNotation{};
            // 엔진 enum 필드(`E`·`E?` — 12절 EI2f8b): Scalar 1·2 slot에 대상 TypeId가 있다.
            const bool optionalShape = field.slots == 2 && type.EndsWith("?");
            if (tagField != ScriptTagField::None) {
                const TypeId tagType = tagField == ScriptTagField::TagSet ? TypeIdOf<tags::TagSet>()
                                                                          : TypeIdOf<tags::Tag>();
                if (!types.AcquireValueType(tagType, TypeKind::Struct)) {
                    return refuse(ErrorCode::NotFound,
                                  "the tag value types (rocks::tags::Tag, TagSet) are not "
                                  "registered");
                }

                value = ValueType{ValueKind::Struct, tagType};
            } else if (inputAction) {
                value = ValueType{ValueKind::Guid, TypeId{}};
                fieldHost = {ScriptHostValueKind::InputAction, !IsOptionalNotation(type)};
            } else if (field.bank == ScalarBank && IsClassFieldType(type, field.slots)) {
                // `Class<T>`·`Class<T>?`는 ClassRef 필드다(23장 27.7절 g4a-D2·D3 — Optional도 저장
                // 칸은 ClassRef 하나이고 없음은 null이다).
                if (auto classified = classify.ClassValue(GuidOf(field.targetId), value);
                    !classified) {
                    return classified;
                }
            } else if (field.bank == ScalarBank && (field.slots == 1 || optionalShape) &&
                       (!field.targetId.IsZero() || type == ClockTypeName ||
                        type == ClockOptionalName)) {
                const StringView bare =
                    optionalShape ? StringView(type.Data(), type.ByteCount() - 1) : type;
                TypeId target = GuidOf(field.targetId);
                if (auto clock = classify.ClockTarget(bare, target); !clock) {
                    return clock;
                }

                if (ScalarKindOf(bare) != ValueKind::Opaque) {
                    return refuse(ErrorCode::InvalidArgument,
                                  "a number field carries a target TypeId");
                }

                auto enumeration = types.AcquireValueType(target, TypeKind::Enum);
                if (!enumeration) {
                    if (IsModuleType(bytecode, bare, sparks::BytecodeTypeKind::Enum)) {
                        return refuse(ErrorCode::NotFound, UnregisteredSparksEnum);
                    }

                    return refuse(ErrorCode::NotFound,
                                  "an enum field's target type is not a registered engine enum");
                }

                // Flags enum은 Sparks에 노출되지 않는다(SparksBinding B4 — case 번호 대응이 없다).
                if ((enumeration.Value().Enum().flags & static_cast<uint32>(EnumFlags::Flags)) !=
                    0) {
                    return refuse(ErrorCode::Unsupported, "a flags enum has no Sparks cases");
                }

                if (optionalShape) {
                    element = ValueType{ValueKind::Enum, target};
                    value = ValueType{ValueKind::Optional, TypeId{}};
                } else {
                    value = ValueType{ValueKind::Enum, target};
                }
            } else if (field.slots == 1 && field.bank == ScalarBank) {
                value.kind = ScalarKindOf(type);
            } else if (container.kind == ValueKind::Set) {
                // Set 필드(12절 EI2f8d2a — 고정 원소, f8d2b3 — enum 원소는 형식 지움 Set 상자).
                if (auto classified =
                        classify.Key(container.inner, GuidOf(field.targetId), element, elementHost);
                    !classified) {
                    return classified;
                }

                value = ValueType{ValueKind::Set, TypeId{}};
            } else if (container.kind == ValueKind::Map) {
                // Map 필드(12절 EI2f8d2b3 — 형식 지움 Map 상자, 키 대상은 targetId·값 대상은
                // valueTargetId — 형식 11).
                StringView keyText;
                StringView valueText;
                if (!SplitMapType(container.inner, keyText, valueText)) {
                    return refuse(ErrorCode::InvalidArgument,
                                  "a map field type has no key and value");
                }

                if (auto classified = classify.Key(keyText, GuidOf(field.targetId), key, keyHost);
                    !classified) {
                    return classified;
                }

                if (auto classified =
                        classify.Element(valueText, GuidOf(field.valueTargetId), element,
                                         structLayout, structLease, elementHost);
                    !classified) {
                    return classified;
                }

                // Map 값 `Tag`는 tags::Tag 칸이다(18장 22.5절 a2-D5 — 칸 변환은 SlotFromVm·
                // SlotToVm).
                if (IsTagValue(element)) {
                    auto structure = types.AcquireValueType(element.type, TypeKind::Struct);
                    if (!structure) {
                        return refuse(ErrorCode::NotFound,
                                      "the tag value type rocks::tags::Tag is not registered");
                    }

                    structLease = Move(structure.Value());
                }

                // 수학 미러 값은 double 판 엔진 struct 저장소다(칸은 struct 값 — 미러가 바꾼다).
                if (const script_math::MathMirror* mirror = MathFieldMirror(valueText)) {
                    auto structure = types.AcquireValueType(mirror->type, TypeKind::Struct);
                    if (!structure) {
                        return refuse(ErrorCode::NotFound,
                                      "the math value's engine struct is not registered");
                    }

                    structLease = Move(structure.Value());
                }

                value = ValueType{ValueKind::Map, TypeId{}};
            } else if (container.kind == ValueKind::Array) {
                // 배열 필드(12절 EI2f8d1).
                if (auto classified =
                        classify.Element(container.inner, GuidOf(field.targetId), element,
                                         structLayout, structLease, elementHost);
                    !classified) {
                    return classified;
                }

                value = ValueType{ValueKind::Array, TypeId{}};
            } else if (field.slots == 1 && field.bank == BufBank && !field.targetId.IsZero()) {
                // 엔진 struct 필드(`S` — Buf 1 struct 버퍼, 12절 EI2f8c).
                if (type == "string" || type == "string?") {
                    return refuse(ErrorCode::InvalidArgument,
                                  "a string field carries a target TypeId");
                }

                const TypeId target = GuidOf(field.targetId);
                const bool optional = type.EndsWith("?");
                const StringView bare =
                    optional ? StringView(type.Data(), type.ByteCount() - 1) : type;
                auto structure = types.AcquireValueType(target, TypeKind::Struct);
                if (!structure) {
                    if (IsModuleType(bytecode, bare, sparks::BytecodeTypeKind::Struct)) {
                        return classify.RefuseStruct(bare);
                    }

                    return refuse(ErrorCode::NotFound,
                                  "a struct field's target type is not a registered engine "
                                  "struct");
                }

                if (structure.Value().Struct().ContainsStrongReference()) {
                    return refuse(ErrorCode::Unsupported,
                                  "a struct holding object references cannot be a script field");
                }

                auto layout = runtime.host_.StructLayoutIndex(target);
                if (!layout) {
                    return refuse(layout.Error(), "the engine struct has no script layout");
                }

                // VM이 값을 쥐므로 배치 밖 멤버는 값이 사라진다 — 거부한다(no silent loss).
                if (!runtime.host_.LayoutCoversAllMembers(layout.Value())) {
                    return refuse(ErrorCode::Unsupported,
                                  "the engine struct has members with no script value mapping "
                                  "(their values would be lost)");
                }

                if (optional) {
                    // `S?`(12절 EI2f8c2 — VM 버퍼 null = 없음).
                    element = ValueType{ValueKind::Struct, target};
                    value = ValueType{ValueKind::Optional, TypeId{}};
                } else {
                    value = ValueType{ValueKind::Struct, target};
                }

                structLayout = layout.Value();
                structLease = Move(structure.Value());
            } else if (field.slots == 1 && field.bank == BufBank && type == "string") {
                value.kind = ValueKind::Utf8String;
            } else if (field.slots == 1 && field.bank == BufBank &&
                       (type == "Text" || type == "Text?")) {
                // `Text`·`Text?`는 엔진 Text 필드다(19장 b-D9 — 빈 Text와 없음이 같은 null).
                value.kind = ValueKind::Text;
            } else if (field.slots == 1 && field.bank == RefBank &&
                       (type == ObjectRootNotation || type == OptionalObjectRootNotation)) {
                // 루트 `Object` 필드는 대상 TypeId가 없는 약한 참조다(49장 ob-D4 — 엔진
                // WeakObjectRef<Object> 칸과 같다, 아무 객체나 받는다).
                value = ValueType{ValueKind::WeakObjectReference, TypeId{}};
            } else if (field.slots == 1 && field.bank == RefBank && !field.targetId.IsZero()) {
                // 객체 필드는 대상 TypeId의 약한 참조다(XF-D5) — 엔진 경로가 다른 타입을 넣지
                // 못한다.
                // 자기 자신·이 runtime의 Sparks 클래스는 등록 전이어도 받는다(자기 참조·같은 모듈
                // 뒤 클래스·상호 참조 — weak 대상은 등록을 요구하지 않는다), 엔진 타입은 등록돼
                // 있어야 한다.
                // 대상이 엔진 interface여도 같다(12절 EI2f10 — Core 참조 검사가 구현 표로 본다).
                const TypeId target = GuidOf(field.targetId);
                if (target != record.id && !runtime.host_.IsScriptClass(target) &&
                    !IsInterfaceTarget(types, target) && !types.Acquire(target)) {
                    return refuse(ErrorCode::NotFound,
                                  "an object field's target type is not registered");
                }

                // 에셋 값(host 값 종류가 맡는 타입)은 약한 객체 참조가 아니다: VM host 값, 엔진
                // 칸은 대상의 소프트 참조다(25장 29.7절 a2-D2).
                if (const ScriptHostValueKind kind = runtime.host_.HostValueKindOfType(target);
                    kind != ScriptHostValueKind::None) {
                    value = ValueType{ValueKind::SoftObjectReference, target};
                    fieldHost = {kind, !IsOptionalNotation(type)};
                } else {
                    value = ValueType{ValueKind::WeakObjectReference, target};
                }
            } else if (const script_math::MathMirror* mirror = MathFieldMirror(type);
                       mirror != nullptr && field.bank == ScalarBank &&
                       field.slots == mirror->slots) {
                // 수학 미러 필드는 double 판 엔진 struct다(12절 EI2f8a).
                value = ValueType{ValueKind::Struct, mirror->type};
            } else if (field.bank == ScalarBank &&
                       ((field.slots == SoftSlots && IsSoftFieldType(type)) ||
                        (field.slots == ScriptSoftSlots && IsRequiredSoftFieldType(type)))) {
                // Soft 필드는 대상 TypeId의 소프트 참조다(12절 EI2f8a — 객체 필드와 같은 대상
                // 규칙). `Soft<T>`는 Required다(25장 29.30절 c3-D3).
                requiredSoft = field.slots == ScriptSoftSlots;
                const TypeId target = GuidOf(field.targetId);
                if (target == TypeId{}) {
                    return refuse(ErrorCode::InvalidArgument,
                                  "a Soft field has no target TypeId (the manifest entry is "
                                  "still pending)");
                }

                if (IsInterfaceTarget(types, target)) {
                    return refuse(ErrorCode::Unsupported, SoftInterfaceTarget);
                }

                if (target != record.id && !runtime.host_.IsScriptClass(target) &&
                    !types.Acquire(target)) {
                    return refuse(ErrorCode::NotFound,
                                  "a Soft field's target type is not registered");
                }

                value = ValueType{ValueKind::SoftObjectReference, target};
            } else if (type.EndsWith("?") && type.ByteCount() > 1) {
                // Optional 필드(12절 EI2f8a2): 수·string·수학 내부.
                const StringView inner(type.Data(), type.ByteCount() - 1);
                const ValueKind scalar = ScalarKindOf(inner);
                const script_math::MathMirror* mirror = MathFieldMirror(inner);
                if (scalar != ValueKind::Opaque && field.bank == ScalarBank && field.slots == 2) {
                    element = ValueType{scalar, TypeId{}};
                } else if (inner == "string" && field.bank == BufBank && field.slots == 1) {
                    element = ValueType{ValueKind::Utf8String, TypeId{}};
                } else if (mirror != nullptr && field.bank == ScalarBank &&
                           field.slots == 1 + mirror->slots) {
                    element = ValueType{ValueKind::Struct, mirror->type};
                }

                if (element.kind != ValueKind::Opaque) {
                    value = ValueType{ValueKind::Optional, TypeId{}};
                }
            }

            if (value.kind == ValueKind::Opaque) {
                // 대상 TypeId 없이 온 이 모듈 Sparks struct·enum(TypeId 발급 대기 — 12절
                // EI2f8e3d)은 그 등록 사유로 거부한다.
                const StringView bare =
                    type.EndsWith("?") ? StringView(type.Data(), type.ByteCount() - 1) : type;
                if (IsModuleType(bytecode, bare, sparks::BytecodeTypeKind::Struct)) {
                    return classify.RefuseStruct(bare);
                }

                if (IsModuleType(bytecode, bare, sparks::BytecodeTypeKind::Enum)) {
                    return refuse(ErrorCode::NotFound, UnregisteredSparksEnum);
                }

                return refuse(ErrorCode::Unsupported,
                              "a field type has no engine value mapping yet (Row: EI5)");
            }

            auto fieldMade = UniquePtr<ScriptFieldRecord>::TryMake(*runtime.allocator_);
            if (!fieldMade) {
                return Result<void>::Failure(fieldMade.Error());
            }

            ScriptFieldRecord& script = *fieldMade.Value();
            script.owner = &record;
            script.index = static_cast<uint32>(record.scriptFields.Size());
            script.runtime = &runtime;
            script.ownerName = record.name.View();
            script.id = GuidOf(field.id);
            script.kind = value.kind;
            script.value = value;
            script.name = bytecode.String(field.name);
            script.keyPath = bytecode.path == sparks::NoBytecodeIndex
                                 ? StringView()
                                 : bytecode.String(bytecode.path);
            auto keyName = InternScriptKeyName(runtime, record.name.View(), script.name);
            if (!keyName) {
                return Result<void>::Failure(keyName.Error());
            }

            script.keyName = keyName.Value();
            script.element = element;
            script.key = key;
            script.elementHostValue = elementHost.kind;
            script.elementHostValueRequired = elementHost.required;
            script.keyHostValue = keyHost.kind;
            script.keyHostValueRequired = keyHost.required;
            script.tagField = static_cast<uint8>(tagField);
            script.hostValue = fieldHost.kind;
            script.hostValueRequired = fieldHost.required;
            script.elementIds = container.elementIds;
            if (structLease.IsValid()) {
                // `S`는 struct 상자, `S?`는 Optional<struct> 상자(공유 값 연산 — 내부는
                // structValueOps).
                script.structType = Move(structLease);
                script.structLayout = structLayout;
                StructValueOps(script.structType, script.structValueOps);
                script.structSlot = RuntimeParameterOps{};
                script.structSlot.value = value.kind == ValueKind::Optional
                                              ? &ErasedOptionalStructValueOps()
                                          : value.kind == ValueKind::Array ? &ErasedArrayValueOps()
                                                                           : &script.structValueOps;
            }

            // enum 원소 배열도 형식 지움 배열 상자다(12절 EI2f8d1b).
            if (value.kind == ValueKind::Array && element.kind == ValueKind::Enum) {
                script.structSlot = RuntimeParameterOps{};
                script.structSlot.value = &ErasedArrayValueOps();
            }

            // Map과 enum 원소 Set은 형식 지움 Set·Map 상자다(12절 EI2f8d2b3 — struct 값의 값
            // 연산은 위에서 채웠다).
            if (value.kind == ValueKind::Map ||
                (value.kind == ValueKind::Set && element.kind == ValueKind::Enum)) {
                script.structSlot = RuntimeParameterOps{};
                script.structSlot.value = &ErasedMapValueOps();
            }

            script.mirror =
                value.kind == ValueKind::Struct     ? script_math::FindMathMirror(value.type)
                : element.kind == ValueKind::Struct ? script_math::FindMathMirror(element.type)
                                                    : nullptr;
            if (!runtime.session_.FieldLocation(linked, classIndex, at, script.location,
                                                PendingOf(stage))) {
                return refuse(ErrorCode::InvalidArgument, "a field has no storage location");
            }

            const void* nativeType = nullptr;
            script.ops = OpsFor(script, nativeType);
            script.ops.context = &script;
            // FieldFlags(10절): 모두 Notify, `@edit`·`@save`가 없으면 Transient, `@save`는
            // SaveGame, `let`은 ReadOnly, `Soft<…>`만 담으면 LazyLoad(25장 29.27절 c-D2),
            // `Soft<T>`는 Required(29.30절 c3-D3 — 지정하지 않은 `@edit` 칸은 쿡 오류).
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
                // Sparks 노출 표지(10장 g-D3 — `let`은 읽기, `var`는 읽기·쓰기 노출).
                ((field.attributes & sparks::BytecodeFieldLet) != 0
                     ? FlagBits(FieldFlags::ReadOnly) | FlagBits(FieldFlags::ScriptReadOnly)
                     : FlagBits(FieldFlags::ScriptWritable)) |
                (LazySoftSlots(value, element, key, fieldHost, elementHost, keyHost)
                     ? FlagBits(FieldFlags::LazyLoad)
                     : 0u) |
                (IsLooseNotation(value, element, type) ? FlagBits(FieldFlags::LooseReference)
                                                       : 0u) |
                (requiredSoft ? FlagBits(FieldFlags::Required) : 0u);
            const StringView name = bytecode.String(field.name);
            schema.name = Span<const char>(name.Data(), name.ByteCount());
            schema.value = value;
            schema.element = element;
            schema.key = key;
            // 배열 필드의 원소 수 상한은 codec 상한이다(0이면 저장이 비어 있지 않은 배열을 모두
            // 거부한다 — 12절 EI2f8d1).
            if (value.kind == ValueKind::Array || value.kind == ValueKind::Set ||
                value.kind == ValueKind::Map) {
                schema.maxElements = MaxArrayElements;
            }

#if ROCKS_WITH_EDITOR_DATA
            // 편집 블록(35장 32.109절 f3b2-D2): `@edit` 값 필드만.
            if ((field.attributes & sparks::BytecodeFieldEdit) != 0) {
                FieldEditorMeta editor;
                if (!MakeScriptFieldEditor(bytecode, sparks::BytecodeEditOwner::ClassField, at,
                                           value.kind, editor)) {
                    reason.AppendFormat("Sparks class '{}' field '{}': its '@edit' range does not "
                                        "match the field value kind",
                                        className, name);
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }

                static_cast<void>(record.fieldEditors.TryPushBack(editor));   // 예약했다
                static_cast<void>(record.editorOrder.TryPushBack(schema.id)); // 예약했다
                schema.editor = &record.fieldEditors[record.fieldEditors.Size() - 1];
            }
#endif

            // 복제 지정자(56장 7b-D6·D7): 기록에만 둔다 — schema.net은 NW15가 잇는다.
            if ((field.attributes & sparks::BytecodeFieldNet) != 0) {
                const sparks::BytecodeNetField* const net = FindScriptFieldEntry(
                    bytecode.netFields, sparks::BytecodeEditOwner::ClassField, at);
                ScriptNetField entryNet;
                entryNet.field = script.id;
                entryNet.container = sparks::BytecodeNetContainerOf(type);
                if (net == nullptr ||
                    !MakeScriptNetMeta(bytecode, *net, value, element, entryNet.net)) {
                    reason.AppendFormat("Sparks class '{}' field '{}': its '@net' arguments do not "
                                        "match the field value kind",
                                        className, name);
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }

                entryNet.net.order = static_cast<uint32>(record.netFields.Size());
                if (entryNet.net.group.Size() != 0) {
                    String group(*runtime.allocator_);
                    if (!group.TryAssign(bytecode.String(net->group))) {
                        return Result<void>::Failure(ErrorCode::OutOfMemory);
                    }

                    static_cast<void>(record.netGroups.TryPushBack(Move(group))); // 예약했다
                    const StringView kept = record.netGroups[record.netGroups.Size() - 1].View();
                    entryNet.net.group = Span<const char>(kept.Data(), kept.ByteCount());
                }

                static_cast<void>(record.netFields.TryPushBack(entryNet)); // 예약했다
            }

            RuntimeFieldOps ops;
            ops.fieldId = script.id;
            ops.external = &script.ops;
            // enum·struct 대상(필드·Optional 내부)은 등록이 값 native 형식을 대조한다(12절
            // EI2f8a·a2).
            ops.valueNativeType = nativeType;
            // 형식 지움 Map의 enum 키 표지(12절 EI2f8d2b3 — ExternalFieldStorage 19절).
            ops.keyNativeType = key.kind == ValueKind::Enum ? ErasedValueNativeType() : nullptr;
            static_cast<void>(record.fields.TryPushBack(schema));
            static_cast<void>(record.fieldOps.TryPushBack(ops));
            static_cast<void>(record.scriptFields.TryPushBack(Move(fieldMade.Value())));
        }

        if (auto added = AddDefaultRoot(types, record, baseSchema, baseOps, className, reason);
            !added) {
            return added;
        }

        // 이 클래스의 이벤트(13장 17.4절 — 노출 이벤트는 값 필드 뒤의 이벤트 필드, 연산표는 기반
        // 이벤트 뒤).
        if (auto events = BuildScriptEvents(record, bytecode, entry, baseOps.events, reason);
            !events) {
            return events;
        }

        // 엔진 재정의 표와 링크 대조(44장 33.10절 d-D1·d-D3).
        record.engineBase = sparksBase != nullptr ? sparksBase->engineBase : GuidOf(entry.baseId);
        if (auto built = BuildOverrides(runtime, record, bytecode, entry, className, reason);
            !built) {
            return built;
        }

        // 타입 구현 표(45장 33.11 e-D5 — 기반 표 뒤 자기 ScriptImplemented 항목).
        if (auto built = BuildInterfaceTable(types, record, bytecode, entry, baseSchema.interfaces,
                                             className, reason);
            !built) {
            return built;
        }

        // 초기값 캡처(SR-D10 — NeedsInit이면 attach는 0 값, raw load는 Unsupported). 준비 모드는
        // 캡처하지 않는다(새 revision이 아직 VM session 모듈이 아니다 — 적용 뒤 캡처하고 소유
        // component 초안을 대조한다, b-D5 4·32.31절 c1-D2).
        if (stage == nullptr) {
            auto captured =
                runtime.session_.CaptureInitialValues(linked, classIndex, record.initial);
            if (!captured) {
                return Result<void>::Failure(captured.Error());
            }

            record.captured = captured.Value() == sparks::VmCaptureOutcome::Captured;
            if (auto matched = MatchDrafts(runtime, record, className, reason); !matched) {
                runtime.session_.ReleaseInitialValues(record.initial);
                return matched;
            }
        } else {
            record.captureDeferred = true;
        }

        // 펼친 subobject 표(f9-D1·D2): 기반 표 + 자기 항목(필드 선언 순서 — 칸 소유 필드). 준비
        // 모드도 만든다(instance 없는 클래스의 R3 — 32.31절 c1-D2, 기반이 stage에 있으면 그 표).
        if (!record.owned.IsEmpty()) {
            if (auto built = BuildSubobjectTable(types, record, baseSchema, baseOps); !built) {
                runtime.session_.ReleaseInitialValues(record.initial);
                return built;
            }
        }

        // TypeSchema(SR-D8): 기반의 subobject·Within·EditorOnly 목록을 그대로(interface 표는 자기
        // 항목이 있으면 기반 표 + 자기 항목 — e-D5), 함수 표는 비운다(FD10), Abstract는 물려받지
        // 않는다.
        TypeSchema schema;
        schema.id = record.id;
        schema.version = 1;
        schema.fields = record.fields.View();
        schema.name = Span<const char>(record.name.View().Data(), record.name.View().ByteCount());
        schema.baseType = GuidOf(entry.baseId);
        schema.flags = (baseSchema.flags & ~static_cast<uint32>(TypeFlags::Abstract)) |
                       static_cast<uint32>(TypeFlags::Script);
        schema.toolName =
            Span<const char>(record.toolName.View().Data(), record.toolName.View().ByteCount());
        schema.withinType = baseSchema.withinType;
        schema.editorOnlyFieldIds = baseSchema.editorOnlyFieldIds;
        schema.subobjects =
            record.owned.IsEmpty() ? baseSchema.subobjects : record.subobjects.View();
        schema.subobjectListField = baseSchema.subobjectListField;
        schema.subobjectRootField = baseSchema.subobjectRootField;
        schema.subobjectAttachField = baseSchema.subobjectAttachField;
        schema.interfaces =
            entry.interfaceCount == 0 ? baseSchema.interfaces : record.interfaces.View();
#if ROCKS_WITH_EDITOR_DATA
        // 타입 블록(35장 32.109절 f3b2-D3): 선언 이름과 자기 블록 필드의 선언 순서.
        record.typeEditor.displayName = schema.name;
        record.typeEditor.fieldOrder = record.editorOrder.View();
        if (auto made = MakeScriptEditorButtons(bytecode, record.classIndex, className,
                                                record.editorButtons, reason);
            !made) {
            runtime.session_.ReleaseInitialValues(record.initial);
            return made;
        }

        record.typeEditor.buttons = record.editorButtons.View();
        schema.editor = &record.typeEditor;
#endif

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
        // 재정의 대리(44장 33.10절 d-D4): 기반의 대리를 물려받고, 있으면 객체를 대리로
        // 만든다(vtable만 다르다 — 크기·배치는 기반과 같다, e10-D2).
        ops.scriptProxy = baseOps.scriptProxy;
        if (baseOps.scriptProxy.construct != nullptr) {
            ops.construct = baseOps.scriptProxy.construct;
            ops.destroy = baseOps.scriptProxy.destroy;
        }

        ops.trace = baseOps.trace;
        ops.fields = record.fieldOps.View();
        ops.nativeBaseType = baseOps.nativeType;
        ops.parallelTraceSafe = baseOps.parallelTraceSafe;
        // 소유 component 칸은 강한 간선이다(XF-D33 — 칸이 있으면 잎 기반이어도 참).
        ops.referenceSlotCount =
            baseOps.referenceSlotCount + static_cast<uint32>(record.owned.Size());
        ops.hasStrongReferences = baseOps.hasStrongReferences || ops.referenceSlotCount != 0;
        ops.completeFieldLayout = baseOps.completeFieldLayout;
        // native 파생 base(조상 배치 선언 — LevelPackage 3.6절)의 Sparks 파생도 그 배치로 저장한다.
        ops.ancestorFieldLayout = baseOps.ancestorFieldLayout;
        ops.generatedFieldCodecs = baseOps.generatedFieldCodecs;
        ops.referenceLayout = baseOps.referenceLayout;
        ops.events = record.events.IsEmpty() ? baseOps.events : record.eventOps.View();
        ops.subobjects = record.owned.IsEmpty() ? baseOps.subobjects : record.subobjectOps.View();
        // 기반 hook은 Core가 사슬로 부른다 — 물려 싣지 않는다(f9-D5). 자기 소유 component가 있으면
        // 생성 인자 재생 hook이다.
        ops.initSubobjectDefaults = DeclaresOwnedComponent(record) ? &SubobjectDefaults : nullptr;
        ops.subobjectListAccess = baseOps.subobjectListAccess;
        ops.subobjectRootAccess = baseOps.subobjectRootAccess;
        ops.subobjectAttachAccess = baseOps.subobjectAttachAccess;
        ops.editHooks = baseOps.editHooks;
        ops.externalInstance.context = &record;
        ops.externalInstance.attach = &Attach;
        ops.externalInstance.release = &Release;
        record.lifecycleHooks = LifecycleHooks(record, bytecode, entry);
        ops.externalInstance.lifecycleHooks = record.lifecycleHooks;
        ops.externalInstance.lifecycle = &Lifecycle;
        ops.externalInstance.overrides = &Overrides;
        ops.externalInstance.invoke = &Invoke;
#if ROCKS_WITH_EDITOR_DATA
        ops.externalInstance.pressButton = &PressButton;
#endif
        if (auto ticks = ResolveTickDefaults(record, bytecode, entry, className, reason); !ticks) {
            runtime.session_.ReleaseInitialValues(record.initial);
            return ticks;
        }

        ops.externalInstance.tickDefaults = record.tickDefaults;
        if (stage != nullptr) {
            return Stage(runtime, *stage, Move(made.Value()), schema, ops, reason);
        }

        if (runtime.joining_) {
            return JoinClass(runtime, Move(made.Value()), className, reason);
        }

        // 공유 클래스 번호(16장 20.3절 g2-D3)와 이 runtime의 번호 표 자리를 등록 앞에서 잡는다.
        if (auto shared = ReserveShared(runtime, record); !shared) {
            runtime.session_.ReleaseInitialValues(record.initial);
            return shared;
        }

        auto registered = types.Register(schema, Move(ops));
        if (!registered) {
            runtime.share_->RemoveClass(record.shared);
            runtime.session_.ReleaseInitialValues(record.initial);
            AppendClassRefusal(reason, className, schema, registered.Error(), "it");
            return Result<void>::Failure(registered.Error());
        }

        record.token = registered.Value();
        record.registration = true;
        record.registered = true;
        if (auto pushed = runtime.classes_.TryPushBack(Move(made.Value())); !pushed) {
            static_cast<void>(types.Unregister(record.token));
            runtime.share_->RemoveClass(record.shared);
            runtime.session_.ReleaseInitialValues(record.initial);
            return pushed;
        }

        runtime.shared_[record.shared] = &record;
        return Result<void>::Success();
    }

    // 준비한 기록을 stage에 넣는다(b-D4): 지금 기록이 있으면 그 공유 번호와 지금 revision
    // lease·등록 보유 기록(32.22절 b5-D4)을, 없으면 새 공유 번호를 잡는다. 합류 모듈(b5-D3)은
    // lease를 쥐지 않고 새 클래스면 lead가 잡은 공유 번호를 쓴다.
    static Result<void> Stage(ScriptRuntime& runtime, ScriptRevisionStage& stage,
                              UniquePtr<ScriptClassRecord> made, const TypeSchema& schema,
                              const RuntimeTypeOps& ops, StringBuilderBase& reason) noexcept {
        if (auto reserved = stage.classes.TryReserve(stage.classes.Size() + 1); !reserved) {
            return reserved;
        }

        ScriptStagedClass staged;
        ScriptClassRecord& record = *made;
        staged.joined = stage.Joins(record.module);
        for (const UniquePtr<ScriptClassRecord>& other : runtime.classes_) {
            if (other->id == record.id && other->registered) {
                staged.previous = other.Get();
            }
        }

        if (staged.previous != nullptr) {
            if (!staged.joined) {
                if (!runtime.FindHolder(record.id, ScriptHolderKind::Class, staged.holder)) {
                    reason.AppendFormat("Sparks class '{}': no runtime holds its type registration",
                                        record.name.View());
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }

                auto lease = runtime.types_->Acquire(record.id);
                if (!lease) {
                    return Result<void>::Failure(lease.Error());
                }

                staged.previousLease = Move(lease.Value());
            }

            record.share = staged.previous->share;
            record.shared = staged.previous->shared;
        } else if (staged.joined) {
            const uint32 shared = runtime.share_->FindClass(record.id);
            if (shared == NoScriptSharedClass) {
                reason.AppendFormat("Sparks class '{}': the shared reload registered no such class",
                                    record.name.View());
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            record.share = runtime.share_;
            record.shared = shared;
            if (auto grown = GrowShared(runtime, shared); !grown) {
                return grown;
            }
        } else if (auto shared = ReserveShared(runtime, record); !shared) {
            return shared;
        }

        staged.schema = schema;
        staged.ops = ops;
        staged.record = Move(made);
        static_cast<void>(stage.classes.TryPushBack(Move(staged))); // 예약했다
        return Result<void>::Success();
    }

    // 합류한 클래스 기록을 둔다(16장 20.3절 g2-D4): 등록 runtime이 등록한 공유 클래스 번호를 쓰고
    // TypeRegistry 등록은 건너뛴다(캡처·필드·이벤트 기록은 이 runtime 것이다). 공유 클래스가
    // 없으면(같은 hash인데 클래스가 다르다 — 계약 위반) reason과 InvalidArgument다.
    static Result<void> JoinClass(ScriptRuntime& runtime, UniquePtr<ScriptClassRecord> made,
                                  StringView className, StringBuilderBase& reason) noexcept {
        ScriptClassRecord& record = *made;
        const uint32 shared = runtime.share_->FindClass(record.id);
        if (shared == NoScriptSharedClass) {
            runtime.session_.ReleaseInitialValues(record.initial);
            reason.AppendFormat("Sparks class '{}': the shared registration of its module has "
                                "no such class",
                                className);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        record.share = runtime.share_;
        record.shared = shared;
        if (auto grown = GrowShared(runtime, shared); !grown) {
            runtime.session_.ReleaseInitialValues(record.initial);
            return grown;
        }

        record.registered = true;
        if (auto pushed = runtime.classes_.TryPushBack(Move(made)); !pushed) {
            runtime.session_.ReleaseInitialValues(record.initial);
            return pushed;
        }

        runtime.shared_[shared] = &record;
        return Result<void>::Success();
    }

    // runtime 번호 표를 공유 클래스 번호 shared까지 늘린다(새 자리는 null). 실패는 할당 실패다.
    static Result<void> GrowShared(ScriptRuntime& runtime, uint32 shared) noexcept {
        const usize had = runtime.shared_.Size();
        if (had > shared) {
            return Result<void>::Success();
        }

        if (auto grown = runtime.shared_.TryResize(usize(shared) + 1); !grown) {
            return grown;
        }

        for (usize at = had; at < runtime.shared_.Size(); ++at) {
            runtime.shared_[at] = nullptr;
        }

        return Result<void>::Success();
    }

    // 클래스 기록의 공유 클래스 번호를 잡고 runtime 번호 표를 그 번호까지 늘린다(16장 20.3절
    // g2-D3). 실패는 할당 실패다(잡은 번호는 놓는다).
    static Result<void> ReserveShared(ScriptRuntime& runtime, ScriptClassRecord& record) noexcept {
        auto shared = runtime.share_->AddClass(record.id);
        if (!shared) {
            return Result<void>::Failure(shared.Error());
        }

        record.share = runtime.share_;
        record.shared = shared.Value();
        if (auto grown = GrowShared(runtime, record.shared); !grown) {
            runtime.share_->RemoveClass(record.shared);
            return grown;
        }

        return Result<void>::Success();
    }

    // StageScriptClass: 등록된 모듈의 클래스는 건너뛴 struct를 쓰지 않는다(쓰면 등록이 거부됐다) —
    // 빈 목록이다.
    static Result<void> StageClass(ScriptRuntime& runtime, const sparks::VmLinkedModule& linked,
                                   uint32 classIndex, ScriptRevisionStage& stage,
                                   StringBuilderBase& reason) noexcept {
        const Array<SkippedStruct> skipped(*runtime.allocator_);
        return Register(runtime, linked, classIndex, skipped, reason, &stage);
    }

    static void DiscardStaged(ScriptRuntime& runtime, ScriptStagedClass& staged) noexcept {
        // 합류의 새 클래스 공유 번호는 lead 것이다(lead가 놓는다 — 32.22절 b5-D3).
        if (staged.previous == nullptr && !staged.joined && staged.record &&
            staged.record->shared != NoScriptSharedClass) {
            runtime.share_->RemoveClass(staged.record->shared);
            staged.record->shared = NoScriptSharedClass;
        }
    }
};

void WarnUnstorableScriptField(ScriptRuntime& runtime, uint64 handle,
                               const ScriptClassRecord& record, const Guid& field) noexcept {
    ScriptClassOps::WarnUnstorable(runtime, handle, record, field);
}

Result<void> StageScriptClass(ScriptRuntime& runtime, const sparks::VmLinkedModule& linked,
                              uint32 classIndex, ScriptRevisionStage& stage,
                              StringBuilderBase& reason) noexcept {
    return ScriptClassOps::StageClass(runtime, linked, classIndex, stage, reason);
}

void DiscardStagedClass(ScriptRuntime& runtime, ScriptStagedClass& staged) noexcept {
    ScriptClassOps::DiscardStaged(runtime, staged);
}

void RelinkScriptOverrides(ScriptRuntime& runtime) noexcept {
    ScriptClassOps::RelinkOverrides(runtime);
}

Result<void> MatchScriptComponentDrafts(ScriptRuntime& runtime, ScriptClassRecord& record,
                                        StringBuilderBase& reason) noexcept {
    return ScriptClassOps::MatchDrafts(runtime, record, record.name.View(), reason);
}

Result<void> ScriptClassOrder(const sparks::BytecodeModule& bytecode, Array<uint32>& order,
                              StringBuilderBase& reason) noexcept {
    return ScriptClassOps::RegistrationOrder(bytecode, order, reason);
}

void ReleaseScriptStructSelfLeases(ScriptStructRecord& record) noexcept {
    ScriptClassOps::ReleaseSelfLeases(record);
}

Result<void> StageScriptValueTypes(ScriptRuntime& runtime, const sparks::VmLinkedModule& linked,
                                   StringBuilderBase& reason) noexcept {
    return ScriptClassOps::StageValueTypes(runtime, linked, reason);
}

void AcquireScriptStructSelfLeases(TypeRegistry& types, ScriptStructRecord& record) noexcept {
    ScriptClassOps::AcquireSelfLeases(types, record);
}

} // namespace detail

Result<void> ScriptRuntime::RegisterClasses(const sparks::VmLinkedModule& linked,
                                            StringBuilderBase& reason) noexcept {
    const usize first = classes_.Size();
    const usize firstEnum = enums_.Size();
    const usize firstStruct = structs_.Size();
    const sparks::BytecodeModule& bytecode = linked.Module();
    if (auto reserved = registeredModules_.TryReserve(registeredModules_.Size() + 1); !reserved) {
        return reserved;
    }

    // 공유 모듈 항목(16장 20.3절 g2-D4): 같은 경로를 다른 runtime이 넣었으면 합류한다(등록 서명이
    // 같아야 한다 — 본문만 다른 revision은 합류한다, 28장 32.4절 a-D3). 경로 없는 모듈은 공유하지
    // 않는다.
    detail::ScriptSharedModule* shared = nullptr;
    bool created = false;
    if (bytecode.path != sparks::NoBytecodeIndex) {
        const StringView path = bytecode.String(bytecode.path);
        shared = share_->FindModule(path);
        if (shared != nullptr) {
            Array<uint8> signature(*allocator_);
            if (auto signed_ = detail::RegistrationSignature(bytecode, signature); !signed_) {
                return signed_;
            }

            if (signature.Size() != shared->signature.Size() ||
                !platform::MemoryEquals(signature.Data(), shared->signature.Data(),
                                        signature.Size())) {
                reason.AppendFormat("Sparks module '{}': another runtime on the shared type "
                                    "registry loaded a build of it with other declarations or "
                                    "defaults",
                                    path);
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }

        if (shared == nullptr) {
            auto added = share_->AddModule(path, bytecode);
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            shared = added.Value();
            created = true;
        }
    }

    joining_ = shared != nullptr && !created;
    // 실패는 이 호출의 기록을 되돌리고 새로 만든 모듈 항목을 지운다.
    auto undo = [&](ErrorCode error) noexcept -> Result<void> {
        RollbackClasses(first);
        RollbackStructs(firstStruct);
        RollbackEnums(firstEnum);
        joining_ = false;
        if (created) {
            share_->RemoveModule(shared);
        }

        return Result<void>::Failure(error);
    };

    // 모듈이 선언한 Sparks enum이 먼저다(12절 EI2f8e2 — 클래스 필드가 의존으로 붙잡는다).
    if (auto enums = detail::ScriptClassOps::RegisterEnums(*this, linked, reason); !enums) {
        return undo(enums.Error());
    }

    // Sparks struct는 enum 뒤·클래스 앞이다(12절 EI2f8e3d — 멤버가 enum을, 필드가 struct를 쓴다).
    // 건너뛴 struct의 사유는 그것을 쓰는 필드의 거부 사유가 된다.
    Array<detail::SkippedStruct> skipped(*allocator_);
    if (auto structs = detail::ScriptClassOps::RegisterStructs(*this, linked, skipped, reason);
        !structs) {
        return undo(structs.Error());
    }

    // 의존 순서(08-EI2f9 f9-D8): 같은 모듈 기반(verifier가 앞에 둔다)과 소유 component 대상
    // 클래스가 먼저다. 소유 관계 순환은 모듈 거부다.
    Array<uint32> order(*allocator_);
    if (auto ordered = detail::ScriptClassOps::RegistrationOrder(bytecode, order, reason);
        !ordered) {
        return undo(ordered.Error());
    }

    for (const uint32 index : order) {
        if (auto registered =
                detail::ScriptClassOps::Register(*this, linked, index, skipped, reason);
            !registered) {
            return undo(registered.Error());
        }
    }

    // 레코드 대조(SR-D13): 등록한 클래스마다 탐침 객체로 본다 — 어긋나면 등록을 되돌린다. 합류는
    // 등록 runtime이 이미 보았다(같은 bytecode). reload의 추가 모듈은 탐침하지 않는다(29장 32.26절
    // b6-D2 — 탐침은 수집 전까지 instance로 남는다, 32.8절).
    probeHeld_ = false;
    for (usize at = first; at < classes_.Size() && !joining_ && !reloadRegistering_ &&
                           !groupRegistering_ && !probeHeld_;
         ++at) {
        if (auto probed = ProbeDefaults(*classes_[at], reason); !probed) {
            return undo(probed.Error());
        }
    }

    joining_ = false;
    RegisteredModule entry;
    entry.shared = shared;
    entry.classEnd = classes_.Size();
    entry.structEnd = structs_.Size();
    entry.enumEnd = enums_.Size();
    static_cast<void>(registeredModules_.TryPushBack(entry)); // 예약했다
    if (shared != nullptr) {
        ++shared->providers;
    }

    return Result<void>::Success();
}

Result<void> ScriptRuntime::ServiceClasses(Array<ScriptServiceClass>& out) const noexcept {
    for (const UniquePtr<sparks::VmLinkedModule>& linked : modules_) {
        const sparks::BytecodeModule& module = linked->Module();
        for (uint32 index = 0; index < module.classes.Size(); ++index) {
            if ((module.classes[index].flags & sparks::BytecodeClassService) == 0) {
                continue;
            }

            // 클래스 수는 작고 Initialize에서 한 번이라 기록을 훑는다.
            const detail::ScriptClassRecord* record = nullptr;
            for (const UniquePtr<detail::ScriptClassRecord>& candidate : classes_) {
                if (candidate->module == linked.Get() && candidate->classIndex == index &&
                    candidate->registered) {
                    record = candidate.Get();
                    break;
                }
            }

            if (record == nullptr) {
                continue;
            }

            ScriptServiceClass entry;
            entry.type = record->id;
            entry.name = record->name.View();
            entry.lifecycleHooks = record->lifecycleHooks;
            entry.tickDefaults = record->tickDefaults.set != 0;
            if (auto pushed = out.TryPushBack(entry); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
