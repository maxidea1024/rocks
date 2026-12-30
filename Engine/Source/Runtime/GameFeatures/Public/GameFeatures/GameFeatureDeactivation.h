#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <GameFeatures/GameFeatureHold.h>

namespace rocks {

class Engine;

// 기능이 꺼지는 동안 action이 받는 문맥이다(UE FGameFeatureDeactivatingContext —
// Docs/Design/ModularGameplay 6.5절). 호출 동안만 유효하다. 켜다가 실패해 되돌릴 때도 온다.
class ROCKS_GAMEFEATURES_API GameFeatureDeactivation {
public:
    GameFeatureDeactivation(StringView feature, Engine& engine,
                            const SharedPtr<detail::GameFeatureHoldList>& holds) noexcept;
    ~GameFeatureDeactivation();
    GameFeatureDeactivation(const GameFeatureDeactivation&) = delete;
    GameFeatureDeactivation& operator=(const GameFeatureDeactivation&) = delete;

    // 꺼지는 기능의 이름이다.
    StringView Feature() const noexcept {
        return feature_;
    }

    Engine& GetEngine() const noexcept {
        return engine_;
    }

    // 돌려준 token을 놓을 때까지 끄기를 미룬다. reason은 오래 붙잡을 때의 경고와
    // game.listfeatures에 나온다(영어, 복사한다). 엔진이 끝날 때는 기다리지 않는다. 오류: 빈
    // reason InvalidArgument, 할당 실패.
    Result<GameFeatureHold> Hold(StringView reason) noexcept;

private:
    StringView feature_;
    Engine& engine_;
    SharedPtr<detail::GameFeatureHoldList> holds_;
};

} // namespace rocks
