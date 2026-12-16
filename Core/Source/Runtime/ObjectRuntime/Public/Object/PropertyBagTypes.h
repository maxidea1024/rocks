#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>

// 매개변수 묶음(PropertyBag — UE FInstancedPropertyBag 대응)의 서술 형식이다(Docs/Design/StateTree/
// 02-PropertyBag.ko.md 2.3·2.4절). 서술 목록 하나가 실행 중 만드는 struct 배치 하나를 정한다.
namespace rocks {

// 묶음 속성 하나의 값 종류다(UE EPropertyBagPropertyType 대응). 번호는 영속 값이다 — 배치 해시
// 입력과 wire에 들어가므로 바꾸면 묶음 형식 버전(PropertyBagFormatVersion)을 올린다.
enum class PropertyBagPropertyType : uint8 {
    None = 0,
    Bool = 1,
    UInt8 = 2,
    Int8 = 3,
    Int16 = 4,
    UInt16 = 5,
    Int32 = 6,
    UInt32 = 7,
    Int64 = 8,
    UInt64 = 9,
    Float32 = 10,
    Float64 = 11,
    Name = 12,
    String = 13,
    Text = 14,
    // valueTypeId = enum ID.
    Enum = 15,
    // valueTypeId = struct ID(엔진·런타임 struct — InstancedStruct 담기 조건을 지킨다).
    Struct = 16,
    // 실행 중 객체 weak 참조다(UE 강한 TObjectPtr와 다르다 — 에셋은 SoftObject). valueTypeId = 대상
    // 클래스 ID.
    Object = 17,
    // 에셋 soft 참조다. valueTypeId = 대상 클래스 ID.
    SoftObject = 18,
    // 클래스 참조(ClassRef)다. valueTypeId = Base 클래스 ID.
    Class = 19
};

// 열거자 수다(None 포함 — 범위 검사가 쓴다).
inline constexpr uint8 PropertyBagPropertyTypeCount = 20;

// 컨테이너 종류다(UE EPropertyBagContainerType 대응 — 한 겹만, 2.8절 차이 3). 번호는 영속 값이다.
enum class PropertyBagContainerType : uint8 {
    None = 0,
    Array = 1,
    Set = 2,
    Map = 3
};

inline constexpr uint8 PropertyBagContainerTypeCount = 4;

// 묶음 오류 사유다(Result 오류 코드와 함께 돌려준다 — 도구가 진단을 가른다).
enum class PropertyBagError : uint8 {
    None,
    // InvalidArgument: 빈 이름, 금지 문자(2.4절).
    NameEmpty,
    NameInvalidCharacters,
    // AlreadyExists: 같은 이름(ASCII 대소문자 무시)·같은 id.
    DuplicateName,
    DuplicateId,
    // InvalidArgument: 서술 id 0(배치 표는 id를 정하지 않는다 — PropertyBag 변경이 새 Guid를 준다).
    IdMissing,
    // InvalidArgument: 값·키 종류 범위 밖, 종류에 필요한 type id 없음·필요 없는 type id 있음.
    UnknownType,
    TypeIdMissing,
    TypeIdUnexpected,
    // NotFound: type id의 enum·struct·클래스 미등록.
    TypeNotFound,
    // InvalidArgument: type id가 종류가 다른 레코드다(enum 자리에 struct ID 등).
    TypeKindMismatch,
    // InvalidArgument: 키로 받지 않는 종류(Set 원소·Map 키), 담을 수 없는 struct, 깊이 초과, Name
    // 키·값 Map(2.3절 상자 표), Map 키 없음.
    KeyTypeNotHashable,
    StructNotContainable,
    TooDeep,
    NameInErasedMap,
    KeyTypeMissing,
    // CapacityExceeded: 속성 수 상한.
    TooManyProperties,
    // WrongThread: 생성 스레드 밖에서 등록되지 않은 배치를 연다(2.5절).
    LayoutNotRegistered,
    // NotFound·TypeMismatch: 읽기·쓰기의 이름·종류.
    PropertyNotFound,
    PropertyTypeMismatch
};

// 묶음 wire(WireType::PropertyBag — 리플렉션 B9n)의 형식 버전이다. 서술 칸이나 종류·컨테이너 번호가
// 바뀌면 올린다(배치 해시 도메인 PropertyBagHashDomain도 함께 — StateTree SRD12).
inline constexpr uint8 PropertyBagFormatVersion = 1;

// 한 묶음의 속성 수 상한이다(Record 필드 상한 RecordLimits::maxFields와 같다).
inline constexpr usize MaxPropertyBagProperties = 4096;

// 묶음 속성 하나의 서술이다(UE FPropertyBagPropertyDesc 대응). 이름은 Name 규칙(NameTextEquals —
// ASCII 대소문자 무시)으로 비교하는 UTF-8 문자열이다(배치 표가 Name pool 없이 다룬다). 해시는
// 저장된 철자 그대로다. 이동 전용이고 사본은 TryCopyFrom이다.
//
// 사용 예:
//   PropertyBagPropertyDesc speed(allocator);
//   speed.valueType = PropertyBagPropertyType::Float32;
//   if (auto named = speed.name.TryAssign("Speed"); !named) { return named; }
struct PropertyBagPropertyDesc {
    explicit PropertyBagPropertyDesc(Allocator& allocator) noexcept : name(allocator) {
    }

    PropertyBagPropertyDesc(PropertyBagPropertyDesc&&) noexcept = default;
    PropertyBagPropertyDesc& operator=(PropertyBagPropertyDesc&&) noexcept = default;
    PropertyBagPropertyDesc(const PropertyBagPropertyDesc&) = delete;
    PropertyBagPropertyDesc& operator=(const PropertyBagPropertyDesc&) = delete;

    // other를 이 서술에 복사한다(이름 할당 실패는 OutOfMemory — 그때 이 서술은 그대로다).
    Result<void> TryCopyFrom(const PropertyBagPropertyDesc& other) noexcept {
        if (auto named = name.TryAssign(other.name.View()); !named) {
            return named;
        }

        id = other.id;
        valueType = other.valueType;
        valueTypeId = other.valueTypeId;
        container = other.container;
        keyType = other.keyType;
        keyTypeId = other.keyTypeId;
        return Result<void>::Success();
    }

    Guid id{};
    String name;
    PropertyBagPropertyType valueType = PropertyBagPropertyType::None;
    TypeId valueTypeId{};
    PropertyBagContainerType container = PropertyBagContainerType::None;
    // Map 키다(Map이 아니면 None·0).
    PropertyBagPropertyType keyType = PropertyBagPropertyType::None;
    TypeId keyTypeId{};
};

// 묶음 속성 이름이 쓸 수 있는 이름인지다(UE IsPropertyNameValid — 비어 있지 않고 2.4절 금지 문자가
// 없다). 아니면 reason에 사유(NameEmpty·NameInvalidCharacters)를 쓴다.
ROCKS_OBJECTRUNTIME_API bool IsPropertyBagNameValid(StringView name,
                                                    PropertyBagError* reason = nullptr) noexcept;

// 이름의 금지 문자(UE InvalidNameCharacters — 공백·`,`·`|`·`+`·`*` 포함)를 replacement로 바꿔 out에
// 쓴다(UE SanitizePropertyName). 빈 이름은 "Property"다. replacement가 금지 문자면 InvalidArgument,
// 할당 실패는 OutOfMemory다(그때 out은 그대로다).
//
// 사용 예:
//   String clean(allocator);
//   if (auto made = SanitizePropertyBagName("my speed", '_', clean); !made) { return made; }
ROCKS_OBJECTRUNTIME_API Result<void> SanitizePropertyBagName(StringView name, char replacement,
                                                             String& out) noexcept;

} // namespace rocks
