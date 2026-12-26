#pragma once

#include <Ai/DataProviders/AiDataProviderBoolValue.h>
#include <Ai/DataProviders/AiDataProviderFloatValue.h>
#include <Ai/Eqs/EnvQueryTypes.h>
#include <Base/Types.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EnvQueryInstance;
class EnvQueryItemType;
struct EnvQueryDescribeContext;

// 실행 시험 기반이다(UE UEnvQueryTest의 동작 몫 — Docs/Design/AiRuntime 11.6절). 에셋 시험이
// 만들고 template이 가진다(불변·공유). 비용과 받는 item 형식은 파생 생성자가 정하고, 거르기·점수
// 설정은 template 만들기가 에셋에서 복사한다.
//
// 사용 예:
//   class MyHeightRuntime final : public EnvQueryRuntimeTest {
//   public:
//       explicit MyHeightRuntime(Allocator& allocator) noexcept
//           : EnvQueryRuntimeTest(allocator, EnvTestCost::Low, EnvQueryItemTypeVectorBase::Get())
//           {}
//       void RunTest(EnvQueryInstance& query) const noexcept override {
//           const AiDataProviderBindContext bind = query.BindContext();
//           const float low = FloatValueMin().Value(bind);
//           const float high = FloatValueMax().Value(bind);
//           for (EnvQueryItemIterator it(*this, query); it; ++it) {
//               const float z = static_cast<float>(ItemLocation(query, it.Index()).z);
//               it.SetScore(Purpose(), FilterType(), z, low, high);
//           }
//       }
//   };
//
// 스레드: 불변이라 공유한다. RunTest는 World의 게임 스레드에서 부른다.
class ROCKS_AI_API EnvQueryRuntimeTest {
public:
    EnvQueryRuntimeTest(const EnvQueryRuntimeTest&) = delete;
    EnvQueryRuntimeTest& operator=(const EnvQueryRuntimeTest&) = delete;

    virtual ~EnvQueryRuntimeTest() = default;

    // query의 item을 거르고 점수를 매긴다(UE RunTest — EnvQueryItemIterator로 돈다).
    virtual void RunTest(EnvQueryInstance& query) const noexcept = 0;

    // 디버거가 보이는 제목 한 줄이다(UE GetDescriptionTitle — 15.7.2절). 기본은 노드 이름이다.
    virtual void DescribeTo(const EnvQueryDescribeContext& context,
                            StringBuilderBase& out) const noexcept;

    // 거르기와 점수의 조건 한 줄이다(UE GetDescriptionDetails). 기본은 AppendRules다. 참거짓 시험은
    // 재정의해서 조건의 이름을 준다.
    virtual void DescribeDetailsTo(const EnvQueryDescribeContext& context,
                                   StringBuilderBase& out) const noexcept;

    // type의 item을 받는지다(UE IsSupportedItem — type이 있고 ValidItemType이거나 그 파생).
    bool IsSupportedItem(const EnvQueryItemType* type) const noexcept;

    // 마지막 거름 조건으로 쓸 수 있는지다(UE CanRunAsFinalCondition — 거르고, 점수를 안 매기거나
    // Constant).
    bool CanRunAsFinalCondition() const noexcept {
        return purpose_ != EnvTestPurpose::Score &&
               (purpose_ == EnvTestPurpose::Filter ||
                scoringEquation_ == EnvTestScoreEquation::Constant);
    }

    bool IsScoring() const noexcept {
        return purpose_ != EnvTestPurpose::Filter;
    }

    bool IsFiltering() const noexcept {
        return purpose_ != EnvTestPurpose::Score;
    }

    // 지금 시험 결과로 item 점수를 더한다(UE NormalizeItemScores — 11.8절).
    void NormalizeItemScores(EnvQueryInstance& query) const noexcept;

    // 도우미(UE GetItemLocation·GetItemRotation·GetItemActor): item 형식이 맞지 않으면 0·null.
    Vec3d ItemLocation(EnvQueryInstance& query, usize index) const noexcept;
    Rotator<double> ItemRotation(EnvQueryInstance& query, usize index) const noexcept;
    ObjectHandle ItemActor(EnvQueryInstance& query, usize index) const noexcept;

    EnvTestCost Cost() const noexcept {
        return cost_;
    }

    const EnvQueryItemType& ValidItemType() const noexcept {
        return *validItemType_;
    }

    EnvTestPurpose Purpose() const noexcept {
        return purpose_;
    }

    EnvTestFilterType FilterType() const noexcept {
        return filterType_;
    }

    EnvTestFilterOperator FilterOperator() const noexcept {
        return filterOperator_;
    }

    EnvTestScoreOperator ScoreOperator() const noexcept {
        return scoreOperator_;
    }

    EnvTestScoreEquation ScoringEquation() const noexcept {
        return scoringEquation_;
    }

    const AiDataProviderBoolValue& BoolValue() const noexcept {
        return boolValue_;
    }

    const AiDataProviderFloatValue& FloatValueMin() const noexcept {
        return floatValueMin_;
    }

    const AiDataProviderFloatValue& FloatValueMax() const noexcept {
        return floatValueMax_;
    }

    // 에셋 노드 이름이다(로그 — 비면 형식 이름).
    StringView NodeName() const noexcept {
        return nodeName_.View();
    }

protected:
    EnvQueryRuntimeTest(Allocator& allocator, EnvTestCost cost,
                        const EnvQueryItemType& validItemType) noexcept
        : cost_(cost), validItemType_(&validItemType), nodeName_(allocator) {
    }

    // 거르기와 점수의 설정을 "at least 100.00, prefer greater [x1.00]"처럼 붙인다. condition은
    // 참거짓 시험이 참일 때의 뜻이다("hit"이면 "require not hit").
    void AppendRules(const EnvQueryDescribeContext& context, StringView condition,
                     StringBuilderBase& out) const noexcept;

private:
    void AppendFilterRule(const EnvQueryDescribeContext& context, StringView condition,
                          StringBuilderBase& out) const noexcept;
    void AppendScoreRule(const EnvQueryDescribeContext& context, StringView condition,
                         StringBuilderBase& out) const noexcept;

    // template 만들기가 에셋 설정을 복사한다(Private/Eqs/EnvQueryTemplateBuild.cpp).
    friend class EnvQueryTemplateBuilder;

    EnvTestCost cost_ = EnvTestCost::Low;
    const EnvQueryItemType* validItemType_ = nullptr;
    String nodeName_;
    EnvTestPurpose purpose_ = EnvTestPurpose::FilterAndScore;
    EnvTestFilterOperator filterOperator_ = EnvTestFilterOperator::AllPass;
    EnvTestScoreOperator scoreOperator_ = EnvTestScoreOperator::AverageScore;
    EnvTestFilterType filterType_ = EnvTestFilterType::Range;
    EnvTestScoreEquation scoringEquation_ = EnvTestScoreEquation::Linear;
    EnvQueryTestClamping clampMinType_ = EnvQueryTestClamping::None;
    EnvQueryTestClamping clampMaxType_ = EnvQueryTestClamping::None;
    EnvQueryNormalizationType normalizationType_ = EnvQueryNormalizationType::Absolute;
    bool defineReferenceValue_ = false;
    AiDataProviderBoolValue boolValue_;
    AiDataProviderFloatValue floatValueMin_;
    AiDataProviderFloatValue floatValueMax_;
    AiDataProviderFloatValue scoreClampMin_;
    AiDataProviderFloatValue scoreClampMax_;
    AiDataProviderFloatValue scoringFactor_;
    AiDataProviderFloatValue referenceValue_;
};

} // namespace rocks
