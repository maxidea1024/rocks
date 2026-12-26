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
    ops.member = &ClassMemberValueOps<T>();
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
// 함수표 ops의 값 연산 부분이다(등록 전 자기 참조 struct — ExternalFieldStorage XF-D27 — 처럼
// lease가 아직 없을 때).
ROCKS_OBJECTRUNTIME_API void StructValueOps(const RuntimeStructOps& ops,
                                            RuntimeValueOps& out) noexcept;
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

    // enum 원소가 든 int64 자리다(index < Size — struct 원소 배열이면 부르지 않는다). 값 자리
    // 풀기가 원소 주소로 쓴다(Object/ValueSlotAccess.h EnumElementSlotAccess로 읽고 쓴다).
    int64* EnumCellAt(usize index) const noexcept;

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

// ---- 형식 지움 Set·Map 상자(Docs/Design/ExternalFieldStorage.ko.md 19절 XF-D20 — XF9) ----

// 형식 지움 Set 원소·Map 키·Map 값 하나의 칸이다. 종류는 칸에 없고 상자(ErasedMapShape)가 쥔다.
// 칸 정규형(같음·해시가 기대는 값 — 깨지면 같은 키가 둘로 들어간다):
//   - 부호 있는 정수·enum(enumerator 값): bits = int64로 부호 확장한 비트
//   - 부호 없는 정수·bool: bits = 0 확장, 실수: 그 폭의 bit 패턴(float32는 32비트)
//   - String: text, Soft: guid = asset, text = 객체 경로
//   - weak 객체: guid = handle(high = registry, low = slot << 32 | generation)
//   - struct(Map 값): structure = inner로 만든 상자 allocator 저장소
//   - Text(Map 값 — ExternalFieldStorage 28절 XF9b): localized(노드는 문구 allocator, 사본은 Clone)
// 쓰지 않는 칸은 0·빈 값이다. 옮김은 칸 교환이고(할당 없음) 소멸은 struct면 inner->destroy 뒤
// 저장소를 반환한다(text의 allocator — 상자 allocator). 그래서 이동은 같은 allocator의 칸끼리만
// 한다(한 상자 안 칸끼리 — 상자 사이는 ErasedMap::Swap과 복사뿐이다).
class ROCKS_OBJECTRUNTIME_API ErasedSlot {
public:
    explicit ErasedSlot(Allocator& allocator) noexcept : text(allocator) {
    }

    ErasedSlot(ErasedSlot&& other) noexcept;
    ErasedSlot& operator=(ErasedSlot&& other) noexcept;
    ErasedSlot(const ErasedSlot&) = delete;
    ErasedSlot& operator=(const ErasedSlot&) = delete;

    ~ErasedSlot() {
        ReleaseStructure();
    }

    // struct 값을 소멸·반환한다(없으면 아무것도 하지 않는다).
    void ReleaseStructure() noexcept;

    uint64 bits = 0;
    Guid guid{};
    String text;
    // Map 값 Text다(키·Set 원소는 Text가 아니라 해시·같음이 보지 않는다).
    Text localized;
    void* structure = nullptr;
    const RuntimeValueOps* inner = nullptr;
};

// 칸의 할당 없는 조회 값이다(키 같음은 bits·guid·text — 생성 String 키의 StringView 조회와 같다).
struct ErasedSlotView {
    uint64 bits = 0;
    Guid guid{};
    StringView text;
};

// ErasedSlot 키의 seed 해시·같음이다(ErasedSlotView 이질 조회도 같은 값).
struct ROCKS_OBJECTRUNTIME_API ErasedSlotHash : SeededHashBase {
    using SeededHashBase::SeededHashBase;

    ErasedSlotHash() noexcept = default;

    uint64 operator()(const ErasedSlot& slot) const noexcept {
        return Of(slot.bits, slot.guid, slot.text.View());
    }

    uint64 operator()(const ErasedSlotView& view) const noexcept {
        return Of(view.bits, view.guid, view.text);
    }

private:
    uint64 Of(uint64 bits, const Guid& guid, StringView text) const noexcept;
};

struct ErasedSlotEqual {
    bool operator()(const ErasedSlot& left, const ErasedSlot& right) const noexcept {
        return left.bits == right.bits && left.guid == right.guid &&
               left.text.View() == right.text.View();
    }

    bool operator()(const ErasedSlot& left, const ErasedSlotView& right) const noexcept {
        return left.bits == right.bits && left.guid == right.guid && left.text.View() == right.text;
    }
};

// 형식 지움 Set·Map 상자의 형식이다(Set은 값 칸이 없다). key는 Set 원소·Map 키 형식(enum이면 type이
// enum ID), value는 Map 값 형식, valueInner는 struct 값의 값 연산이다.
struct ErasedMapShape {
    bool set = false;
    ValueType key{};
    ValueType value{};
    const RuntimeValueOps* valueInner = nullptr;
};

// 형식 지움 Set·Map 상자다(XF-D20): Core OrderedMap·OrderedSet을 재사용해 해시 색인·넣은 순서·
// 예약(PrepareReserve·CommitReserve)·순회 보호를 생성 컨테이너와 같은 구현으로 얻는다. 형식은
// 상자가 쥔다(불변식: host load·decode 2단계가 채운다 — XF8과 같다). 소유 스레드 전용이다.
class ROCKS_OBJECTRUNTIME_API ErasedMap {
public:
    using Entries = OrderedMap<ErasedSlot, ErasedSlot, ErasedSlotHash, ErasedSlotEqual>;
    using Elements = OrderedSet<ErasedSlot, ErasedSlotHash, ErasedSlotEqual>;

    explicit ErasedMap(Allocator& allocator) noexcept
        : entries_(allocator), elements_(allocator), allocator_(&allocator) {
    }

    ErasedMap(const ErasedMap&) = delete;
    ErasedMap& operator=(const ErasedMap&) = delete;

    // 형식을 정한다(항목이 있고 형식이 다르면 먼저 비운다).
    void SetShape(const ErasedMapShape& shape) noexcept;

    const ErasedMapShape& Shape() const noexcept {
        return shape_;
    }

    bool HasShape() const noexcept {
        return shape_.key.kind != ValueKind::Opaque &&
               (shape_.set || shape_.value.kind != ValueKind::Opaque);
    }

    bool IsSet() const noexcept {
        return shape_.set;
    }

    Entries& Map() noexcept {
        return entries_;
    }

    const Entries& Map() const noexcept {
        return entries_;
    }

    Elements& Set() noexcept {
        return elements_;
    }

    const Elements& Set() const noexcept {
        return elements_;
    }

    usize Count() const noexcept {
        return shape_.set ? elements_.Count() : entries_.Count();
    }

    Allocator& GetAllocator() const noexcept {
        return *allocator_;
    }

    // 상자 allocator의 빈 칸이다.
    ErasedSlot MakeSlot() const noexcept {
        return ErasedSlot(*allocator_);
    }

    // 항목을 모두 소멸한다(형식은 둔다).
    void Clear() noexcept;

    // 형식·항목·allocator를 맞바꾼다(할당 없음).
    void Swap(ErasedMap& other) noexcept;

private:
    ErasedMapShape shape_{};
    Entries entries_;
    Elements elements_;
    Allocator* allocator_;
};

// 칸 변환이다(경로·codec과 같은 정규형 — host load·prepare가 쓴다). AssignErasedSlot은 kind 값
// value(FieldValue 칸 — String·Soft 경로는 slot의 allocator로 복사, OutOfMemory)를 slot에 두고,
// CopyErasedSlotValue는 slot을 type의 FieldValue로 out(그 allocator로 텍스트 복사)에 담고,
// MakeErasedStructSlot은 inner 기본 값 저장소를 allocator로 만들어 slot에 둔다(OutOfMemory).
ROCKS_OBJECTRUNTIME_API Result<void> AssignErasedSlot(ValueKind kind, const FieldValue& value,
                                                      ErasedSlot& slot) noexcept;
ROCKS_OBJECTRUNTIME_API Result<void>
CopyErasedSlotValue(const ValueType& type, const ErasedSlot& slot, FieldValue& out) noexcept;
ROCKS_OBJECTRUNTIME_API Result<void>
MakeErasedStructSlot(const RuntimeValueOps& inner, Allocator& allocator, ErasedSlot& slot) noexcept;

// 필드 스키마(Set·Map)의 상자 형식이다(inner는 struct 값의 값 연산 — 아니면 무시).
ROCKS_OBJECTRUNTIME_API ErasedMapShape ErasedMapShapeOf(const FieldSchema& field,
                                                        const RuntimeValueOps* inner) noexcept;

// ErasedMap 상자의 값 연산이다(모든 형식이 공유 — 생성·소멸·복사(대상 allocator의 새 상자 뒤 교환
// — 강한 보장)·교환·validateTree(struct 값)).
ROCKS_OBJECTRUNTIME_API const RuntimeValueOps& ErasedMapValueOps() noexcept;

// ErasedMap 상자의 native 키다.
ROCKS_OBJECTRUNTIME_API const void* ErasedMapNativeType() noexcept;

// 상자가 ErasedMap인 함수표다(생성 OrderedMap<K, V>·OrderedSet<T>와 같은 wire·경로). slot은 호출자
// 소유({&ErasedMapValueOps(), read·write null}). struct 값이면 inner(값 struct 값 연산 — 함수표
// inner 칸)를 주고 그 밖은 null이다(키·값 enum ID는 필드 스키마 key·element.type). host는 context·
// load·prepareStore·commitStore·discardStore를 채우고 함수표 표지를 둔다: 키(Set 원소) enum이면
// keyNativeType(Set은 valueNativeType)에 ErasedValueNativeType(), Map 값 enum이면 valueNativeType에
// ErasedValueNativeType(), Map 값 struct면 valueNativeType에 그 레코드 native 키.
ROCKS_OBJECTRUNTIME_API RuntimeExternalFieldOps MakeErasedMapExternalFieldOps(
    const RuntimeParameterOps& slot, const RuntimeValueOps* inner) noexcept;

// 형식 지움 Set·Map 상자의 경로 진입이다(생성 PathKeyedContainer와 같은 연산).
ROCKS_OBJECTRUNTIME_API Result<void> PathEnterErasedMap(PathCursor& cursor, void* value) noexcept;

// 칸 공용 연산(XF9 — 런타임 struct XF10a도 쓴다): 칸을 type의 wire 입력(value·text — 할당 없음)으로
// 옮기기, 칸 깊은 복사(to의 allocator — struct 칸은 inner copy, OutOfMemory), 경로 끝 단일 값 칸의
// 읽기·쓰기(생성 PathValue와 같은 규칙).
ROCKS_OBJECTRUNTIME_API void ErasedSlotWireValue(const ValueType& type, const ErasedSlot& slot,
                                                 FieldValue& value, StringView& text) noexcept;
ROCKS_OBJECTRUNTIME_API Result<void> CopyErasedSlot(const ErasedSlot& from,
                                                    ErasedSlot& to) noexcept;
ROCKS_OBJECTRUNTIME_API Result<void> PathErasedSlotValue(PathCursor& cursor, const ValueType& type,
                                                         ErasedSlot& slot) noexcept;

// 칸 자체가 상자인 값 연산이다(XF-D26 — 런타임 struct 단일 값 멤버의 분리 상자: 생성 = 빈 칸,
// 복사 = 대상 allocator의 새 칸 뒤 교환, 교환 = 칸 이동 대입). 칸에는 형식이 없으므로 분리 상자
// 진입(PathEnterErasedSlot)은 지금 프레임의 필드(상자가 담은 멤버 스키마)로 형식을 읽는다.
ROCKS_OBJECTRUNTIME_API const RuntimeValueOps& ErasedSlotValueOps() noexcept;
ROCKS_OBJECTRUNTIME_API Result<void> PathEnterErasedSlot(PathCursor& cursor, void* value) noexcept;

// ---- 런타임 struct(Docs/Design/ExternalFieldStorage.ko.md 21절 XF10 — XF10a·24절 XF10b) ----

// 런타임 struct 멤버 하나다: 안정 ID, 형식(단일 값 — 정수·실수·bool·String·Soft·weak·enum — 또는
// struct), struct 멤버의 값 연산(inner — 런타임·엔진 struct, 수학 미러 포함 — 그 밖은 null).
//
// 컨테이너·Optional 멤버(XF10b — Docs/Design/ExternalFieldStorage.ko.md XF-D24)는 box에 객체 밖
// 필드와 같은 상자 함수표를 준다(slot->value 값 연산·encodeValue·decodeValue·enter·inner — context·
// load·store 칸은 멤버에서 부르지 않는다). 칸 structure가 상자 값, 칸 inner가 상자 값 연산이다.
// valueNativeType·keyNativeType은 멤버 함수표 칸(객체 밖 필드 함수표와 같은 값)이다. shapeBox는
// 형식 지움 상자(XF5·XF7·XF8·XF9 — 상자가 원소·내부 형식을 쥔다)의 형식을 채우는 함수다(Assign이
// 기본 이미지 상자에 부른다 — 값은 기본 이미지의 복사라 형식을 물려받는다, 생성 템플릿 상자는
// null). box와 inner는 함께 쓰지 않는다. 함수표·값 연산은 호출자가 배치보다 오래 쥔다.
struct ErasedStructMember {
    Guid id{};
    ValueType type{};
    const RuntimeValueOps* inner = nullptr;
    const RuntimeExternalFieldOps* box = nullptr;
    const void* valueNativeType = nullptr;
    const void* keyNativeType = nullptr;
    void (*shapeBox)(const ErasedStructMember& member, void* box) noexcept = nullptr;
    // 멤버가 담은 생성(C++) struct의 정적 깊이다(struct 멤버·struct 원소 — 런타임 struct 내용은
    // 데이터를 따라 센다, 그 밖은 0). 데이터 깊이 불변식(XF-D31)이 쓴다.
    uint32 depth = 0;
};

// 런타임 struct의 배치다(XF-D21·XF-D23): 멤버 목록과 기본 이미지(멤버 칸 한 벌 — 등록하는 쪽이
// 채운다, 기본 생성이 복사한다). 값은 머리에 이 배치의 주소를, 그 뒤에 멤버 칸(ErasedSlot)을 둔다.
// 등록된 동안 살아 있어야 한다(등록하는 쪽 소유 — 주소가 native 키 후보다). 소유 스레드 전용.
class ROCKS_OBJECTRUNTIME_API ErasedStructLayout {
public:
    static constexpr usize NoMember = NumericLimits<usize>::Max();

    explicit ErasedStructLayout(Allocator& allocator) noexcept
        : members_(allocator), defaults_(allocator), allocator_(&allocator) {
    }

    ErasedStructLayout(const ErasedStructLayout&) = delete;
    ErasedStructLayout& operator=(const ErasedStructLayout&) = delete;

    // 멤버를 정하고 기본 이미지를 0 값 칸으로 만든다(struct 멤버는 inner 기본 값, 상자 멤버는 상자
    // 기본 값 + shapeBox — OutOfMemory). box와 inner를 함께 준 멤버, slot·값 연산·enter·codec이
    // 없는 상자 함수표는 InvalidArgument다. 실패하면 배치는 반쯤 채워져 쓸 수 없다(다시
    // Assign하거나 버린다).
    Result<void> Assign(Span<const ErasedStructMember> members) noexcept;

    usize MemberCount() const noexcept {
        return members_.Size();
    }

    const ErasedStructMember& Member(usize index) const noexcept {
        return members_[index];
    }

    // id 멤버의 번호다(없으면 NoMember).
    usize IndexOf(const Guid& id) const noexcept;

    // 기본 이미지의 index 멤버 칸이다(등록 전에 채운다 — 정규형은 AssignErasedSlot).
    ErasedSlot& DefaultSlot(usize index) noexcept {
        return defaults_[index];
    }

    const ErasedSlot& DefaultSlot(usize index) const noexcept {
        return defaults_[index];
    }

    // 값 한 개의 byte 수·정렬이다(머리 + 멤버 칸 — RuntimeStructOps size·alignment).
    usize ValueSize() const noexcept;
    static usize ValueAlignment() noexcept;

    Allocator& GetAllocator() const noexcept {
        return *allocator_;
    }

private:
    Array<ErasedStructMember> members_;
    Array<ErasedSlot> defaults_;
    Allocator* allocator_;
};

// 런타임 struct 값의 멤버 칸(머리 뒤)과 배치다.
ROCKS_OBJECTRUNTIME_API ErasedSlot* ErasedStructSlots(void* value) noexcept;
ROCKS_OBJECTRUNTIME_API const ErasedSlot* ErasedStructSlots(const void* value) noexcept;
ROCKS_OBJECTRUNTIME_API const ErasedStructLayout* ErasedStructLayoutOf(const void* value) noexcept;
// 값 없이 struct 함수표에서 찾은 배치다(런타임 struct가 아니면 nullptr). 함수표를 가진 등록이
// 살아 있는 동안 유효하다.
ROCKS_OBJECTRUNTIME_API const ErasedStructLayout*
RuntimeStructLayoutOf(const RuntimeStructOps& ops) noexcept;

// kind 자리(필드·멤버의 값 종류)에 놓인 ops 형식 값 value의 struct 데이터 깊이다
// (ExternalFieldStorage XF-D31): 런타임 struct 값과 런타임 struct를 담은 형식 지움 배열·Map·
// Optional 상자는 데이터를 따라 struct 값 단계를 센다(컨테이너는 단계를 더하지 않는다). 그 밖(생성
// struct·수·문자열)은 0이다 — 정적 깊이는 등록이 보장한다. limit을 넘으면 limit + 1을 돌려주고
// 멈춘다(스택 깊이는 limit + 1까지).
//
// 사용 예:
//   if (position + ErasedValueDataDepth(kind, ops, value, MaxStructDepth) > MaxStructDepth) { ... }
ROCKS_OBJECTRUNTIME_API uint32 ErasedValueDataDepth(ValueKind kind, const RuntimeValueOps& ops,
                                                    const void* value, uint32 limit) noexcept;

// struct 함수표 ops 형식 값 value의 데이터 깊이다(런타임 struct면 데이터를 따라 센다 — 그 밖은
// 0, 한도는 ErasedValueDataDepth와 같다). 독립 struct Record 저장이 쓴다(XF-D32).
ROCKS_OBJECTRUNTIME_API uint32 ErasedStructDataDepth(const RuntimeStructOps& ops, const void* value,
                                                     uint32 limit) noexcept;

// inner(struct 값 연산)의 기본 값이 가질 데이터 깊이다(런타임 struct면 배치 기본 이미지를 따라
// 센다 — 그 밖은 0). 원소 넣기·Map 항목 넣기·Optional Emplace가 쓴다(XF-D31).
ROCKS_OBJECTRUNTIME_API uint32 ErasedDefaultDataDepth(const RuntimeValueOps& inner,
                                                      uint32 limit) noexcept;

// 런타임 struct의 함수표다(RegisterStruct에 넘긴다): size·alignment·nativeType(호출자 — 보통 배치
// 주소)·construct(ConstructWithoutContext)·constructWith·constructContext(배치)·destroy·copy·swap·
// validateTree. fields는 멤버 수만큼(멤버 순서)이고 호출자 소유다(등록이 깊게 복사한다) — 멤버마다
// fieldId·encode·decode·path·context(배치)·valueNativeType(enum은 ErasedValueNativeType, struct는
// inner native, 상자 멤버는 멤버의 값)·keyNativeType(상자 멤버)을 채운다. 등록 스키마의 필드는 같은
// 순서·ID여야 한다.
//
// 멤버 경로의 끝 단계 Detach·Attach는 멤버 값 연산이다(생성 PathDetachedMember와 같다): 상자
// 멤버는 상자 값 연산, struct 멤버는 inner, 단일 값 멤버는 칸 자체(ErasedSlotValueOps —
// XF-D26). 붙이기는 분리해 온 바로 그 멤버(같은 FieldSchema)에만 된다(PathPrepareAttach 대조).
ROCKS_OBJECTRUNTIME_API RuntimeStructOps
MakeErasedStructOps(const ErasedStructLayout& layout, const void* nativeType,
                    Span<RuntimeStructFieldOps> fields) noexcept;

} // namespace rocks::detail
