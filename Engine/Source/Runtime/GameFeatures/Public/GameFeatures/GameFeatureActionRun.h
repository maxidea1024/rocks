#pragma once

#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class GameFeatureActivation;
class GameFeatureDeactivation;
class GameFeatureInstance;
class World;

// 켜져 있는 기능의 action 하나가 갖는 실행 상태다(Docs/Design/ModularGameplay 6.2절). 에셋의
// GameFeatureAction은 읽기 전용이라 등록한 것, 얻은 handle 같은 값은 모두 여기에 둔다. 기능이
// Registered에 들어갈 때 만들고, Installed로 내려가면 없앤다.
//
// 들어가는 hook(OnRegistering·OnLoading·OnActivating·OnInstanceAdded·OnWorldAdded)이 실패하면
// 기능은 앞 상태로 되돌아간다. 이미 성공한 action에는 짝이 되는 나오는 hook을 역순으로 부른다.
// 실패한 action 자신의 나오는 hook은 부르지 않으므로, 실패를 돌려주기 전에 자기가 한 일을 되돌린다.
//
// 사용 예:
//   class FishingWeatherRun final : public GameFeatureActionRun {
//   public:
//       // 등록하고 token을 갖는다.
//       Result<void> OnActivating(GameFeatureActivation&) noexcept override;
//       // token을 놓는다.
//       void OnDeactivating(GameFeatureDeactivation&) noexcept override;
//   };
//
// 스레드: 모든 hook은 게임 스레드에서, World Tick 밖에서 부른다.
class ROCKS_GAMEFEATURES_API GameFeatureActionRun {
public:
    GameFeatureActionRun() noexcept = default;
    virtual ~GameFeatureActionRun() = default;
    GameFeatureActionRun(const GameFeatureActionRun&) = delete;
    GameFeatureActionRun& operator=(const GameFeatureActionRun&) = delete;

    // Registered에 들고 날 때다. 기본은 아무것도 하지 않는다(아래 모두 같다).
    virtual Result<void> OnRegistering() noexcept;
    virtual void OnUnregistering() noexcept;

    // Loaded에 들고 날 때다. 들어갈 때 bundle의 에셋은 이미 메모리에 있다.
    virtual Result<void> OnLoading() noexcept;
    virtual void OnUnloading() noexcept;

    // 켤 때와 끌 때다. 끄기를 미루려면 deactivation에서 붙잡는 token을 받는다.
    virtual Result<void> OnActivating(GameFeatureActivation& activation) noexcept;
    virtual void OnDeactivating(GameFeatureDeactivation& deactivation) noexcept;

    // 켜져 있는 동안 게임이 첫 World를 열 때와 끝날 때다. 켤 때 이미 있는 게임에는 모든 action의
    // OnActivating 뒤에, 끌 때는 OnDeactivating 앞에 부른다. 켤 때 온 게임에서 실패하면 켜기가
    // 실패하고, 나중에 온 게임에서 실패하면 그 게임에서만 이 기능이 빠진다.
    virtual Result<void> OnInstanceAdded(GameFeatureInstance& instance) noexcept;
    virtual void OnInstanceRemoved(GameFeatureInstance& instance) noexcept;

    // instance가 앞과 다른 네트워크 모드의 World를 열 때다. 그 World의 Actor는 아직 없다.
    virtual void OnInstanceNetModeChanged(GameFeatureInstance& instance) noexcept;

    // instance가 게임 World를 열 때마다(맵의 Actor가 놓이기 전), 그리고 켤 때 이미 연 World에
    // 부른다. OnInstanceAdded와 OnInstanceNetModeChanged 뒤다. 켤 때 실패하면 켜기가 실패하고,
    // 나중에 연 World에서 실패하면 그 게임에서만 이 기능이 빠진다. 여기서 그 World를 없앤 action은
    // 실패한 것으로 본다.
    virtual Result<void> OnWorldAdded(GameFeatureInstance& instance, World& world) noexcept;
    // 끌 때와 그 World가 끝난 뒤다(OnInstanceRemoved 앞). 끝난 World의 Actor는 이미 없고, 누가
    // World를 직접 없앴으면 저장소만 남아 있다. world 참조를 여기서 놓는다. World의 객체를
    // RootRef로 쥐면 안 된다. World는 그것이 사라져야 끝나고, 이 hook은 그 뒤에 온다.
    virtual void OnWorldRemoved(GameFeatureInstance& instance, World& world) noexcept;

    // 플레이어가 PlayerController와 이어진 뒤, Pawn을 만들기 전이다. 접속한 사람도 온다. 켤 때 이미
    // 있는 플레이어에는 OnWorldAdded 뒤에 부른다. 앞의 hook이 내보낸 플레이어는 뒤의 action에 오지
    // 않는다. 나갈 때의 hook은 없다. PlayerController가 World에서 사라진다.
    virtual void OnPlayerJoined(GameFeatureInstance& instance, World& world,
                                ObjectHandle playerController) noexcept;

    // instance의 World가 열려 있는 동안 프레임마다, 그 프레임의 World Tick 앞이다. World가 멈춰
    // 있어도 온다. 그 자리에서 하지 못한 일을 이어서 하는 action이 쓴다. 예: 스크립트를 다시 읽어
    // 새 객체가 된 Actor에 다시 할 일. World::AddRegenerationHandleListener 안에서는 게임 코드를
    // 부를 수 없어서 거기서는 handle만 옮기고 나머지를 여기서 한다. 할 일이 없으면 바로 돌아간다.
    virtual void OnWorldFrame(GameFeatureInstance& instance, World& world) noexcept;
};

} // namespace rocks
