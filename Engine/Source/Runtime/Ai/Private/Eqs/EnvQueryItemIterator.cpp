#include "../AiLog.h"

#include <Ai/Eqs/EnvQueryInstance.h>
#include <Ai/Eqs/EnvQueryItemIterator.h>
#include <Ai/Eqs/EnvQueryRuntimeTest.h>
#include <Core/Math/MathUtility.h>

// 시험의 item 반복자다(UE FEnvQueryInstance::FItemIterator — Docs/Design/AiRuntime 11.8절).
namespace rocks {

EnvQueryItemIterator::EnvQueryItemIterator(const EnvQueryRuntimeTest& test, EnvQueryInstance& query,
                                           int32 startIndex) noexcept
    : query_(query) {
    if (startIndex >= 0) {
        currentItem_ = startIndex;
    } else {
        // 이어 할 item부터, 그 item이 없거나 유효하지 않으면 다음 유효 item이다(UE).
        currentItem_ = query.currentTestStartingItem_;
        const auto count = static_cast<int32>(query.items.Size());
        if (currentItem_ >= count || !query.items[static_cast<usize>(currentItem_)].IsValid()) {
            Advance();
        }
    }

    filterOperator_ = test.FilterOperator();
    scoreOperator_ = test.ScoreOperator();
    filtering_ = test.Purpose() == EnvTestPurpose::Filter ||
                 test.Purpose() == EnvTestPurpose::FilterAndScore;
    deadline_ =
        query.currentStepTimeLimit_ > 0.0 ? query.Now() + query.currentStepTimeLimit_ : -1.0;
    InitItemScore();
}

EnvQueryItemIterator::~EnvQueryItemIterator() {
    query_.currentTestStartingItem_ = currentItem_;
}

EnvQueryItemIterator::operator bool() const noexcept {
    return currentItem_ < static_cast<int32>(query_.items.Size()) && !query_.foundSingleResult_ &&
           (deadline_ < 0.0 || query_.Now() < deadline_);
}

void EnvQueryItemIterator::operator++() noexcept {
    StoreTestResult();
    if (!query_.foundSingleResult_) {
        InitItemScore();
        Advance();
    }
}

void EnvQueryItemIterator::Advance() noexcept {
    const auto count = static_cast<int32>(query_.items.Size());
    ++currentItem_;
    while (currentItem_ < count && !query_.items[static_cast<usize>(currentItem_)].IsValid()) {
        ++currentItem_;
    }
}

void EnvQueryItemIterator::InitItemScore() noexcept {
    numPassedForItem_ = 0;
    numTestsForItem_ = 0;
    itemScore_ = 0.0f;
    passed_ = true;
    forced_ = false;
    failedValue_ = {};
}

void EnvQueryItemIterator::SetScore(EnvTestPurpose purpose, EnvTestFilterType filterType,
                                    float score, float filterMin, float filterMax) noexcept {
    if (forced_) {
        return;
    }

    bool passedTest = true;
    if (purpose != EnvTestPurpose::Score) {
        switch (filterType) {
        case EnvTestFilterType::Maximum:
            passedTest = score <= filterMax;
            break;
        case EnvTestFilterType::Minimum:
            passedTest = score >= filterMin;
            break;
        case EnvTestFilterType::Range:
            passedTest = score >= filterMin && score <= filterMax;
            break;
        case EnvTestFilterType::Match:
            Log::Error(LogEqs,
                       "Filtering Type set to 'Match' for floating point test.  Will consider test "
                       "as failed in all cases.");
            passedTest = false;
            break;
        }
    }

    if (passedTest) {
        SetScoreInternal(score);
        ++numPassedForItem_;
    } else if (!failedValue_.HasValue()) {
        failedValue_ = score;
    }

    ++numTestsForItem_;
}

void EnvQueryItemIterator::SetScore(EnvTestPurpose purpose, EnvTestFilterType filterType,
                                    bool score, bool expected) noexcept {
    (void)purpose;
    if (forced_) {
        return;
    }

    bool passedTest = true;
    switch (filterType) {
    case EnvTestFilterType::Match:
        passedTest = score == expected;
        break;
    case EnvTestFilterType::Maximum:
        Log::Error(LogEqs,
                   "Filtering Type set to 'Maximum' for boolean test.  Will consider test as "
                   "failed in all cases.");
        passedTest = false;
        break;
    case EnvTestFilterType::Minimum:
        Log::Error(LogEqs,
                   "Filtering Type set to 'Minimum' for boolean test.  Will consider test as "
                   "failed in all cases.");
        passedTest = false;
        break;
    case EnvTestFilterType::Range:
        Log::Error(LogEqs,
                   "Filtering Type set to 'Range' for boolean test.  Will consider test as failed "
                   "in all cases.");
        passedTest = false;
        break;
    }

    // 거르지 않으면 다른 값도 통과로 치고 점수만 다르다(UE).
    if (passedTest || !filtering_) {
        SetScoreInternal(passedTest ? 1.0f : 0.0f);
        ++numPassedForItem_;
    } else if (!failedValue_.HasValue()) {
        failedValue_ = score ? 1.0f : 0.0f;
    }

    ++numTestsForItem_;
}

void EnvQueryItemIterator::SetScoreInternal(float score) noexcept {
    switch (scoreOperator_) {
    case EnvTestScoreOperator::AverageScore:
        itemScore_ += score;
        break;
    case EnvTestScoreOperator::MinScore:
        if (numPassedForItem_ == 0 || itemScore_ > score) {
            itemScore_ = score;
        }

        break;
    case EnvTestScoreOperator::MaxScore:
        if (numPassedForItem_ == 0 || itemScore_ < score) {
            itemScore_ = score;
        }

        break;
    case EnvTestScoreOperator::Multiply:
        // 첫 값은 그대로 둔다(0에 곱하지 않는다 — UE).
        itemScore_ = numTestsForItem_ == 0 ? score : itemScore_ * score;
        break;
    }
}

void EnvQueryItemIterator::CheckItemPassed() noexcept {
    if (forced_) {
        return;
    }

    if (numTestsForItem_ == 0) {
        passed_ = false;
    } else if (!filtering_) {
        passed_ = true;
    } else if (filterOperator_ == EnvTestFilterOperator::AllPass) {
        passed_ = passed_ && numPassedForItem_ == numTestsForItem_;
    } else {
        passed_ = passed_ && numPassedForItem_ > 0;
    }
}

void EnvQueryItemIterator::HandleFailedTestResult() noexcept {
    itemScore_ = -1.0f;
    query_.items[static_cast<usize>(currentItem_)].Discard();
    query_.NoteFailure(static_cast<usize>(currentItem_), failedValue_);
    --query_.numValidItems_;
}

void EnvQueryItemIterator::StoreTestResult() noexcept {
    CheckItemPassed();
    if (math::IsNaN(itemScore_)) {
        Log::Error(LogEqs, "Query [{Query}] test produced a NaN score for item {Item}",
                   query_.QueryName(), currentItem_);
    }

    const auto item = static_cast<usize>(currentItem_);
    const auto test = static_cast<usize>(query_.currentTest_);
    if (query_.IsInSingleItemFinalSearch()) {
        // SingleResult 마지막 거름: 처음 통과한 item 하나를 고른다(UE).
        if (passed_) {
            if (forced_) {
                // 건너뛴 값 같은 특별 값을 남긴다.
                query_.TestResult(item, test) = itemScore_;
            }

            query_.PickSingleItem(item);
            query_.foundSingleResult_ = true;
        } else {
            HandleFailedTestResult();
        }

        return;
    }

    if (!passed_ && filtering_) {
        HandleFailedTestResult();
    } else if (scoreOperator_ == EnvTestScoreOperator::AverageScore && !forced_) {
        itemScore_ =
            numPassedForItem_ != 0 ? itemScore_ / static_cast<float>(numPassedForItem_) : 0.0f;
    }

    query_.TestResult(item, test) = itemScore_;
}

} // namespace rocks
