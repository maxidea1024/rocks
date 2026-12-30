#pragma once

namespace rocks {

// 조건 하나의 답이다(UE FWorldConditionResult).
struct WorldConditionResult {
    // 다음 평가에 다시 물어야 하는 답이다.
    static constexpr WorldConditionResult Uncached(bool value) noexcept {
        return WorldConditionResult{value, false};
    }

    // WorldConditionInvalidator로 지울 때까지 같은 답이다. 답이 바뀌는 것을 알 길이 있을 때만 쓴다.
    static constexpr WorldConditionResult Cached(bool value) noexcept {
        return WorldConditionResult{value, true};
    }

    bool value = false;
    bool canBeCached = false;
};

} // namespace rocks
