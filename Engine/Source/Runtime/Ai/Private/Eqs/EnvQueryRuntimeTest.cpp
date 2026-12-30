#include "EnvQueryDescription.h"

#include <Ai/Eqs/EnvQueryInstance.h>
#include <Ai/Eqs/EnvQueryRuntimeTest.h>
#include <Ai/Eqs/Items/EnvQueryItemTypeActorBase.h>
#include <Ai/Eqs/Items/EnvQueryItemTypeVectorBase.h>
#include <Core/Math/MathUtility.h>

// 실행 시험 기반이다(UE UEnvQueryTest — Docs/Design/AiRuntime 11.6·11.8절).
namespace rocks {

namespace {

// UE FMath::Clamp다(min > max여도 같은 식).
float ClampEqsScore(float value, float minimum, float maximum) noexcept {
    return value < minimum ? minimum : (value < maximum ? value : maximum);
}

} // namespace

bool EnvQueryRuntimeTest::IsSupportedItem(const EnvQueryItemType* type) const noexcept {
    return type != nullptr && type->IsChildOf(*validItemType_);
}

// --- 설명(15.7.2절) ---

void EnvQueryRuntimeTest::DescribeTo(const EnvQueryDescribeContext&,
                                     StringBuilderBase& out) const noexcept {
    out.Append(NodeName());
}

void EnvQueryRuntimeTest::DescribeDetailsTo(const EnvQueryDescribeContext& context,
                                            StringBuilderBase& out) const noexcept {
    AppendRules(context, "true", out);
}

void EnvQueryRuntimeTest::AppendRules(const EnvQueryDescribeContext& context, StringView condition,
                                      StringBuilderBase& out) const noexcept {
    if (IsFiltering()) {
        AppendFilterRule(context, condition, out);
        out.Append(", ");
    }

    AppendScoreRule(context, condition, out);
}

void EnvQueryRuntimeTest::AppendFilterRule(const EnvQueryDescribeContext& context,
                                           StringView condition,
                                           StringBuilderBase& out) const noexcept {
    switch (filterType_) {
    case EnvTestFilterType::Minimum:
        out.Append("at least ");
        eqs_text::AppendValue(context, floatValueMin_, out);
        return;
    case EnvTestFilterType::Maximum:
        out.Append("up to ");
        eqs_text::AppendValue(context, floatValueMax_, out);
        return;
    case EnvTestFilterType::Range:
        out.Append("between ");
        eqs_text::AppendValue(context, floatValueMin_, out);
        out.Append(" and ");
        eqs_text::AppendValue(context, floatValueMax_, out);
        return;
    case EnvTestFilterType::Match:
        break;
    }

    out.Append("require ");
    if (boolValue_.IsDynamic()) {
        out.AppendFormat("{}: ", condition);
        eqs_text::AppendValue(context, boolValue_, out);
        return;
    }

    out.Append(boolValue_.defaultValue ? "" : "not ");
    out.Append(condition);
}

void EnvQueryRuntimeTest::AppendScoreRule(const EnvQueryDescribeContext& context,
                                          StringView condition,
                                          StringBuilderBase& out) const noexcept {
    if (!IsScoring()) {
        out.Append("don't score");
        return;
    }

    const float weight = math::Abs(scoringFactor_.defaultValue);
    if (scoringEquation_ == EnvTestScoreEquation::Constant) {
        out.Append("constant score [");
        if (scoringFactor_.IsDynamic()) {
            eqs_text::AppendValue(context, scoringFactor_, out);
        } else {
            out.AppendFormat("x{:.2f}", weight);
        }

        out.Append("]");
        return;
    }

    if (scoringFactor_.IsDynamic()) {
        out.Append("score factor: ");
        eqs_text::AppendValue(context, scoringFactor_, out);
        return;
    }

    // 큰 값이 높은 점수를 받는지다. InverseLinear는 방향을 뒤집는다.
    const bool rises = scoringEquation_ == EnvTestScoreEquation::InverseLinear
                           ? scoringFactor_.defaultValue < 0.0f
                           : scoringFactor_.defaultValue > 0.0f;
    out.Append("prefer ");
    if (filterType_ == EnvTestFilterType::Match) {
        // 참거짓 시험의 값은 바라는 값과 같으면 1이다.
        const bool dynamic = boolValue_.IsDynamic();
        out.Append(rises == (dynamic || boolValue_.defaultValue) ? "" : "not ");
        out.Append(condition);
        if (dynamic) {
            out.Append(": ");
            eqs_text::AppendValue(context, boolValue_, out);
        }
    } else if (defineReferenceValue_) {
        out.Append(rises ? "near " : "far from ");
        eqs_text::AppendValue(context, referenceValue_, out);
    } else {
        out.Append(rises ? "greater" : "lesser");
    }

    out.AppendFormat(" [x{:.2f}]", weight);
}

void EnvQueryRuntimeTest::NormalizeItemScores(EnvQueryInstance& query) const noexcept {
    if (!IsScoring()) {
        return;
    }

    const AiDataProviderBindContext bind = query.BindContext();
    const float factor = scoringFactor_.Value(bind);
    float minScore =
        normalizationType_ == EnvQueryNormalizationType::Absolute ? 0.0f : EnvQueryBigNumber;
    float maxScore = -EnvQueryBigNumber;
    if (clampMinType_ == EnvQueryTestClamping::FilterThreshold) {
        minScore = floatValueMin_.Value(bind);
    } else if (clampMinType_ == EnvQueryTestClamping::SpecifiedValue) {
        minScore = scoreClampMin_.Value(bind);
    }

    if (clampMaxType_ == EnvQueryTestClamping::FilterThreshold) {
        maxScore = floatValueMax_.Value(bind);
    } else if (clampMaxType_ == EnvQueryTestClamping::SpecifiedValue) {
        maxScore = scoreClampMax_.Value(bind);
    }

    const usize test = static_cast<usize>(query.currentTest_);
    const usize count = query.items.Size();
    if (clampMinType_ == EnvQueryTestClamping::None ||
        clampMaxType_ == EnvQueryTestClamping::None) {
        for (usize index = 0; index < count; ++index) {
            if (!query.items[index].IsValid()) {
                continue;
            }

            const float value = query.TestResult(index, test);
            if (value != EnvQuerySkippedItemValue) {
                if (clampMinType_ == EnvQueryTestClamping::None) {
                    minScore = math::Min(minScore, value);
                }

                if (clampMaxType_ == EnvQueryTestClamping::None) {
                    maxScore = math::Max(maxScore, value);
                }
            }
        }
    }

    if (minScore == maxScore) {
        return;
    }

    const float target = defineReferenceValue_ ? referenceValue_.Value(bind) : maxScore;
    const float span = math::Max(math::Abs(target - minScore), math::Abs(target - maxScore));
    const float weight = math::Abs(factor);
    for (usize index = 0; index < count; ++index) {
        if (!query.items[index].IsValid()) {
            continue;
        }

        float weighted = 0.0f;
        const float value = query.TestResult(index, test);
        if (value != EnvQuerySkippedItemValue) {
            const float clamped = ClampEqsScore(value, minScore, maxScore);
            const float normalized = factor >= 0.0f ? 1.0f - math::Abs(target - clamped) / span
                                                    : math::Abs(target - clamped) / span;
            switch (scoringEquation_) {
            case EnvTestScoreEquation::Linear:
                weighted = weight * normalized;
                break;
            case EnvTestScoreEquation::InverseLinear:
                weighted = weight * (1.0f - normalized);
                break;
            case EnvTestScoreEquation::Square:
                weighted = weight * (normalized * normalized);
                break;
            case EnvTestScoreEquation::SquareRoot:
                weighted = weight * math::Sqrt(normalized);
                break;
            case EnvTestScoreEquation::Constant:
                weighted = normalized > 0.0f ? weight : 0.0f;
                break;
            }
        }

        query.items[index].score += weighted;
        query.NoteScore(index, test, weighted);
    }
}

Vec3d EnvQueryRuntimeTest::ItemLocation(EnvQueryInstance& query, usize index) const noexcept {
    if (query.itemType == nullptr ||
        !query.itemType->IsChildOf(EnvQueryItemTypeVectorBase::Get())) {
        return Vec3d();
    }

    const auto& vectors = static_cast<const EnvQueryItemTypeVectorBase&>(*query.itemType);
    return vectors.ItemLocation(query.GetWorld(), query.ItemRawMemory(index));
}

Rotator<double> EnvQueryRuntimeTest::ItemRotation(EnvQueryInstance& query,
                                                  usize index) const noexcept {
    if (query.itemType == nullptr ||
        !query.itemType->IsChildOf(EnvQueryItemTypeVectorBase::Get())) {
        return Rotator<double>();
    }

    const auto& vectors = static_cast<const EnvQueryItemTypeVectorBase&>(*query.itemType);
    return vectors.ItemRotation(query.GetWorld(), query.ItemRawMemory(index));
}

ObjectHandle EnvQueryRuntimeTest::ItemActor(EnvQueryInstance& query, usize index) const noexcept {
    if (query.itemType == nullptr || !query.itemType->IsChildOf(EnvQueryItemTypeActorBase::Get())) {
        return ObjectHandle();
    }

    const auto& actors = static_cast<const EnvQueryItemTypeActorBase&>(*query.itemType);
    return actors.ItemActor(query.ItemRawMemory(index));
}

} // namespace rocks
