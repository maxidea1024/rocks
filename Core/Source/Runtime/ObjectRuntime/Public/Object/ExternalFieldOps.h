#pragma once

#include <Object/ConstructionContext.h>
#include <Object/FunctionCall.h>
#include <Object/GeneratedFieldCodec.h>
#include <Object/GeneratedPathAccess.h>

// 객체 밖 필드(Docs/Design/ExternalFieldStorage.ko.md XF-D2)의 엔진 형식 상자 연산이다. host는 필드
// 형식 T마다 MakeExternalFieldOps<T, Target>()로 상자 형식 연산(slot)·상자 진입(enter)·값 codec
// (encodeValue·decodeValue)을 받고, 자기 저장소 연산(context·load·prepareStore·commitStore·
// discardStore)만 채운다. codec과 경로는 생성 코드와 같은 템플릿을 쓴다(wire가 객체 안 필드와
// 같다).
namespace rocks::detail {

// 상자 값(T)을 지금 위치의 필드 값으로 쓴다(생성 encode와 같은 wire).
template <class T>
Result<uint32> EncodeExternalValue(const RuntimeExternalFieldOps&, const void* box,
                                   ArchiveWriter& out, FieldEncodeContext& context) noexcept {
    if (!MatchesSchema<T>(context.Field())) {
        return Result<uint32>::Failure(ErrorCode::TypeMismatch);
    }

    return EncodeMemberValue(*static_cast<const T*>(box), out, context);
}

// 필드 값을 해석한다: construction·box가 null이면 1단계(값 없이 검증), 아니면 2단계(그 트랜잭션의
// owner 객체용 값을 box에 만든다 — 단일 값은 slot 변환이 트랜잭션 기준으로 검사한다).
template <class T>
Result<void> DecodeExternalValue(const RuntimeExternalFieldOps& self,
                                 ConstructionContext* construction, ObjectHandle owner, void* box,
                                 const FieldView& field, FieldDecodeContext& context) noexcept {
    if (!MatchesSchema<T>(context.Field())) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    T* target = static_cast<T*>(box);
    if constexpr (StaticArrayField<T>::Supported) {
        return DecodeStaticArrayField<T>(construction, owner, target, field, context);
    } else if constexpr (ArrayField<T>::Supported) {
        return DecodeArrayField(construction, owner, target, field, context);
    } else if constexpr (OptionalField<T>::Supported) {
        return DecodeOptionalField(construction, owner, target, field, context);
    } else if constexpr (MapField<T>::Supported) {
        return DecodeMapField(construction, owner, target, field, context);
    } else if constexpr (InstancedStructField<T>::Supported) {
        return DecodeInstancedStructField(construction, owner, target, field, context);
    } else if constexpr (ReflectedStructField<T>::Supported) {
        if (!MatchesStructView<T>(context)) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        return DecodeStructField(context.Current()->structure, construction, owner, target, field,
                                 context);
    } else {
        FieldValue value(context.Scratch());
        FieldValue* apply =
            target != nullptr || ReflectedEnumField<T>::Supported ? &value : nullptr;
        if (auto parsed = ParseFieldValue(field, context, StaticReferenceNative<T>(), apply);
            !parsed) {
            return parsed;
        }

        // 1단계는 등록 enum 스키마로 판정하므로 정적 enum으로도 확인한다(생성 decode와 같다).
        if constexpr (ReflectedEnumField<T>::Supported) {
            if (!GeneratedType<T>::IsDeclared(value.signedInteger)) {
                return Result<void>::Failure(ErrorCode::CorruptData);
            }
        }

        if (target == nullptr) {
            return Result<void>::Success();
        }

        const RuntimeParameterOps& slot = *self.slot;
        if (slot.writeStaged != nullptr) {
            return slot.writeStaged(*construction, target, value, construction->ObjectAllocator());
        }

        return slot.write(construction->Registry(), construction->Access(), target, value,
                          construction->ObjectAllocator());
    }
}

// 엔진 형식 T(Target은 필드의 대상 종류 — 배열이면 원소, struct·enum이면 그 종류, 단일 값이면 값
// 종류)의 상자 연산이다. 저장소 연산(context·load·prepareStore·commitStore·discardStore)은
// 호출자가 채운다. slot은 T마다 정적 표다(수명 — 프로그램 끝까지).
//
// 사용 예(host가 Vector3 필드를 낸다):
//   RuntimeExternalFieldOps ops = detail::MakeExternalFieldOps<Vector3, ValueKind::Struct>();
//   ops.context = &fieldDescriptor;
//   ops.load = &LoadVector3;
//   ops.prepareStore = &PrepareVector3;
//   ops.commitStore = &CommitVector3;
//   ops.discardStore = &DiscardVector3;
template <class T, ValueKind Target>
RuntimeExternalFieldOps MakeExternalFieldOps() noexcept {
    static const RuntimeParameterOps slot = ParameterOpsOf<T>();
    RuntimeExternalFieldOps ops;
    ops.slot = &slot;
    ops.enter = &PathEnterDetached<Target, T>;
    ops.encodeValue = &EncodeExternalValue<T>;
    ops.decodeValue = &DecodeExternalValue<T>;
    return ops;
}

// ---- 형식 지움 단일 값 상자(Docs/Design/ExternalFieldStorage.ko.md XF-D15) ----

// FieldValue가 상자인 함수표다(C++ 형식 없이 런타임 TypeId로만 아는 단일 값 — enum과 그 Optional).
// 상자 값은 소유 저장소가 없는 종류(Bool·정수·실수·Enum)이고 복사·교환은 그 값 칸만 옮긴다(할당
// 없음, String·Text 칸은 건드리지 않는다). codec은 범용 단일 값 wire(EncodeFieldWire·
// ParseFieldValue — 생성 codec과 같은 wire)이고, 경로 진입은 한 단계짜리 형식 지움 진입이다.
// optional은 필드가 Optional<내부>인지다. host는
// context·load·prepareStore·commitStore·discardStore만 채우고 함수표 valueNativeType에
// ErasedValueNativeType()을 둔다. 불변식: 상자 FieldValue의 kind·type(enum ID)은 host load가 늘
// 채운다(Optional unset이어도 type은 그 enum ID — unset의 값 칸은 0). 형식 지움 진입은 상자 자신의
// kind·type을 대상 기준으로 삼으므로, 채우지 않은 상자(kind Opaque)로 진입하면
// StaticTypeMismatch다.
//
// 사용 예(host가 엔진 enum 필드를 낸다):
//   RuntimeExternalFieldOps ops = detail::MakeErasedExternalFieldOps(false);
//   ops.context = &fieldDescriptor;
//   ops.load = &LoadEnum;   // 상자 FieldValue에 kind Enum·type·signedInteger를 채운다
//   ...
//   fieldOps.valueNativeType = detail::ErasedValueNativeType();
ROCKS_OBJECTRUNTIME_API RuntimeExternalFieldOps MakeErasedExternalFieldOps(bool optional) noexcept;

// 형식 지움 상자의 경로 진입이다(분리된 상자 위 경로 — 첫 단계는 상자에 담은 필드 자신, 한 단계만).
// 끝 단계의 Read·Write·Detach·Attach만 받고 그 밖은 NotStruct·InvalidArgument다.
ROCKS_OBJECTRUNTIME_API Result<void> PathEnterErasedValue(PathCursor& cursor, void* value) noexcept;
ROCKS_OBJECTRUNTIME_API Result<void> PathEnterErasedOptional(PathCursor& cursor,
                                                             void* value) noexcept;

// ---- 형식 지움 struct 상자(Docs/Design/ExternalFieldStorage.ko.md XF-D16) ----

// struct 레코드(structType — TypeKind::Struct lease)의 RuntimeStructOps로 상자 값 연산 out을
// 채운다(크기·정렬·native 키·생성·소멸·복사·교환·validateTree). out의 포인터는 그 레코드를
// 가리키므로 호출자는 lease를 out보다 오래 쥔다.
ROCKS_OBJECTRUNTIME_API void StructValueOps(const TypeLease& structType,
                                            RuntimeValueOps& out) noexcept;

// 상자가 그 struct의 C++ 값인 함수표다(C++ 형식 없이 런타임 TypeId로만 아는 엔진 struct). slot은
// 호출자가 소유한다({&StructValueOps로 채운 값 연산, read·write null} — aggregate라 값 변환이
// 없다). codec은 지금 위치 프레임의 struct view(필드 스키마)와 상자 native 키를 대조한 뒤
// EncodeStructRecord·DecodeStructField(생성 codec과 같다), 경로 진입은 PathEnterErasedStruct다.
// host는 context·load·prepareStore·commitStore·discardStore만 채우고 함수표 valueNativeType에 그
// struct 레코드의 native 키를 둔다(일반 struct 대조를 그대로 지난다).
//
// 사용 예:
//   detail::StructValueOps(structLease, record.valueOps);
//   record.slot = RuntimeParameterOps{&record.valueOps};
//   RuntimeExternalFieldOps ops = detail::MakeErasedStructExternalFieldOps(record.slot);
//   ops.context = &record;   // load·prepareStore·commitStore·discardStore를 채운다
ROCKS_OBJECTRUNTIME_API RuntimeExternalFieldOps
MakeErasedStructExternalFieldOps(const RuntimeParameterOps& slot) noexcept;

// 형식 지움 struct 상자의 경로 진입이다(첫 단계는 상자에 담은 필드 자신): 끝이 아니면 대상 struct로
// 내려가 멤버 thunk를 부르고, 끝 단계 통째 읽기·쓰기는 AggregateValue, 끝 단계 Detach·Attach는
// 분리 상자 루트의 값 연산으로 한다.
ROCKS_OBJECTRUNTIME_API Result<void> PathEnterErasedStruct(PathCursor& cursor,
                                                           void* value) noexcept;

// ---- 형식 지움 Optional<struct> 상자(Docs/Design/ExternalFieldStorage.ko.md XF-D17) ----

// C++ 형식 없이 런타임 TypeId로만 아는 struct S의 Optional<S> 값이다. RuntimeValueOps는 문맥을 받지
// 않으므로 상자가 내부 struct 값 연산(inner — StructValueOps로 만든 것)을 스스로 쥔다. 값은
// 생성 allocator로 할당한다(소멸·교환이 그 allocator와 함께 다닌다). 불변식: inner는 host load(없음
// 일 때도)와 decode 2단계가 채우고, 복사는 원본의 것을 옮긴다 — 채우지 않은 상자의 Emplace는
// InvalidArgument다. decode 1단계 관찰 자리의 상자(ObservationScratch 값)는 교환·Attach에 쓰지
// 않는다. 소유 스레드 전용이다.
//
// 사용 예(host load):
//   auto& box = *static_cast<detail::ErasedOptionalStruct*>(boxValue);
//   box.SetInner(record.structValueOps);
//   if (present) { auto made = box.Emplace(); /* made.Value()에 멤버를 쓴다 */ } else {
//   box.Reset(); }
class ROCKS_OBJECTRUNTIME_API ErasedOptionalStruct {
public:
    explicit ErasedOptionalStruct(Allocator& allocator) noexcept : allocator_(&allocator) {
    }

    ~ErasedOptionalStruct() {
        Reset();
    }

    ErasedOptionalStruct(const ErasedOptionalStruct&) = delete;
    ErasedOptionalStruct& operator=(const ErasedOptionalStruct&) = delete;

    bool HasValue() const noexcept {
        return value_ != nullptr;
    }

    // 있으면 내부 struct 값, 없으면 null이다.
    void* Value() const noexcept {
        return value_;
    }

    const RuntimeValueOps* Inner() const noexcept {
        return inner_;
    }

    Allocator& GetAllocator() const noexcept {
        return *allocator_;
    }

    // 내부 값 연산을 정한다(값이 있으면 같은 연산이어야 한다 — 다르면 먼저 Reset).
    void SetInner(const RuntimeValueOps& inner) noexcept;

    // 값이 없으면 기본 값을 만든다(있으면 그대로). inner가 없으면 InvalidArgument, 할당 실패는
    // OutOfMemory다. 값 주소를 돌려준다.
    Result<void*> Emplace() noexcept;

    // 값을 소멸·반환한다(없으면 아무것도 하지 않는다).
    void Reset() noexcept;

    // 세 칸(inner·값·allocator)을 맞바꾼다(할당 없음).
    void Swap(ErasedOptionalStruct& other) noexcept;

private:
    const RuntimeValueOps* inner_ = nullptr;
    void* value_ = nullptr;
    Allocator* allocator_;
};

// 상자가 ErasedOptionalStruct인 함수표다(생성 Optional<값 struct>와 같은 wire·경로). slot은 호출자
// 소유({&ErasedOptionalStructValueOps(), read·write null}), inner는 내부 struct 값 연산(호출자가
// struct lease와 함께 함수표보다 오래 쥔다 — 함수표 inner 칸에 실린다). host는 context·load·
// prepareStore·commitStore·discardStore를 채우고 함수표 valueNativeType에 내부 struct 레코드의
// native 키를 둔다.
ROCKS_OBJECTRUNTIME_API RuntimeExternalFieldOps MakeErasedOptionalStructExternalFieldOps(
    const RuntimeParameterOps& slot, const RuntimeValueOps& inner) noexcept;

// ErasedOptionalStruct 상자의 값 연산이다(모든 S가 공유 — 생성·소멸·복사·교환·validateTree).
ROCKS_OBJECTRUNTIME_API const RuntimeValueOps& ErasedOptionalStructValueOps() noexcept;

// 형식 지움 Optional<struct> 상자의 경로 진입이다(생성 PathOptionalStruct와 같은 모양).
ROCKS_OBJECTRUNTIME_API Result<void> PathEnterErasedOptionalStruct(PathCursor& cursor,
                                                                   void* value) noexcept;

// ---- 형식 지움 배열 상자(Docs/Design/ExternalFieldStorage.ko.md XF-D18 — XF8) ----

// C++ 형식 없이 런타임 TypeId로만 아는 원소(엔진 enum — enumerator 값 int64 하나, 엔진 struct —
// inner 값 연산)의 Array 값이다. RuntimeValueOps는 문맥을 받지 않으므로 상자가 원소 형식을 쥔다
// (XF-D17과 같다 — 불변식: host load·decode 2단계가 원소 형식을 채운다, 복사는 원본의 것을 옮긴다).
// struct 원소는 생성·교환(inner swap)만으로 옮긴다(memcpy하지 않는다 — 원소 안 String의 자리).
// 소유 스레드 전용이다.
class ROCKS_OBJECTRUNTIME_API ErasedArray {
public:
    explicit ErasedArray(Allocator& allocator) noexcept : allocator_(&allocator) {
    }

    ~ErasedArray() {
        Release();
    }

    ErasedArray(const ErasedArray&) = delete;
    ErasedArray& operator=(const ErasedArray&) = delete;

    // 원소 형식을 정한다(원소가 있고 형식이 다르면 먼저 비운다).
    void SetEnumElements(TypeId enumeration) noexcept;
    void SetStructElements(const RuntimeValueOps& inner) noexcept;

    bool HasElementType() const noexcept {
        return isStruct_ ? inner_ != nullptr : enumeration_ != TypeId{};
    }

    bool IsStruct() const noexcept {
        return isStruct_;
    }

    TypeId EnumType() const noexcept {
        return enumeration_;
    }

    const RuntimeValueOps* Inner() const noexcept {
        return inner_;
    }

    usize Size() const noexcept {
        return count_;
    }

    usize Capacity() const noexcept {
        return capacity_;
    }

    Allocator& GetAllocator() const noexcept {
        return *allocator_;
    }

    // struct 원소의 주소다(index < Size).
    void* StructAt(usize index) const noexcept;

    // enum 원소의 enumerator 값이다(index < Size).
    int64 EnumAt(usize index) const noexcept;
    void SetEnumAt(usize index, int64 value) noexcept;

    // 용량을 늘린다(줄이지 않는다). 원소 형식이 없으면 InvalidArgument, 할당 실패는 OutOfMemory.
    Result<void> Reserve(usize capacity) noexcept;

    // 끝에 기본 원소(struct 기본 값·enum 0)를 넣는다(용량이 모자라면 늘린다).
    Result<void> AppendDefault() noexcept;

    // index 위치에 기본 원소를 넣는다(용량 안이어야 한다 — 아니면 InvalidArgument, 뒤 원소는
    // 교환으로 민다).
    Result<void> InsertDefaultWithinCapacity(usize index) noexcept;

    // index 원소를 지운다(뒤 원소를 교환으로 당긴 뒤 끝을 소멸한다).
    void RemoveAt(usize index) noexcept;

    // 원소를 모두 소멸하고 저장소를 반환한다(원소 형식은 둔다).
    void Release() noexcept;

    // 원소 형식·저장소·allocator를 맞바꾼다(할당 없음).
    void Swap(ErasedArray& other) noexcept;

private:
    usize Stride() const noexcept;

    bool isStruct_ = false;
    TypeId enumeration_{};
    const RuntimeValueOps* inner_ = nullptr;
    uint8* data_ = nullptr;
    usize count_ = 0;
    usize capacity_ = 0;
    Allocator* allocator_;
};

// ErasedArray 상자의 값 연산이다(모든 원소 형식이 공유 — 생성·소멸·복사(새 배열에 만든 뒤 교환 —
// 강한 보장)·교환·validateTree(struct 원소)).
ROCKS_OBJECTRUNTIME_API const RuntimeValueOps& ErasedArrayValueOps() noexcept;

// ErasedArray 상자의 native 키다.
ROCKS_OBJECTRUNTIME_API const void* ErasedArrayNativeType() noexcept;

// 상자가 ErasedArray인 함수표다(생성 Array<E>와 같은 wire·경로 — enum 원소는 ValueArray, struct
// 원소는 RecordList). slot은 호출자 소유({&ErasedArrayValueOps(), read·write null}). struct 원소면
// inner(struct 값 연산 — 함수표 inner 칸)를 주고, enum 원소면 null이다(원소 enum ID는 필드
// 스키마 element.type). host는 context·load·prepareStore·commitStore·discardStore를 채우고 함수표
// valueNativeType에 struct 원소면 그 레코드 native 키, enum 원소면 ErasedValueNativeType()을 둔다.
ROCKS_OBJECTRUNTIME_API RuntimeExternalFieldOps MakeErasedArrayExternalFieldOps(
    const RuntimeParameterOps& slot, const RuntimeValueOps* inner) noexcept;

// 형식 지움 배열 상자의 경로 진입이다(생성 PathContainer와 같은 연산).
ROCKS_OBJECTRUNTIME_API Result<void> PathEnterErasedArray(PathCursor& cursor, void* value) noexcept;

} // namespace rocks::detail
