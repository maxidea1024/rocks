#pragma once

#include <Config/CVar.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <GameFeatures/GameFeatureState.h>

namespace rocks::detail {

// `game.features`: 시작 상태를 바꾼다(부팅 값, 예: `Fishing:Active,Racing:Installed`).
extern BootCVar<String> GameFeaturesVar;
// `game.feature_hold_warning_ms`: 끄기를 이만큼 붙잡으면 이유를 Warning으로 남긴다(0이면 끈다).
extern CVar<int64> GameFeatureHoldWarningVar;

// text(game.features의 형식)의 항목을 차례로 읽는다.
//
// 사용 예:
//   GameFeatureOverrideReader reader(GameFeaturesVar.Get());
//   while (reader.Next()) { Apply(reader.Feature(), reader.State()); }
//   if (!reader.IsValid()) { /* reader.Entry()가 틀린 항목이다 */ }
class GameFeatureOverrideReader {
public:
    explicit GameFeatureOverrideReader(StringView text) noexcept : rest_(text) {
    }

    // 다음 항목을 읽는다. 끝났거나 틀린 항목을 만나면 거짓이다. 빈 항목(쉼표만)은 건너뛴다.
    bool Next() noexcept;

    bool IsValid() const noexcept {
        return valid_;
    }

    // 마지막으로 본 항목 전체다.
    StringView Entry() const noexcept {
        return entry_;
    }

    StringView Feature() const noexcept {
        return feature_;
    }

    GameFeatureState State() const noexcept {
        return state_;
    }

private:
    StringView rest_;
    StringView entry_;
    StringView feature_;
    GameFeatureState state_ = GameFeatureState::Installed;
    bool valid_ = true;
};

// 위 설정과 콘솔 명령을 등록한다(시험도 부른다). 오류는 ConfigContext::Register와 같다.
ROCKS_GAMEFEATURES_API Result<void>
RegisterGameFeatureSettings(config::ConfigContext& context) noexcept;

} // namespace rocks::detail
