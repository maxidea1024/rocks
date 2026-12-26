#pragma once

#include <Core/Delegate.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <GameFeatures/GameFeatureState.h>
#include <Meta/Annotations.h>
#include <Object/Event.h>
#include <ScriptWorld/ScriptWorldSystem.h>

namespace rocks {

class GameFeatureSubsystem;

// Sparks가 게임 기능을 묻고 켜고 끄는 World 객체다(UE UGameFeaturesSubsystem의 Blueprint 쪽 —
// Docs/Design/ModularGameplay 6.9절). C++는 GameFeatureSubsystem을 바로 쓴다.
//
// 기능은 엔진 전체의 것이라 맵을 바꿔도 상태가 남는다. 편집 World이거나 엔진에 기능이 없으면 처음
// 한 번 Warning을 남기고 아무것도 하지 않는다.
//
// 사용 예(Sparks):
//   class FishingSign : Actor {
//       var Features: GameFeatureSystem? = null;
//
//       on Start() {
//           let features = World.System<GameFeatureSystem>();
//           Features = features;
//           if (!features.SetTargetState("Fishing", GameFeatureState.Active)) { ShowClosed(); }
//       }
//
//       on Features.StateChanged(feature: string, state: GameFeatureState) {
//           if (feature == "Fishing" && state == GameFeatureState.Active) { ShowOpen(); }
//       }
//   }
ROCKS_CLASS(ScriptType)
class ROCKS_GAMEFEATURES_API GameFeatureSystem final : public ScriptWorldSystem {
    ROCKS_GENERATED_BODY()

public:
    explicit GameFeatureSystem(Allocator& allocator) noexcept;
    ~GameFeatureSystem() noexcept;

    // 켜져 있는지다. 끄는 중이거나 없는 기능이면 거짓이다.
    ROCKS_FUNCTION(ScriptCallable, Pure) bool IsActive(StringView feature) const noexcept;
    // 지금 상태다. 없는 기능이면 비었다.
    ROCKS_FUNCTION(ScriptCallable, Pure)
    Optional<GameFeatureState> StateOf(StringView feature) const noexcept;
    // feature가 갈 상태를 정한다. 다음 프레임부터 한 단계씩 간다. 결과는 event로 온다. 없는
    // 기능이거나 게임의 정책이 거절하면 거짓이다(Warning).
    ROCKS_FUNCTION(ScriptCallable)
    bool SetTargetState(StringView feature, GameFeatureState state) const noexcept;

    // 어느 기능이든 상태가 한 단계 바뀌었다. 이 객체를 처음 얻은 뒤의 변화만 온다. 스크립트는
    // 그 프레임의 다음 스크립트 차례에 순서대로 받는다. 기능은 그 사이 더 갔을 수 있으므로 state가
    // StateOf의 답과 다를 수 있다.
    ROCKS_PROPERTY(ScriptAssignable, Params = "feature,state")
    Event<const String&, GameFeatureState> stateChanged;
    // 어느 기능이 state로 가지 못했다. 이유는 로그에 있다.
    ROCKS_PROPERTY(ScriptAssignable, Params = "feature,state")
    Event<const String&, GameFeatureState> failed;

protected:
    Result<void> OnBound() noexcept override;
    void OnReleased() noexcept override;

private:
    // 이 World의 엔진이 가진 기능이다. 없으면 처음 한 번 Warning을 남기고 null이다.
    GameFeatureSubsystem* Features() const noexcept;
    void Forward(Event<const String&, GameFeatureState>& event, StringView feature,
                 GameFeatureState state) noexcept;

    ROCKS_NATIVE() Allocator* allocator_;
    // 알림을 건 곳이다. OnReleased까지 유효하다.
    ROCKS_NATIVE() GameFeatureSubsystem* features_ = nullptr;
    ROCKS_NATIVE() DelegateHandle changedHandle_;
    ROCKS_NATIVE() DelegateHandle failedHandle_;
    ROCKS_NATIVE() mutable bool warnedMissing_ = false;
};

} // namespace rocks
