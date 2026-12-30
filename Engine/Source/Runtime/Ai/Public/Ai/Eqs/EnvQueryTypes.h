#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Gameplay/Ai/AiRequestId.h>
#include <Meta/Annotations.h>

// EQS(환경 질의) 공용 형식이다(UE EnvQueryTypes.h — Docs/Design/AiRuntime 11.2절). 값과 기본값은
// UE와 같다.
namespace rocks {

class EnvQueryResult;

// 시험의 목적이다(UE EEnvTestPurpose).
ROCKS_ENUM()
enum class EnvTestPurpose : uint8 {
    // 거르기만 한다.
    Filter,
    // 점수만 매긴다.
    Score,
    // 거르고 점수도 매긴다.
    FilterAndScore
};

// 거르기 방식이다(UE EEnvTestFilterType — 앞 셋은 수 시험, Match는 bool 시험).
ROCKS_ENUM()
enum class EnvTestFilterType : uint8 {
    Minimum,
    Maximum,
    Range,
    Match
};

// 정규 점수에 쓰는 식이다(UE EEnvTestScoreEquation).
ROCKS_ENUM()
enum class EnvTestScoreEquation : uint8 {
    Linear,
    Square,
    InverseLinear,
    SquareRoot,
    // 정규 점수가 0보다 크면 |factor|, 아니면 0이다.
    Constant
};

// 시험 비용이다(UE EEnvTestCost — 자동 정렬이 싼 것을 먼저 돌린다).
ROCKS_ENUM()
enum class EnvTestCost : uint8 {
    // 자료 읽기·셈(거리 등).
    Low,
    // 여러 원천을 처리한다.
    Medium,
    // 아주 비싸다(가시 trace·경로 찾기).
    High
};

// context 값이 여럿일 때의 거르기 연산이다(UE EEnvTestFilterOperator).
ROCKS_ENUM()
enum class EnvTestFilterOperator : uint8 {
    // 모든 context가 통과해야 한다.
    AllPass,
    // context 하나라도 통과하면 된다.
    AnyPass
};

// context 값이 여럿일 때의 점수 연산이다(UE EEnvTestScoreOperator).
ROCKS_ENUM()
enum class EnvTestScoreOperator : uint8 {
    AverageScore,
    MinScore,
    MaxScore,
    Multiply
};

// 강제한 item 상태다(UE EEnvItemStatus — 리플렉션 안 함).
enum class EnvItemStatus : uint8 {
    Passed,
    Failed
};

// 질의 상태다(UE EEnvQueryStatus).
ROCKS_ENUM()
enum class EnvQueryStatus : uint8 {
    Processing,
    Success,
    Failed,
    Aborted,
    OwnerLost,
    MissingParam
};

// 결과 고르기 방식이다(UE EEnvQueryRunMode).
ROCKS_ENUM()
enum class EnvQueryRunMode : uint8 {
    // 점수가 가장 좋은 첫 item 하나다.
    SingleResult,
    // 최고 점수의 95–100% 안에서 무작위 하나다.
    RandomBest5Pct,
    // 최고 점수의 75–100% 안에서 무작위 하나다.
    RandomBest25Pct,
    // 조건에 맞는 item 모두다.
    AllMatching
};

// 결과 점수 정규화다(UE EEnvQueryResultNormalizationOption — Default는 AllMatching만 정규화).
ROCKS_ENUM()
enum class EnvQueryResultNormalization : uint8 {
    Default,
    Normalized,
    Unaltered
};

// 이름 있는 매개변수의 형식이다(UE EAIParamType).
ROCKS_ENUM()
enum class AiParamType : uint8 {
    Float,
    Int,
    Bool
};

// 방향을 정하는 방식이다(UE EEnvDirection).
ROCKS_ENUM()
enum class EnvDirectionMode : uint8 {
    // 한 context 위치에서 다른 context 위치로의 방향이다.
    TwoPoints,
    // context 회전의 방향이다.
    Rotation
};

// 정규화 범위 끝을 정하는 방식이다(UE EEnvQueryTestClamping).
ROCKS_ENUM()
enum class EnvQueryTestClamping : uint8 {
    // 시험한 값에서 찾는다.
    None,
    // 시험의 지정 값이다.
    SpecifiedValue,
    // 시험의 거르기 경계다.
    FilterThreshold
};

// 정규화 범위의 아래 끝이다(UE EEQSNormalizationType).
ROCKS_ENUM()
enum class EnvQueryNormalizationType : uint8 {
    // 0에서 시작한다.
    Absolute,
    // 가장 낮은 item 값에서 시작한다.
    RelativeToScores
};

// 원·고리 위 점 간격 방식이다(UE EEnvQueryPointSpacingMethod).
ROCKS_ENUM()
enum class EnvQueryPointSpacingMethod : uint8 {
    // spaceBetween 거리마다 점을 둔다.
    BySpaceBetween,
    // 정한 수만큼 점을 둔다.
    ByNumberOfPoints
};

// Distance 시험이 재는 축이다(UE EEnvTestDistance).
ROCKS_ENUM()
enum class EnvTestDistanceMode : uint8 {
    Distance3D,
    Distance2D,
    // context Z − item Z다(부호 있음).
    DistanceZ,
    // |context Z − item Z|다.
    DistanceAbsoluteZ
};

// Dot 시험의 내적 종류다(UE EEnvTestDot).
ROCKS_ENUM()
enum class EnvTestDotMode : uint8 {
    // 3D 내적이다.
    Dot3D,
    // XY 평면 내적이다(방향 yaw 사이 cos).
    Dot2D
};

// 무효 질의 id다(UE INDEX_NONE).
inline constexpr int32 EnvQueryInvalidId = -1;

// manager가 id 다음에 줄 질의 id다(Docs/Design/AiRuntime 13.6절 — 0부터 int32 최댓값까지 주고 그
// 다음은 0이다, 음수는 0).
//
// 사용 예:
//   instance.queryId = nextQueryId_;
//   nextQueryId_ = NextEnvQueryId(nextQueryId_);
constexpr int32 NextEnvQueryId(int32 queryId) noexcept {
    return queryId < 0 || queryId >= NumericLimits<int32>::Max() ? 0 : queryId + 1;
}

// 질의 id를 AI 메시지 요청 id로 바꾼다(13.6절 — 질의 id 0이 와일드카드 요청 id Current와 겹치지
// 않게 1을 더한다, uint32로 더해 넘치지 않는다). 무효(음수) id는 AiRequestId::Invalid()다.
//
// 사용 예:
//   (void)task.WaitForMessage(owner, queryFinished, EqsQueryRequestId(queryId));
constexpr AiRequestId EqsQueryRequestId(int32 queryId) noexcept {
    return queryId < 0 ? AiRequestId::Invalid()
                       : AiRequestId::FromValue(static_cast<uint32>(queryId) + 1u);
}

// 조건 검사로 건너뛴 item의 시험 값이다(UE UEnvQueryTypes::SkippedItemValue = -MAX_flt).
inline constexpr float EnvQuerySkippedItemValue = -NumericLimits<float>::Max();

// 시간 제한 없이 단계를 돌리는 한도다(UE UnlimitedStepTime — 0 이하면 제한 없음).
inline constexpr double EnvQueryUnlimitedStepTime = -1.0;

// 정규화 경계의 큰 수다(UE BIG_NUMBER).
inline constexpr float EnvQueryBigNumber = 3.4e+38f;

// 질의가 끝났을 때 부르는 delegate다(UE FQueryFinishedSignature). 결과는 끝난 질의 instance다.
using EnvQueryFinishedDelegate = Delegate<void(const SharedPtr<EnvQueryResult>&)>;

} // namespace rocks
