#pragma once

#include <Core/Text/StringView.h>

namespace rocks {

class Engine;

// 기능이 켜지는 동안 action이 받는 문맥이다(Docs/Design/ModularGameplay 6.2절). 호출 동안만
// 유효하다.
class ROCKS_GAMEFEATURES_API GameFeatureActivation {
public:
    GameFeatureActivation(StringView feature, Engine& engine) noexcept
        : feature_(feature), engine_(engine) {
    }

    GameFeatureActivation(const GameFeatureActivation&) = delete;
    GameFeatureActivation& operator=(const GameFeatureActivation&) = delete;

    // 켜지는 기능의 이름이다.
    StringView Feature() const noexcept {
        return feature_;
    }

    Engine& GetEngine() const noexcept {
        return engine_;
    }

private:
    StringView feature_;
    Engine& engine_;
};

} // namespace rocks
