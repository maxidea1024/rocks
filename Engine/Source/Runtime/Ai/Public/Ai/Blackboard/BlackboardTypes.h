#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// blackboard key 번호다(UE FBlackboard::FKey — Docs/Design/AiRuntime 2.1절, AID8). 부모 사슬
// key가 먼저 번호를 받는다.
using BlackboardKey = uint16;

// 없는 key 번호다(UE FBlackboard::InvalidKey).
inline constexpr BlackboardKey InvalidBlackboardKey = 0xFFFF;

// blackboard 하나(부모 사슬 포함)의 key 수 상한이다.
inline constexpr uint32 MaxBlackboardKeys = 0xFFFE;

// 부모 사슬 에셋 수 상한이다(Rocks 검사 — 넘으면 실행 사본을 만들지 않는다).
inline constexpr uint32 MaxBlackboardParentDepth = 64;

// key 값 종류다(UE UBlackboardKeyType_* 클래스 — 2.2절, AID3). Struct는 AI1b다.
ROCKS_ENUM()
enum class BlackboardKeyKind : uint8 {
    Bool,
    Int,
    Float,
    Enum,
    Name,
    String,
    Vector,
    Rotator,
    Object,
    Class,
    Struct
};

inline constexpr uint32 BlackboardKeyKindCount = 11;

// 값 비교 결과다(UE EBlackboardCompare). 순서 있는 종류(Int·Float·Enum)만 Less·Greater를,
// 순서 없는 종류는 다르면 NotEqual을 돌려준다(UE는 NotEqual = Greater).
enum class BlackboardCompare : uint8 {
    Less,
    Equal,
    Greater,
    NotEqual
};

// key 종류가 받는 decorator 시험 종류다(UE EBlackboardKeyOperation).
enum class BlackboardKeyOperation : uint8 {
    Basic,
    Arithmetic,
    Text
};

// 값이 있는지 시험이다(UE EBasicKeyOperation).
ROCKS_ENUM()
enum class BasicKeyOperation : uint8 {
    Set,
    NotSet
};

// 수 비교 시험이다(UE EArithmeticKeyOperation).
ROCKS_ENUM()
enum class ArithmeticKeyOperation : uint8 {
    Equal,
    NotEqual,
    Less,
    LessOrEqual,
    Greater,
    GreaterOrEqual
};

// 문자열 시험이다(UE ETextKeyOperation). ASCII 대소문자를 무시한다.
ROCKS_ENUM()
enum class TextKeyOperation : uint8 {
    Equal,
    NotEqual,
    Contain,
    NotContain
};

// 관찰자가 계속 볼지다(UE EBlackboardNotificationResult).
enum class BlackboardNotificationResult : uint8 {
    RemoveObserver,
    ContinueObserving
};

// 설명 문자열 형태다(UE EBlackboardDescription).
enum class BlackboardDescription : uint8 {
    OnlyValue,
    KeyWithValue,
    DetailedKeyWithValue,
    Full
};

} // namespace rocks
