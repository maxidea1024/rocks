#pragma once

#include <Core/Memory/SharedPtr.h>

namespace rocks {

class GameFeatureDeactivation;

namespace detail {
class GameFeatureHoldList;
} // namespace detail

// 기능 끄기를 붙잡는 token이다(UE FGameFeatureDeactivatingContext::PauseDeactivationUntilComplete —
// Docs/Design/ModularGameplay 6.5절). 이동만 된다. 쥐고 있는 동안 기능은 Loaded로 내려가지 않는다.
// 사라지거나 Reset하면 풀린다. GameFeatureSubsystem보다 오래 살아도 된다.
//
// 사용 예(컷씬이 끝날 때까지 끄기를 미룬다):
//   void OnDeactivating(GameFeatureDeactivation& deactivation) noexcept override {
//       if (auto hold = deactivation.Hold("the fishing cutscene is playing"); hold) {
//           cutscene_.OnFinished([held = Move(hold.Value())]() mutable noexcept { held.Reset(); });
//       }
//   }
//
// 스레드: 게임 스레드에서만 놓는다.
class ROCKS_GAMEFEATURES_API GameFeatureHold {
public:
    GameFeatureHold() noexcept;
    ~GameFeatureHold();
    GameFeatureHold(GameFeatureHold&& other) noexcept;
    GameFeatureHold& operator=(GameFeatureHold&& other) noexcept;
    GameFeatureHold(const GameFeatureHold&) = delete;
    GameFeatureHold& operator=(const GameFeatureHold&) = delete;

    // 끄기를 붙잡고 있는지다.
    bool IsValid() const noexcept;

    // 지금 놓는다. 비어 있으면 아무것도 하지 않는다. 기능은 다음 프레임에 내려간다.
    void Reset() noexcept;

private:
    friend class GameFeatureDeactivation;

    GameFeatureHold(const SharedPtr<detail::GameFeatureHoldList>& list, uint64 serial) noexcept;

    SharedPtr<detail::GameFeatureHoldList> list_;
    uint64 serial_ = 0;
};

} // namespace rocks
