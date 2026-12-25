#include "EqsItemMarks.h"

#include <Ai/Eqs/EnvQueryRuntimeTest.h>
#include <Core/Math/MathUtility.h>

namespace rocks::detail {

namespace {

constexpr Color WinnerColor(0, 255, 97);
constexpr Color OtherColor(0, 124, 44);
constexpr Color DiscardedColor(0, 0, 203, 153);
constexpr Color UntestedColor(124, 255, 255);
constexpr float Best5PctFraction = 0.95f;
constexpr float Best25PctFraction = 0.75f;

// 0이 빨강, 0.5가 노랑, 1이 초록이다.
Color RedToGreen(float fraction) noexcept {
    const float value = math::Clamp(fraction, 0.0f, 1.0f);
    const float red = math::Min((1.0f - value) * 2.0f, 1.0f);
    const float green = math::Min(value * 2.0f, 1.0f);
    return Color(static_cast<uint8>(red * 255.0f), static_cast<uint8>(green * 255.0f), 0);
}

} // namespace

EqsItemMarks::EqsItemMarks(const EnvQueryRecord& record) noexcept : record_(record) {
    // 점수가 모두 양수면 0이 빨강이다(UE).
    for (usize item = 0; item < record.validCount; ++item) {
        const float score = record.items[item].score;
        lowest_ = math::Min(lowest_, score);
        highest_ = item == 0 ? score : math::Max(highest_, score);
    }
}

Color EqsItemMarks::ColorOf(usize item) const noexcept {
    if (item >= record_.validCount) {
        return DiscardedColor;
    }

    if (record_.singleResult) {
        return item == 0 ? WinnerColor : OtherColor;
    }

    if (record_.testsRun == 0) {
        return UntestedColor;
    }

    const float range = highest_ - lowest_;
    return RedToGreen(range > 0.0f ? (record_.items[item].score - lowest_) / range : 0.0f);
}

bool EqsItemMarks::IsHighlighted(usize item, EqsHighlightMode mode) const noexcept {
    if (mode == EqsHighlightMode::All) {
        return true;
    }

    if (item >= record_.validCount || record_.testsRun == 0) {
        return false;
    }

    // 점수가 음수여도 가장 높은 item은 든다.
    const float fraction =
        mode == EqsHighlightMode::Best5Pct ? Best5PctFraction : Best25PctFraction;
    const float threshold = math::Min(highest_, highest_ * fraction);
    return (record_.singleResult && item == 0) || record_.items[item].score >= threshold;
}

void EqsItemMarks::AppendLabel(usize item, StringBuilderBase& out) const noexcept {
    const EnvQueryRecord::Item& entry = record_.items[item];
    if (item >= record_.validCount) {
        if (entry.failedTest >= 0) {
            out.AppendFormat("{}({})",
                             record_.Test(static_cast<usize>(entry.failedTest)).NodeName(),
                             entry.failedTest);
        }

        return;
    }

    if (record_.singleResult && item == 0) {
        out.AppendFormat("Winner {:.2f}", entry.score);
    } else if (record_.testsRun != 0) {
        out.AppendFormat("{:.2f}", entry.score);
    }
}

} // namespace rocks::detail
