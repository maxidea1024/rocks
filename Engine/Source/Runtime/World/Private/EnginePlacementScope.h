#pragma once

namespace rocks::detail {

// 엔진이 서버의 뜻대로 옮기거나 제자리로 돌려놓는 동안 세운다. 게임 코드가 옮긴 것으로 치지 않는다
// (SceneComponent::placedByEngine_ — Docs/Design/EngineRuntime 44.15절).
class EnginePlacementScope {
public:
    explicit EnginePlacementScope(bool& flag) noexcept : flag_(flag), previous_(flag) {
        flag_ = true;
    }

    ~EnginePlacementScope() {
        flag_ = previous_;
    }

    EnginePlacementScope(const EnginePlacementScope&) = delete;
    EnginePlacementScope& operator=(const EnginePlacementScope&) = delete;

private:
    bool& flag_;
    bool previous_;
};

} // namespace rocks::detail
