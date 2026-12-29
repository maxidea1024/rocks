#pragma once

#include <Base/Types.h>
#include <ControlRig/RigValueType.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Text/Json.h>
#include <Core/Text/String.h>

namespace rocks::exchange_detail {

// UE rig의 값 하나를 어떻게 읽을지다(Docs/Design/UnrealExchange 27.4절).
enum class ExchangeRigLeaf : uint8 {
    Bool,
    Int,
    // 값은 UE의 수다.
    Enum,
    Float,
    Name,
    // FString과 FText다. Name이 된다.
    Text,
    Vec2,
    Vec3,
    Rotator,
    Quaternion,
    Transform,
    EulerTransform,
    Color,
    Element,
    // 아래 셋은 UE에서 값 하나지만 Rocks에서는 배열이다.
    ElementList,
    Pose,
    Spline
};

RigValueType ExchangeRigValueType(ExchangeRigLeaf leaf) noexcept;

constexpr bool IsExchangeRigList(ExchangeRigLeaf leaf) noexcept {
    return leaf == ExchangeRigLeaf::ElementList || leaf == ExchangeRigLeaf::Pose ||
           leaf == ExchangeRigLeaf::Spline;
}

// UE 값의 타입이다. 글은 문서나 상수를 가리킨다.
struct ExchangeRigTypeRef {
    // UE의 C++ 타입이다. 배열이면 원소의 것이다. 예: "double", "FVector"
    StringView type;
    // 구조나 열거형의 경로다. 없으면 비어 있다. 예: "/Script/CoreUObject.Vector"
    StringView object;
    bool isArray = false;

    // typed(type, typeObject, isArray가 있는 객체)를 읽는다. 거짓이면 형식이 틀렸다.
    static bool Read(JsonValue typed, ExchangeRigTypeRef& out) noexcept;

    ExchangeRigTypeRef As(bool array) const noexcept {
        return {type, object, array};
    }
};

// 구조의 칸 하나다.
struct ExchangeRigField {
    StringView name;
    ExchangeRigTypeRef type;
};

// UE 타입을 펼친 칸 하나다. 구조가 아닌 타입은 칸이 하나이고 path가 비어 있다.
struct ExchangeRigCell {
    explicit ExchangeRigCell(Allocator& allocator) noexcept : path(allocator) {
    }

    // 구조 안의 자리다. 예: "Settings.Axis"
    String path;
    ExchangeRigLeaf leaf = ExchangeRigLeaf::Float;
    bool isArray = false;
    // 원소가 배열인 UE 배열이 path의 어디에 있는지다. path의 앞 arrayBytes가 배열까지의 자리이고
    // 나머지는 원소 안의 자리다. 예: 구조의 배열 Items의 Weight는 path가 "Items.Weight"이고 5다.
    usize arrayBytes = 0;
    // leaf가 Enum일 때 열거자의 목록([{name, value}])이다.
    JsonValue enumValues;
};

// 묶음의 타입 표(data.types)다. 구조의 칸과 열거자의 수를 안다.
//
//   ExchangeRigTypes types(allocator);
//   auto read = types.Read(Member(data, "types"));
//   Array<ExchangeRigCell> cells(allocator);
//   auto known = types.Flatten(variable, cells);   // {type, typeObject, isArray}
//   if (known && !known.Value()) { ... }           // Rocks에 없는 타입
class ExchangeRigTypes {
public:
    // 구조 하나가 가질 수 있는 칸의 수다. 넘으면 없는 타입이다.
    static constexpr usize MaxCells = 32;

    explicit ExchangeRigTypes(Allocator& allocator) noexcept : types_(allocator) {
    }

    // 표를 읽는다. 없는 값은 빈 표다. 거짓이면 형식이 틀렸다. 문서는 이 객체보다 오래 산다.
    // 오류: OutOfMemory.
    Result<bool> Read(JsonValue types) noexcept;

    // typed(type, typeObject, isArray가 있는 객체)의 타입을 칸으로 펼쳐 out 뒤에 더한다. 거짓이면
    // Rocks에 없는 타입이고 out은 그대로다: 객체, 배열의 배열, 배열이 든 구조의 배열, 표에 없는
    // 구조, 칸이 너무 많은 구조. 오류: OutOfMemory.
    Result<bool> Flatten(JsonValue typed, Array<ExchangeRigCell>& out) const noexcept;
    Result<bool> Flatten(const ExchangeRigTypeRef& type,
                         Array<ExchangeRigCell>& out) const noexcept;
    // 칸마다의 UE 타입을 같은 차례로 out 뒤에 더한다. 거짓인 때와 오류는 Flatten과 같다.
    Result<bool> CellTypes(const ExchangeRigTypeRef& type,
                           Array<ExchangeRigTypeRef>& out) const noexcept;

    // type의 원소가 값 하나인지다(구조면 거짓). leaf가 Enum이면 enumValues에 열거자의 목록을 둔다.
    bool FindLeaf(const ExchangeRigTypeRef& type, ExchangeRigLeaf& leaf,
                  JsonValue& enumValues) const noexcept;

    // 열거형의 열거자 목록([{name, value}])이다. 열거형이 아니거나 모르면 없는 값이다.
    JsonValue EnumValues(const ExchangeRigTypeRef& type) const noexcept {
        ExchangeRigLeaf leaf = ExchangeRigLeaf::Float;
        JsonValue values;
        return FindLeaf(type, leaf, values) ? values : JsonValue();
    }

    // owner의 index번째 칸이다. 벡터와 변환처럼 값 하나인 구조의 칸도 안다. owner가 구조의 배열이면
    // 칸은 그 칸만 모은 배열이다. 거짓이면 없는 칸이거나 배열 안의 배열이다.
    bool FieldAt(const ExchangeRigTypeRef& owner, usize index,
                 ExchangeRigField& out) const noexcept;

private:
    struct Walk {
        Array<ExchangeRigCell>& out;
        usize first;
        // 남은 칸 읽기의 수다. 서로를 담는 구조나 빈 구조가 많은 문서를 끊는다.
        usize budget;
        bool isInArray;
        usize arrayBytes;
    };

    // Flatten이 받은 타입의 칸을 더한다.
    Result<void> AddCellTypes(const ExchangeRigTypeRef& type,
                              Array<ExchangeRigTypeRef>& out) const noexcept;
    // path는 지금 내려간 자리다.
    Result<bool> AddType(const ExchangeRigTypeRef& type, StringView path, uint32 depth,
                         Walk& walk) const noexcept;
    static Result<bool> AddLeaf(ExchangeRigLeaf leaf, JsonValue enumValues, StringView path,
                                Walk& walk) noexcept;
    Result<bool> AddFields(JsonValue fields, StringView path, uint32 depth,
                           Walk& walk) const noexcept;

    // 키는 문서를 가리킨다.
    HashMap<StringView, JsonValue> types_;
};

} // namespace rocks::exchange_detail
