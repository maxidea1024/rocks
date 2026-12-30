#pragma once

#include <Ai/DataProviders/AiDataProviderBoolValue.h>
#include <Ai/DataProviders/AiDataProviderFloatValue.h>
#include <Ai/Eqs/EnvQueryNode.h>
#include <Ai/Eqs/EnvQueryTypes.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>

namespace rocks {

class EnvQueryBuildContext;
class EnvQueryRuntimeTest;

// 시험 에셋 기반이다(UE UEnvQueryTest — Docs/Design/AiRuntime 11.6절). item을 거르고 점수를
// 매기는 설정이다. 비용·받는 item 형식은 실행 시험이 정하고(UE Cost·ValidItemType — 저장하지
// 않는다), 기반 설정은 만들기가 실행 시험에 복사한다.
//
// 사용 예(bool 시험 생성자):
//   MyVisibleTest(Allocator& allocator) noexcept : EnvQueryTest(allocator) {
//       SetWorkOnBoolValues();   // filterType Match, scoringEquation Constant
//   }
ROCKS_CLASS(Abstract)
class ROCKS_AI_API EnvQueryTest : public EnvQueryNode {
    ROCKS_GENERATED_BODY()

public:
    explicit EnvQueryTest(Allocator& allocator) noexcept
        : EnvQueryNode(allocator), testComment(allocator), boolValue(true), scoringFactor(1.0f) {
    }

    // 실행 시험을 만든다(context.MakeTest로). 기반 설정은 만들기가 채운다. 오류: 설정 오류
    // InvalidArgument(원인 Error 로그), 할당 실패.
    virtual Result<UniquePtr<EnvQueryRuntimeTest>>
    CreateRuntimeTest(EnvQueryBuildContext& context) const noexcept = 0;

    // 시험의 목적이다(UE TestPurpose, 기본 FilterAndScore).
    ROCKS_PROPERTY(Edit, Category = "Test", Help = "Filter items, score them, or both.")
    EnvTestPurpose testPurpose = EnvTestPurpose::FilterAndScore;
    // 설명 메모다(UE TestComment).
    ROCKS_PROPERTY(Edit, Category = "Test", Help = "Comment about what this test is for.")
    String testComment;
    // context 값이 여럿일 때의 거르기 연산이다(UE MultipleContextFilterOp).
    ROCKS_PROPERTY(Edit, Category = "Filter",
                   Help = "Filter operator when the context returns several values.")
    EnvTestFilterOperator multipleContextFilterOp = EnvTestFilterOperator::AllPass;
    // context 값이 여럿일 때의 점수 연산이다(UE MultipleContextScoreOp).
    ROCKS_PROPERTY(Edit, Category = "Score",
                   Help = "Score operator when the context returns several values.")
    EnvTestScoreOperator multipleContextScoreOp = EnvTestScoreOperator::AverageScore;
    // 거르기 방식이다(UE FilterType, 수 시험 기본 Range, bool 시험 Match).
    ROCKS_PROPERTY(Edit, Category = "Filter", Help = "How the raw value is filtered.")
    EnvTestFilterType filterType = EnvTestFilterType::Range;
    // bool 시험이 바라는 값이다(UE BoolValue, 기본 참).
    ROCKS_PROPERTY(Edit, Category = "Filter", Help = "Wanted value of a boolean test.")
    AiDataProviderBoolValue boolValue;
    // 거르기 아래 경계(포함)다(UE FloatValueMin).
    ROCKS_PROPERTY(Edit, Category = "Filter", Help = "Lowest raw value that passes the filter.")
    AiDataProviderFloatValue floatValueMin;
    // 거르기 위 경계(포함)다(UE FloatValueMax).
    ROCKS_PROPERTY(Edit, Category = "Filter", Help = "Highest raw value that passes the filter.")
    AiDataProviderFloatValue floatValueMax;
    // 정규 점수에 쓰는 식이다(UE ScoringEquation, 기본 Linear).
    ROCKS_PROPERTY(Edit, Category = "Score", Help = "Curve applied to the normalized score.")
    EnvTestScoreEquation scoringEquation = EnvTestScoreEquation::Linear;
    // 정규화 아래 끝을 정하는 방식이다(UE ClampMinType).
    ROCKS_PROPERTY(Edit, Category = "Score", Help = "How the lower normalization bound is chosen.")
    EnvQueryTestClamping clampMinType = EnvQueryTestClamping::None;
    // 정규화 위 끝을 정하는 방식이다(UE ClampMaxType).
    ROCKS_PROPERTY(Edit, Category = "Score", Help = "How the upper normalization bound is chosen.")
    EnvQueryTestClamping clampMaxType = EnvQueryTestClamping::None;
    // 정규화 범위의 아래 끝 기준이다(UE NormalizationType).
    ROCKS_PROPERTY(Edit, Category = "Score", Help = "Base of the normalization range.")
    EnvQueryNormalizationType normalizationType = EnvQueryNormalizationType::Absolute;
    // 지정 아래 끝이다(UE ScoreClampMin).
    ROCKS_PROPERTY(Edit, Category = "Score", Help = "Specified lower normalization bound.")
    AiDataProviderFloatValue scoreClampMin;
    // 지정 위 끝이다(UE ScoreClampMax).
    ROCKS_PROPERTY(Edit, Category = "Score", Help = "Specified upper normalization bound.")
    AiDataProviderFloatValue scoreClampMax;
    // 정규 점수에 곱하는 무게다(UE ScoringFactor, 기본 1 — 음수면 방향이 뒤집힌다).
    ROCKS_PROPERTY(Edit, Category = "Score", Help = "Weight applied to the normalized score.")
    AiDataProviderFloatValue scoringFactor;
    // 이 값에 가까울수록 높은 점수다(UE ReferenceValue — defineReferenceValue일 때).
    ROCKS_PROPERTY(Edit, Category = "Score", Help = "Values closer to this score higher.")
    AiDataProviderFloatValue referenceValue;
    // referenceValue를 쓴다(UE bDefineReferenceValue, 기본 거짓).
    ROCKS_PROPERTY(Edit, Category = "Score", Help = "Use the reference value.")
    bool defineReferenceValue = false;

    // 실행 사본의 값 종류(bool·수)를 정한다(UE SetWorkOnFloatValues — template 만들기가 거르기
    // 설정을 복사한 뒤 부른다, Docs/Design/AiRuntime 12.6절). 기본은 에셋 값 그대로다. 모드로 값
    // 종류가 바뀌는 시험(Pathfinding)이 재정의한다. 인자는 실행 사본의 값이다.
    virtual void ResolveValueKind(EnvTestFilterType& runtimeFilterType,
                                  EnvTestScoreEquation& runtimeScoringEquation) const noexcept {
        (void)runtimeFilterType;
        (void)runtimeScoringEquation;
    }

protected:
    // bool 시험 기본값이다(UE SetWorkOnFloatValues(false)): Match 거르기, Constant 점수.
    void SetWorkOnBoolValues() noexcept {
        filterType = EnvTestFilterType::Match;
        scoringEquation = EnvTestScoreEquation::Constant;
    }
};

} // namespace rocks
