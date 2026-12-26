#pragma once

#include <Ai/Eqs/EnvQueryTypes.h>
#include <Base/Types.h>
#include <Core/Optional.h>

namespace rocks {

class EnvQueryInstance;
class EnvQueryRuntimeTest;

// 시험이 유효 item을 돌며 거르고 점수를 매기는 반복자다(UE FEnvQueryInstance::FItemIterator —
// Docs/Design/AiRuntime 11.8절). 질의 시간 한도가 있으면 마감에 닿을 때 멈추고, 소멸이 이어 할
// item을 질의에 남긴다(시간 조각). context 값이 여럿이면 item 하나에 SetScore를 여러 번 부른다.
//
// 사용 예:
//   for (EnvQueryItemIterator it(*this, query); it; ++it) {
//       const float distance = ...;
//       it.SetScore(Purpose(), FilterType(), distance, low, high);
//   }
//
// 스레드: World의 게임 스레드 전용이다. 한 질의에 반복자 하나만 산다.
class ROCKS_AI_API EnvQueryItemIterator {
public:
    // startIndex가 음수면 질의가 남긴 이어 할 item부터다(UE INDEX_NONE).
    EnvQueryItemIterator(const EnvQueryRuntimeTest& test, EnvQueryInstance& query,
                         int32 startIndex = -1) noexcept;

    EnvQueryItemIterator(const EnvQueryItemIterator&) = delete;
    EnvQueryItemIterator& operator=(const EnvQueryItemIterator&) = delete;

    ~EnvQueryItemIterator();

    // 지금 item 번호다.
    usize Index() const noexcept {
        return static_cast<usize>(currentItem_);
    }

    // 수 값으로 거르고 점수를 매긴다(UE SetScore float). score는 날 값이고 filterMin·filterMax는
    // 거르기에만 쓴다. Match 거르기는 Error 뒤 실패다.
    void SetScore(EnvTestPurpose purpose, EnvTestFilterType filterType, float score,
                  float filterMin, float filterMax) noexcept;

    // bool 값으로 거르고 점수를 매긴다(UE SetScore bool — Match만, 다른 형식은 Error 뒤 실패).
    void SetScore(EnvTestPurpose purpose, EnvTestFilterType filterType, bool score,
                  bool expected) noexcept;

    // 지금 item의 상태·점수를 정한다(뒤의 SetScore는 무시 — UE ForceItemState).
    void ForceItemState(EnvItemStatus status, float score = EnvQuerySkippedItemValue) noexcept {
        forced_ = true;
        passed_ = status == EnvItemStatus::Passed;
        itemScore_ = score;
    }

    // 시간 한도를 끈다(UE IgnoreTimeLimit — 조심해서 쓴다).
    EnvQueryItemIterator& IgnoreTimeLimit() noexcept {
        deadline_ = -1.0;
        return *this;
    }

    explicit operator bool() const noexcept;

    void operator++() noexcept;

private:
    void Advance() noexcept;
    void InitItemScore() noexcept;
    void SetScoreInternal(float score) noexcept;
    void CheckItemPassed() noexcept;
    void HandleFailedTestResult() noexcept;
    void StoreTestResult() noexcept;

    EnvQueryInstance& query_;
    int32 currentItem_ = 0;
    double deadline_ = -1.0;
    float itemScore_ = 0.0f;
    int32 numPassedForItem_ = 0;
    int32 numTestsForItem_ = 0;
    EnvTestFilterOperator filterOperator_ = EnvTestFilterOperator::AllPass;
    EnvTestScoreOperator scoreOperator_ = EnvTestScoreOperator::AverageScore;
    bool passed_ = true;
    bool forced_ = false;
    bool filtering_ = false;
    // 이 item에서 처음 떨어진 값이다(디버거의 기록에 남는다).
    Optional<float> failedValue_;
};

} // namespace rocks
