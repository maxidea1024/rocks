#pragma once

#include <Base/Types.h>
#include <ControlRig/RigPinDefault.h>
#include <ControlRig/RigValueType.h>
#include <Core/Text/StringView.h>
#include <Meta/GeneratedType.h>
#include <Meta/TypeSchema.h>

namespace rocks {

// 핀이 나르는 것이다.
enum class RigPinKind : uint8 {
    // 실행 차례다. 값이 없다.
    Execution,
    // type의 값이다.
    Value,
    // 노드마다 고른 타입의 값이다. 한 노드의 Any 핀은 모두 같은 타입이다.
    Any
};

enum class RigPinDirection : uint8 {
    Input,
    Output,
    // 받은 값을 그 자리에서 고친다. 배열에 더하는 노드가 배열을 복사하지 않는다(UE의 IO 핀).
    InOut
};

// 열거형의 schema를 주는 함수다. 예: &RigEnumSchemaOf<MyMode>
using RigEnumSchemaFn = const EnumSchema& (*)() noexcept;

// 노드의 핀 하나다(Docs/Design/ControlRig 3.3절). 잇지 않은 입력은 핀에 적은 값을, 적지 않았으면
// defaultValue를 쓴다. 배열의 기본값은 빈 배열이다.
struct RigNodePin {
    // 문서가 연결과 값을 적을 때 쓰는 이름이다. 노드 안에서 대소문자를 구별하지 않고 하나뿐이다.
    // '.'은 성분을 가리키는 데 쓰므로 넣지 않는다.
    // 바꾸면 노드의 버전을 올리고 migrate에서 옮긴다.
    StringView key;
    // 화면에 보이는 영어 이름이다. 비어 있으면 key를 보인다.
    StringView displayName;
    RigPinKind kind = RigPinKind::Value;
    RigPinDirection direction = RigPinDirection::Input;
    RigValueType type = RigValueType::Float;
    bool isArray = false;
    // 자주 쓰지 않는 핀이다. 화면이 접어 둔다.
    bool isAdvanced = false;
    // Any 핀에는 적지 않는다.
    RigPinDefault defaultValue;
    // Any 입력의 기본값이 고른 타입의 1이다. 벡터와 색은 성분마다 1이다. 곱하는 노드를 새로 놓았을
    // 때 결과가 늘 0이지 않게 한다.
    bool startsAtOne = false;
    // type이 Enum이면 꼭 있어야 하고, 아니면 없어야 한다. RigEnumPin이 채운다.
    RigEnumSchemaFn enumType = nullptr;
};

// 실행 입력과 실행 출력이다. 실행 노드는 이 둘을 하나씩 갖는다.
constexpr RigNodePin RigExecuteInputPin(StringView key = "Execute") noexcept {
    RigNodePin pin;
    pin.key = key;
    pin.kind = RigPinKind::Execution;
    return pin;
}

constexpr RigNodePin RigExecuteOutputPin(StringView key = "Then") noexcept {
    RigNodePin pin;
    pin.key = key;
    pin.kind = RigPinKind::Execution;
    pin.direction = RigPinDirection::Output;
    return pin;
}

constexpr RigNodePin RigInputPin(StringView key, RigValueType type,
                                 const RigPinDefault& defaultValue) noexcept {
    RigNodePin pin;
    pin.key = key;
    pin.type = type;
    pin.defaultValue = defaultValue;
    return pin;
}

constexpr RigNodePin RigInputPin(StringView key, RigValueType type) noexcept {
    return RigInputPin(key, type, RigPinDefault::Of(type));
}

constexpr RigNodePin RigOutputPin(StringView key, RigValueType type) noexcept {
    RigNodePin pin = RigInputPin(key, type);
    pin.direction = RigPinDirection::Output;
    return pin;
}

constexpr RigNodePin RigInOutPin(StringView key, RigValueType type) noexcept {
    RigNodePin pin = RigInputPin(key, type);
    pin.direction = RigPinDirection::InOut;
    return pin;
}

// E의 schema를 주는 함수다. 다른 공유 라이브러리가 내보낸 함수의 주소는 상수식이 아니므로 이 모듈
// 안의 함수로 감싼다(Docs/Design/BuildTargets 3.8절).
template <typename E>
const EnumSchema& RigEnumSchemaOf() noexcept {
    return GeneratedType<E>::Schema();
}

// 열거형 핀이다. E는 ROCKS_ENUM이고 값이 int32 안에 있어야 한다.
// 예: RigEnumPin("Mode", MyMode::Additive), RigEnumPin("Mode", MyMode::None,
// RigPinDirection::Output)
template <typename E>
constexpr RigNodePin RigEnumPin(StringView key, E defaultValue,
                                RigPinDirection direction = RigPinDirection::Input) noexcept {
    RigNodePin pin = RigInputPin(key, RigValueType::Enum, static_cast<int32>(defaultValue));
    pin.direction = direction;
    pin.enumType = &RigEnumSchemaOf<E>;
    return pin;
}

constexpr RigNodePin RigAnyPin(StringView key, RigPinDirection direction) noexcept {
    RigNodePin pin;
    pin.key = key;
    pin.kind = RigPinKind::Any;
    pin.direction = direction;
    return pin;
}

// 기본값이 1인 Any 입력이다. 예: RigAnyFactorPin("B")
constexpr RigNodePin RigAnyFactorPin(StringView key) noexcept {
    RigNodePin pin = RigAnyPin(key, RigPinDirection::Input);
    pin.startsAtOne = true;
    return pin;
}

// 핀의 타입이 type일 때의 기본값이다. Any 핀이 아니면 type은 핀의 타입이다.
constexpr RigPinDefault RigPinDefaultAs(const RigNodePin& pin, RigValueType type) noexcept {
    if (pin.kind == RigPinKind::Value) {
        return pin.defaultValue;
    }

    return pin.startsAtOne ? RigPinDefault::OneOf(type) : RigPinDefault::Of(type);
}

// 같은 핀의 배열이다. 예: RigArrayPin(RigInputPin("Weights", RigValueType::Float))
constexpr RigNodePin RigArrayPin(RigNodePin pin) noexcept {
    pin.isArray = true;
    pin.defaultValue = RigPinDefault();
    return pin;
}

} // namespace rocks
