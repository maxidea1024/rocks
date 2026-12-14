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
